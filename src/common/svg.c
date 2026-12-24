/* SVG pictures (logos, icons, charts): an original small renderer. It reads the drawing straight from its
 * text - paths, shapes, groups, <use>, gradients, simple style sheets, strokes and short texts - and paints
 * it with soft edges over the picture's background colour. Everything is bounded: memory comes from the
 * picture decoder's scratch, and a drawing that is too much work is shown as far as it got. */
#include "image.h"
#include "svg.h"
#include "text.h"
typedef struct { float a, b, c, d, e, f; } Mat;                    /* x' = a x + c y + e, y' = b x + d y + f */
typedef struct { u8 kind; u32 rgb; s32 grad; } Paint;               /* kind: 0 none, 1 a colour, 2 a gradient (where its tag is) */
typedef struct {
    Mat m; Paint fill, stroke; u32 color; float sw, op, fop, sop, miter, fsize, dash[6], dasho; int ndash;
    u8 even, cap, join, hide, anchor, bold;
} St;
typedef struct { float x0, y0, x1, y1; s8 dir; } Edge;
typedef struct { const char *n, *v; int nl, vl; } At;
typedef struct { u32 id; u32 pos; } IdPos;
#define MAXAT 48
typedef struct { u8 kind; u32 h; u32 a, b; } SRule;                  /* kind: '.', '#', 't', '*'; its declarations */
typedef struct { float off; u32 rgb; float op; } Stop;
#define MAXE 60000
#define MAXID 1500
#define MAXSR 300
#define MAXPT 12000
static const char *D; static u32 N;
static Edge *ed; static int ne; static IdPos *ids; static int nids; static SRule *sr; static int nsr;
static float *pt; static int npt;                                   /* the flattened line being read, before the matrix */
static float *cov; static s32 *act; static float *xs; static s8 *xd;
static At (*at)[MAXAT]; static u8 *px; static int W, H; static u32 work;                    /* work: what is left of the allowance */
int svg_want_w, svg_want_h; u32 svg_color;
static const Mat ID = { 1, 0, 0, 1, 0, 0 };

/* ---- small arithmetic (the console has no maths library for this part) ---- */
static float fab(float x) { return x < 0 ? -x : x; }
static int bad(float x) { return !(x > -1e7f && x < 1e7f); }
static float root(float x) { if (!(x > 0)) return 0; union { float f; u32 u; } v = { x }; v.u = (v.u >> 1) + 0x1FBD1DF5u; float y = v.f; y = 0.5f * (y + x / y); y = 0.5f * (y + x / y); return 0.5f * (y + x / y); }
#define PI 3.14159265f
static float sn(float x) { if (bad(x)) return 0; int k = (int)(x / (2 * PI)); x -= (float)k * 2 * PI; if (x > PI) x -= 2 * PI; if (x < -PI) x += 2 * PI; if (x > PI / 2) x = PI - x; if (x < -PI / 2) x = -PI - x; float q = x * x; return x * (1 - q / 6 * (1 - q / 20 * (1 - q / 42 * (1 - q / 72)))); }
static float cs(float x) { return sn(x + PI / 2); }
static float at2(float y, float x) {
    float ax = fab(x), ay = fab(y); if (ax + ay == 0) return 0; int sw = ay > ax; float t = sw ? ax / ay : ay / ax, add = 0;
    if (t > 0.41421356f) { t = (t - 1) / (t + 1); add = PI / 4; }
    float q = t * t, r = add + t * (1 - q * (1 / 3.f - q * (1 / 5.f - q * (1 / 7.f - q / 9)))); if (sw) r = PI / 2 - r; if (x < 0) r = PI - r; return y < 0 ? -r : r;
}
static Mat mul(Mat p, Mat q) { Mat r = { p.a * q.a + p.c * q.b, p.b * q.a + p.d * q.b, p.a * q.c + p.c * q.d, p.b * q.c + p.d * q.d, p.a * q.e + p.c * q.f + p.e, p.b * q.e + p.d * q.f + p.f }; return r; }
static float scale_of(Mat m) { return root(fab(m.a * m.d - m.b * m.c)); }

/* ---- reading ---- */
static int ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
static char lc(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static int namec(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == ':' || (u8)c >= 128; }
static u32 hash(const char *s, int n) { u32 h = 2166136261u; for (int i = 0; i < n; i++) h = (h ^ (u8)s[i]) * 16777619u; return h; }
static int is(const char *s, int n, const char *w) { int i = 0; for (; w[i]; i++) if (i >= n || lc(s[i]) != w[i]) return 0; return i == n; }
static int begins(const char *s, int n, const char *w) { for (int i = 0; w[i]; i++) if (i >= n || lc(s[i]) != w[i]) return 0; return 1; }
/* a number at *p (before e); 1 if there was one */
static int num(const char **p, const char *e, float *out) {
    const char *s = *p; while (s < e && (ws(*s) || *s == ',')) s++;
    int neg = 0, dg = 0; if (s < e && (*s == '-' || *s == '+')) neg = *s++ == '-';
    float v = 0; while (s < e && *s >= '0' && *s <= '9') { v = v * 10 + (float)(*s++ - '0'); dg = 1; }
    if (s < e && *s == '.') { s++; float k = 0.1f; while (s < e && *s >= '0' && *s <= '9') { v += k * (float)(*s++ - '0'); k *= 0.1f; dg = 1; } }
    if (!dg) return 0;
    if (s + 1 < e && (*s | 32) == 'e' && ((s[1] >= '0' && s[1] <= '9') || ((s[1] == '-' || s[1] == '+') && s + 2 < e && s[2] >= '0' && s[2] <= '9'))) {
        s++; int en = 0, x = 0; if (*s == '-' || *s == '+') en = *s++ == '-'; while (s < e && *s >= '0' && *s <= '9') { if (x < 40) x = x * 10 + *s - '0'; s++; }
        while (x-- > 0 && v != 0) { v = en ? v * 0.1f : v * 10; if (v > 1e9f) break; }
    }
    if (v > 9e6f) v = 9e6f; *out = neg ? -v : v; *p = s; return 1;
}
static float len_of(const char *v, int n, float full, float em, float def) {   /* a length, in the drawing's units; full: what 100% is */
    const char *p = v, *e = v + n; float x; if (n <= 0 || !num(&p, e, &x)) return def; int l = (int)(e - p);
    if (l && *p == '%') return x * full / 100; if (begins(p, l, "em") || begins(p, l, "rem")) return x * em; if (begins(p, l, "pt")) return x * 4 / 3; if (begins(p, l, "pc")) return x * 16; if (begins(p, l, "mm")) return x * 3.7795f; if (begins(p, l, "cm")) return x * 37.795f; if (begins(p, l, "in")) return x * 96;
    return x;
}
static int hexd(char c) { c = lc(c); return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
int html_color_name(const char *v, int n, u32 *rgb);
/* a colour; op is multiplied by its own see-through part */
static int color(const char *v, int n, u32 cur, u32 *rgb, float *op) {
    while (n && ws(*v)) v++, n--; while (n && ws(v[n - 1])) n--;
    if (n > 1 && v[0] == '#') { int k = 0; u32 d[8]; while (k < 8 && k + 1 < n && hexd(v[k + 1]) >= 0) { d[k] = (u32)hexd(v[k + 1]); k++; }
        if (k == 3 || k == 4) { *rgb = d[0] * 17 << 16 | d[1] * 17 << 8 | d[2] * 17; if (k == 4) *op *= (float)d[3] / 15; return 1; }
        if (k == 6 || k == 8) { *rgb = d[0] << 20 | d[1] << 16 | d[2] << 12 | d[3] << 8 | d[4] << 4 | d[5]; if (k == 8) *op *= (float)(d[6] * 16 + d[7]) / 255; return 1; } return 0; }
    if (is(v, n, "currentcolor")) { *rgb = cur; return 1; }
    if (begins(v, n, "rgb")) {
        const char *p = v, *e = v + n; while (p < e && *p != '(') p++; if (p < e) p++; u32 r = 0; float x;
        for (int i = 0; i < 3; i++) { if (!num(&p, e, &x)) return 0; if (p < e && *p == '%') { x = x * 2.55f; p++; } if (x < 0) x = 0; if (x > 255) x = 255; r = r << 8 | (u32)(x + 0.5f); }
        while (p < e && (ws(*p) || *p == ',' || *p == '/')) p++; if (num(&p, e, &x)) { if (p < e && *p == '%') x /= 100; if (x < 0) x = 0; if (x < 1) *op *= x; }
        *rgb = r; return 1;
    }
    if (is(v, n, "transparent")) { *rgb = 0; *op = 0; return 1; }
    return html_color_name(v, n, rgb);
}
static u32 tag_end(u32 i) { char q = 0; while (i < N) { char c = D[i]; if (q) { if (c == q) q = 0; } else if (c == '"' || c == '\'') q = c; else if (c == '>') return i; i++; } return N; }
/* the attributes of the tag at pos ("<name a=b ...>"); returns how many */
static int attrs(u32 pos, At *a) {
    u32 e = tag_end(pos), i = pos + 1; int n = 0; while (i < e && !ws(D[i]) && D[i] != '/' && D[i] != '>') i++;
    while (i < e && n < MAXAT) {
        while (i < e && (ws(D[i]) || D[i] == '/')) i++; if (i >= e) break;
        u32 s = i; while (i < e && !ws(D[i]) && D[i] != '=' && D[i] != '/') i++; if (i == s) { i++; continue; }
        a[n].n = D + s; a[n].nl = (int)(i - s); while (i < e && ws(D[i])) i++;
        a[n].v = D + i; a[n].vl = 0;
        if (i < e && D[i] == '=') { i++; while (i < e && ws(D[i])) i++; if (i < e && (D[i] == '"' || D[i] == '\'')) { char q = D[i++]; s = i; while (i < e && D[i] != q) i++; a[n].v = D + s; a[n].vl = (int)(i - s); i++; } else { s = i; while (i < e && !ws(D[i])) i++; a[n].v = D + s; a[n].vl = (int)(i - s); } }
        n++;
    }
    return n;
}
static const At *get(const At *a, int n, const char *w) { for (int i = 0; i < n; i++) if (is(a[i].n, a[i].nl, w)) return &a[i]; return 0; }
static float getl(const At *a, int n, const char *w, float full, float em, float def) { const At *t = get(a, n, w); return t ? len_of(t->v, t->vl, full, em, def) : def; }
static int tag_name(u32 pos, const char **s) { u32 i = pos + 1, k = i; while (i < N && namec(D[i])) i++; *s = D + k; for (u32 q = k; q < i; q++) if (D[q] == ':') { *s = D + q + 1; return (int)(i - q - 1); } return (int)(i - k); }
/* the next tag at or after i (comments and the like are passed over); N: none */
static u32 next_tag(u32 i) {
    while (i < N) {
        if (D[i] != '<') { i++; continue; }
        if (i + 3 < N && D[i + 1] == '!' && D[i + 2] == '-') { i += 4; while (i + 2 < N && !(D[i] == '-' && D[i + 1] == '-' && D[i + 2] == '>')) i++; i += 3; continue; }
        if (i + 8 < N && D[i + 1] == '!' && D[i + 2] == '[') { i += 9; continue; }
        if (i + 1 < N && (D[i + 1] == '!' || D[i + 1] == '?')) { int d = 0; while (i < N) { if (D[i] == '[') d++; else if (D[i] == ']') d--; else if (D[i] == '>' && d <= 0) break; i++; } continue; }
        return i;
    }
    return N;
}
static u32 skip_elem(u32 pos) {                                      /* past the whole element */
    int d = 0; for (u32 i = pos; i < N; i = next_tag(i)) { u32 e = tag_end(i); if (e >= N) return N; if (D[i + 1] == '/') d--; else if (D[e - 1] != '/') d++; i = e + 1; if (d <= 0) return i; } return N;
}
static s32 find_id(const char *v, int n) { while (n && ws(*v)) v++, n--; if (!n) return -1; u32 h = hash(v, n); for (int i = 0; i < nids; i++) if (ids[i].id == h) return (s32)ids[i].pos; return -1; }
static s32 ref(const char *v, int n) {                               /* "#id" or "url(#id)": where; -1 */
    while (n && *v != '#') v++, n--; if (!n) return -1; v++; n--; int k = 0; while (k < n && v[k] != ')' && v[k] != '"' && v[k] != '\'') k++; return find_id(v, k);
}

/* ---- painting: edges into coverage, line by line ---- */
static void edge(float x0, float y0, float x1, float y1) {
    if (ne >= MAXE || y0 == y1 || bad(x0) || bad(y0) || bad(x1) || bad(y1)) return;
    Edge *e = &ed[ne]; if (y0 < y1) { e->x0 = x0; e->y0 = y0; e->x1 = x1; e->y1 = y1; e->dir = 1; } else { e->x0 = x1; e->y0 = y1; e->x1 = x0; e->y1 = y0; e->dir = -1; }
    if (e->y1 <= 0 || e->y0 >= (float)H) return; ne++;
}
typedef struct { int radial, n, spread; Mat inv; float x1, y1, dx, dy, l2, r; Stop s[12]; } Grad;
static void put_px(u8 *p, u32 c, float a) { int k = (int)(a * 256 + 0.5f); if (k <= 0) return; if (k > 256) k = 256; int r = (int)(c >> 16 & 255), g = (int)(c >> 8 & 255), b = (int)(c & 255); p[0] = (u8)(p[0] + ((r - p[0]) * k) / 256); p[1] = (u8)(p[1] + ((g - p[1]) * k) / 256); p[2] = (u8)(p[2] + ((b - p[2]) * k) / 256); }
static u32 grad_at(const Grad *g, float x, float y, float *a) {
    float u = g->inv.a * x + g->inv.c * y + g->inv.e, v = g->inv.b * x + g->inv.d * y + g->inv.f, t;
    if (g->radial) { float dx = u - g->x1, dy = v - g->y1; t = g->r > 0 ? root(dx * dx + dy * dy) / g->r : 1; } else t = g->l2 > 0 ? ((u - g->x1) * g->dx + (v - g->y1) * g->dy) / g->l2 : 1;
    if (bad(t)) t = 1; if (g->spread) { int k = (int)t; if (t < 0) k--; t -= (float)k; if (g->spread == 1 && (k & 1)) t = 1 - t; }
    if (t <= g->s[0].off) { *a = g->s[0].op; return g->s[0].rgb; }
    for (int i = 1; i < g->n; i++) if (t <= g->s[i].off) {
        const Stop *p = &g->s[i - 1], *q = &g->s[i]; float d = q->off - p->off, k = d > 0 ? (t - p->off) / d : 1; *a = p->op + (q->op - p->op) * k; u32 c = 0;
        for (int z = 16; z >= 0; z -= 8) { float w = (float)(p->rgb >> z & 255), y2 = (float)(q->rgb >> z & 255); c |= (u32)(w + (y2 - w) * k + 0.5f) << z; } return c;
    }
    *a = g->s[g->n - 1].op; return g->s[g->n - 1].rgb;
}
#define SUB 4
static void sort_edges(int lo, int hi) {                            /* by where they start (heap sort: no deep recursion) */
    int n = hi - lo; Edge *a = ed + lo, t;
    for (int s = n / 2 - 1; s >= 0; s--) { int r = s; for (;;) { int c = 2 * r + 1; if (c >= n) break; if (c + 1 < n && a[c + 1].y0 > a[c].y0) c++; if (a[r].y0 >= a[c].y0) break; t = a[r]; a[r] = a[c]; a[c] = t; r = c; } }
    for (int e = n - 1; e > 0; e--) { t = a[0]; a[0] = a[e]; a[e] = t; int r = 0; for (;;) { int c = 2 * r + 1; if (c >= e) break; if (c + 1 < e && a[c + 1].y0 > a[c].y0) c++; if (a[r].y0 >= a[c].y0) break; t = a[r]; a[r] = a[c]; a[c] = t; r = c; } }
}
static void paint(int even, u32 rgb, float op, const Grad *g) {      /* fills what the edges enclose */
    if (!ne || op <= 0.003f) { ne = 0; return; }
    sort_edges(0, ne); int na = 0, nx = 0; int y = ed[0].y0 > 0 ? (int)ed[0].y0 : 0;
    for (; y < H && (nx < ne || na); y++) {
        int x0 = W, x1 = -1, any = 0;
        for (int s = 0; s < SUB; s++) {
            float sy = (float)y + ((float)s + 0.5f) / SUB; int n = 0;
            while (nx < ne && ed[nx].y0 <= sy) { if (ed[nx].y1 > sy) act[na++] = nx; nx++; }
            for (int i = 0; i < na;) { const Edge *e = &ed[act[i]]; if (e->y1 <= sy) { act[i] = act[--na]; continue; }
                float x = e->x0 + (e->x1 - e->x0) * (sy - e->y0) / (e->y1 - e->y0); int k = n++; while (k && xs[k - 1] > x) { xs[k] = xs[k - 1]; xd[k] = xd[k - 1]; k--; } xs[k] = x; xd[k] = e->dir; i++; }
            if (work < (u32)n + 4) { work = 0; ne = 0; return; } work -= (u32)n + 4;
            int wd = 0; for (int k = 0; k + 1 < n; k++) {
                wd += even ? 1 : xd[k]; if (even ? !(wd & 1) : !wd) continue;
                float a = xs[k], b = xs[k + 1]; if (a < 0) a = 0; if (b > (float)W) b = (float)W; if (b <= a) continue;
                if (!any) { memset(cov, 0, (u32)W * sizeof *cov); any = 1; }
                int ia = (int)a, ib = (int)b; if (ia < x0) x0 = ia; if (ib >= W) ib = W - 1; if (ib > x1) x1 = ib;
                if (ia == ib) cov[ia] += b - a; else { cov[ia] += (float)(ia + 1) - a; for (int q = ia + 1; q < ib; q++) cov[q] += 1; cov[ib] += b - (float)ib; }
            }
        }
        if (!any) continue; u8 *p = px + ((u32)y * (u32)W + (u32)x0) * 3; if (work < (u32)(x1 - x0 + 1)) { work = 0; break; } work -= (u32)(x1 - x0 + 1);
        for (int x = x0; x <= x1; x++, p += 3) if (cov[x] > 0) { float a = cov[x] / SUB; if (a > 1) a = 1; if (g) { float ga; u32 c = grad_at(g, (float)x + 0.5f, (float)y + 0.5f, &ga); put_px(p, c, a * op * ga); } else put_px(p, rgb, a * op); }
    }
    ne = 0;
}

/* ---- the line being drawn: points in the drawing's units, broken into parts ---- */
typedef struct { int at, n, closed; } Part;
#define MAXPART 600
static Part part[MAXPART]; static int nparts; static float cx_, cy_, bx0, by0, bx1, by1;
static void p_begin(void) { npt = 0; nparts = 0; bx0 = by0 = 1e9f; bx1 = by1 = -1e9f; cx_ = cy_ = 0; }
static void p_add(float x, float y) { if (bad(x) || bad(y) || npt >= MAXPT || !nparts) return; pt[npt * 2] = x; pt[npt * 2 + 1] = y; npt++; part[nparts - 1].n++; if (x < bx0) bx0 = x; if (x > bx1) bx1 = x; if (y < by0) by0 = y; if (y > by1) by1 = y; cx_ = x; cy_ = y; }
static void p_move(float x, float y) { if (nparts && part[nparts - 1].n < 2 && !part[nparts - 1].closed) { npt = part[nparts - 1].at; nparts--; } if (nparts >= MAXPART) return; part[nparts].at = npt; part[nparts].n = 0; part[nparts].closed = 0; nparts++; p_add(x, y); cx_ = x; cy_ = y; }
static float flat;                                                   /* how many pixels one unit is */
static int steps(float len) { float k = root(len * flat) * 0.9f + 2; return k > 60 ? 60 : k < 3 ? 3 : (int)k; }
static void p_cubic(float x1, float y1, float x2, float y2, float x3, float y3) {
    float x0 = cx_, y0 = cy_; int n = steps(fab(x1 - x0) + fab(y1 - y0) + fab(x2 - x1) + fab(y2 - y1) + fab(x3 - x2) + fab(y3 - y2));
    for (int i = 1; i <= n; i++) { float t = (float)i / (float)n, u = 1 - t, a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t; if (i == n) p_add(x3, y3); else p_add(a * x0 + b * x1 + c * x2 + d * x3, a * y0 + b * y1 + c * y2 + d * y3); }
}
static void p_arc(float rx, float ry, float rot, int large, int sweep, float x, float y) {
    float x0 = cx_, y0 = cy_; rx = fab(rx); ry = fab(ry); if (rx < 1e-6f || ry < 1e-6f) { p_add(x, y); return; } if (x == x0 && y == y0) return;
    float sp = sn(rot * PI / 180), cp = cs(rot * PI / 180), dx = (x0 - x) / 2, dy = (y0 - y) / 2, xp = cp * dx + sp * dy, yp = -sp * dx + cp * dy, l = xp * xp / (rx * rx) + yp * yp / (ry * ry);
    if (l > 1) { l = root(l); rx *= l; ry *= l; }
    float q = rx * rx * yp * yp + ry * ry * xp * xp, k = q > 0 ? (rx * rx * ry * ry - q) / q : 0; k = root(k > 0 ? k : 0); if (large == sweep) k = -k;
    float cxp = k * rx * yp / ry, cyp = -k * ry * xp / rx, cx = cp * cxp - sp * cyp + (x0 + x) / 2, cy = sp * cxp + cp * cyp + (y0 + y) / 2;
    float a0 = at2((yp - cyp) / ry, (xp - cxp) / rx), a1 = at2((-yp - cyp) / ry, (-xp - cxp) / rx), da = a1 - a0; if (sweep && da < 0) da += 2 * PI; if (!sweep && da > 0) da -= 2 * PI;
    int n = steps((rx + ry) * fab(da)); for (int i = 1; i <= n; i++) { if (i == n) { p_add(x, y); break; } float t = a0 + da * (float)i / (float)n, u = rx * cs(t), v = ry * sn(t); p_add(cx + cp * u - sp * v, cy + sp * u + cp * v); }
}
static void p_ellipse(float cx, float cy, float rx, float ry) { if (rx <= 0 || ry <= 0) return; p_move(cx + rx, cy); int n = steps((rx + ry) * 6); if (n < 8) n = 8; for (int i = 1; i < n; i++) { float t = 2 * PI * (float)i / (float)n; p_add(cx + rx * cs(t), cy + ry * sn(t)); } part[nparts - 1].closed = 1; }
static int flag(const char **p, const char *e, float *v) { while (*p < e && (ws(**p) || **p == ',')) (*p)++; if (*p < e && (**p == '0' || **p == '1')) { *v = (float)(*(*p)++ - '0'); return 1; } return 0; }
static void path(const char *p, int n) {
    const char *e = p + n; char cmd = 0, last = 0; float sx = 0, sy = 0, qx = 0, qy = 0, v[7];
    while (p < e) {
        while (p < e && (ws(*p) || *p == ',')) p++; if (p >= e) break;
        char c = *p; if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) { cmd = c; p++; } else if (cmd == 'z' || cmd == 'Z' || !cmd) return;
        char k = lc(cmd); int rel = cmd >= 'a', need = k == 'm' || k == 'l' || k == 't' ? 2 : k == 'h' || k == 'v' ? 1 : k == 'c' ? 6 : k == 's' || k == 'q' ? 4 : k == 'a' ? 7 : 0;
        if (k == 'z') { if (nparts) { part[nparts - 1].closed = 1; cx_ = sx; cy_ = sy; } last = 'z'; continue; }
        if (!need) return;
        for (int i = 0; i < need; i++) if (!(k == 'a' && (i == 3 || i == 4) ? flag(&p, e, &v[i]) : num(&p, e, &v[i]))) return;
        float ox = rel ? cx_ : 0, oy = rel ? cy_ : 0;
        if (k == 'm') { p_move(v[0] + ox, v[1] + oy); sx = cx_; sy = cy_; cmd = rel ? 'l' : 'L'; last = 'm'; if (nparts >= MAXPART) return; continue; }
        if (last == 'z' || !nparts) { p_move(cx_, cy_); sx = cx_; sy = cy_; }
        if (k == 'l') p_add(v[0] + ox, v[1] + oy); else if (k == 'h') p_add(v[0] + ox, cy_); else if (k == 'v') p_add(cx_, v[0] + oy);
        else if (k == 'c') { qx = v[2] + ox; qy = v[3] + oy; p_cubic(v[0] + ox, v[1] + oy, qx, qy, v[4] + ox, v[5] + oy); }
        else if (k == 's') { float x1 = last == 'c' ? 2 * cx_ - qx : cx_, y1 = last == 'c' ? 2 * cy_ - qy : cy_; qx = v[0] + ox; qy = v[1] + oy; p_cubic(x1, y1, qx, qy, v[2] + ox, v[3] + oy); k = 'c'; }
        else if (k == 'q' || k == 't') { float x1 = k == 'q' ? v[0] + ox : last == 'q' ? 2 * cx_ - qx : cx_, y1 = k == 'q' ? v[1] + oy : last == 'q' ? 2 * cy_ - qy : cy_, x = v[k == 'q' ? 2 : 0] + ox, y = v[k == 'q' ? 3 : 1] + oy, x0 = cx_, y0 = cy_; qx = x1; qy = y1; p_cubic(x0 + (x1 - x0) * 2 / 3, y0 + (y1 - y0) * 2 / 3, x + (x1 - x) * 2 / 3, y + (y1 - y) * 2 / 3, x, y); k = 'q'; }
        else p_arc(v[0], v[1], v[2], v[3] != 0, v[4] != 0, v[5] + ox, v[6] + oy);
        last = k; if (npt >= MAXPT) return;
    }
}

/* ---- filling and stroking it ---- */
static Mat transform(const char *v, int n);
static void style_text(const char *v, int n, void (*f)(const char *, int, const char *, int, void *), void *u);
static void stop_prop(const char *k, int kl, const char *v, int vl, void *u);
static int gradient(s32 pos, const St *s, Grad *g) {
    At a[MAXAT]; float x1 = 0, y1 = 0, x2 = 1, y2 = 0, cx = 0.5f, cy = 0.5f, r = 0.5f; int user = 0; Mat t = ID; memset(g, 0, sizeof *g); int have = 0;
    
    for (int hop = 0; pos >= 0 && hop < 5; hop++) {                 /* itself, then the ones it takes from (the first to say something wins) */
        int n = attrs((u32)pos, a); const char *nm; int nl = tag_name((u32)pos, &nm); const At *q; int rad = is(nm, nl, "radialgradient"); if (!rad && !is(nm, nl, "lineargradient")) return 0; if (!hop) g->radial = rad;
        #define G1(w_, bit_, var_) if (!(have & bit_) && (q = get(a, n, w_))) { var_ = len_of(q->v, q->vl, 1, 1, var_); have |= bit_; }
        if (!(have & 1) && (q = get(a, n, "gradientunits"))) { user = is(q->v, q->vl, "userspaceonuse"); have |= 1; }
        if (!(have & 2) && (q = get(a, n, "gradienttransform"))) { t = transform(q->v, q->vl); have |= 2; }
        if (!(have & 1024) && (q = get(a, n, "spreadmethod"))) { g->spread = is(q->v, q->vl, "reflect") ? 1 : is(q->v, q->vl, "repeat") ? 2 : 0; have |= 1024; }
        G1("x1", 4, x1) G1("y1", 8, y1) G1("x2", 16, x2) G1("y2", 32, y2) G1("cx", 64, cx) G1("cy", 128, cy) G1("r", 256, r)
        if (!g->n) { u32 i = tag_end((u32)pos), end = D[i < N ? i - 1 : 0] == '/' ? 0 : N; i++;
            while (i < end && g->n < 12) { i = next_tag(i); if (i >= N || D[i + 1] == '/') { const char *cn; int cl; if (i >= N) break; cl = 0; cn = D + i + 2; while (i + 2 + (u32)cl < N && namec(cn[cl])) cl++; if (!is(cn, cl, "stop") && !is(cn, cl, "svg:stop")) break; i = tag_end(i) + 1; continue; }
                nl = tag_name(i, &nm); if (is(nm, nl, "stop")) { At b[MAXAT]; int bn = attrs(i, b); Stop *S = &g->s[g->n]; S->rgb = 0; S->op = 1; S->off = getl(b, bn, "offset", 1, 1, 0); if (S->off > 1) S->off = 1; if (S->off < 0) S->off = 0; if (g->n && S->off < g->s[g->n - 1].off) S->off = g->s[g->n - 1].off;
                    if ((q = get(b, bn, "stop-color"))) color(q->v, q->vl, s->color, &S->rgb, &S->op); if ((q = get(b, bn, "stop-opacity"))) S->op *= len_of(q->v, q->vl, 1, 1, 1);
                    if ((q = get(b, bn, "style"))) style_text(q->v, q->vl, stop_prop, S);
                    if ((q = get(b, bn, "class"))) for (int z = 0; z < nsr; z++) if (sr[z].kind == '.' && sr[z].h == hash(q->v, q->vl)) style_text(D + sr[z].a, (int)(sr[z].b - sr[z].a), stop_prop, S);
                    g->n++; }
                i = tag_end(i) + 1; } }
        q = get(a, n, "xlink:href"); if (!q) q = get(a, n, "href"); s32 to = q ? ref(q->v, q->vl) : -1; if (to == pos) break; pos = to;
    }
    if (!g->n) return 0;
    Mat m = s->m; if (!user) { Mat b = { bx1 - bx0, 0, 0, by1 - by0, bx0, by0 }; if (b.a < 1e-6f) b.a = 1e-6f; if (b.d < 1e-6f) b.d = 1e-6f; m = mul(m, b); } m = mul(m, t);
    float det = m.a * m.d - m.b * m.c; if (fab(det) < 1e-12f) { g->n = 1; g->inv = ID; return 1; }
    g->inv.a = m.d / det; g->inv.b = -m.b / det; g->inv.c = -m.c / det; g->inv.d = m.a / det; g->inv.e = (m.c * m.f - m.d * m.e) / det; g->inv.f = (m.b * m.e - m.a * m.f) / det;
    if (g->radial) { g->x1 = cx; g->y1 = cy; g->r = r; } else { g->x1 = x1; g->y1 = y1; g->dx = x2 - x1; g->dy = y2 - y1; g->l2 = g->dx * g->dx + g->dy * g->dy; }
    return 1;
}
static void lay(const Paint *p, const St *s, int even, float op) { static Grad g; if (p->kind == 2) { if (gradient(p->grad, s, &g)) paint(even, 0, op, &g); else ne = 0; } else paint(even, p->rgb, op, 0); }
static void tr(const Mat *m, float x, float y, float *u, float *v) { *u = m->a * x + m->c * y + m->e; *v = m->b * x + m->d * y + m->f; }
static void poly(const Mat *m, const float *q, int n) {              /* one piece of a stroke, always turning the same way (so pieces add up) */
    float u[34], v[34], ar = 0; if (n > 34) n = 34; for (int i = 0; i < n; i++) { tr(m, q[2 * i], q[2 * i + 1], &u[i], &v[i]); if (bad(u[i]) || bad(v[i])) return; }
    for (int i = 0; i < n; i++) { int j = (i + 1) % n; ar += u[i] * v[j] - u[j] * v[i]; }
    for (int i = 0; i < n; i++) { int j = (i + 1) % n; if (ar >= 0) edge(u[i], v[i], u[j], v[j]); else edge(u[j], v[j], u[i], v[i]); }
}
static void disc(const Mat *m, float x, float y, float r) { float q[32]; int n = r * flat > 4 ? 16 : 8; for (int i = 0; i < n; i++) { float t = 2 * PI * (float)i / (float)n; q[2 * i] = x + r * cs(t); q[2 * i + 1] = y + r * sn(t); } poly(m, q, n); }
static void stroke_run(const St *s, const float *p, int n, int closed, float hw) {
    float pdx = 0, pdy = 0, fdx = 0, fdy = 0; int have = 0;
    for (int i = 0; i < n - (closed ? 0 : 1); i++) {
        const float *a = p + 2 * i, *b = p + 2 * ((i + 1) % n); float dx = b[0] - a[0], dy = b[1] - a[1], l = root(dx * dx + dy * dy); if (l < 1e-6f) continue; dx /= l; dy /= l;
        float ax = a[0], ay = a[1], bx = b[0], by = b[1]; int lastseg = !closed && i == n - 2;
        if (s->cap == 2 && !closed) { if (!have) { ax -= dx * hw; ay -= dy * hw; } if (lastseg) { bx += dx * hw; by += dy * hw; } }
        float q[8] = { ax - dy * hw, ay + dx * hw, bx - dy * hw, by + dx * hw, bx + dy * hw, by - dx * hw, ax + dy * hw, ay - dx * hw }; poly(&s->m, q, 4);
        if (!have) { fdx = dx; fdy = dy; if (s->cap == 1 && !closed) disc(&s->m, a[0], a[1], hw); }
        #define JOIN(x_, y_, ax_, ay_, bx_, by_) do { float cr = (ax_) * (by_) - (ay_) * (bx_), dt = (ax_) * (bx_) + (ay_) * (by_); if (fab(cr) > 0.02f || dt < 0) { \
            if (s->join == 1) disc(&s->m, x_, y_, hw); else { float sg = cr > 0 ? -1.f : 1.f, x1_ = (x_) - (ay_) * hw * sg, y1_ = (y_) + (ax_) * hw * sg, x2_ = (x_) - (by_) * hw * sg, y2_ = (y_) + (bx_) * hw * sg; \
              float c2 = (1 + dt) / 2; if (s->join == 0 && c2 > 0.001f && 1 / c2 <= s->miter * s->miter) { float mx = (x1_ + x2_) / 2 - (x_), my = (y1_ + y2_) / 2 - (y_), k_ = 1 / c2; float w[8] = { x_, y_, x1_, y1_, (x_) + mx * k_, (y_) + my * k_, x2_, y2_ }; poly(&s->m, w, 4); } \
              else { float w[6] = { x_, y_, x1_, y1_, x2_, y2_ }; poly(&s->m, w, 3); } } } } while (0)
        else JOIN(a[0], a[1], pdx, pdy, dx, dy);
        if (lastseg && s->cap == 1) disc(&s->m, b[0], b[1], hw);
        pdx = dx; pdy = dy; have = 1; if (ne > MAXE - 200) return;
    }
    if (closed && have) JOIN(p[0], p[1], pdx, pdy, fdx, fdy);
    if (!have && n && s->cap == 1) disc(&s->m, p[0], p[1], hw);
}
static void stroke(const St *s) {
    float hw = s->sw / 2, least = 0.35f / flat; if (hw < least) hw = least;
    for (int k = 0; k < nparts; k++) {
        const float *p = pt + 2 * part[k].at; int n = part[k].n, cl = part[k].closed; if (!n) continue;
        if (cl && n > 1 && p[0] == p[2 * n - 2] && p[1] == p[2 * n - 1]) n--;
        if (!s->ndash) { stroke_run(s, p, n, cl && n > 2, hw); continue; }
        int di = 0; float left = s->dash[0], off = s->dasho; int guard = 0; float all = 0; for (int i = 0; i < s->ndash; i++) all += s->dash[i]; if (all * flat < 1) { stroke_run(s, p, n, cl && n > 2, hw); continue; }
        if (off < 0) { int q = (int)(-off / (all * 2)) + 1; off += all * 2 * (float)q; } while (off > 0 && guard++ < 10000) { if (off >= left) { off -= left; di++; left = s->dash[di % s->ndash]; } else { left -= off; off = 0; } }
        float seg[128]; int ns = 0; int on = !(di & 1); if (on) { seg[0] = p[0]; seg[1] = p[1]; ns = 1; } guard = 0;
        for (int i = 0; i < n - (cl ? 0 : 1); i++) {
            const float *a = p + 2 * i, *b = p + 2 * ((i + 1) % n); float dx = b[0] - a[0], dy = b[1] - a[1], l = root(dx * dx + dy * dy), at = 0; if (l < 1e-6f) continue;
            while (l - at > left && guard++ < 6000) { at += left; float x = a[0] + dx * at / l, y = a[1] + dy * at / l; if (on) { if (ns < 64) { seg[2 * ns] = x; seg[2 * ns + 1] = y; ns++; } stroke_run(s, seg, ns, 0, hw); ns = 0; } else { seg[0] = x; seg[1] = y; ns = 1; } on = !on; di++; left = s->dash[di % s->ndash]; if (left <= 0) left = 1e-4f; }
            left -= l - at; if (on) { if (ns >= 64) { stroke_run(s, seg, ns, 0, hw); seg[0] = seg[126]; seg[1] = seg[127]; ns = 1; } seg[2 * ns] = b[0]; seg[2 * ns + 1] = b[1]; ns++; }
        }
        if (on && ns > 1) stroke_run(s, seg, ns, 0, hw);
    }
}
static void draw(const St *s) {
    if (s->hide || !npt || !work) return;
    if (s->fill.kind) {
        ne = 0; for (int k = 0; k < nparts; k++) { const float *p = pt + 2 * part[k].at; int n = part[k].n; if (n < 3) continue; float x0, y0, x, y, u, v; tr(&s->m, p[0], p[1], &x0, &y0); x = x0; y = y0; for (int i = 1; i < n; i++) { tr(&s->m, p[2 * i], p[2 * i + 1], &u, &v); edge(x, y, u, v); x = u; y = v; } edge(x, y, x0, y0); }
        lay(&s->fill, s, s->even, s->op * s->fop);
    }
    if (s->stroke.kind && s->sw > 0) { float thin = s->sw * flat / 0.7f; ne = 0; stroke(s); lay(&s->stroke, s, 0, s->op * s->sop * (thin < 1 ? thin : 1)); }   /* hairlines: a fainter line, not a thinner one */
}

/* ---- styles ---- */
static Mat transform(const char *v, int n) {
    Mat m = ID; const char *p = v, *e = v + n;
    while (p < e) {
        while (p < e && !((*p | 32) >= 'a' && (*p | 32) <= 'z')) p++; const char *w = p; while (p < e && *p != '(') p++; int l = (int)(p - w); while (l && ws(w[l - 1])) l--; if (p >= e) break; p++;
        float a[6] = { 0 }; int k = 0; while (k < 6 && num(&p, e, &a[k])) { k++; while (p < e && *p != ',' && *p != ')' && !ws(*p) && *p != '-') p++; } while (p < e && *p != ')') p++; if (p < e) p++;
        Mat t = ID; if (is(w, l, "matrix") && k == 6) { t.a = a[0]; t.b = a[1]; t.c = a[2]; t.d = a[3]; t.e = a[4]; t.f = a[5]; } else if (is(w, l, "translate")) { t.e = a[0]; t.f = a[1]; } else if (is(w, l, "scale")) { t.a = a[0]; t.d = k > 1 ? a[1] : a[0]; }
        else if (is(w, l, "rotate")) { float s = sn(a[0] * PI / 180), c = cs(a[0] * PI / 180); t.a = c; t.b = s; t.c = -s; t.d = c; t.e = a[1] - c * a[1] + s * a[2]; t.f = a[2] - s * a[1] - c * a[2]; }
        else if (is(w, l, "skewx")) t.c = sn(a[0] * PI / 180) / cs(a[0] * PI / 180); else if (is(w, l, "skewy")) t.b = sn(a[0] * PI / 180) / cs(a[0] * PI / 180);
        m = mul(m, t);
    }
    return m;
}
static void set_paint(Paint *p, const char *v, int n, const St *s, float *op) {
    while (n && ws(*v)) v++, n--; if (is(v, n, "none")) { p->kind = 0; return; } if (is(v, n, "inherit") || is(v, n, "context-fill") || is(v, n, "context-stroke")) return;
    if (begins(v, n, "url(")) { s32 g = ref(v, n); if (g >= 0) { p->kind = 2; p->grad = g; return; } while (n && *v != ')') v++, n--; if (n) v++, n--; while (n && ws(*v)) v++, n--; if (!n || is(v, n, "none")) { p->kind = 0; return; } }
    if (begins(v, n, "var(")) { while (n && *v != ',') v++, n--; if (n < 2) { p->kind = 1; p->rgb = s->color; return; } v++; n--; if (n && v[n - 1] == ')') n--; }
    u32 c; float o = 1; if (color(v, n, s->color, &c, &o)) { p->kind = 1; p->rgb = c; if (o < 1) *op = o; }
}
static void prop(const char *k, int kl, const char *v, int vl, void *u) {
    St *s = u; while (vl && ws(*v)) v++, vl--; while (vl && ws(v[vl - 1])) vl--; for (int i = 0; i + 1 < vl; i++) if (v[i] == '!') { vl = i; while (vl && ws(v[vl - 1])) vl--; break; } if (!vl) return;
    #define K(w_) is(k, kl, w_)
    #define V1() ({ float x_ = len_of(v, vl, 1, 1, 1); x_ < 0 ? 0 : x_ > 1 ? 1 : x_; })
    switch (lc(k[0])) {
        case 'f': if (K("fill")) set_paint(&s->fill, v, vl, s, &s->fop); else if (K("fill-rule")) s->even = lc(v[0]) == 'e'; else if (K("fill-opacity")) s->fop = V1();
            else if (K("font-size")) { float f = len_of(v, vl, s->fsize, s->fsize, s->fsize); if (f > 0 && f < 4000) s->fsize = f; } else if (K("font-weight")) s->bold = lc(v[0]) == 'b' || (v[0] >= '6' && v[0] <= '9'); break;
        case 's': if (K("stroke")) set_paint(&s->stroke, v, vl, s, &s->sop); else if (K("stroke-width")) { float w = len_of(v, vl, 100, 16, s->sw); if (w >= 0) s->sw = w; } else if (K("stroke-opacity")) s->sop = V1();
            else if (K("stroke-linecap")) s->cap = lc(v[0]) == 'r' ? 1 : lc(v[0]) == 's' ? 2 : 0; else if (K("stroke-linejoin")) s->join = lc(v[0]) == 'r' ? 1 : lc(v[0]) == 'b' ? 2 : 0; else if (K("stroke-miterlimit")) { float w = len_of(v, vl, 1, 1, 4); if (w >= 1) s->miter = w; }
            else if (K("stroke-dasharray")) { s->ndash = 0; const char *p = v, *e = v + vl; float x, t = 0; while (s->ndash < 6 && num(&p, e, &x)) { s->dash[s->ndash++] = x < 0 ? 0 : x; t += x; while (p < e && !ws(*p) && *p != ',') p++; } if (s->ndash & 1) { if (s->ndash <= 3) { int q = s->ndash; for (int i = 0; i < q; i++) s->dash[q + i] = s->dash[i]; s->ndash = 2 * q; } else s->ndash--; } if (!(t > 0)) s->ndash = 0; }
            else if (K("stroke-dashoffset")) s->dasho = len_of(v, vl, 100, 16, 0); break;
        case 'c': if (K("color")) { u32 c; float o = 1; if (color(v, vl, s->color, &c, &o)) s->color = c; } break;
        case 'd': if (K("display")) { if (is(v, vl, "none")) s->hide |= 2; } break;
        case 'v': if (K("visibility")) { if (is(v, vl, "hidden") || is(v, vl, "collapse")) s->hide |= 1; else s->hide &= (u8)~1; } break;
        case 'o': if (K("opacity")) s->op *= V1(); break;
        case 't': if (K("text-anchor")) s->anchor = lc(v[0]) == 'm' ? 1 : lc(v[0]) == 'e' ? 2 : 0; else if (K("transform")) s->m = mul(s->m, transform(v, vl)); break;
    }
}
static void style_text(const char *v, int n, void (*f)(const char *, int, const char *, int, void *), void *u) {
    const char *e = v + n; while (v < e) { while (v < e && (ws(*v) || *v == ';')) v++; const char *k = v; while (v < e && *v != ':' && *v != ';') v++; int kl = (int)(v - k); while (kl && ws(k[kl - 1])) kl--; if (v >= e || *v == ';') continue; v++; const char *a = v; int d = 0; while (v < e && (*v != ';' || d)) { if (*v == '(') d++; else if (*v == ')' && d) d--; v++; } if (kl) f(k, kl, a, (int)(v - a), u); }
}
static void stop_prop(const char *k, int kl, const char *v, int vl, void *u) { Stop *s = u; while (vl && ws(*v)) v++, vl--; if (is(k, kl, "stop-color")) { float o = 1; if (color(v, vl, 0, &s->rgb, &o) && o < 1) s->op = o; } else if (is(k, kl, "stop-opacity")) s->op = len_of(v, vl, 1, 1, 1); }
static void restyle(St *s, const At *a, int n, const char *nm, int nl) {   /* attributes, then the style sheet, then style="" */
    const At *q; if ((q = get(a, n, "color"))) prop(q->n, q->nl, q->v, q->vl, s);
    for (int i = 0; i < n; i++) if (!is(a[i].n, a[i].nl, "color")) prop(a[i].n, a[i].nl, a[i].v, a[i].vl, s);
    if (nsr) {
        const At *c = get(a, n, "class"), *id = get(a, n, "id"); u32 ih = id ? hash(id->v, id->vl) : 0, th = hash(nm, nl);
        for (int pass = 0; pass < 3; pass++) for (int i = 0; i < nsr; i++) {
            int hit = 0; if (pass == 0) hit = sr[i].kind == '*' || (sr[i].kind == 't' && sr[i].h == th); else if (pass == 2) hit = sr[i].kind == '#' && id && sr[i].h == ih;
            else if (sr[i].kind == '.' && c) for (int k = 0; k < c->vl && !hit;) { while (k < c->vl && ws(c->v[k])) k++; int b = k; while (k < c->vl && !ws(c->v[k])) k++; if (k > b) hit = hash(c->v + b, k - b) == sr[i].h; }
            if (hit) style_text(D + sr[i].a, (int)(sr[i].b - sr[i].a), prop, s);
        }
    }
    if ((q = get(a, n, "style"))) style_text(q->v, q->vl, prop, s);
}
static void sheet(u32 a, u32 b) {                                    /* <style>: simple selectors only */
    while (a < b) {
        while (a < b && ws(D[a])) a++; if (a + 1 < b && D[a] == '/' && D[a + 1] == '*') { a += 2; while (a + 1 < b && !(D[a] == '*' && D[a + 1] == '/')) a++; a += 2; continue; }
        if (a + 8 < b && D[a] == '<') { while (a < b && D[a] != '[' ) a++; a++; while (a < b && D[a] != '[') a++; a++; continue; }
        u32 s = a; while (a < b && D[a] != '{' && D[a] != ';' && D[a] != '}') a++; if (a >= b) return; if (D[a] != '{') { a++; continue; }
        u32 e = a, body = a + 1; int d = 1; a++; while (a < b && d) { if (D[a] == '{') d++; else if (D[a] == '}') d--; a++; } if (D[s] == '@') continue;
        u32 be = a ? a - 1 : a;
        while (s < e) { while (s < e && (ws(D[s]) || D[s] == ',')) s++; u32 k = s; while (k < e && D[k] != ',') k++; u32 z = k; while (z > s && ws(D[z - 1])) z--; u32 l = s; for (u32 q = s; q < z; q++) if (ws(D[q]) || D[q] == '>') l = q + 1;
            if (z > l && nsr < MAXSR) { char c = D[l]; u32 w = c == '.' || c == '#' ? l + 1 : l; for (u32 q = w; q < z; q++) if (D[q] == '.' && c != '.' && c != '#') { c = '.'; w = q + 1; } u32 x = w; while (x < z && namec(D[x]) && D[x] != ':') x++; if (x == z && (z > w)) { sr[nsr].kind = c == '.' || c == '#' ? (u8)c : 't'; sr[nsr].h = hash(D + w, (int)(z - w)); sr[nsr].a = body; sr[nsr].b = be; nsr++; } else if (c == '*' && z == l + 1) { sr[nsr].kind = '*'; sr[nsr].h = 0; sr[nsr].a = body; sr[nsr].b = be; nsr++; } }
            s = k; }
    }
}

/* ---- the drawing's parts ---- */
static void view(St *s, const At *a, int n, float w, float h) {      /* viewBox: what it shows, fitted into w x h */
    const At *q = get(a, n, "viewbox"); if (!q) return; const char *p = q->v, *e = q->v + q->vl; float v[4]; for (int i = 0; i < 4; i++) if (!num(&p, e, &v[i])) return; if (v[2] <= 0 || v[3] <= 0) return;
    float sx = w / v[2], sy = h / v[3], tx = 0, ty = 0; q = get(a, n, "preserveaspectratio");
    if (!q || !begins(q->v, q->vl, "none")) { int slice = 0, l = q ? q->vl : 0; for (int i = 0; i < l; i++) if (begins(q->v + i, l - i, "slice")) slice = 1; float k = slice ? (sx > sy ? sx : sy) : (sx < sy ? sx : sy); float fx = q && begins(q->v, l, "xmin") ? 0 : q && begins(q->v, l, "xmax") ? 1 : 0.5f, fy = 0.5f; if (l >= 8 && lc(q->v[4]) == 'y') fy = lc(q->v[6]) == 'i' && lc(q->v[7]) == 'n' ? 0 : lc(q->v[6]) == 'a' ? 1 : 0.5f; tx = (w - v[2] * k) * fx; ty = (h - v[3] * k) * fy; sx = sy = k; }
    Mat m = { sx, 0, 0, sy, tx - v[0] * sx, ty - v[1] * sy }; s->m = mul(s->m, m);
}
static float vbw, vbh;                                               /* what 100% is */
static void text(St *s, u32 a, u32 b, float *x, float y) {           /* short texts, in the system's letters */
    static char t[200]; u32 k = 0; const char *p = D + a, *e = D + b; int sp = 1; 
    while (p < e && k < sizeof t - 1) { u32 c; if (*p == '<') { while (p < e && *p != '>') p++; p++; continue; } if (*p == '&') { const char *q = p + 1; c = 0; if (*q == '#') { q++; int hx = q < e && (*q | 32) == 'x'; if (hx) q++; while (q < e && *q != ';') { int d = hexd(*q); if (d < 0) break; c = c * (hx ? 16u : 10u) + (u32)d; q++; } } else { int l = 0; while (q + l < e && q[l] != ';' && l < 6) l++; c = is(q, l, "amp") ? '&' : is(q, l, "lt") ? '<' : is(q, l, "gt") ? '>' : is(q, l, "quot") ? '"' : is(q, l, "apos") ? '\'' : ' '; q += l; } p = q < e ? q + 1 : e; if (c > 0x10FFFF) c = '?'; } else c = utf8_get(&p, e);
        if (c <= 32) { if (sp) continue; sp = 1; c = 32; } else sp = 0; char ch = font_ch(c); t[k++] = (u8)ch >= 32 ? ch : '?'; }
    while (k && t[k - 1] == ' ' && s->anchor) k--; if (!k || s->hide || !s->fill.kind) return;
    float u = s->fsize / 9.5f, w = (float)k * 6 * u * 0.95f, x0 = *x - (s->anchor == 1 ? w / 2 : s->anchor == 2 ? w : 0); *x = x0 + w; ne = 0;   /* one dot of a letter; its letters are a little narrower than ours */
    bx0 = x0; bx1 = x0 + w; by0 = y - s->fsize; by1 = y;
    for (u32 i = 0; i < k; i++) { int rows, up; const u8 *g = gfx_glyph((u8)t[i], &rows, &up); float gx = x0 + (float)i * 6 * u * 0.95f, gy = y - (float)(7 + up) * u;
        for (int r = 0; r < rows; r++) for (int c = 0; c < 5; c++) if (g[r] >> (4 - c) & 1) { int c1 = c; while (c1 + 1 < 5 && (g[r] >> (3 - c1) & 1)) c1++; float l = gx + (float)c * u * 0.95f, q[8] = { l, gy + (float)r * u, l + ((float)(c1 - c + 1) + (s->bold ? 0.4f : 0)) * u * 0.95f, gy + (float)r * u, 0, gy + (float)(r + 1) * u, l, gy + (float)(r + 1) * u }; q[4] = q[2]; poly(&s->m, q, 4); c = c1; } }
    lay(&s->fill, s, 0, s->op * s->fop);
}
/* everything between two tags; from: just after the opening one. Returns where it ended. */
static u32 walk(u32 i, const St *in, int depth, int only_one) {
    while ((i = next_tag(i)) < N && work) {
        u32 pos = i, e = tag_end(i); if (e >= N) return N; if (D[i + 1] == '/') return e + 1;
        const char *nm; int nl = tag_name(i, &nm); int self = D[e - 1] == '/'; i = e + 1; if (!nl) continue;
        #define T(w_) is(nm, nl, w_)
        if (work < 200) { work = 0; return N; } work -= 200;
        if (T("defs") || T("clippath") || T("mask") || T("lineargradient") || T("radialgradient") || T("filter") || T("pattern") || T("marker") || T("title") || T("desc") || T("metadata") || T("style") || T("script") || T("foreignobject") || (T("symbol") && !only_one)) { if (!self) i = skip_elem(pos); if (only_one) return i; continue; }
        At *a = at[depth]; int n = attrs(pos, a); St s = *in; restyle(&s, a, n, nm, nl); if (s.hide & 2) { if (!self) i = skip_elem(pos); if (only_one) return i; continue; }
        flat = scale_of(s.m); if (!(flat > 1e-6f)) flat = 1e-6f; if (flat > 1e4f) flat = 1e4f;
        if (T("g") || T("a") || T("switch") || T("svg") || T("symbol")) {
            if (T("svg") && depth) { float w = getl(a, n, "width", vbw, 16, vbw), h = getl(a, n, "height", vbh, 16, vbh); Mat m = { 1, 0, 0, 1, getl(a, n, "x", vbw, 16, 0), getl(a, n, "y", vbh, 16, 0) }; s.m = mul(s.m, m); view(&s, a, n, w, h); }
            if (!self) { if (depth < 24) i = walk(i, &s, depth + 1, 0); else i = skip_elem(pos); }
        } else if (T("use")) {
            const At *q = get(a, n, "href"); if (!q) q = get(a, n, "xlink:href"); s32 to = q ? ref(q->v, q->vl) : -1; static int inside;
            if (to >= 0 && inside < 6 && depth < 22) {
                Mat m = { 1, 0, 0, 1, getl(a, n, "x", vbw, 16, 0), getl(a, n, "y", vbh, 16, 0) }; s.m = mul(s.m, m); const char *tn; int tl = tag_name((u32)to, &tn); if (is(tn, tl, "symbol") || is(tn, tl, "svg")) { At *b = at[depth + 1]; int bn = attrs((u32)to, b); view(&s, b, bn, getl(a, n, "width", vbw, 16, vbw), getl(a, n, "height", vbh, 16, vbh)); }
                inside++; walk((u32)to, &s, depth + 1, 1); inside--;
            }
            if (!self) i = skip_elem(pos);
        } else {
            p_begin(); const At *q; float x = getl(a, n, "x", vbw, s.fsize, 0), y = getl(a, n, "y", vbh, s.fsize, 0);
            if (T("path")) { if ((q = get(a, n, "d"))) path(q->v, q->vl); }
            else if (T("rect")) { float w = getl(a, n, "width", vbw, 16, 0), h = getl(a, n, "height", vbh, 16, 0), rx = getl(a, n, "rx", vbw, 16, -1), ry = getl(a, n, "ry", vbh, 16, -1); if (rx < 0) rx = ry; if (ry < 0) ry = rx; if (rx < 0) rx = ry = 0; if (rx > w / 2) rx = w / 2; if (ry > h / 2) ry = h / 2;
                if (w > 0 && h > 0) { if (rx <= 0 || ry <= 0) { p_move(x, y); p_add(x + w, y); p_add(x + w, y + h); p_add(x, y + h); } else { p_move(x + rx, y); p_add(x + w - rx, y); p_arc(rx, ry, 0, 0, 1, x + w, y + ry); p_add(x + w, y + h - ry); p_arc(rx, ry, 0, 0, 1, x + w - rx, y + h); p_add(x + rx, y + h); p_arc(rx, ry, 0, 0, 1, x, y + h - ry); p_add(x, y + ry); p_arc(rx, ry, 0, 0, 1, x + rx, y); } part[nparts - 1].closed = 1; } }
            else if (T("circle") || T("ellipse")) { float r = getl(a, n, "r", vbw, 16, 0), rx = T("circle") ? r : getl(a, n, "rx", vbw, 16, 0), ry = T("circle") ? r : getl(a, n, "ry", vbh, 16, 0); p_ellipse(getl(a, n, "cx", vbw, 16, 0), getl(a, n, "cy", vbh, 16, 0), rx, ry); }
            else if (T("line")) { p_move(getl(a, n, "x1", vbw, 16, 0), getl(a, n, "y1", vbh, 16, 0)); p_add(getl(a, n, "x2", vbw, 16, 0), getl(a, n, "y2", vbh, 16, 0)); s.fill.kind = 0; }
            else if (T("polyline") || T("polygon")) { if ((q = get(a, n, "points"))) { const char *p = q->v, *pe = q->v + q->vl; float u, v; int first = 1; while (num(&p, pe, &u) && num(&p, pe, &v)) { if (first) p_move(u, v); else p_add(u, v); first = 0; } if (!first && T("polygon") && nparts) part[nparts - 1].closed = 1; } }
            else if (T("text") && !self) {                            /* its own letters, then each <tspan> */
                float tx = x + getl(a, n, "dx", vbw, s.fsize, 0), ty = y + getl(a, n, "dy", vbh, s.fsize, 0); u32 k = i;
                for (int g = 0; g < 40 && k < N; g++) { u32 z = k; while (z < N && D[z] != '<') z++; if (z > k) text(&s, k, z, &tx, ty); if (z >= N) break; u32 ze = tag_end(z); if (ze >= N) break; const char *sn_; int sl = tag_name(z, &sn_); if (D[z + 1] == '/') break;
                    if (is(sn_, sl, "tspan") && D[ze - 1] != '/' && depth < 24) { At *b = at[depth + 1]; int bn = attrs(z, b); St ts = s; restyle(&ts, b, bn, sn_, sl); tx = getl(b, bn, "x", vbw, ts.fsize, tx) + getl(b, bn, "dx", vbw, ts.fsize, 0); ty = getl(b, bn, "y", vbh, ts.fsize, ty) + getl(b, bn, "dy", vbh, ts.fsize, 0); u32 ce = ze + 1; while (ce < N && D[ce] != '<') ce++; text(&ts, ze + 1, ce, &tx, ty); k = ce < N && D[ce + 1 < N ? ce + 1 : ce] == '/' ? tag_end(ce) + 1 : ce; } else k = D[ze - 1] == '/' ? ze + 1 : skip_elem(z); }
                p_begin();
            }
            draw(&s); if (!self) i = skip_elem(pos);
        }
        if (only_one) return i;
    }
    return N;
}
int svg_sniff(const u8 *d, u32 n) {                                  /* the first tag must be <svg */
    const char *kd = D; u32 kn = N, i = 0; D = (const char *)d; N = n < 8192 ? n : 8192; if (N >= 3 && d[0] == 0xEF) i = 3; while (i < N && ws(D[i])) i++;
    int ok = 0; if (i < N && D[i] == '<') { i = next_tag(i); const char *nm; if (i < N) { int l = tag_name(i, &nm); ok = is(nm, l, "svg"); } } D = kd; N = kn; return ok;
}
int svg_decode(const u8 *d, u32 n, u16 *out, int maxw, int maxh, u32 bg, void *(*alloc)(u32), ImageInfo *info) {
    D = (const char *)d; N = n; nids = nsr = ne = npt = 0; work = 12000000;
    ids = alloc(MAXID * sizeof *ids); sr = alloc(MAXSR * sizeof *sr); ed = alloc(MAXE * sizeof *ed); act = alloc(MAXE * sizeof *act); xs = alloc(MAXE * sizeof *xs); xd = alloc(MAXE); pt = alloc(MAXPT * 2 * sizeof *pt); at = alloc(26 * sizeof *at);
    if (!ids || !sr || !ed || !act || !xs || !xd || !pt || !at) return 0;
    u32 top = N; At a[MAXAT];
    for (u32 i = next_tag(0); i < N; i = next_tag(i)) {               /* names and style sheets first: they may be used before they appear */
        u32 e = tag_end(i); if (e >= N) break; if (D[i + 1] == '/') { i = e + 1; continue; } const char *nm; int nl = tag_name(i, &nm); if (top == N && is(nm, nl, "svg")) top = i;
        if (nids < MAXID) { int k = attrs(i, a); const At *q = get(a, k, "id"); if (q && q->vl) { ids[nids].id = hash(q->v, q->vl); ids[nids++].pos = i; } }
        if (is(nm, nl, "style") && D[e - 1] != '/') { u32 z = e + 1; while (z + 7 < N && !begins(D + z, (int)(N - z), "</style")) z++; sheet(e + 1, z); i = z; continue; }
        i = e + 1;
    }
    if (top >= N) return 0;
    int na = attrs(top, a); const At *vb = get(a, na, "viewbox"); float vx[4] = { 0, 0, 0, 0 }; if (vb) { const char *p = vb->v, *e = p + vb->vl; for (int i = 0; i < 4; i++) if (!num(&p, e, &vx[i])) { vx[2] = vx[3] = 0; break; } }
    const At *qw = get(a, na, "width"), *qh = get(a, na, "height"); float w = qw && !(qw->vl && qw->v[qw->vl - 1] == '%') ? len_of(qw->v, qw->vl, 0, 16, 0) : 0, h = qh && !(qh->vl && qh->v[qh->vl - 1] == '%') ? len_of(qh->v, qh->vl, 0, 16, 0) : 0;
    if (vx[2] > 0 && vx[3] > 0) { if (w <= 0 && h <= 0) w = vx[2], h = vx[3]; else if (w <= 0) w = h * vx[2] / vx[3]; else if (h <= 0) h = w * vx[3] / vx[2]; } if (w <= 0) w = 300; if (h <= 0) h = 150;
    if (w < 0.01f || h < 0.01f || w > 100000 || h > 100000) return 0;
    info->src_w = (int)(w + 0.5f); info->src_h = (int)(h + 0.5f); if (info->src_w < 3) info->src_w = 3; if (info->src_h < 3) info->src_h = 3; info->format = "SVG";   /* (never taken for a 1-pixel spacer) */
    float k = 1; if (svg_want_w > 0 && svg_want_h > 0) { float kx = (float)svg_want_w / w, ky = (float)svg_want_h / h; k = kx < ky ? kx : ky; } else if (svg_want_w > 0) k = (float)svg_want_w / w; else if (svg_want_h > 0) k = (float)svg_want_h / h;
    if (w * k > (float)maxw) k = (float)maxw / w; if (h * k > (float)maxh) k = (float)maxh / h;
    W = (int)(w * k + 0.5f); H = (int)(h * k + 0.5f); if (W < 1) W = 1; if (H < 1) H = 1; if (W > maxw) W = maxw; if (H > maxh) H = maxh;
    px = alloc((u32)W * (u32)H * 3); cov = alloc((u32)(W + 1) * sizeof *cov); if (!px || !cov) return 0;
    for (u32 i = 0; i < (u32)W * (u32)H; i++) { px[3 * i] = (u8)(bg >> 16); px[3 * i + 1] = (u8)(bg >> 8); px[3 * i + 2] = (u8)bg; }
    St s; memset(&s, 0, sizeof s); s.m = ID; s.fill.kind = 1; s.sw = 1; s.op = s.fop = s.sop = 1; s.miter = 4; s.fsize = 16; s.color = svg_color;
    const char *nm; int nl = tag_name(top, &nm); restyle(&s, a, na, nm, nl); s.hide = 0; s.m = ID; vbw = vx[2] > 0 ? vx[2] : w; vbh = vx[3] > 0 ? vx[3] : h;
    if (vx[2] > 0 && vx[3] > 0) view(&s, a, na, (float)W, (float)H); else { s.m.a = (float)W / w; s.m.d = (float)H / h; }
    u32 e = tag_end(top); if (e < N && D[e - 1] != '/') walk(e + 1, &s, 1, 0);
    for (u32 i = 0; i < (u32)W * (u32)H; i++) out[i] = RGB(px[3 * i], px[3 * i + 1], px[3 * i + 2]);
    info->w = W; info->h = H; return 1;
}
