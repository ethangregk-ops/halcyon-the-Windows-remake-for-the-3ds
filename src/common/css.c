/* Halcyon: style sheets. Reads CSS (rules, @media, @layer, @supports, custom properties), matches the
 * selectors against the page's tree (dom.c) and works out the few things a small screen can show:
 * colours, sizes, bold, alignment, boxes, rows and columns, and what is hidden. */
#include "dom.h"

static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int ws(int c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f'; }
static int idc(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c >= 0x80 || c == '\\'; }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static int starts(const char *a, const char *b) { while (*b && *a == *b) a++, b++; return !*b; }

/* ---- what is kept of a sheet ---- */
enum { P_var = 1, P_color, P_bg, P_display, P_vis, P_align, P_transform, P_weight, P_size, P_font, P_space, P_list, P_float, P_position, P_left, P_top, P_right, P_indent, P_width, P_height, P_maxw, P_maxh, P_minw, P_overflow, P_clip,
       P_pad, P_padl, P_padr, P_padt, P_padb, P_padx, P_pady, P_border, P_bl, P_br, P_bt, P_bb, P_bcolor, P_bwidth, P_bstyle, P_dir, P_flow, P_wrap, P_just, P_items, P_gap, P_cols, P_flex, P_grow, P_gcol, P_opacity, P_transf, P_tcolor, P_mar, P_mart, P_marb, P_marl, P_marr, P_marx, P_mary, P_rad, P_bimg, P_bsize, P_brep, P_shadow, P_deco, P_fill, P_minh, P_place, P_bclip };
static const struct { const char *n; u8 p; } prop_names[] = {
    {"color",P_color},{"background",P_bg},{"background-color",P_bg},{"display",P_display},{"visibility",P_vis},{"text-align",P_align},{"text-transform",P_transform},{"font-weight",P_weight},{"font-size",P_size},{"font",P_font},
    {"white-space",P_space},{"list-style",P_list},{"list-style-type",P_list},{"float",P_float},{"position",P_position},{"left",P_left},{"top",P_top},{"right",P_right},{"text-indent",P_indent},{"width",P_width},{"height",P_height},
    {"max-width",P_maxw},{"max-height",P_maxh},{"min-width",P_minw},{"overflow",P_overflow},{"overflow-y",P_overflow},{"clip",P_clip},{"clip-path",P_clip},{"padding",P_pad},{"padding-left",P_padl},{"padding-right",P_padr},{"padding-top",P_padt},{"padding-bottom",P_padb},
    {"padding-inline",P_padx},{"padding-block",P_pady},{"padding-inline-start",P_padl},{"padding-inline-end",P_padr},{"border",P_border},{"border-left",P_bl},{"border-right",P_br},{"border-top",P_bt},{"border-bottom",P_bb},{"border-color",P_bcolor},{"border-width",P_bwidth},{"border-style",P_bstyle},
    {"flex-direction",P_dir},{"flex-flow",P_flow},{"flex-wrap",P_wrap},{"justify-content",P_just},{"align-items",P_items},{"gap",P_gap},{"column-gap",P_gap},{"grid-gap",P_gap},{"grid-template-columns",P_cols},{"flex",P_flex},{"flex-grow",P_grow},{"grid-column",P_gcol},
    {"margin",P_mar},{"margin-top",P_mart},{"margin-bottom",P_marb},{"margin-left",P_marl},{"margin-right",P_marr},{"margin-inline",P_marx},{"margin-block",P_mary},{"margin-block-start",P_mart},{"margin-block-end",P_marb},{"margin-inline-start",P_marl},{"margin-inline-end",P_marr},
    {"border-radius",P_rad},{"background-image",P_bimg},{"background-size",P_bsize},{"background-repeat",P_brep},{"box-shadow",P_shadow},{"text-decoration",P_deco},{"text-decoration-line",P_deco},{"fill",P_fill},{"background-clip",P_bclip},{"-webkit-background-clip",P_bclip},{"min-height",P_minh},{"place-items",P_place},{"padding-block-start",P_padt},{"padding-block-end",P_padb},
    {"opacity",P_opacity},{"-webkit-text-fill-color",P_tcolor} };
typedef struct { u32 off; u16 len; u8 prop, imp; u32 name; } Decl;             /* the value's place in the sheets' text; name: a custom property's */
enum { S_TAG = 1, S_ID, S_CLS, S_ATTR, S_FIRST, S_LAST, S_ONLY, S_NTH, S_ROOT, S_LINK, S_EMPTY, S_NEVER, S_GROUP, S_OR, S_END, S_DESC, S_CHILD, S_ADJ, S_SIB, S_ALWAYS };
typedef struct { u8 k, a; u16 b; u32 h; } Tok;               /* selectors, rightmost part first */
typedef struct { u32 tok, decl, order; u16 ndecl; u16 spec; s32 next; } Rule;
static Tok *tok; static Decl *decl; static Rule *rule; static u32 ntok, ndecl, nrule, mtok, mdecl, mrule;
static s32 *bucket;                                         /* rules by what their last part names: 2048 lists */
#define BUCKETS 2048
static char *txt; static u32 ntxt, mtxt;                     /* kept values */
typedef struct { u32 name, off; u16 len; } Var; static Var *vars; static u32 nvars, mvars;
static int vw, layer; static u32 order;
static char imports[6][256]; static int nimports;
int css_rules(void) { return (int)nrule; }
const char *css_base; const char *css_text(u32 at_) { return txt + at_; }
int css_import(int i, char *u, int max) { if (i >= nimports) return 0; int k = 0; for (; imports[i][k] && k < max - 1; k++) u[k] = imports[i][k]; u[k] = 0; return 1; }

void css_begin(u8 *mem, u32 size, int width) {
    vw = width; ntok = ndecl = nrule = ntxt = nvars = 0; order = 0; layer = 0; nimports = 0;
    u32 u = size / 16; mem = (u8 *)(((__SIZE_TYPE__)mem + 7) & ~(__SIZE_TYPE__)7);
    bucket = (s32 *)mem; for (int i = 0; i < BUCKETS; i++) bucket[i] = -1; mem += BUCKETS * 4; size -= BUCKETS * 4 + 64; u = size / 16;
    rule = (Rule *)mem; mrule = u * 3 / sizeof(Rule); mem += u * 3; mem = (u8 *)(((__SIZE_TYPE__)mem + 7) & ~(__SIZE_TYPE__)7);
    tok = (Tok *)mem; mtok = u * 4 / sizeof(Tok); mem += u * 4 & ~7u;
    decl = (Decl *)mem; mdecl = u * 4 / sizeof(Decl); mem += u * 4 & ~7u;
    vars = (Var *)mem; mvars = u / sizeof(Var); mem += u & ~7u;
    txt = (char *)mem; mtxt = u * 4 - 64;
}

/* ---- small helpers over the sheet being read ---- */
static const char *S; static u32 N;
static int at(u32 i, const char *w) { while (*w && i < N && S[i] == *w) i++, w++; return !*w; }
static u32 skip_ws(u32 i, u32 e) { for (;;) { while (i < e && ws(S[i])) i++; if (i + 1 < e && S[i] == '/' && S[i + 1] == '*') { i += 2; while (i + 1 < e && !(S[i] == '*' && S[i + 1] == '/')) i++; i += 2; } else return i < e ? i : e; } }
static u32 skip_str(u32 i, u32 e) { char q = S[i++]; while (i < e && S[i] != q) { if (S[i] == '\\') i++; i++; } return i < e ? i + 1 : e; }
/* the first of any characters in set outside strings, comments and brackets */
static u32 find_out(u32 i, u32 e, const char *set) {
    int d = 0;
    while (i < e) {
        char c = S[i];
        if (c == '"' || c == '\'') { i = skip_str(i, e); continue; }
        if (c == '/' && i + 1 < e && S[i + 1] == '*') { i += 2; while (i + 1 < e && !(S[i] == '*' && S[i + 1] == '/')) i++; i += 2; continue; }
        if (c == '\\') { i += 2; continue; }
        if (!d) for (const char *q = set; *q; q++) if (c == *q) return i;
        if (c == '(' || c == '[') d++; else if ((c == ')' || c == ']') && d) d--;
        i++;
    }
    return e;
}
static u32 block_end(u32 i, u32 e) {                        /* i: just inside "{"; returns the matching "}" */
    int d = 1;
    while (i < e) { char c = S[i]; if (c == '"' || c == '\'') { i = skip_str(i, e); continue; } if (c == '/' && i + 1 < e && S[i + 1] == '*') { i += 2; while (i + 1 < e && !(S[i] == '*' && S[i + 1] == '/')) i++; i += 2; continue; }
        if (c == '\\') { i += 2; continue; } if (c == '{') d++; else if (c == '}' && !--d) return i; i++; }
    return e;
}

/* ---- lengths: CSS pixels; pct: what 100% is (0: no idea) ---- */
static int num_ok; static int em_px = 16;
static const char *V;                                        /* reading a value */
static int num_expr(int pct, int depth);
static int num_one(int pct, int depth) {                     /* in 1/16 pixels */
    while (ws(*V)) V++;
    if (depth > 8) { num_ok = 0; return 0; }
    if (*V == '(') { V++; int v = num_expr(pct, depth + 1); while (*V && *V != ')') V++; if (*V) V++; return v; }
    if ((*V >= 'a' && *V <= 'z')) {
        char f[10]; int k = 0; while (((*V >= 'a' && *V <= 'z') || *V == '-') && k < 9) f[k++] = *V++; f[k] = 0;
        if (*V != '(') { num_ok = 0; return 0; }
        V++; int r = 0, n = 0, a[3] = { 0, 0, 0 };
        if (same(f, "calc")) r = num_expr(pct, depth + 1);
        else if (same(f, "min") || same(f, "max") || same(f, "clamp")) {
            for (;;) { int v = num_expr(pct, depth + 1); if (n < 3) a[n] = v; if (n == 0) r = v; else if (f[1] == 'i' ? v < r : f[1] == 'a' ? v > r : 0) r = v; n++; while (ws(*V)) V++; if (*V != ',') break; V++; }
            if (f[0] == 'c') { r = a[1]; if (r > a[2]) r = a[2]; if (r < a[0]) r = a[0]; }
        } else num_ok = 0;
        while (*V && *V != ')') V++; if (*V) V++;
        return r;
    }
    int neg = 0; if (*V == '-' || *V == '+') neg = *V++ == '-';
    if (!((*V >= '0' && *V <= '9') || *V == '.')) { num_ok = 0; return 0; }
    long long v = 0; while (*V >= '0' && *V <= '9') { if (v < 10000000) v = v * 10 + (*V - '0'); V++; }
    v *= 1000; if (*V == '.') { V++; int m = 100; while (*V >= '0' && *V <= '9') { v += (*V - '0') * m; m /= 10; V++; } }
    char u[5]; int k = 0; while (((*V >= 'a' && *V <= 'z') || *V == '%') && k < 4) u[k++] = *V++; u[k] = 0;
    long long f = 16;
    if (same(u, "em")) f = 16 * em_px; else if (same(u, "rem")) f = 256; else if (same(u, "%")) { if (!pct) num_ok = 0; f = 0; v = v * pct * 16 / 100; } else if (same(u, "vw")) f = 16 * vw / 100; else if (same(u, "vh") || same(u, "svh") || same(u, "dvh")) f = 16 * 4;
    else if (same(u, "pt")) f = 21; else if (same(u, "ch") || same(u, "ex")) f = 8 * em_px;
    if (f) v *= f;
    v /= 1000; if (v > 1600000) v = 1600000;
    return (int)(neg ? -v : v);
}
static int num_term(int pct, int depth) {
    int v = num_one(pct, depth);
    for (;;) { while (ws(*V)) V++; if (*V == '*') { V++; int b = num_one(pct, depth); v = (int)((long long)v * b / 16); } else if (*V == '/' ) { V++; int b = num_one(pct, depth); v = b ? (int)((long long)v * 16 / b) : 0; } else return v; }
}
static int num_expr(int pct, int depth) {
    int v = num_term(pct, depth);
    for (;;) { const char *k = V; while (ws(*V)) V++; if (*V == '+' && V > k) { V++; v += num_term(pct, depth); } else if (*V == '-' && V > k) { V++; v -= num_term(pct, depth); } else return v; if (v > 1 << 26 || v < -(1 << 26)) v = 0; }
}
static int length(const char *v, int pct, int *px) { num_ok = 1; V = v; int r = num_one(pct, 0); if (!num_ok) return 0; *px = (r + (r < 0 ? -8 : 8)) / 16; return 1; }

/* ---- colours ---- */
static int hexd(int c) { c |= 32; return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static double num_plain(const char **p) {                    /* a number, with its % kept as is; stops after it */
    const char *s = *p; while (ws(*s) || *s == ',' || *s == '/') s++;
    int neg = 0; if (*s == '-' || *s == '+') neg = *s++ == '-';
    double v = 0, m = 0.1; while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); if (*s == '.') { s++; while (*s >= '0' && *s <= '9') { v += (*s++ - '0') * m; m *= 0.1; } }
    if (*s == 'e' && (s[1] == '-' || (s[1] >= '0' && s[1] <= '9'))) { s++; int en = 0, x = 0; if (*s == '-') { en = 1; s++; } while (*s >= '0' && *s <= '9') { if (x < 1000) x = x * 10 + (*s - '0'); s++; } while (x-- > 0 && x < 40) v = en ? v / 10 : v * 10; }
    *p = s; return neg ? -v : v;
}
static double dsin(double d) {                               /* degrees */
    while (d < 0) d += 360; while (d >= 360) d -= 360; double sg = 1; if (d > 180) { d -= 180; sg = -1; } if (d > 90) d = 180 - d;
    double x = d * 0.017453292519943295, x2 = x * x; return sg * x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72))));
}
static int gamma8(double l) {                                /* linear light to an sRGB byte */
    static float lin[256]; static int made;
    if (!made) { made = 1; for (int i = 0; i < 256; i++) { double c = i / 255.0; if (c <= 0.04045) { lin[i] = (float)(c / 12.92); continue; } double t = (c + 0.055) / 1.055, x = 1; for (int k = 0; k < 24; k++) x -= (x * x * x * x * x - t * t) / (5 * x * x * x * x); lin[i] = (float)(t * t * x); } }
    if (l <= 0) return 0; if (l >= 1) return 255;
    int lo = 0, hi = 255; while (lo < hi) { int mid = (lo + hi) / 2; if (lin[mid] < l) lo = mid + 1; else hi = mid; }
    return lo;
}
static u32 oklab(double L, double a, double b) {
    double l = L + 0.3963377774 * a + 0.2158037573 * b, m = L - 0.1055613458 * a - 0.0638541728 * b, s = L - 0.0894841775 * a - 1.2914855480 * b;
    l = l * l * l; m = m * m * m; s = s * s * s;
    return (u32)gamma8(4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s) << 16 | (u32)gamma8(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s) << 8 | (u32)gamma8(-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s);
}
static u32 hsl(double h, double s, double l) {
    while (h < 0) h += 360; while (h >= 360) h -= 360; if (s > 1) s = 1; if (l > 1) l = 1; if (s < 0) s = 0; if (l < 0) l = 0;
    double c = (1 - (2 * l - 1 < 0 ? 1 - 2 * l : 2 * l - 1)) * s, hh = h / 60, f = hh - 2 * (int)(hh / 2) - 1; if (f < 0) f = -f; double x = c * (1 - f), m = l - c / 2, r = 0, g = 0, b = 0;
    int q = (int)hh; if (q == 0) r = c, g = x; else if (q == 1) r = x, g = c; else if (q == 2) g = c, b = x; else if (q == 3) g = x, b = c; else if (q == 4) r = x, b = c; else r = c, b = x;
    return (u32)((r + m) * 255 + 0.5) << 16 | (u32)((g + m) * 255 + 0.5) << 8 | (u32)((b + m) * 255 + 0.5);
}
int html_color_name(const char *v, int n, u32 *rgb);         /* html.c */
/* a colour: 1 and rgb + alpha (0-255); 0: not one. *end: after it */
static int color(const char *v, u32 *rgb, int *alpha, const char **end, u32 cur) {
    while (ws(*v)) v++;
    *alpha = 255;
    if (*v == '#') {
        int d[8], n = 0; v++; while (n < 8 && hexd(*v) >= 0) d[n++] = hexd(*v++); *end = v;
        if (n == 3 || n == 4) { *rgb = (u32)(d[0] * 17) << 16 | (u32)(d[1] * 17) << 8 | (u32)(d[2] * 17); if (n == 4) *alpha = d[3] * 17; return 1; }
        if (n == 6 || n == 8) { *rgb = (u32)(d[0] * 16 + d[1]) << 16 | (u32)(d[2] * 16 + d[3]) << 8 | (u32)(d[4] * 16 + d[5]); if (n == 8) *alpha = d[6] * 16 + d[7]; return 1; }
        return 0;
    }
    char f[24]; int k = 0; while (idc((u8)*v) && k < 23) f[k++] = (char)lc(*v++); f[k] = 0; *end = v; if (!k) return 0;
    if (*v != '(') {
        if (same(f, "transparent")) { *rgb = 0; *alpha = 0; return 1; }
        if (same(f, "currentcolor")) { *rgb = cur; return 1; }
        if (same(f, "canvastext") || same(f, "windowtext")) { *rgb = 0; return 1; } if (same(f, "canvas") || same(f, "window")) { *rgb = 0xFFFFFF; return 1; }
        return html_color_name(f, k, rgb);
    }
    v++; const char *in = v; int d = 1; while (*v && d) { if (*v == '(') d++; else if (*v == ')') d--; v++; } *end = v; v = in;
    if (same(f, "light-dark")) { const char *e; return color(v, rgb, alpha, &e, cur); }
    if (same(f, "color-mix")) {                              /* the first colour (or the second, if the first is see-through) */
        while (*v && *v != ',' && *v != ')') v++; if (*v) v++; const char *e; int a1; if (!color(v, rgb, &a1, &e, cur)) return 0;
        const char *p = e; double pc = 50; while (ws(*p)) p++; if (*p >= '0' && *p <= '9') { pc = num_plain(&p); if (*p == '%') p++; }
        while (*p && *p != ',' && *p != ')') p++; if (*p == ',') { u32 c2; int a2; if (color(p + 1, &c2, &a2, &e, cur)) {
            if (!a2) { *alpha = (int)(a1 * pc / 100); return 1; } if (!a1) { *rgb = c2; *alpha = (int)(a2 * (100 - pc) / 100); return 1; }
            u32 o = 0; for (int s = 0; s < 24; s += 8) o |= (u32)((((*rgb >> s) & 255) * pc + ((c2 >> s) & 255) * (100 - pc)) / 100) << s; *rgb = o; } }
        return 1;
    }
    double a[4] = { 0, 0, 0, 1 }; int pct[4] = { 0, 0, 0, 0 }, n = 0;
    if (same(f, "color")) while (*v && *v != ' ' && *v != ')') v++;
    while (n < 4) { while (ws(*v) || *v == ',' || *v == '/') v++; if (!*v || *v == ')') break; if (starts(v, "none")) { v += 4; n++; continue; } const char *b = v; a[n] = num_plain(&v); if (v == b) break; if (*v == '%') { pct[n] = 1; v++; } else while (*v >= 'a' && *v <= 'z') v++; n++; }
    if (n < 3) return 0;
    double al = pct[3] ? a[3] / 100 : a[3]; *alpha = al >= 1 ? 255 : al <= 0 ? 0 : (int)(al * 255);
    if (same(f, "rgb") || same(f, "rgba")) { u32 o = 0; for (int i = 0; i < 3; i++) { double x = pct[i] ? a[i] * 2.55 : a[i]; o = o << 8 | (u32)(x < 0 ? 0 : x > 255 ? 255 : (int)(x + 0.5)); } *rgb = o; return 1; }
    if (same(f, "hsl") || same(f, "hsla")) { *rgb = hsl(a[0], a[1] / 100, a[2] / 100); return 1; }
    if (same(f, "hwb")) { double w = a[1] / 100, b = a[2] / 100; u32 c = hsl(a[0], 1, 0.5), o = 0; for (int s = 16; s >= 0; s -= 8) { double x = ((c >> s) & 255) / 255.0 * (1 - w - b) + w; o = o << 8 | (u32)(x < 0 ? 0 : x > 1 ? 255 : (int)(x * 255)); } *rgb = o; return 1; }
    if (same(f, "oklch")) { *rgb = oklab(pct[0] ? a[0] / 100 : a[0], (pct[1] ? a[1] * 0.004 : a[1]) * dsin(a[2] + 90), (pct[1] ? a[1] * 0.004 : a[1]) * dsin(a[2])); return 1; }
    if (same(f, "oklab")) { *rgb = oklab(pct[0] ? a[0] / 100 : a[0], a[1], a[2]); return 1; }
    if (same(f, "lch") || same(f, "lab")) { double A = a[1], B = a[2]; if (f[1] == 'c') { A = a[1] * dsin(a[2] + 90); B = a[1] * dsin(a[2]); } *rgb = oklab(a[0] / 100 * 0.93 + 0.07 * (a[0] > 0), A / 330, B / 330); return 1; }   /* close enough */
    if (same(f, "color")) { u32 o = 0; for (int i = 0; i < 3; i++) { double x = pct[i] ? a[i] / 100 : a[i]; o = o << 8 | (u32)(x < 0 ? 0 : x > 1 ? 255 : (int)(x * 255)); } *rgb = o; return 1; }
    return 0;
}
int css_luma(u32 c) { return (int)(((c >> 16) & 255) * 77 + ((c >> 8) & 255) * 150 + (c & 255) * 29) >> 8; }

/* ---- @media ---- */
static int media_feature(u32 a, u32 b) {                     /* inside one pair of brackets */
    char t[96]; int k = 0; for (; a < b && k < 95; a++) { char c = (char)lc(S[a]); if (!ws(c)) t[k++] = c; } t[k] = 0;
    int px, r = 1; em_px = 16;
    if (starts(t, "min-width:")) return length(t + 10, 0, &px) && vw >= px;
    if (starts(t, "max-width:")) return length(t + 10, 0, &px) && vw <= px;
    if (starts(t, "min-height:")) return length(t + 11, 0, &px) && 400 >= px;
    if (starts(t, "max-height:")) return length(t + 11, 0, &px) && 400 <= px;
    if (starts(t, "orientation:")) return t[12] == 'p';
    if (starts(t, "hover:")) return t[6] == 'n'; if (starts(t, "any-hover:")) return t[10] == 'n';
    if (starts(t, "pointer:") || starts(t, "any-pointer:")) return t[t[0] == 'p' ? 8 : 12] == 'c';
    if (starts(t, "prefers-color-scheme:")) return t[21] == 'l'; if (starts(t, "prefers-reduced-motion:")) return t[23] == 'r'; if (starts(t, "color")) return 1;
    char *w = t; while (*w && !starts(w, "width")) w++;
    if (*w && (w == t ? w[5] == '<' || w[5] == '>' : w[-1] == '=' || w[-1] == '<' || w[-1] == '>')) {   /* 400px <= width < 900px */
        if (w > t) { if (!length(t, 0, &px)) return 0; char *o = t; while (*o != '<' && *o != '>' && o < w) o++; r = *o == '<' ? (o[1] == '=' ? px <= vw : px < vw) : (o[1] == '=' ? px >= vw : px > vw); }
        if (w[5]) { int eq = w[6] == '='; if (!length(w + 6 + eq, 0, &px)) return 0; r = r && (w[5] == '<' ? (eq ? vw <= px : vw < px) : (eq ? vw >= px : vw > px)); }
        return r;
    }
    return 0;
}
static int media(u32 a, u32 b, int depth) {                  /* a media query list: any part that holds */
    a = skip_ws(a, b); if (a >= b) return 1;
    while (a < b) {
        u32 e = find_out(a, b, ","); int r = 1, neg = 0, any = -1; u32 i = a;
        while ((i = skip_ws(i, e)) < e) {
            if (S[i] == '(') {
                u32 c = i + 1; int d = 1; while (c < e && d) { if (S[c] == '(') d++; else if (S[c] == ')') d--; c++; }
                u32 q = skip_ws(i + 1, c); int v = depth < 5 && q < c && (S[q] == '(' || (lc(S[q]) == 'n' && lc(S[q + 1]) == 'o' && lc(S[q + 2]) == 't')) ? media(i + 1, c - 1, depth + 1) : media_feature(i + 1, c - 1);
                if (any == 2) { any = r || v; r = any; any = -1; } else r = r && v;
                i = c; continue;
            }
            char w[12]; int k = 0; while (i < e && !ws(S[i]) && S[i] != '(' && k < 11) w[k++] = (char)lc(S[i++]); w[k] = 0; if (!k) { i++; continue; }
            if (same(w, "not")) neg = 1; else if (same(w, "or")) any = 2; else if (same(w, "print") || same(w, "speech") || same(w, "tty") || same(w, "tv")) r = 0;
        }
        if (neg ? !r : r) return 1;
        a = e + 1;
    }
    return 0;
}

/* ---- declarations ---- */
static u32 keep_text(u32 a, u32 b) { u32 o = ntxt; if (ntxt + (b - a) + 1 >= mtxt) return 0xFFFFFFFF; for (; a < b; a++) txt[ntxt++] = S[a]; txt[ntxt++] = 0; return o; }
int url_resolve(const char *base, const char *rel, char *out, int max);    /* html.c */
/* a background: written-in pictures (data:) are left out, and addresses are made whole while the sheet's own is known */
static u32 keep_back(u32 a, u32 b) {
    u32 o = ntxt; if (ntxt + (b - a) + 1 >= mtxt) return 0xFFFFFFFF;
    while (a < b) {
        if (S[a] == 'u' && at(a, "url(") && (a == 0 || !idc((u8)S[a - 1]))) {
            u32 q = skip_ws(a + 4, b), z; char qc = q < b && (S[q] == '"' || S[q] == '\'') ? S[q++] : 0; z = q; while (z < b && (qc ? S[z] != qc : S[z] != ')' && !ws(S[z]))) z++;
            u32 end = z; while (end < b && S[end] != ')') end++; if (end < b) end++;
            static char u[480], w[480]; int k = 0; for (u32 y = q; y < z && k < 479; y++) u[k++] = S[y]; u[k] = 0;
            if (k && k < 479 && !starts(u, "data:") && u[0] != '#') { const char *p = u; if (css_base && url_resolve(css_base, u, w, sizeof w)) p = w; u32 l = (u32)strlen_(p); if (ntxt + l + (b - end) + 8 < mtxt) { const char *t = "url("; while (*t) txt[ntxt++] = *t++; while (*p) txt[ntxt++] = *p++; txt[ntxt++] = ')'; } }
            a = end; continue;
        }
        if (ntxt + 2 >= mtxt) break; txt[ntxt++] = S[a++];
    }
    txt[ntxt++] = 0; if (ntxt - o >= 600) { ntxt = o; return 0xFFFFFFFF; } return o;
}
static u32 read_decls(u32 i, u32 e) {                        /* adds the ones that matter; returns how many */
    static u32 ph[sizeof prop_names / sizeof *prop_names]; if (!ph[0]) for (u32 k = 0; k < sizeof ph / sizeof *ph; k++) ph[k] = dom_hash(prop_names[k].n, (u32)strlen_(prop_names[k].n));
    u32 n = 0;
    while (i < e) {
        i = skip_ws(i, e); if (i >= e) break; if (S[i] == ';') { i++; continue; }
        u32 c = find_out(i, e, ":;{"); if (c >= e) break;
        if (S[c] == ';') { i = c + 1; continue; }
        if (S[c] == '{') { i = block_end(c + 1, e) + 1; continue; }                  /* a rule inside a rule: left out */
        u32 v = skip_ws(c + 1, e), z = find_out(v, e, ";{"); if (z < e && S[z] == '{') { i = block_end(z + 1, e) + 1; continue; }
        u32 nb = c; while (nb > i && ws(S[nb - 1])) nb--;
        u32 vb = z; while (vb > v && ws(S[vb - 1])) vb--;
        int imp = 0; if (vb - v > 10) { u32 q = vb - 9; if (lc(S[q]) == 'i' && lc(S[q + 8]) == 't' && lc(S[q + 1]) == 'm' && lc(S[q + 2]) == 'p') { while (q > v && ws(S[q - 1])) q--; if (q > v && S[q - 1] == '!') { imp = 1; vb = q - 1; while (vb > v && ws(S[vb - 1])) vb--; } } }
        int p = 0; u32 nh = 0;
        if (nb - i > 2 && S[i] == '-' && S[i + 1] == '-') { p = P_var; nh = dom_hash_cs(S + i, nb - i); }
        else { nh = dom_hash(S + i, nb - i); for (u32 k = 0; k < sizeof ph / sizeof *ph; k++) if (ph[k] == nh) { p = prop_names[k].p; break; } }
        int bk = p == P_bg || p == P_bimg || (p == P_var && at(v, "url(")); if (p && (vb - v < 600 || bk) && ndecl < mdecl) { u32 o = bk ? keep_back(v, vb) : keep_text(v, vb); if (o != 0xFFFFFFFF) { Decl *d = &decl[ndecl++]; d->off = o; d->len = (u16)(ntxt - o - 1); d->prop = (u8)p; d->imp = (u8)imp; d->name = nh; n++; } }
        i = z + 1;
    }
    return n;
}

/* ---- selectors ---- */
static int emit(int k, int a, int b, u32 h) { if (ntok >= mtok) return 0; tok[ntok].k = (u8)k; tok[ntok].a = (u8)a; tok[ntok].b = (u16)b; tok[ntok].h = h; ntok++; return 1; }
static u32 ident(u32 i, u32 e, u32 *h) {                     /* a name (undoing \ escapes); its hash */
    u32 r = 2166136261u, s = i;
    while (i < e && idc((u8)S[i])) {
        u32 c = (u8)S[i++];
        if (c == '\\' && i < e) { c = (u8)S[i++]; if (hexd((int)c) >= 0) { u32 v = (u32)hexd((int)c); int k = 1; while (i < e && k < 6 && hexd(S[i]) >= 0) { v = v * 16 + (u32)hexd(S[i++]); k++; } if (i < e && ws(S[i])) i++; c = v & 255; } }
        r = (r ^ c) * 16777619u;
    }
    *h = i > s ? (r ? r : 1) : 0; return i;
}
static int compound(u32 a, u32 b, int depth, int *spec, u32 *key);
static int group(u32 a, u32 b, int neg, int depth, int *spec) {   /* :not(...), :is(...): choices of simple parts */
    u32 at = ntok; int best = 0; if (!emit(S_GROUP, neg, 0, 0)) return 0;
    while (a < b) {
        u32 e = find_out(a, b, ","); u32 s = skip_ws(a, e), z = e; while (z > s && ws(S[z - 1])) z--;
        int sp = 0; u32 k; u32 t0 = ntok;
        if (find_out(s, z, " >+~") < z || !compound(s, z, depth + 1, &sp, &k)) { ntok = t0; emit(S_NEVER, 0, 0, 0); }
        emit(S_OR, 0, 0, 0); if (sp > best) best = sp;
        a = e + 1;
    }
    emit(S_END, 0, 0, 0); if (ntok >= mtok) return 0;
    tok[at].b = (u16)(ntok - at); *spec += best; return 1;
}
static int compound(u32 i, u32 b, int depth, int *spec, u32 *key) {   /* "div.a#b[c]:first-child" */
    *key = 0; int kk = 0; u32 h;
    if (depth > 3 || i >= b) return 0;
    if (S[i] == '*') i++;
    else if (idc((u8)S[i])) { u32 s = i; i = ident(i, b, &h); h = dom_hash(S + s, i - s); if (!emit(S_TAG, 0, 0, h)) return 0; *spec += 1; *key = h; kk = 1; }
    while (i < b) {
        char c = S[i];
        if (c == '.' || c == '#') { i = ident(i + 1, b, &h); if (!h || !emit(c == '.' ? S_CLS : S_ID, 0, 0, h)) return 0; *spec += c == '.' ? 16 : 256; int w = c == '.' ? 2 : 3; if (w > kk) { kk = w; *key = h; } }
        else if (c == '[') {
            u32 e = i; while (e < b && S[e] != ']') { if (S[e] == '"' || S[e] == '\'') e = skip_str(e, b); else e++; }
            u32 o = keep_text(i + 1, e); if (o == 0xFFFFFFFF || !emit(S_ATTR, 0, 0, o)) return 0; *spec += 16; i = e < b ? e + 1 : b;
        } else if (c == ':') {
            i++; if (i < b && S[i] == ':') { return 0; }              /* ::before and so on: no element */
            char w[24]; int k = 0; while (i < b && (idc((u8)S[i])) && k < 23) w[k++] = (char)lc(S[i++]); w[k] = 0;
            u32 ia = i, ib = i; if (i < b && S[i] == '(') { int d = 1; ia = ++i; while (i < b && d) { if (S[i] == '(') d++; else if (S[i] == ')') d--; i++; } ib = i - 1; }
            if (same(w, "not") || same(w, "is") || same(w, "where") || same(w, "matches") || same(w, "-webkit-any")) { int sp = 0; if (!group(ia, ib, w[0] == 'n', depth, &sp)) return 0; if (w[1] != 'h') *spec += sp; }
            else if (same(w, "root") || same(w, "host")) { if (!emit(S_ROOT, 0, 0, 0)) return 0; *spec += 16; }
            else if (same(w, "first-child") || same(w, "first-of-type")) { emit(S_FIRST, w[6] == 'o', 0, 0); *spec += 16; }
            else if (same(w, "last-child") || same(w, "last-of-type")) { emit(S_LAST, w[5] == 'o', 0, 0); *spec += 16; }
            else if (same(w, "only-child")) { emit(S_ONLY, 0, 0, 0); *spec += 16; }
            else if (same(w, "link") || same(w, "any-link")) { emit(S_LINK, 0, 0, 0); *spec += 16; }
            else if (same(w, "empty")) { emit(S_EMPTY, 0, 0, 0); *spec += 16; }
            else if (same(w, "nth-child") || same(w, "nth-of-type")) {
                char t[24]; int n = 0; for (u32 q = ia; q < ib && n < 23; q++) if (!ws(S[q])) t[n++] = (char)lc(S[q]); t[n] = 0; int A = 0, B = 0;
                if (same(t, "odd")) A = 2, B = 1; else if (same(t, "even")) A = 2; else {
                    const char *q = t; int neg = 0, v = 0, dg = 0; if (*q == '-' || *q == '+') neg = *q++ == '-'; while (*q >= '0' && *q <= '9') { if (v < 9999) v = v * 10 + *q - '0'; q++; dg = 1; }
                    if (*q == 'n') { A = dg ? v : 1; if (neg) A = -A; q++; neg = 0; v = 0; if (*q == '-' || *q == '+') neg = *q++ == '-'; while (*q >= '0' && *q <= '9') { if (v < 9999) v = v * 10 + *q - '0'; q++; } } else if (!dg) return 0;
                    B = neg ? -v : v; if (*q) return 0; }
                emit(S_NTH, w[4] == 'o', 0, (u32)(A & 0xFFFF) << 16 | (u32)(B & 0xFFFF)); *spec += 16;
            } else return 0;                                          /* :hover, :focus, :checked ... never on */
        } else return 0;
    }
    return ntok < mtok;
}
static void selector(u32 a, u32 b, u32 d0, u32 nd, int lay) {   /* one complex selector */
    u32 pa[24], pb[24]; char comb[24]; int n = 0; u32 i = skip_ws(a, b); char cm = 0;
    while (i < b) {
        u32 e = find_out(i, b, " \t\n\r>+~"); if (n == 24 || e == i) return;
        pa[n] = i; pb[n] = e; comb[n++] = cm;
        i = e; cm = ' '; while (i < b && (ws(S[i]) || S[i] == '>' || S[i] == '+' || S[i] == '~')) { if (!ws(S[i])) cm = S[i]; i++; }
    }
    if (!n || nrule >= mrule) return;
    u32 t0 = ntok, key = 0, k; int spec = 0;
    for (int q = n - 1; q >= 0; q--) {
        if (!compound(pa[q], pb[q], 0, &spec, &k)) { ntok = t0; return; }
        if (q == n - 1) key = k;
        if (q) { char c = comb[q]; if (!emit(c == '>' ? S_CHILD : c == '+' ? S_ADJ : c == '~' ? S_SIB : S_DESC, 0, 0, 0)) { ntok = t0; return; } }
    }
    if (!emit(0, 0, 0, 0)) { ntok = t0; return; }
    Rule *r = &rule[nrule]; r->tok = t0; r->decl = d0; r->ndecl = (u16)nd; r->order = order; if (spec > 0x3FFF) spec = 0x3FFF; r->spec = (u16)(lay ? spec : spec | 0x4000);
    u32 bk = key ? key % (BUCKETS - 1) + 1 : 0; r->next = bucket[bk]; bucket[bk] = (s32)nrule; nrule++;
}
static void rules(u32 i, u32 e, int lay, int depth) {
    while (i < e) {
        i = skip_ws(i, e); if (i >= e) return;
        if (S[i] == '}' || S[i] == ';') { i++; continue; }
        if (at(i, "<!--")) { i += 4; continue; } if (at(i, "-->")) { i += 3; continue; }
        if (S[i] == '@') {
            char w[20]; int k = 0; u32 j = i + 1; while (j < e && idc((u8)S[j]) && k < 19) w[k++] = (char)lc(S[j++]); w[k] = 0;
            u32 z = find_out(j, e, ";{");
            if (z >= e) return;
            if (S[z] == ';') {
                if (same(w, "import") && nimports < 6) {
                    u32 q = j; while (q < z && S[q] != '"' && S[q] != '\'' && S[q] != '(') q++;
                    if (q < z && S[q] == '(') { q = skip_ws(q + 1, z); if (q < z && (S[q] == '"' || S[q] == '\'')) q++; } else q++;
                    int n = 0; while (q < z && S[q] != '"' && S[q] != '\'' && S[q] != ')' && n < 255) imports[nimports][n++] = S[q++]; imports[nimports][n] = 0;
                    while (q < z && (S[q] == '"' || S[q] == '\'' || S[q] == ')')) q++;
                    if (n && (skip_ws(q, z) >= z || at(skip_ws(q, z), "layer") || media(q, z, 0))) nimports++;
                }
                i = z + 1; continue;
            }
            u32 b = block_end(z + 1, e);
            if (depth < 12) {
                if (same(w, "media")) { if (media(j, z, 0)) rules(z + 1, b, lay, depth + 1); }
                else if (same(w, "layer")) rules(z + 1, b, 1, depth + 1);
                else if (same(w, "supports")) { u32 q = skip_ws(j, z); if (!(lc(S[q]) == 'n' && lc(S[q + 1]) == 'o')) rules(z + 1, b, lay, depth + 1); }
                else if (same(w, "scope")) rules(z + 1, b, lay, depth + 1);
            }
            i = b + 1; continue;
        }
        u32 z = find_out(i, e, "{;}"); if (z >= e) return;
        if (S[z] != '{') { i = z + 1; continue; }
        u32 b = block_end(z + 1, e), d0 = ndecl, nd = read_decls(z + 1, b);
        if (nd) { order++; if (nd > 60000) nd = 60000; for (u32 a = i; a < z;) { u32 c = find_out(a, z, ","), t = c; while (t > a && ws(S[t - 1])) t--; selector(a, t, d0, nd, lay); a = c + 1; } }
        i = b + 1;
    }
}
void css_add(const char *text, u32 n) { S = text; N = n; if (n >= 3 && (u8)text[0] == 0xEF) { S += 3; N -= 3; } em_px = 16; if (nrule < mrule) rules(0, N, 0, 0); }

/* ---- matching ---- */
static int elem(int i) { return i >= 0 && dom_n[i].type == DN_ELEM; }
static int prev_elem(int i) { do i = dom_n[i].prev; while (i >= 0 && dom_n[i].type != DN_ELEM); return i; }
static int next_elem(int i) { do i = dom_n[i].next; while (i >= 0 && dom_n[i].type != DN_ELEM); return i; }
static int attr_match(const Node *e, const char *t) {        /* name, name=v, name^=v ... */
    char n[32]; int k = 0; while (idc((u8)*t) && k < 31) n[k++] = (char)lc(*t++); n[k] = 0;
    u32 a, b; if (!dom_attr_at(e, n, &a, &b)) return 0;
    while (ws(*t)) t++; if (!*t) return 1;
    char op = *t; if (op != '=') { t++; if (*t != '=') return 0; } t++; while (ws(*t)) t++;
    char q = *t == '"' || *t == '\'' ? *t++ : 0; u32 vl = 0; while (t[vl] && (q ? t[vl] != q : !ws(t[vl]))) vl++;
    #define AT(p_) ({ int m_ = (p_) + vl <= b; for (u32 z_ = 0; m_ && z_ < vl; z_++) m_ = dom_src[(p_) + z_] == (u8)t[z_]; m_; })
    if (op == '=') return b - a == vl && AT(a);
    if (!vl) return 0;
    if (op == '^') return AT(a); if (op == '$') return b - a >= vl && AT(b - vl);
    if (op == '|') return AT(a) && (a + vl == b || dom_src[a + vl] == '-');
    for (u32 p = a; p + vl <= b; p++) if (AT(p)) { if (op == '*') return 1; if (op == '~' && (p == a || ws(dom_src[p - 1])) && (p + vl == b || ws(dom_src[p + vl]))) return 1; }
    return 0;
}
static int one(const Tok *t, int i) {                        /* one simple part (not a group) */
    const Node *e = &dom_n[i];
    switch (t->k) {
        case S_TAG: return e->name == t->h; case S_ID: return e->id == t->h; case S_ALWAYS: return 1;
        case S_CLS: for (int k = 0; k < e->ncls; k++) if (dom_cls[e->cls + (u32)k] == t->h) return 1; return 0;
        case S_ATTR: return attr_match(e, txt + t->h);
        case S_ROOT: return e->parent < 0; case S_LINK: return e->tag == T_a; case S_EMPTY: return e->first < 0;
        case S_FIRST: { int p = prev_elem(i); if (t->a) while (p >= 0 && dom_n[p].name != e->name) p = prev_elem(p); return p < 0; }
        case S_LAST: { int p = next_elem(i); if (t->a) while (p >= 0 && dom_n[p].name != e->name) p = next_elem(p); return p < 0; }
        case S_ONLY: return prev_elem(i) < 0 && next_elem(i) < 0;
        case S_NTH: { int n = 1, A = (s16)(t->h >> 16), B = (s16)(t->h & 0xFFFF); for (int p = prev_elem(i); p >= 0 && n < 3000; p = prev_elem(p)) if (!t->a || dom_n[p].name == e->name) n++; n -= B; return A ? n % A == 0 && n / A >= 0 : n == 0; }
    }
    return 0;
}
static int simple(const Tok **pt, int i) {                   /* parts until a combinator, OR or the end */
    const Tok *t = *pt; int ok = 1;
    for (;; t++) {
        if (t->k == 0 || t->k >= S_DESC || t->k == S_OR || t->k == S_END) break;
        if (t->k == S_GROUP) {
            if (ok) { const Tok *g = t + 1; int any = 0; while (g->k != S_END) { if (simple(&g, i)) any = 1; if (g->k == S_OR) g++; } if (any == (int)t->a) ok = 0; }
            t += t->b - 1; continue;
        }
        if (ok) ok = one(t, i);
    }
    *pt = t; return ok;
}
/* 1: yes; 0: no; -1: no, and starting further up won't help either (nothing above fits: without this,
 * a long selector on a deep page tried every combination) */
static int matches(const Tok *t, int i, int depth) {
    if (!simple(&t, i)) return 0;
    if (!t->k) return 1; if (depth > 24) return 0;
    int k = t->k; t++;
    if (k == S_CHILD) return elem(dom_n[i].parent) ? matches(t, dom_n[i].parent, depth + 1) : -1;
    if (k == S_ADJ) { int p = prev_elem(i); return p >= 0 ? matches(t, p, depth + 1) : 0; }
    if (k == S_SIB) { for (int p = prev_elem(i); p >= 0; p = prev_elem(p)) { int r = matches(t, p, depth + 1); if (r) return r; } return 0; }
    for (int p = dom_n[i].parent; p >= 0; p = dom_n[p].parent) { int r = matches(t, p, depth + 1); if (r) return r; }
    return -1;
}

/* ---- values: var() put in place ---- */
static int expand(const char *v, u32 top, char *out, int o, int max, int depth) {
    while (*v && o < max - 1) {
        if (*v == 'v' && starts(v, "var(")) {
            v += 4; while (ws(*v)) v++; const char *n = v; while (idc((u8)*v)) v++; u32 h = dom_hash_cs(n, (u32)(v - n));
            while (ws(*v)) v++; const char *fb = *v == ',' ? v + 1 : 0; int d = 1; while (*v && d) { if (*v == '(') d++; else if (*v == ')') d--; if (d) v++; } const char *fe = v; if (*v) v++;
            const char *val = 0; for (u32 k = top; k-- > 0;) if (vars[k].name == h) { val = txt + vars[k].off; break; }
            if (depth > 8) return -1;
            if (val && !starts(val, "initial")) { int q = expand(val, top, out, o, max, depth + 1); if (q >= 0) { o = q; continue; } }
            if (!fb) return -1;
            char t[200]; int k = 0; while (fb < fe && k < 199) t[k++] = *fb++; t[k] = 0; o = expand(t, top, out, o, max, depth + 1); if (o < 0) return -1;
            continue;
        }
        out[o++] = *v++;
    }
    out[o] = 0; return o;
}
static int sides(const char *v, int *a) {                    /* 1-4 lengths: top right bottom left */
    int n = 0; while (n < 4) { while (ws(*v)) v++; if (!*v) break; num_ok = 1; V = v; int r = num_one(vw, 0); if (!num_ok) { if (starts(v, "auto")) { V = v + 4; r = 0; } else break; } a[n++] = r / 16; v = V; }
    if (!n) return 0; if (n == 1) a[1] = a[2] = a[3] = a[0]; if (n == 2) a[2] = a[0], a[3] = a[1]; if (n == 3) a[3] = a[1]; return 1;
}
static s16 cap(int v) { return (s16)(v > 9999 ? 9999 : v < -9999 ? -9999 : v); }
static int columns(const char *v) {                          /* how many columns a grid has at our width */
    int n = 0;
    while (*v) {
        while (ws(*v)) v++; if (!*v) break;
        if (*v == '[') { while (*v && *v != ']') v++; if (*v) v++; continue; }
        if (starts(v, "repeat(")) {
            v += 7; while (ws(*v)) v++; int c = 0; while (*v >= '0' && *v <= '9') { if (c < 1000) c = c * 10 + (*v - '0'); v++; } int fit = 0; if (starts(v, "auto-fi")) fit = 1; while (*v && *v != ',') v++; if (*v) v++; while (ws(*v)) v++;
            char in[120]; int k = 0, d = 1; while (*v && d) { if (*v == '(') d++; else if (*v == ')' && !--d) break; if (k < 119) in[k++] = *v; v++; } in[k] = 0; if (*v) v++;
            if (fit) { const char *m = in; if (starts(m, "minmax(")) m += 7; int px = 0; if (!length(m, vw, &px) || px < 40) px = 200; c = vw / px; if (c < 1) c = 1; n += c; }
            else { int q = columns(in); n += c * (q ? q : 1); }
            if (n > 12) return 12;
            continue;
        }
        if (starts(v, "none") || starts(v, "subgrid")) return 0; if (v[0] == '0' && (ws(v[1]) || starts(v, "0px "))) { while (*v && !ws(*v)) v++; continue; }      /* a column of no width */
        int d = 0; while (*v && (d || !ws(*v))) { if (*v == '(') d++; if (*v == ')') d--; v++; } n++; if (n > 12) return 12;
    }
    return n;
}
static void border_one(Style *s, const char *v, int mask) {
    int w = -1, a, px; u32 c; const char *e; int none = 0, got = 0, style = 0;
    while (*v) {
        while (ws(*v)) v++; if (!*v) break;
        if ((*v >= '0' && *v <= '9') || *v == '.' || starts(v, "calc")) { if (length(v, 0, &px)) w = px; if (w == 0 && *v != '0') w = 1; }
        else if (starts(v, "none") || starts(v, "hidden")) none = 1; else if (starts(v, "solid") || starts(v, "dashed") || starts(v, "dotted") || starts(v, "double") || starts(v, "inset") || starts(v, "outset") || starts(v, "ridge") || starts(v, "groove")) style = 1;
        else if (color(v, &c, &a, &e, s->color)) { if (a > 40) s->bcol = c; else none = 1; got = 1; }
        int d = 0; while (*v && (d || !ws(*v))) { if (*v == '(') d++; if (*v == ')') d--; v++; }
    }
    (void)got; if (none || w == 0 || !style) s->bmask &= (u8)~mask; else s->bmask |= (u8)mask;
}
static u32 mix(u32 a, u32 b, int al) { u32 o = 0; for (int s = 0; s < 24; s += 8) o |= (((a >> s) & 255) * (u32)al + ((b >> s) & 255) * (u32)(255 - al)) / 255 << s; return o; }
static u32 behind(int i) { for (i = dom_n[i].parent; i >= 0; i = dom_n[i].parent) if (dom_s[i].bg < 0xFF000000u) return dom_s[i].bg; return 0xFFFFFF; }
static char burl[480];                                       /* the picture behind the element being worked out */
static void apply(int i, Style *s, const Style *p, int prop, const char *v) {
    int px, a; u32 c; const char *e; int sd[4]; while (ws(*v)) v++;
    char low[24]; int k = 0; for (; v[k] && k < 23; k++) low[k] = (char)lc(v[k]); low[k] = 0;
    int inh = same(low, "inherit"), ini = same(low, "initial") || same(low, "unset") || same(low, "revert") || same(low, "revert-layer");
    switch (prop) {
        case P_color: if (inh) { s->color = p ? p->color : 0; s->has_color = p ? p->has_color : 0; s->spec_col = 1; } else if (!ini && color(v, &c, &a, &e, p ? p->color : 0)) { s->color = a > 235 ? c : mix(c, behind(i), a < 90 ? 90 : a); s->has_color = 1; s->spec_col = 1; } break;
        case P_tcolor: if (color(v, &c, &a, &e, s->color) && a > 100) { s->color = c; s->has_color = 1; } break;
        case P_bg: s->bg = 0xFF000000u;                      /* (and all of a background's other parts start again) */ /* fall through */
        case P_bimg:
            if (prop == P_bg) s->brep = 0, s->bcover = 0, s->bcon = 0;
            s->bimg = 0; s->bg2 = 0xFF000000u; s->bdark = 0;
            if (inh || ini || same(low, "none")) break;
            for (int ng = 0; *v;) {                          /* the last colour in it; a gradient's first and last; a picture */
                while (ws(*v) || *v == ',') v++; if (!*v) break;
                if (starts(v, "url(")) { int z = 0; v += 4; while (*v && *v != ')') { if (z < 479) burl[z++] = *v; v++; } burl[z] = 0; if (*v) v++; if (z && !s->bimg) s->bimg = 1; continue; }
                const char *g = v; while (idc((u8)*g)) g++;
                if (*g == '(' && !starts(v, "rgb") && !starts(v, "hsl") && !starts(v, "okl") && !starts(v, "lab") && !starts(v, "lch") && !starts(v, "hwb") && !starts(v, "color") && !starts(v, "light")) {
                    const char *z = g; int d = 0; do { if (*z == '(') d++; else if (*z == ')') d--; z++; } while (*z && d);
                    int nc = 0, grad = 0; for (const char *q = v; q < g; q++) if (starts(q, "gradient")) grad = 1; u32 back = prop == P_bg || s->bg >= 0xFF000000u ? behind(i) : s->bg;
                    if (grad && !ng++) { const char *q = g + 1; while (ws(*q)) q++; int side = 0; if (starts(q, "to ")) { for (const char *y = q; y < z && *y != ','; y++) if (starts(y, "right")) side = 1; else if (starts(y, "left")) side = 2; } else if (*q == '9' && q[1] == '0' && q[2] == 'd') side = 1; else if (starts(q, "270d") || starts(q, "-90d")) side = 2; else if (starts(q, "0d") || starts(q, "360d")) side = 4; if (starts(q, "to top")) side = 4;
                        u32 c1 = 0, c2 = 0; int a1 = 0, a2 = 0; const char *y = g + 1; while (y < z) { while (y < z && (ws(*y) || *y == ',')) y++; if (y >= z) break; const char *b = y; if (color(y, &c, &a, &e, s->color)) { if (!nc++) { c1 = c; a1 = a; } c2 = c; a2 = a; y = e; } else { int d2 = 0; while (y < z && (d2 || (*y != ',' && !ws(*y)))) { if (*y == '(') d2++; else if (*y == ')') d2--; y++; } } if (y == b) y++; }
                        if (nc && (a1 > 25 || a2 > 25)) { c1 = mix(c1, back, a1); c2 = mix(c2, back, a2); if (side == 2 || side == 4) { u32 t = c1; c1 = c2; c2 = t; } s->bdark = (u8)((a1 + a2) / 2); if (s->bimg == 0 || a1 > 200) { s->bg = c1; if (c1 != c2) { s->bg2 = c2; s->across = (u8)(side == 1 || side == 2); } } } }
                    v = z; continue;
                }
                if (prop == P_bg && color(v, &c, &a, &e, s->color)) { if (ng) break; s->bg = a < 8 ? 0xFF000000u : a > 247 ? c : mix(c, behind(i), a); v = e; }
                else { if (starts(v, "no-repeat") || starts(v, "repeat-")) s->brep = 1; else if (starts(v, "cover")) s->bcover = 1; else if (starts(v, "contain")) s->bcon = 1; while (*v && !ws(*v) && *v != ',') v++; }
            }
            break;
        case P_bsize: s->bcover = (u8)starts(low, "cover"); s->bcon = (u8)(!s->bcover && !starts(low, "100%") && !ini && !starts(low, "auto")); if (starts(low, "100%")) s->bcover = 1; break;
        case P_brep: s->brep = (u8)(starts(low, "no-") || starts(low, "repeat-")); break;
        case P_mar: { int n = 0, am = 0; const char *q = v; while (n < 4 && *q) { while (ws(*q)) q++; if (!*q) break; int x = 0; num_ok = 1; V = q; int l = num_one(vw, 0); if (num_ok) { x = l / 16; q = V; } else { if (starts(q, "auto")) am |= 1 << n; int d = 0; while (*q && (d || !ws(*q))) { if (*q == '(') d++; if (*q == ')') d--; q++; } } sd[n++] = x; }
            if (n) { if (n == 1) sd[2] = sd[0], am |= am ? 15 : 0; else if (n == 2) sd[2] = sd[0], am |= (am & 2) << 2; else if (n == 3) am |= (am & 2) << 2; s->mt = cap(sd[0]); s->mb = cap(sd[2]); { int L = n == 1 ? sd[0] : n < 4 ? sd[1] : sd[3], Q = n == 1 ? sd[0] : sd[1]; s->side = (u8)((L >= 3) | (Q >= 3) << 1); } s->autom = (u8)((am & 8 ? 1 : 0) | (am & 2 ? 2 : 0)); } break; }
        case P_mart: if (length(v, vw, &px)) s->mt = cap(px); break; case P_marb: if (length(v, vw, &px)) s->mb = cap(px); break;
        case P_mary: if (sides(v, sd)) { s->mt = cap(sd[0]); s->mb = cap(sd[1]); } break; case P_marx: s->autom = (u8)(starts(low, "auto") ? 3 : 0); break;
        case P_marl: s->side = (u8)((s->side & 2) | (length(v, 0, &px) && px >= 3)); s->autom = (u8)((s->autom & 2) | starts(low, "auto")); break; case P_marr: s->side = (u8)((s->side & 1) | (length(v, 0, &px) && px >= 3) << 1); s->autom = (u8)((s->autom & 1) | starts(low, "auto") << 1); break;
        case P_rad: { const char *q = v; if (length(q, 200, &px)) s->rad = (u8)(px < 0 ? 0 : px > 200 ? 200 : px); break; }
        case P_shadow: s->shadow = (u8)(!same(low, "none") && !ini && !starts(low, "0 0 #") && !starts(low, "inset")); break;
        case P_deco: s->nodeco = (u8)!starts(low, "under"); break;
        case P_bclip: s->bclip = (u8)starts(low, "text"); break;
        case P_fill: if (color(v, &c, &a, &e, s->color) && a > 40) s->fill = c; else if (same(low, "none")) s->fill = 0xFE000000u; break;
        case P_minh: if (length(v, 0, &px)) s->minh = cap(px); break;
        case P_place: s->center = (u8)starts(low, "center"); if (s->center) s->align = 'C'; break;
        case P_display: s->inlf = (u8)starts(low, "inline-"); s->disp = same(low, "none") ? CD_NONE : same(low, "flex") || same(low, "-webkit-flex") || same(low, "-ms-flexbox") || same(low, "-webkit-box") || same(low, "inline-flex") ? CD_FLEX : same(low, "grid") || same(low, "-ms-grid") || same(low, "inline-grid") ? CD_GRID : same(low, "inline-block") ? CD_ITEM
                        : same(low, "inline") || same(low, "contents") ? CD_INLINE : ini ? CD_INLINE : inh ? (p ? p->disp : CD_BLOCK) : starts(low, "table-c") && dom_n[i].tag != T_caption ? CD_ITEM : CD_BLOCK; break;
        case P_vis: s->hidden = (u8)(same(low, "hidden") || same(low, "collapse")); break;
        case P_align: s->align = (u8)(starts(low, "center") || starts(low, "-webkit-c") ? 'C' : starts(low, "right") || starts(low, "end") ? 'R' : inh ? (p ? p->align : 0) : 'L'); break;
        case P_transform: s->upper = (u8)starts(low, "upper"); break;
        case P_weight: s->bold = (u8)(inh ? p && p->bold : starts(low, "bold") || (low[0] >= '6' && low[0] <= '9' && low[1] && low[2]) || (low[0] == '5' && low[1] >= '5' && low[1] <= '9' && low[2])); break;
        case P_font: { if (inh) break; const char *q = v; while (*q) { while (ws(*q)) q++; if (starts(q, "bold") || ((*q >= '6' && *q <= '9') && q[1] == '0' && q[2] == '0' && ws(q[3]))) s->bold = 1; else if (((*q >= '0' && *q <= '9') || *q == '.') && !(q[1] == '0' && q[2] == '0' && ws(q[3]))) { apply(i, s, p, P_size, q); break; } while (*q && !ws(*q)) q++; } break; }
        case P_size: { em_px = p ? p->font : 16; int f = same(low, "small") ? 13 : same(low, "smaller") ? em_px * 5 / 6 : same(low, "x-small") ? 10 : same(low, "medium") || ini ? 16 : same(low, "large") ? 18 : same(low, "larger") ? em_px * 6 / 5 : same(low, "x-large") ? 24 : same(low, "xx-large") ? 32 : 0; if (f) s->font = (s16)f; else if (length(v, em_px, &px)) s->font = cap(px); break; }
        case P_space: s->pre = (u8)starts(low, "pre"); break;
        case P_list: s->nobullet = 0; for (const char *q = v; *q; q++) if (starts(q, "none")) s->nobullet = 1; break;
        case P_float: s->fl = low[0] == 'l' ? 1 : low[0] == 'r' ? 2 : 0; break;
        case P_position: s->abs = (u8)(starts(low, "abs") ? 1 : starts(low, "fix") ? 2 : 0); break;
        case P_left: case P_top: case P_right: case P_indent: if (length(v, 0, &px) && px <= -900) s->zero |= 4; else if (prop == P_left || prop == P_indent) s->zero &= (u8)~4; break;
        case P_width: s->w = -1; if (starts(low, "100%") && dom_n[i].tag != T_img && dom_n[i].tag != T_svg) { s->zero &= (u8)~1; break; } if (length(v, 0, &px)) { s->w = cap(px); if (px <= 1) s->zero |= 1; else s->zero &= (u8)~1; } else { s->w = -1; s->zero &= (u8)~1; } break;
        case P_height: s->h = length(v, 0, &px) ? cap(px) : -1; if (length(v, 0, &px) && px <= 1) s->zero |= 2; else s->zero &= (u8)~2; break;
        case P_maxh: if (length(v, 0, &px) && px <= 1) s->zero |= 2; else if (!length(v, 0, &px) || px > 1) s->zero &= (u8)~2; break;
        case P_maxw: if (length(v, 0, &px)) s->maxw = cap(px); break;
        case P_overflow: s->ovh = (u8)(starts(low, "hidden") || starts(low, "clip")); break;
        case P_clip: { s->clip = 0; const char *q = v; if (starts(low, "rect(")) { q += 5; int z = 1; while (*q && *q != ')') { if (*q >= '2' && *q <= '9') z = 0; if (*q == 'a') z = 0; q++; } s->clip = (u8)z; } else if (starts(low, "inset(5") || starts(low, "inset(1")) s->clip = low[7] != 'p' && low[7] != '%' && low[6] != '1' ? 1 : low[7] == '0' && low[8] == '0'; break; }
        case P_pad: if (sides(v, sd)) { s->pt = cap(sd[0]); s->pr = cap(sd[1]); s->pb = cap(sd[2]); s->pl = cap(sd[3]); } break;
        case P_padx: if (sides(v, sd)) { s->pl = cap(sd[0]); s->pr = cap(sd[1]); } break; case P_pady: if (sides(v, sd)) { s->pt = cap(sd[0]); s->pb = cap(sd[1]); } break;
        case P_padl: if (length(v, vw, &px)) s->pl = cap(px); break; case P_padr: if (length(v, vw, &px)) s->pr = cap(px); break; case P_padt: if (length(v, vw, &px)) s->pt = cap(px); break; case P_padb: if (length(v, vw, &px)) s->pb = cap(px); break;
        case P_border: border_one(s, v, 15); break; case P_bt: border_one(s, v, 1); break; case P_br: border_one(s, v, 2); break; case P_bb: border_one(s, v, 4); break; case P_bl: border_one(s, v, 8); break;
        case P_bcolor: if (color(v, &c, &a, &e, s->color)) { if (a > 40) s->bcol = c; else s->bmask = 0; } break;
        case P_bwidth: if (sides(v, sd)) s->bmask = (u8)((s->bmask ? 15 : 0) & ((sd[0] > 0) | (sd[1] > 0) << 1 | (sd[2] > 0) << 2 | (sd[3] > 0) << 3)); break;
        case P_bstyle: if (starts(low, "none")) s->bmask = 0; break;
        case P_dir: s->dircol = (u8)starts(low, "column"); break;
        case P_flow: s->dircol = (u8)starts(low, "column"); for (const char *q = v; *q; q++) if (starts(q, "wrap") && (q == v || q[-1] == ' ')) s->wrap = 1; break;
        case P_wrap: s->wrap = (u8)starts(low, "wrap"); break;
        case P_just: s->just = (u8)(starts(low, "center") ? 'C' : starts(low, "space") ? 'B' : starts(low, "flex-end") || starts(low, "end") || starts(low, "right") ? 'R' : 0); break;
        case P_items: s->center = (u8)starts(low, "center"); break;
        case P_gap: { const char *q = v; if (length(q, vw, &px)) { s->gap = cap(px); q = V; while (ws(*q)) q++; if (*q && length(q, vw, &px)) s->gap = cap(px); } break; }
        case P_cols: s->cols = (u8)columns(v); break;
        case P_flex: s->grow = (u8)(starts(low, "auto") || (low[0] >= '1' && low[0] <= '9')); break; case P_grow: s->grow = (u8)(low[0] >= '1' && low[0] <= '9'); break;
        case P_gcol: { const char *q = v; s->span = 1; if (starts(low, "1/-1") || starts(low, "1 / -1") || starts(low, "span full")) s->span = 12; else { while (*q && !starts(q, "span")) q++; if (*q) { q += 4; while (ws(*q)) q++; int n = 0; while (*q >= '0' && *q <= '9' && n < 99) n = n * 10 + (*q++ - '0'); if (n > 12) n = 12; if (n) s->span = (u8)n; } } break; }
        case P_opacity: s->ownbg = (u8)((low[0] == '0' && (!low[1] || (low[1] == '.' && low[2] == '0' && !low[3]))) || same(low, "0%")); break;
    }
}
static s16 default_gap(int t, const Style *s, const Style *p) {   /* the room browsers leave above and below */
    (void)s; int f = p ? p->font : 16; switch (t) { case T_p: case T_blockquote: case T_figure: case T_dl: case T_pre: return (s16)f; case T_ul: case T_ol: case T_menu: return 14; case T_h1: return 21; case T_h2: return 20; case T_h3: return 18; case T_h4: case T_h5: case T_h6: return 20; case T_table: return 4; } return 0;
}
static void defaults(int i, Style *s, const Style *p) {      /* before the sheets: inherited things, and what the tag means */
    int t = dom_n[i].tag; memset(s, 0, sizeof *s);
    if (p) { s->color = p->color; s->has_color = p->has_color; s->hidden = p->hidden; s->align = p->align; s->bold = p->bold; s->upper = p->upper; s->pre = p->pre; s->nobullet = p->nobullet; s->font = p->font; } else s->font = 16;
    s->bg = s->bg2 = s->fill = 0xFF000000u; s->w = s->h = s->maxw = s->gap = -1; s->mt = s->mb = default_gap(t, s, p); s->span = 1; s->bcol = s->has_color ? s->color : 0;
    s->disp = dom_inline_tag(t) ? CD_INLINE : CD_BLOCK;
    if (t == T_h1) s->font = 32; else if (t == T_h2) s->font = 24; else if (t == T_h3) s->font = 19; else if (t == T_h4 || t == T_h5 || t == T_h6) s->font = 16; else if (t == T_big) s->font = 24; else if (t == T_small) s->font = (s16)(s->font * 5 / 6);
    if (t == T_b || t == T_strong || (t >= T_h1 && t <= T_h6) || t == T_th) s->bold = 1;
    if (t == T_center) s->align = 'C'; if (t == T_pre && s->align == 'C') s->align = 'L';
    if (t == T_select || t == T_textarea) { s->bg = 0xFFFFFF; s->rad = 3; s->color = 0x202020; s->has_color = 1; s->nodeco = 1; }
    if (t == T_button || t == T_input) { u32 va, vb; s->nodeco = 1; s->upper = 0; if (t == T_button || (dom_attr_at(&dom_n[i], "type", &va, &vb) && vb > va + 4 && ((dom_src[va] | 32) == 's' || (dom_src[va] | 32) == 'b') && (dom_src[va + 1] | 32) == 'u')) { s->bg = 0xE4E4E8; s->rad = 4; s->color = 0x202020; s->has_color = 1; } else { s->bg = 0xFFFFFF; s->rad = 3; s->color = 0x202020; s->has_color = 1; } } if (t == T_table) { s->pre = 0; }
    if (t == T_ul || t == T_ol) s->nobullet = 0;
    if (t == T_a) { s->has_color = 0; s->color = 0x1846BE; }
    u32 a, b; if (dom_attr_at(&dom_n[i], "hidden", &a, &b) && !(b > a && dom_src[a] == 'u')) s->disp = CD_NONE;
    if (t == T_dialog && !dom_attr_at(&dom_n[i], "open", &a, &b)) s->disp = CD_NONE;
    if (t == T_head || t == T_title) s->disp = CD_BLOCK;
}
void css_compute(void) {
    static struct { u32 key, ord; int r; } hit[400];
    u32 base_txt = ntxt;                                     /* inline styles' text goes after the sheets' */
    for (int i = 0; i < dom_count; i++) {
        Node *e = &dom_n[i]; Style *s = &dom_s[i]; const Style *p = e->parent >= 0 ? &dom_s[e->parent] : 0;
        if (e->type != DN_ELEM) { if (p) *s = *p; else memset(s, 0, sizeof *s); s->bg = 0xFF000000u; continue; }
        defaults(i, s, p); u32 top = p ? p->vars : 0;
        if (p && (p->disp == CD_NONE)) { s->disp = CD_NONE; s->vars = top; continue; }
        if (e->tag == T_br || e->tag == T_script || e->tag == T_style || e->tag == T_meta || e->tag == T_link || e->tag == T_title) { s->vars = top; continue; }
        /* the rules that may match, by id, class, tag, and the ones for anything */
        int nh = 0;
        for (int b = -3; b < e->ncls; b++) {
            u32 key = b == -3 ? 0 : b == -2 ? e->name : b == -1 ? e->id : dom_cls[e->cls + (u32)b]; if (b > -3 && !key) continue;
            u32 bk = b == -3 ? 0 : key % (BUCKETS - 1) + 1; int dup = 0; for (int q = -2; q < b; q++) { u32 k2 = q == -2 ? e->name : q == -1 ? e->id : dom_cls[e->cls + (u32)q]; if (k2 && b > -3 && k2 % (BUCKETS - 1) + 1 == bk) dup = 1; } if (dup) continue;
            for (s32 r = bucket[bk]; r >= 0; r = rule[r].next) if (nh < 400 && matches(tok + rule[r].tok, i, 0) > 0) { int k = nh++; while (k && (hit[k - 1].key > rule[r].spec || (hit[k - 1].key == rule[r].spec && hit[k - 1].ord > rule[r].order))) { hit[k] = hit[k - 1]; k--; } hit[k].key = rule[r].spec; hit[k].ord = rule[r].order; hit[k].r = r; }
        }
        u32 id0 = ndecl, idn = 0, a, b;
        if (dom_attr_at(e, "style", &a, &b) && b > a) { S = (const char *)dom_src; N = b; idn = read_decls(a, b); }
        /* a custom property's scope is the element: they are stacked, and children start from their parent's top.
         * Children are visited after all of an element's own, so a sibling's leftovers must go first. */
        u32 vt = top;
        for (int imp = 0; imp < 2; imp++) for (int q = 0; q <= nh; q++) {
            const Decl *d = q < nh ? decl + rule[hit[q].r].decl : decl + id0; u32 n = q < nh ? rule[hit[q].r].ndecl : idn;
            for (u32 k = 0; k < n; k++) if (d[k].prop == P_var && d[k].imp == imp && vt < mvars) { vars[vt].name = d[k].name; vars[vt].off = d[k].off; vars[vt].len = d[k].len; vt++; }
        }
        s->vars = vt;
        static char val[1200];
        for (int imp = 0; imp < 2; imp++) for (int pass = 0; pass < 2; pass++) for (int q = 0; q <= nh; q++) {
            const Decl *d = q < nh ? decl + rule[hit[q].r].decl : decl + id0; u32 n = q < nh ? rule[hit[q].r].ndecl : idn;
            for (u32 k = 0; k < n; k++) {
                if (d[k].prop == P_var || d[k].imp != imp) continue; int early = d[k].prop == P_size || d[k].prop == P_font || d[k].prop == P_color; if (early != !pass) continue;
                em_px = s->font > 0 ? s->font : 16;
                const char *v = txt + d[k].off; int hv = 0; for (const char *z = v; *z; z++) if (z[0] == 'v' && z[1] == 'a' && z[2] == 'r' && z[3] == '(') { hv = 1; break; }
                if (hv) { if (expand(v, vt, val, 0, sizeof val, 0) < 0) continue; v = val; }
                apply(i, s, p, d[k].prop, v);
            }
        }
        ndecl = id0; if (idn && vt == top && !s->bimg) ntxt = base_txt; else if (idn) base_txt = ntxt;
        /* what that adds up to */
        s->lvl = (u8)(e->tag == T_li || e->tag == T_body || e->tag == T_html ? 0 : s->font >= 29 ? 2 : s->font >= 19 ? 1 : 0); s->big = s->lvl > 1;
        if (s->bimg) { u32 l = (u32)strlen_(burl); s->bimg = 0; ntxt = base_txt; if (l && ntxt + l + 1 < mtxt) { memcpy(txt + ntxt, burl, l + 1); s->bimg = ntxt + 1; ntxt += l + 1; } base_txt = ntxt; }
        if (s->inlf && (s->disp == CD_FLEX || s->disp == CD_GRID)) s->disp = CD_ITEM;
        if (s->just == 'C' && !s->dircol && (s->disp == CD_FLEX || s->disp == CD_ITEM) && s->align != 'R') s->align = 'C';
        if (s->dircol && s->center && (s->disp == CD_FLEX || s->disp == CD_GRID) && s->align != 'R') s->align = 'C';
        if ((s->zero & 4) || (s->clip && s->abs) || ((s->zero & 3) == 3 && (s->ovh || s->abs)) || ((s->zero & 2) && s->ovh) || (s->ownbg && s->abs)) s->disp = CD_NONE;
        if (e->tag == T_body || e->tag == T_html) { if (s->disp == CD_NONE) s->disp = CD_BLOCK; s->hidden = 0; }   /* pages that show themselves by script */
        if (e->tag == T_summary && s->disp == CD_NONE) s->disp = CD_BLOCK;
        /* text must stay readable on what is really painted behind it */
        if (s->bclip) { if (s->bg < 0xFF000000u) { s->color = s->bg2 < 0xFF000000u ? mix(s->bg, s->bg2, 128) : s->bg; s->has_color = s->spec_col = 1; } s->bg = s->bg2 = 0xFF000000u; s->bimg = 0; }     /* letters filled with it */
        if (s->bimg && s->bg >= 0xFF000000u && (s->bcover || !s->brep)) s->bg = css_luma(s->color) > 140 ? 0x505058 : behind(i);      /* until the picture is there, and mixed into it */
        u32 bb = behind(i), back = s->bg < 0xFF000000u ? s->bg : bb;
        if (s->disp == CD_INLINE || s->disp == CD_ITEM || e->tag == T_button || e->tag == T_input || e->tag == T_select || e->tag == T_textarea) {   /* in a line of text: a coloured shape behind it */
            if (s->bg >= 0xFF000000u && s->bmask == 15 && s->bcol != bb && (e->tag == T_a || e->tag == T_button || s->disp == CD_ITEM)) s->bg = back = mix(s->bcol, bb, 44);    /* only an outline: a light tint of it */
            if ((e->tag == T_input || e->tag == T_select || e->tag == T_textarea) && s->bg >= 0xFF000000u) s->bg = back = bb;      /* a box to type in always shows */
            s->pill = s->bg < 0xFF000000u && (s->bg != bb || e->tag == T_input || e->tag == T_select || e->tag == T_textarea);
        }
        if (s->has_color || e->tag == T_a || back != 0xFFFFFF) {
            int lb = css_luma(back), d = css_luma(s->color) - lb; if (d < 0) d = -d;
            if (d < 60) { s->color = e->tag == T_a ? (lb < 128 ? 0x9CC4FF : 0x1846BE) : lb < 128 ? 0xF0F0F0 : 0x202020; s->has_color = 1; s->spec_col = 1; }
        }
    }
}
