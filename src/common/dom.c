/* Halcyon: modern web pages as a tree - reading them, writing them back simplified for the page
 * view, and Reader view (finding the article in a page). See dom.h. */
#include "dom.h"
#include "text.h"
#define DOM_ARTS 160

const u8 *dom_src; u32 dom_len;
Node *dom_n; Style *dom_s; int dom_count, dom_max; u32 *dom_cls; static u32 ncls, cls_max;
int dom_viewport;

static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int ws(int c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f'; }
u32 dom_hash(const char *s, u32 n) { u32 h = 2166136261u; for (u32 i = 0; i < n; i++) h = (h ^ (u32)lc((u8)s[i])) * 16777619u; return h ? h : 1; }
u32 dom_hash_cs(const char *s, u32 n) { u32 h = 2166136261u; for (u32 i = 0; i < n; i++) h = (h ^ (u8)s[i]) * 16777619u; return h ? h : 1; }
static const char *const tag_name[T_count] = { "",
#define X(n) #n,
    DOM_TAGS(X)
#undef X
};
static u8 tag_slot[512]; static int tags_ready;
int dom_tag(u32 h) {
    static u32 th[T_count];
    if (!tags_ready) {
        for (int i = 1; i < T_count; i++) { th[i] = dom_hash(tag_name[i], (u32)strlen_(tag_name[i])); u32 k = th[i] & 511; while (tag_slot[k]) k = (k + 1) & 511; tag_slot[k] = (u8)i; }
        tags_ready = 1;
    }
    for (u32 k = h & 511; tag_slot[k]; k = (k + 1) & 511) if (th[tag_slot[k]] == h) return tag_slot[k];
    return T_other;
}

/* ---- attributes ---- */
/* the next attribute from *i (before end): its name [na,nb) and value [va,vb) */
static int next_attr(u32 *i, u32 end, u32 *na, u32 *nb, u32 *va, u32 *vb) {
    const u8 *h = dom_src; u32 p = *i;
    while (p < end && (ws(h[p]) || h[p] == '/' || h[p] == '"' || h[p] == '\'')) p++;
    if (p >= end) return 0;
    *na = p; if (h[p] == '=') p++;
    while (p < end && !ws(h[p]) && h[p] != '=' && h[p] != '/') p++;
    *nb = p; *va = *vb = p;
    u32 q = p; while (q < end && ws(h[q])) q++;
    if (q < end && h[q] == '=') {
        q++; while (q < end && ws(h[q])) q++;
        u8 qc = q < end && (h[q] == '"' || h[q] == '\'') ? h[q++] : 0;
        *va = q; while (q < end && (qc ? h[q] != qc : !ws(h[q]))) q++;
        *vb = q; p = q < end && qc ? q + 1 : q;
    }
    *i = p; return 1;
}
int dom_attr_at(const Node *e, const char *name, u32 *a, u32 *b) {
    u32 i = e->a, na, nb, va, vb, nl = (u32)strlen_(name);
    if (e->type != DN_ELEM) return 0;
    while (next_attr(&i, e->b, &na, &nb, &va, &vb)) {
        if (nb - na != nl) continue;
        u32 k = 0; while (k < nl && lc(dom_src[na + k]) == name[k]) k++;
        if (k == nl) { *a = va; *b = vb; return 1; }
    }
    return 0;
}
int dom_attr(const Node *e, const char *name, char *out, int max) {
    u32 a, b; out[0] = 0; if (!dom_attr_at(e, name, &a, &b)) return 0;
    int k = 0; for (; a < b && k < max - 1; a++) {
        if (dom_src[a] == '&' && a + 4 < b && !mem_cmp(dom_src + a, "&amp;", 5)) { out[k++] = '&'; a += 4; continue; }
        out[k++] = (char)dom_src[a];
    }
    out[k] = 0; return 1;
}
static int attr_has(const Node *e, const char *name, const char *word) {   /* its value contains word (any case) */
    u32 a, b; if (!dom_attr_at(e, name, &a, &b)) return 0;
    int n = strlen_(word); if (!n) return 1;
    for (; a + (u32)n <= b; a++) { int k = 0; while (k < n && lc(dom_src[a + (u32)k]) == word[k]) k++; if (k == n) return 1; }
    return 0;
}

/* ---- reading ---- */
static int is_void(int t) { return t == T_area || t == T_base || t == T_br || t == T_col || t == T_embed || t == T_hr || t == T_img || t == T_input || t == T_link || t == T_meta || t == T_param || t == T_source || t == T_track || t == T_wbr || t == T_frame; }
int dom_inline_tag(int t) {
    switch (t) { case T_a: case T_abbr: case T_b: case T_big: case T_button: case T_cite: case T_code: case T_del: case T_em: case T_font: case T_i: case T_ins: case T_kbd: case T_label: case T_mark: case T_q: case T_s:
        case T_samp: case T_small: case T_span: case T_strike: case T_strong: case T_sub: case T_sup: case T_time: case T_tt: case T_u: case T_var: case T_img: case T_br: case T_wbr: case T_input: case T_select: case T_textarea:
        case T_picture: case T_source: case T_map: case T_area: case T_other: case T_iframe: case T_embed: case T_object: case T_audio: case T_video: case T_canvas: case T_svg: case T_math: case T_option: case T_optgroup: return 1; }
    return 0;
}
static int add(int type, int tag, int parent, u32 a, u32 b) {
    if (dom_count >= dom_max) return -1;
    int i = dom_count++; Node *e = &dom_n[i]; memset(e, 0, sizeof *e);
    e->type = (u8)type; e->tag = (u8)tag; e->a = a; e->b = b; e->parent = parent; e->first = e->last = e->next = e->prev = -1;
    if (parent >= 0) { Node *p = &dom_n[parent]; e->prev = p->last; if (p->last >= 0) dom_n[p->last].next = i; else p->first = i; p->last = i; }
    return i;
}
#define MAXDEPTH 160
int dom_parse(const u8 *h, u32 n, u8 *mem, u32 size) {
    dom_src = h; dom_len = n; dom_count = 0; dom_viewport = 0; ncls = 0;
    dom_max = (int)(size / (sizeof(Node) + sizeof(Style) + 16)); if (dom_max < 64) return 0;
    dom_n = (Node *)mem; dom_s = (Style *)(mem + (u32)dom_max * sizeof(Node)); dom_cls = (u32 *)(mem + (u32)dom_max * (sizeof(Node) + sizeof(Style))); cls_max = (u32)dom_max * 4;
    int root = add(DN_ELEM, T_html, -1, 0, 0); dom_n[root].name = dom_hash("html", 4);
    int st[MAXDEPTH], sp = 0, seen_html = 0; st[sp++] = root;
    u32 i = 0;
    while (i < n && dom_count < dom_max - 2) {
        if (h[i] != '<' || i + 1 >= n || !(h[i + 1] == '/' || h[i + 1] == '!' || h[i + 1] == '?' || (lc(h[i + 1]) >= 'a' && lc(h[i + 1]) <= 'z'))) {
            u32 a = i; i++; while (i < n && h[i] != '<') i++;                  /* text */
            Node *l = dom_n[st[sp - 1]].last >= 0 ? &dom_n[dom_n[st[sp - 1]].last] : 0;
            if (l && l->type == DN_TEXT && l->b == a) l->b = i; else add(DN_TEXT, 0, st[sp - 1], a, i);
            continue;
        }
        if (h[i + 1] == '!' || h[i + 1] == '?') {
            if (i + 3 < n && h[i + 2] == '-' && h[i + 3] == '-') { i += 4; while (i + 2 < n && !(h[i] == '-' && h[i + 1] == '-' && h[i + 2] == '>')) i++; i += 3; }
            else { while (i < n && h[i] != '>') i++; i++; }
            continue;
        }
        int close = h[i + 1] == '/'; u32 j = i + 1 + (u32)close, na = j;
        while (j < n && !ws(h[j]) && h[j] != '>' && h[j] != '/') j++;
        u32 name = dom_hash((const char *)h + na, j - na); int tag = dom_tag(name);
        u32 a = j;
        { u8 q = 0, eq = 0; u32 qs = 0, j0 = j;                                  /* to the '>' - not one inside quotes */
          while (j < n) { u8 c = h[j];
              if (q) { if (c == q) q = 0; else if (j - qs > 60000) { j = j0; while (j < n && h[j] != '>') j++; break; } }
              else if (c == '>') break; else if (c == '=') eq = 1; else if ((c == '"' || c == '\'') && eq) { q = c; qs = j; eq = 0; } else if (!ws(c)) eq = 0;
              j++; }
          if (q && j >= n) { j = j0; while (j < n && h[j] != '>') j++; } }
        u32 b = j; int self = b > a && h[b - 1] == '/'; if (self && b > a) b--;
        i = j < n ? j + 1 : n;
        if (close) {
            if (tag == T_body || tag == T_html || tag == T_head) { if (tag == T_head) while (sp > 1) sp--; continue; }
            int k = sp - 1;
            while (k > 0 && dom_n[st[k]].name != name) {
                int t = dom_n[st[k]].tag;                                     /* a stray end tag can't close these from inside */
                if ((t == T_td || t == T_th) && tag != T_table && tag != T_tr && tag != T_tbody && tag != T_thead) { k = 0; break; }
                if (t == T_table && tag != T_table && dom_inline_tag(tag)) { k = 0; break; }
                k--;
            }
            if (k > 0) sp = k;
            else if (tag == T_p) add(DN_ELEM, T_br, st[sp - 1], a, a);
            continue;
        }
        if (tag == T_html || tag == T_head || (tag == T_body && seen_html > 1)) {  /* one of each: keep the first's attributes */
            if (tag == T_html && !dom_n[root].b) { dom_n[root].a = a; dom_n[root].b = b; goto classes_root; }
            if (tag != T_head) continue;
        }
        if (tag == T_body) { seen_html = 2; sp = 1; }
        /* what this start tag closes by itself */
        if (!dom_inline_tag(tag) && tag != T_script && tag != T_style && tag != T_template && tag != T_noscript && tag != T_link && tag != T_meta)
            for (int k = sp - 1; k > 0; k--) { int t = dom_n[st[k]].tag; if (t == T_p) { sp = k; break; } if (!dom_inline_tag(t)) break; if (t == T_button || t == T_object) break; }
        {   int k = sp - 1;
            #define CLOSE_UP(match, stop) do { for (k = sp - 1; k > 0; k--) { int t = dom_n[st[k]].tag; if (match) { sp = k; break; } if (stop) break; } } while (0)
            if (tag == T_li) CLOSE_UP(t == T_li, t == T_ul || t == T_ol || t == T_menu || t == T_table);
            else if (tag == T_dd || tag == T_dt) CLOSE_UP(t == T_dd || t == T_dt, t == T_dl || t == T_table);
            else if (tag == T_option || tag == T_optgroup) CLOSE_UP(t == T_option, t == T_select);
            else if (tag == T_td || tag == T_th) CLOSE_UP(t == T_td || t == T_th, t == T_table || t == T_tr);
            else if (tag == T_tr) CLOSE_UP(t == T_tr, t == T_table);
            else if (tag == T_tbody || tag == T_thead || tag == T_tfoot) CLOSE_UP(t == T_tbody || t == T_thead || t == T_tfoot, t == T_table);
            else if (tag == T_a) CLOSE_UP(t == T_a, t == T_td || t == T_table || t == T_li || t == T_div);
        }
        {
            int e = add(DN_ELEM, tag, st[sp - 1], a, b); if (e < 0) break;
            dom_n[e].name = name;
            if (0) { classes_root: e = root; }
            Node *x = &dom_n[e]; u32 va, vb;
            if (dom_attr_at(x, "id", &va, &vb) && vb > va) x->id = dom_hash_cs((const char *)h + va, vb - va);
            if (dom_attr_at(x, "class", &va, &vb)) {
                x->cls = ncls;
                while (va < vb) { while (va < vb && ws(h[va])) va++; u32 s = va; while (va < vb && !ws(h[va])) va++; if (va > s && x->ncls < 80 && ncls < cls_max) { dom_cls[ncls++] = dom_hash_cs((const char *)h + s, va - s); x->ncls++; } }
            }
            if (e == root) continue;
            if (tag == T_meta && attr_has(x, "name", "viewport") && attr_has(x, "content", "width")) dom_viewport = 1;
            if (tag == T_script || tag == T_style || tag == T_textarea || tag == T_title || tag == T_noscript || tag == T_template || tag == T_svg || tag == T_math || tag == T_iframe) {
                u32 s = i, tl = 0; const char *tn = tag_name[tag]; while (tn[tl]) tl++;     /* raw: to its own end tag */
                int depth = 1; if (self && (tag == T_svg || tag == T_math)) continue;
                while (i < n) {
                    if (h[i] == '<' && i + 1 < n) {
                        if (h[i + 1] == '/' && i + 2 + tl <= n) { u32 k = 0; while (k < tl && lc(h[i + 2 + k]) == tn[k]) k++; if (k == tl && !--depth) break; }
                        else if (tag == T_template || tag == T_svg) { u32 k = 0; while (k < tl && i + 1 + k < n && lc(h[i + 1 + k]) == tn[k]) k++; if (k == tl) depth++; }
                    }
                    i++;
                }
                if (i >= n && (tag == T_noscript || tag == T_template || tag == T_svg || tag == T_math || tag == T_title || tag == T_textarea || tag == T_iframe)) i = s;   /* never closed: carry on inside */
                else { if (i > s) add(DN_TEXT, 0, e, s, i); while (i < n && h[i] != '>') i++; i++; }
                continue;
            }
            if (is_void(tag) || (self && tag == T_other)) continue;
            if (sp < MAXDEPTH) st[sp++] = e;
        }
    }
    return 1;
}

/* ---- writing ---- */
static char *O; static u32 on, omax;
static void put(const char *s) { while (*s && on + 1 < omax) O[on++] = *s++; }
static void putc_(char c) { if (on + 1 < omax) O[on++] = c; }
static void putn(int v) { char t[12]; itoa_(v, t); put(t); }
static void put6(u32 v) { for (int s = 20; s >= 0; s -= 4) putc_("0123456789ABCDEF"[(v >> s) & 15]); }
static void raw(u32 a, u32 b) { for (; a < b && on + 1 < omax; a++) O[on++] = (char)dom_src[a]; }
static int blank(const Node *t) { for (u32 i = t->a; i < t->b; i++) { if (!ws(dom_src[i])) { if (t->b - i >= 6 && !mem_cmp(dom_src + i, "&nbsp;", 6)) { i += 5; continue; } return 0; } } return 1; }

/* the best file for a picture: srcset's smallest one that is wide enough, or the lazy-loading attributes */
DomArt dom_art[DOM_ARTS]; int dom_narts; u8 *dom_art_mem; u32 dom_art_max, dom_art_used;
void dom_art_begin(u8 *mem, u32 size) { dom_art_mem = mem; dom_art_max = mem ? size : 0; dom_art_used = 0; dom_narts = 0; }
static u32 art_sum(const u8 *p, u32 n) { u32 h = 2166136261u; for (u32 i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u; return h; }
static void art_name(int n, char *out) { char t[8]; const char *p = "halcyon:pic-"; int k = 0; while (*p) out[k++] = *p++; itoa_(n, t); for (int q = 0; t[q]; q++) out[k++] = t[q]; out[k] = 0; }
/* keeps the text a..b of the page (and for a drawing: what goes before it, and a part from elsewhere in the page); its number, 0: no room */
static int art_keep(u32 a, u32 b, const char *head, u32 color, const char *want) {
    u32 at = dom_art_used, o = at; if (!dom_art_mem || dom_narts >= DOM_ARTS) return 0;
    #define AP(c_) do { if (o + 1 >= dom_art_max) return 0; dom_art_mem[o++] = (u8)(c_); } while (0)
    if (head) while (*head) AP(*head++);
    for (; a < b; a++) AP(dom_src[a]);
    if (want && want[0]) for (int i = 0; i < dom_count; i++) {                      /* <use href="#want">: that part of another drawing */
        const Node *e = &dom_n[i]; if (e->tag != T_svg || e->type != DN_ELEM || e->first < 0) continue; const Node *t = &dom_n[e->first]; int n = strlen_(want), done = 0;
        for (u32 k = t->a; k + (u32)n + 6 < t->b && !done; k++) {
            if (dom_src[k] != ' ' || mem_cmp(dom_src + k + 1, "id=", 3)) continue; u32 q = k + 4; u8 qc = dom_src[q]; if (qc == '"' || qc == '\'') q++; else qc = 0;
            if (mem_cmp(dom_src + q, want, n) || !(qc ? dom_src[q + (u32)n] == qc : dom_src[q + (u32)n] == ' ' || dom_src[q + (u32)n] == '>')) continue;
            u32 s = k; while (s > t->a && dom_src[s] != '<') s--; u32 tl = 0; while (s + 1 + tl < t->b && lc(dom_src[s + 1 + tl]) >= 'a' && lc(dom_src[s + 1 + tl]) <= 'z') tl++; if (!tl) break;
            u32 z = k; while (z < t->b && dom_src[z] != '>') z++; int depth = 1; if (z > s && dom_src[z - 1] == '/') { depth = 0; z++; }
            while (depth && ++z < t->b) if (dom_src[z] == '<') { int cl = z + 1 < t->b && dom_src[z + 1] == '/'; if (z + 1 + (u32)cl + tl < t->b && !mem_cmp(dom_src + z + 1 + cl, dom_src + s + 1, (int)tl)) { if (cl) { depth--; } else depth++; } }
            if (depth) break; while (z < t->b && dom_src[z] != '>' && dom_src[z - 1] != '>') z++; if (z < t->b && dom_src[z] == '>') z++;
            for (const char *p = "<defs>"; *p; p++) AP(*p); for (u32 y = s; y < z; y++) AP(dom_src[y]); for (const char *p = "</defs>"; *p; p++) AP(*p); done = 1;
        }
        if (done) break;
    }
    if (head) for (const char *p = "</svg>"; *p; p++) AP(*p);
    u32 sum = art_sum(dom_art_mem + at, o - at); for (int i = 0; i < dom_narts; i++) if (dom_art[i].len == o - at && dom_art[i].sum == sum && dom_art[i].color == color) return i + 1;
    DomArt *d = &dom_art[dom_narts++]; d->off = at; d->len = o - at; d->sum = sum; d->color = color; dom_art_used = o; return dom_narts;
}
/* what was kept, as a picture file (data: addresses undone); 0: it's gone */
u32 dom_art_open(int n, u8 *out, u32 max) {
    if (n < 1 || n > dom_narts || !dom_art_mem) return 0; const DomArt *d = &dom_art[n - 1]; const u8 *p = dom_art_mem + d->off, *e = p + d->len; if (d->off + d->len > dom_art_max || art_sum(p, d->len) != d->sum) return 0;
    u32 o = 0; if (d->len < 12 || mem_cmp(p, "data:", 5)) { while (p < e && o < max) out[o++] = *p++; return o; }
    int b64 = 0; while (p < e && *p != ',') { if (*p == ';' && p + 7 <= e && !mem_cmp(p + 1, "base64", 6)) b64 = 1; p++; } p++;
    u32 v = 0; int bits = 0;
    while (p < e && o < max) {
        int c = *p++; if (c == '%' && p + 1 < e) { int h = 0; for (int k = 0; k < 2; k++) { int x = p[k]; h = h * 16 + (x >= '0' && x <= '9' ? x - '0' : (lc(x) >= 'a' && lc(x) <= 'f') ? lc(x) - 'a' + 10 : 0); } c = h; p += 2; } else if (c == '&' && p + 5 <= e && !mem_cmp(p, "quot;", 5)) { c = '"'; p += 5; } else if (c == '&' && p + 4 <= e && !mem_cmp(p, "amp;", 4)) p += 4; else if (c == '&' && p + 3 <= e && (!mem_cmp(p, "lt;", 3) || !mem_cmp(p, "gt;", 3))) { c = *p == 'l' ? '<' : '>'; p += 3; } else if (c == '&' && p + 4 <= e && !mem_cmp(p, "#39;", 4)) { c = '\''; p += 4; }
        if (!b64) { out[o++] = (u8)c; continue; }
        int x = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1; if (x < 0) continue;
        v = v << 6 | (u32)x; bits += 6; if (bits >= 8) { bits -= 8; out[o++] = (u8)(v >> bits); }
    }
    return o;
}
static int usable_pic(const char *s) {
    if (!mem_cmp(s, "halcyon:", 8)) return 1;
    if (!s[0] || !mem_cmp(s, "data:", 5) || !mem_cmp(s, "blob:", 5)) return 0;
    int n = 0; while (s[n] && s[n] != '?') n++;
    if (n > 5 && !mem_cmp(s + n - 5, ".avif", 5)) return 0;
    return 1;
}
static int from_srcset(const Node *e, const char *attr, char *out, int max) {
    u32 a, b; if (!dom_attr_at(e, attr, &a, &b)) return 0;
    int best = 0; char u[512];
    while (a < b) {
        while (a < b && (ws(dom_src[a]) || dom_src[a] == ',')) a++;
        int k = 0; u32 s = a; while (a < b && !ws(dom_src[a])) a++;
        u32 e2 = a; int ended = 0; if (e2 > s && dom_src[e2 - 1] == ',') { e2--; ended = 1; }
        for (; s < e2 && k < 511; s++) { if (dom_src[s] == '&' && s + 4 < e2 && !mem_cmp(dom_src + s, "&amp;", 5)) { u[k++] = '&'; s += 4; } else u[k++] = (char)dom_src[s]; }
        u[k] = 0; int w = 0; if (!ended) { while (a < b && ws(dom_src[a])) a++; while (a < b && dom_src[a] >= '0' && dom_src[a] <= '9') { if (w < 100000) w = w * 10 + dom_src[a] - '0'; a++; } if (a < b && dom_src[a] == 'x') w *= 400; while (a < b && dom_src[a] != ',') a++; }
        if (!w) w = 400;
        if (!usable_pic(u) || k >= max || k >= 511) continue;
        if (!best || (best < 320 && w > best) || (w >= 320 && w < best)) { best = w; for (int q = 0; q <= k; q++) out[q] = u[q]; }
    }
    return best;
}
static int pic_src(const Node *e, char *out, int max) {
    static const char *const lazy[] = { "data-src", "data-lazy-src", "data-original", "data-lazy", "data-url", 0 };
    if (from_srcset(e, "srcset", out, max) || from_srcset(e, "data-srcset", out, max)) return 1;
    for (int i = 0; lazy[i]; i++) if (dom_attr(e, lazy[i], out, max) && usable_pic(out)) return 1;
    if (dom_attr(e, "src", out, max) && usable_pic(out)) return 1;
    { u32 a, b; if (dom_attr_at(e, "src", &a, &b) && b > a + 180 && b - a < 300000 && !mem_cmp(dom_src + a, "data:image/", 11)) { int n = art_keep(a, b, 0, 0, 0); if (n) { art_name(n, out); return 1; } } }
    if (e->parent >= 0 && dom_n[e->parent].tag == T_picture)
        for (int k = dom_n[e->parent].first; k >= 0; k = dom_n[k].next)
            if (dom_n[k].tag == T_source && !attr_has(&dom_n[k], "type", "avif") && (from_srcset(&dom_n[k], "srcset", out, max) || from_srcset(&dom_n[k], "data-srcset", out, max))) return 1;
    out[0] = 0; return 0;
}
static void put_attr(const char *name, const char *v) {
    putc_(' '); put(name); put("=\""); for (; *v; v++) { if (*v == '"') put("%22"); else if (*v == '&') put("&amp;"); else putc_(*v); } putc_('"');
}
static int num_attr(const Node *e, const char *name) { char t[8]; if (!dom_attr(e, name, t, sizeof t)) return 0; int v = 0, k = 0; while (t[k] >= '0' && t[k] <= '9') v = v * 10 + t[k++] - '0'; return t[k] == '%' ? 0 : v; }
static u32 bg_of(int i) { for (; i >= 0; i = dom_n[i].parent) if (dom_s[i].bg < 0xFF000000u && (dom_s[i].disp != CD_INLINE || dom_s[i].pill || !dom_n[i].parent)) return dom_s[i].bg; return 0xFFFFFF; }
static int sc(int px) { int v = px * 5 / 8; return v > 0 ? v : 1; }      /* the page's pixels to ours */
static void put_img_end(const Node *e, const Style *s, int w, int h) {
    if (w > 0) { put(" width="); putn(sc(w)); } if (h > 0) { put(" height="); putn(sc(h)); }
    if (s) { if (s->rad) { put(" rad="); putn(sc(s->rad) > 60 ? 60 : sc(s->rad)); } u32 bg = e->parent >= 0 ? bg_of(e->parent) : 0xFFFFFF; if (s->bg < 0xFF000000u && !s->bimg) bg = s->bg; if (bg != 0xFFFFFF) { put(" bk=\""); put6(bg); putc_('"'); } }
}
static void put_img(const Node *e, const Style *s) {
    static char u[512]; if (!pic_src(e, u, sizeof u)) return;
    int w = num_attr(e, "width"), h = num_attr(e, "height");
    if ((w && w <= 2) || (h && h <= 2)) return;                                /* counting pixels */
    if (s) { int sw = s->w > 2 && s->w < 480 ? s->w : 0, sh = s->h > 2 && s->h < 1000 ? s->h : 0; if (sw && sh) { w = sw; h = sh; } else if (sw) { h = w ? h * sw / w : 0; w = sw; } else if (sh) { w = h ? w * sh / h : 0; h = sh; } if (s->maxw > 2 && w > s->maxw) { h = h * s->maxw / w; w = s->maxw; } }
    if (s) for (int k = 0, p = e->parent; p >= 0 && k < 4 && dom_n[p].tlen < 3; k++, p = dom_n[p].parent) {      /* no wider than the little box it is alone in */
        int m = dom_s[p].w > 8 ? dom_s[p].w : 0; if (dom_s[p].maxw > 8 && (!m || dom_s[p].maxw < m)) m = dom_s[p].maxw; if (m && m < 300 && (!w || w > m)) { h = w && h ? h * m / w : 0; w = m; }
    }
    put("<img"); put_attr("src", u); put_img_end(e, s, w, h);
    char t[80]; if (dom_attr(e, "alt", t, sizeof t) && t[0]) put_attr("alt", t);
    if (s && s->fl && w && w <= 240) put(s->fl == 1 ? " align=left" : " align=right");
    putc_('>');
}
/* a drawing in the page: kept in the store, and written as a picture */
static int svg_size(const Node *e, const Style *s, int *w, int *h) {
    char t[48]; int *o[2] = { w, h }; static const char *const an[] = { "width", "height" }; *w = *h = 0;
    for (int k = 0; k < 2; k++) if (dom_attr(e, an[k], t, sizeof t)) { int v = 0, q = 0, f = 0; while (t[q] >= '0' && t[q] <= '9') { if (v < 10000) v = v * 10 + t[q] - '0'; q++; } if (t[q] == '.') { q++; if (t[q] >= '0' && t[q] <= '9') f = t[q] - '0'; while (t[q] >= '0' && t[q] <= '9') q++; } if (t[q] == 'e' && t[q + 1] == 'm') v = (v * 10 + f) * s->font / 10; else if (t[q] == 'r') v = (v * 10 + f) * 16 / 10; else if (t[q] == '%') v = 0; *o[k] = v; }
    if (s->w > 0) *w = s->w; if (s->h > 0) *h = s->h;
    int vw = 0, vh = 0; if (dom_attr(e, "viewbox", t, sizeof t)) { int v[4] = { 0, 0, 0, 0 }, n = 0, q = 0; while (t[q] && n < 4) { while (t[q] && !((t[q] >= '0' && t[q] <= '9') || t[q] == '-' || t[q] == '.')) q++; if (!t[q]) break; int neg = t[q] == '-'; if (neg) q++; while (t[q] >= '0' && t[q] <= '9') { if (v[n] < 100000) v[n] = v[n] * 10 + t[q] - '0'; q++; } if (t[q] == '.') { q++; while (t[q] >= '0' && t[q] <= '9') q++; } if (neg) v[n] = -v[n]; n++; } vw = v[2]; vh = v[3]; }
    if (vw > 0 && vh > 0) { if (*w && !*h) *h = *w * vh / vw; else if (*h && !*w) *w = *h * vw / vh; else if (!*w) { *w = vw; *h = vh; } }
    if (!*w) *w = *h ? *h : 24; if (!*h) *h = *w;
    if (*w > 480) { *h = *h * 480 / *w; *w = 480; } return *w > 2 && *h > 2 && *h < 2000;
}
static void put_svg(int i) {
    const Node *e = &dom_n[i]; const Style *s = &dom_s[i]; int w, h; if (e->first < 0 || dom_n[e->first].b - dom_n[e->first].a < 8 || !svg_size(e, s, &w, &h)) return;
    static char head[700], want[80]; int k = 0; const Node *t = &dom_n[e->first]; want[0] = 0;
    #define H(s_) do { for (const char *q_ = (s_); *q_ && k < 690; q_++) head[k++] = *q_; } while (0)
    H("<svg "); for (u32 q = e->a; q < e->b && k < 600; q++) if (dom_src[q] != '/' || q + 1 < e->b) head[k++] = (char)dom_src[q];
    if (k >= 600) { char v[60]; k = 5; if (dom_attr(e, "viewbox", v, sizeof v)) { H("viewBox=\""); H(v); H("\""); } if (dom_attr(e, "fill", v, sizeof v)) { H(" fill=\""); H(v); H("\""); } if (dom_attr(e, "stroke", v, sizeof v)) { H(" stroke=\""); H(v); H("\""); } }
    if (s->fill == 0xFE000000u) H(" style=\"fill:none\""); else if (s->fill < 0xFE000000u) { H(" style=\"fill:#"); for (int z = 20; z >= 0; z -= 4) head[k++] = "0123456789ABCDEF"[(s->fill >> z) & 15]; H("\""); }
    H(">"); head[k] = 0;
    for (u32 q = t->a; q + 12 < t->b; q++) if (dom_src[q] == '<' && !mem_cmp(dom_src + q, "<use", 4)) { while (q < t->b && dom_src[q] != '>' && dom_src[q] != '#') q++; if (q < t->b && dom_src[q] == '#') { int z = 0; q++; while (q < t->b && dom_src[q] != '"' && dom_src[q] != '\'' && dom_src[q] != '>' && z < 79) want[z++] = (char)dom_src[q++]; want[z] = 0; } break; }
    int n = art_keep(t->a, t->b, head, s->color, want); if (!n) return;
    char u[24]; art_name(n, u); put("<img"); put_attr("src", u); put_img_end(e, s, w, h); char al[40]; if (dom_attr(e, "aria-label", al, sizeof al) && al[0]) put_attr("alt", al); putc_('>');
}
/* an empty box with a picture behind it: the picture */
static void put_back(int i) {
    const Style *s = &dom_s[i]; put("<img"); put_attr("src", css_text(s->bimg - 1)); int w = s->w > 2 ? s->w : 0, h = s->h > 2 ? s->h : s->minh > 2 ? s->minh : 0; if (w > 480) { h = h * 480 / w; w = 480; } if (h > 320) h = 320; if (!w) h = 0; put_img_end(&dom_n[i], s, w, h); putc_('>');
}
/* what a link or button with no text is for: its label */
static int has_pic(int i) { for (int k = dom_n[i].first; k >= 0; k = dom_n[k].next) { static char u[512]; if (dom_n[k].flags & DF_HIDE) continue; if (dom_n[k].flags & DF_BACK) return 1; if (dom_n[k].type == DN_ELEM && dom_n[k].tag == T_svg) { int w, h; if (dom_n[k].first >= 0 && dom_art_mem && svg_size(&dom_n[k], &dom_s[k], &w, &h)) return 1; continue; } if (dom_n[k].tag == T_img && pic_src(&dom_n[k], u, sizeof u)) return 1; if (dom_n[k].type == DN_ELEM && has_pic(k)) return 1; } return 0; }
static void put_label(int i) {
    char t[48]; const Node *e = &dom_n[i];
    if (e->tlen || has_pic(i)) return;
    if ((dom_attr(e, "aria-label", t, sizeof t) && t[0]) || (dom_attr(e, "title", t, sizeof t) && t[0])) put(t); else if (e->tag == T_button) put("Go");
}
/* the style, short, in one attribute for html.c: C colour, G background, A alignment, b bold, s size,
 * N no bullet, U capitals, M and m the room above and below, P a shape behind words in a line (colour and corners), D links
 * without a line; and the box: E border colour, K its sides, l r t d space inside, q round corners, g/h a second colour (down,
 * across), x width, z centred */
static void put_style(int i, int block) {
    const Node *e = &dom_n[i]; const Style *s = &dom_s[i], *p = e->parent >= 0 ? &dom_s[e->parent] : 0; u32 on0 = on;
    put(" hs=\""); u32 on1 = on;
    if (e->tag == T_body) { u32 bg = s->bg < 0xFF000000u ? s->bg : p ? p->bg : 0xFFFFFF; if (bg < 0xFF000000u) { putc_('G'); put6(bg); } if (s->has_color) { putc_('C'); put6(s->color); } }
    else {
        if (s->has_color && (!p || !p->has_color || p->color != s->color || (e->tag == T_a && s->spec_col))) { putc_('C'); put6(s->color); }
        int natb = e->tag == T_b || e->tag == T_strong || (e->tag >= T_h1 && e->tag <= T_h6) || e->tag == T_th;
        if (p && s->bold && !p->bold && !natb) put("b1"); if ((e->tag == T_h1 || e->tag == T_h2) && !s->bold) put("b0");
        int natl = e->tag == T_h1 || e->tag == T_h2 ? 2 : 0; if (natl ? s->lvl != 2 : p && s->lvl != p->lvl) { putc_('s'); putn(s->lvl); }
        if (s->upper && (!p || !p->upper)) put("U1"); else if (!s->upper && p && p->upper) put("U0");
        u32 back = e->parent >= 0 ? bg_of(e->parent) : 0xFFFFFF; int rad = s->rad ? sc(s->rad) : 0;
        if (e->tag == T_a && s->nodeco) put("D1");
        if (!block) { if (s->bg < 0xFF000000u && (s->bg != back || s->pill) && s->disp != CD_NONE && !s->bimg) { putc_('P'); put6(s->bg); putc_("0123456789ABCDEF"[rad > 15 ? 15 : rad]); } }
        else {
            if (s->align && (!p || p->align != s->align)) { putc_('A'); putc_((char)s->align); }
            int cell = e->parent >= 0 && (dom_n[e->parent].flags & DF_ROW), pic = s->bimg && (s->bcover || !s->brep) && !s->bcon && e->tlen;
            int g = s->bg < 0xFF000000u && (s->bg != back || s->bg2 < 0xFF000000u), k = s->bmask && s->bcol != back ? s->bmask : 0; u32 ec = s->bcol;
            if (s->shadow && !k && s->disp != CD_INLINE) { k = 15; ec = 0; for (int z = 0; z < 24; z += 8) ec |= (((back >> z) & 255) * 13 / 16 + (css_luma(back) < 60 ? 40 : 0)) << z; }
            if (g || pic) { putc_('G'); put6(s->bg < 0xFF000000u ? s->bg : back); } if (g && s->bg2 < 0xFF000000u && !pic) { putc_(s->across ? 'h' : 'g'); put6(s->bg2); }
            if (k) { putc_('E'); put6(ec); putc_('K'); putn(k); }
            #define PAD(c_, v_, m_) do { int q_ = (v_) / 2; if (q_ > (m_)) q_ = (m_); if (q_ > 0) { putc_(c_); putn(q_); } } while (0)
            int mt = s->mt > 0 ? s->mt : 0, mb = s->mb > 0 ? s->mb : 0;
            if (g || k || pic) {
                PAD('l', s->pl, 12); PAD('r', s->pr, 12); PAD('t', s->pt, 24); PAD('d', s->pb, 24); if (rad) { putc_('q'); putn(rad > 40 ? 40 : rad); }
                int w = s->w > 0 ? s->w : s->maxw > 0 ? s->maxw : 0; if (w >= 160 && w < 640 && !cell) { putc_('x'); putn(sc(w + (s->w > 0 ? 0 : 0))); if (s->autom == 3 || (p && p->align == 'C')) put("z1"); }
            } else { mt += s->pt > 0 ? s->pt : 0; mb += s->pb > 0 ? s->pb : 0; }
            if (cell) mt = mb = 0; else if (p && p->gap > 0 && !(dom_n[e->parent].flags & (DF_ROW | DF_LINK)) && (p->disp == CD_FLEX || p->disp == CD_GRID)) mt += p->gap;      /* one under another: the gap */
            #define GAP(c_, v_) do { int q_ = (v_) / 2; if (q_ > 24) q_ = 24; if (q_ > 0 || natural) { putc_(c_); putn(q_); } } while (0)
            int natural = e->tag == T_p || (e->tag >= T_h1 && e->tag <= T_h6); GAP('M', mt); GAP('m', mb);
            if (pic) { putc_('"'); put_attr("bkp", css_text(s->bimg - 1)); put(" bkd="); putn(s->bdark); put(" hs2=\""); }
        }
        if (e->tag == T_ul || e->tag == T_ol || e->tag == T_li || e->tag == T_menu) if (s->nobullet) put("N1");
    }
    if (on == on1) on = on0; else putc_('"');
}
static void copy_attrs(const Node *e, const char *const *names) {
    u32 i = e->a, na, nb, va, vb;
    while (next_attr(&i, e->b, &na, &nb, &va, &vb))
        for (int k = 0; names[k]; k++) {
            u32 l = 0; while (names[k][l] && na + l < nb && lc(dom_src[na + l]) == names[k][l]) l++;
            if (names[k][l] || na + l != nb) continue;
            u8 qc = va > 0 && dom_src[va - 1] == '\'' ? '\'' : '"';
            putc_(' '); put(names[k]); if (vb > va) { putc_('='); putc_((char)qc); raw(va, vb); putc_((char)qc); }
        }
}
/* how each element is written: as which tag (0: only its contents) */
static const char *out_tag(int i, int *block) {
    const Node *e = &dom_n[i]; int t = e->tag, d = dom_s[i].disp, inl = (e->flags & DF_INL) || d == CD_INLINE || d == CD_ITEM;
    *block = !inl;
    switch (t) {
        case T_html: return 0; case T_tbody: case T_thead: case T_tfoot: case T_colgroup: case T_picture: case T_map: *block = 0; return 0;
        case T_body: *block = 1; return "body"; case T_head: *block = 0; return 0; case T_title: *block = 0; return "title";
        case T_a: case T_b: case T_strong: case T_br: case T_input: case T_select: case T_option: case T_optgroup: case T_textarea: case T_button: case T_iframe: case T_object: case T_embed: case T_param: *block = 0; return tag_name[t];
        case T_table: case T_tr: case T_td: case T_th: case T_pre: case T_hr: case T_form: *block = t == T_form && !inl; return tag_name[t];
        case T_ul: case T_ol: case T_menu: case T_dir: case T_dl: case T_blockquote: *block = 0; return inl ? "span" : tag_name[t];
        case T_li: *block = 0; return inl ? "span" : dom_s[i].nobullet ? "div" : "li";
        case T_dd: return inl ? "span" : "div";
        case T_p: return inl ? "span" : "p";
        case T_h1: case T_h2: case T_h3: case T_h4: case T_h5: case T_h6: return inl ? "span" : tag_name[t];
        case T_i: case T_em: case T_small: case T_u: return "span";
        case T_caption: case T_legend: return "div";
    }
    return inl ? "span" : "div";
}
static const char *const keep[] = { "href", "id", "name", "onclick", "colspan", "align", "valign", "bgcolor", "border", "cellpadding", "cellspacing", "width", "action", "method", "type", "value", "placeholder", "aria-label", "checked", "selected",
    "onchange", "onload", "color", "size", "background", "text", "link", "src", "data", "classid", "hj", 0 };
static const char *const keep_few[] = { "id", "name", 0 };
/* Work out which parts sit side by side, and how much text everything holds. Children always come
 * after their parents, so walking backwards adds up. */
static void measure_tree(void) {
    for (int i = dom_count - 1; i >= 0; i--) {
        Node *e = &dom_n[i]; if (e->flags & DF_HIDE) continue;
        if (e->type == DN_TEXT) { u32 n = 0; int sp = 1; for (u32 k = e->a; k < e->b && n < 100000; k++) { u8 c = dom_src[k]; if (ws(c)) { if (!sp) n++; sp = 1; } else if ((c & 0xC0) != 0x80) { n++; sp = 0; } } if (n == 1 && blank(e)) n = 0; e->tlen = n; }
        if (e->tag == T_title) { e->tlen = 0; continue; }
        if (e->type == DN_ELEM && dom_s[i].disp != CD_INLINE && dom_s[i].disp != CD_ITEM && e->tag != T_td && e->tag != T_button && e->tag != T_svg) e->flags |= DF_BLOCKS;
        if (e->parent >= 0) { Node *p = &dom_n[e->parent]; p->tlen += e->tlen; if (e->flags & DF_BLOCKS) p->flags |= DF_BLOCKS; }
    }
}
static int shown(int k) { const Node *e = &dom_n[k]; if (e->flags & (DF_HIDE | DF_DROP)) return 0; if (e->flags & DF_BACK) return 1; if (e->type == DN_ELEM && e->tag == T_svg) return dom_art_mem != 0 && e->first >= 0; if (e->type == DN_TEXT) return e->tlen > 0; if (e->tag == T_input || e->tag == T_select || e->tag == T_textarea) return 1; if (e->tag == T_br || e->tag == T_wbr) return 0; return e->tlen > 0 || has_pic(k) || e->tag == T_img || e->first >= 0; }
static int small_kid(int k, int depth) {                    /* a short, one-line thing: a menu entry, a label, a button */
    const Node *e = &dom_n[k]; if (e->type == DN_TEXT) return e->tlen <= 28;
    if (e->tlen > 28 || e->tag == T_table || e->tag == T_form || e->tag == T_pre || (e->tag >= T_h1 && e->tag <= T_h3)) return 0;
    if (e->tag == T_svg) { int w, h; return svg_size(e, &dom_s[k], &w, &h) && w <= 64; } if (e->flags & DF_BACK) return 0;
    if (e->tag == T_img) return dom_s[k].w > 0 && dom_s[k].w <= 40;
    int blocks = 0; for (int c = e->first; c >= 0; c = dom_n[c].next) { if (!shown(c)) continue; if (depth > 6 || !small_kid(c, depth + 1)) return 0; blocks += (dom_n[c].flags & DF_BLOCKS) != 0; }
    return blocks <= 1;
}
static void make_inline(int k) { dom_n[k].flags |= DF_INL; for (int c = dom_n[k].first; c >= 0; c = dom_n[c].next) make_inline(c); }
static u32 words_in(int i, int depth) { u32 n = dom_n[i].tlen; if (depth < 6) for (int k = dom_n[i].first; k >= 0; k = dom_n[k].next) if (dom_n[k].type == DN_ELEM && dom_n[k].tlen) n -= dom_n[k].tag == T_svg ? dom_n[k].tlen : dom_n[k].tlen - words_in(k, depth + 1); return n; }      /* without the insides of drawings */
static void tame_text(void) {                               /* long text stays small, however big the page wants it; so do links that are only a mark */
    for (int i = 0; i < dom_count; i++) {
        Node *e = &dom_n[i]; Style *s = &dom_s[i]; if (e->type != DN_ELEM) { s->zero = 0; continue; } s->zero = 0;
        if (s->lvl && e->tlen > 70) { u32 n = words_in(i, 0); if (s->lvl == 2 && n > 70) s->lvl = 1; if (n > 220) s->lvl = 0; }
        if (e->parent >= 0 && s->font <= dom_s[e->parent].font && s->lvl > dom_s[e->parent].lvl && dom_n[e->parent].tag != T_body) s->lvl = dom_s[e->parent].lvl;
        if (s->pill && e->tag != T_select && e->tag != T_textarea && (e->tlen > 48 || (e->flags & DF_BLOCKS && s->disp == CD_INLINE) || (e->tag != T_button && e->tag != T_input && e->tag != T_select && e->tag != T_textarea && !e->tlen))) {     /* too much for a shape in a line: a box, or just its colour */
            s->pill = 0; if (s->disp == CD_ITEM && e->tlen && e->tag != T_button) s->disp = CD_BLOCK; else if (e->tag != T_button || e->tlen > 48) { u32 back = e->parent >= 0 ? bg_of(e->parent) : 0xFFFFFF; int d = css_luma(s->color) - css_luma(back); if (d < 60 && d > -60) { s->color = css_luma(back) < 128 ? 0xF0F0F0 : 0x202020; s->has_color = 1; s->spec_col = 1; } s->bg = 0xFF000000u; }
        }
        if (s->bimg && !e->tlen && s->bcon + (s->brep && !s->bcover && !s->bcon) < 2 && !(e->flags & DF_HIDE) && e->tag != T_body && e->tag != T_html && (s->bcover || s->bcon || (s->w >= 60 && (s->h >= 40 || s->minh >= 40)) ) && !has_pic(i)) e->flags |= DF_BACK;
        if (e->tag == T_a && e->tlen == 1 && e->first >= 0 && e->first == e->last && dom_n[e->first].type == DN_TEXT) { u32 k = dom_n[e->first].a; while (ws(dom_src[k])) k++; if (dom_src[k] == '#' || (dom_src[k] == 0xC2 && (dom_src[k + 1] == 0xB6 || dom_src[k + 1] == 0xA7))) e->flags |= DF_HIDE; }
    }
    for (int i = 1; i < dom_count; i++) if (dom_n[dom_n[i].parent].flags & DF_HIDE) dom_n[i].flags |= DF_HIDE;
}
static void plan_rows(void) {
    for (int i = 0; i < dom_count; i++) {
        Node *e = &dom_n[i]; Style *s = &dom_s[i];
        if (e->type != DN_ELEM || (e->flags & (DF_HIDE | DF_INL)) || (s->disp != CD_FLEX && s->disp != CD_GRID)) continue;
        int n = 0, small = 1, tot = 0; for (int k = e->first; k >= 0; k = dom_n[k].next) if (shown(k)) { n++; tot += (int)dom_n[k].tlen; if (small && !small_kid(k, 0)) small = 0; }
        if (n < 2 || (s->disp == CD_FLEX && s->dircol) || (s->disp == CD_GRID && s->cols < 2 && !small)) continue;
        if (s->disp == CD_GRID && s->cols < 2) continue;
        int spread = s->just == 'B' && n == 2 && tot < 44;
        if (small && !spread && n <= 60) { for (int k = e->first; k >= 0; k = dom_n[k].next) make_inline(k); if (s->just == 'C') s->align = 'C'; e->flags |= DF_LINK; continue; }
        int deep = 0, bad = 0; for (int p = e->parent; p >= 0; p = dom_n[p].parent) { if (dom_n[p].flags & DF_ROW) deep++; if (dom_n[p].tag == T_a || dom_n[p].tag == T_table) bad = 1; }
        if (deep < 3 && !bad && e->tag != T_a && e->tag != T_button && e->tag != T_table && e->tag != T_tr && e->tag != T_ul && e->tag != T_ol) e->flags |= DF_ROW;
        else if (deep < 3 && !bad && (e->tag == T_ul || e->tag == T_ol)) { e->flags |= DF_ROW; for (int k = e->first; k >= 0; k = dom_n[k].next) dom_s[k].nobullet = 1; }
    }
}
static void enter(int i, int *closes) {                     /* writes the start; closes: what to write at the end (bits) */
    const Node *e = &dom_n[i]; const Style *s = &dom_s[i]; int block; const char *t = out_tag(i, &block); *closes = 0;
    int cell = e->parent >= 0 && (dom_n[e->parent].flags & DF_ROW) && e->tag != T_br;
    if (cell) { put("<hcell"); if (s->span > 1) { put(" n="); putn(s->span); } if (s->grow) put(" g=1"); putc_('>'); *closes |= 1; }
    else if (e->parent >= 0 && (((e->flags & DF_INL) && (dom_n[e->parent].flags & DF_LINK)) || s->disp == CD_ITEM)) put("<hsp>");
    if (!cell && (s->side & 1) && ((e->flags & DF_INL) || s->disp == CD_INLINE)) put("<hsp>");
    if (e->flags & DF_BACK) { put_back(i); return; }
    if (e->tag == T_svg) { int far = 0; for (int q = i, k = 0; q >= 0 && k < 4; q = dom_n[q].parent, k++) far |= dom_s[q].abs; if (!far || (s->w > 0 && s->w <= 64) || (dom_n[i].parent >= 0 && dom_n[dom_n[i].parent].tag == T_a)) put_svg(i); return; }      /* (big ones laid over the page are decoration) */
    if (e->tag == T_img) { int box = !(e->flags & DF_INL) && s->disp != CD_INLINE && s->disp != CD_ITEM && (s->mt > 0 || s->mb > 0 || s->autom == 3); if (box) { put("<div"); put_style(i, 1); if (s->autom == 3) put(" align=center"); putc_('>'); } put_img(e, s); if (box) put("</div>"); return; }
    if (e->tag == T_video || e->tag == T_audio || e->tag == T_canvas) {
        char u[256]; if (e->tag != T_canvas && dom_attr(e, "poster", u, sizeof u) && usable_pic(u)) { put("<img"); put_attr("src", u); put(" alt=\"Video\">"); }
        return;
    }
    int wrap = e->tag == T_a || e->tag == T_table || e->tag == T_form || e->tag == T_pre || e->tag == T_blockquote || e->tag == T_dl || ((e->tag == T_ul || e->tag == T_ol || e->tag == T_menu || e->tag == T_dir) && !(e->flags & DF_ROW && 0));
    if (wrap && !(e->flags & DF_INL) && s->disp != CD_INLINE && s->disp != CD_ITEM) { put("<div"); put_style(i, 1); putc_('>'); *closes |= 2; }
    if (t) {
        *closes |= 4; putc_('<'); put(t);
        copy_attrs(e, t == tag_name[e->tag] && e->tag != T_li && e->tag != T_p ? keep : keep_few);
        if (!(*closes & 2)) put_style(i, block); else if (e->tag == T_a) { put(" hs=\""); if (s->has_color) { putc_('C'); put6(s->color); } if (s->nodeco) put("D1"); putc_('"'); } else if (s->nobullet && (e->tag == T_ul || e->tag == T_ol || e->tag == T_menu)) put(" hs=\"N1\"");
        putc_('>');
    }
    if (e->flags & DF_ROW) { put("<hrow f="); putn(s->disp == CD_GRID ? 2 : 1); if (s->disp == CD_GRID) { put(" n="); putn(s->cols); } put(" g="); putn(s->gap > 0 ? (s->gap / 2 > 10 ? 10 : s->gap / 2) : 0); if (s->just) { put(" j="); putc_((char)s->just); } if (s->wrap) put(" w=1"); if (s->center) put(" v=1"); putc_('>'); *closes |= 8; }
    if (e->tag == T_a || e->tag == T_button) put_label(i);
}
static void leave(int i, int closes) {
    int block; const char *t = out_tag(i, &block);
    if (closes & 8) put("</hrow>");
    if ((closes & 4) && !is_void(dom_n[i].tag)) { put("</"); put(t); putc_('>'); }
    if (closes & 2) put("</div>");
    if (closes & 1) put("</hcell>");
}
static int never(const Node *e) {
    int t = e->tag;
    if (t == T_meta) return !attr_has(e, "http-equiv", "refresh");
    if (t == T_button && attr_has(e, "hj", "")) return 0;   /* a script listens (webjs.c) */
    if (t == T_button) for (int p = e->parent; p >= 0; p = dom_n[p].parent) if (dom_n[p].tag == T_pre || dom_n[p].tag == T_code || dom_n[p].tag == T_p) return 0;      /* a word that opens a note: the word */
    if (t == T_button) { for (int p = e->parent; p >= 0; p = dom_n[p].parent) if (dom_n[p].tag == T_form) return attr_has(e, "type", "button") && !attr_has(e, "onclick", ""); return !attr_has(e, "onclick", ""); }
    if (t == T_iframe) { char u[16]; return !dom_attr(e, "src", u, sizeof u) || !u[0] || attr_has(e, "src", "googletag") || attr_has(e, "src", "about:") || (num_attr(e, "width") && num_attr(e, "width") < 10); }
    return t == T_script || t == T_style || t == T_noscript || t == T_template || (t == T_svg && !dom_art_mem) || t == T_math || t == T_link || t == T_base || t == T_col || t == T_source || t == T_track || t == T_wbr || t == T_area;
}
u32 dom_emit(char *out, u32 max) {
    O = out; on = 0; omax = max;
    for (int i = 0; i < dom_count; i++) { Node *e = &dom_n[i]; e->tlen = 0; e->flags = 0; if ((e->type == DN_ELEM && (never(e) || dom_s[i].hidden || dom_s[i].disp == CD_NONE)) || (e->parent >= 0 && (dom_n[e->parent].flags & DF_HIDE))) e->flags = DF_HIDE; }
    measure_tree(); tame_text(); plan_rows();
    static u8 cl[MAXDEPTH + 8]; int d = 0, i = 0, down = 1;
    while (i >= 0) {
        if (down) {
            const Node *e = &dom_n[i]; int c = 0, go = !(e->flags & DF_HIDE);
            if (go && e->type == DN_TEXT) {
                int cell = e->parent >= 0 && (dom_n[e->parent].flags & DF_ROW);
                if (!cell) raw(e->a, e->b); else if (e->tlen) { put("<hcell>"); raw(e->a, e->b); put("</hcell>"); }
            } else if (go) {
                if (e->parent >= 0 && (dom_n[e->parent].flags & DF_ROW) && !shown(i)) go = 0;
                else { enter(i, &c); if (e->tag == T_img || e->tag == T_svg || (e->flags & DF_BACK) || e->tag == T_video || e->tag == T_audio || e->tag == T_canvas) { if (c & 1) put("</hcell>"); go = 0; } }
            }
            if (go && e->type == DN_ELEM) { cl[d < MAXDEPTH + 7 ? d : MAXDEPTH + 7] = (u8)c; if (e->first >= 0) { d++; i = e->first; continue; } leave(i, c); }
        }
        if (dom_n[i].next >= 0) { i = dom_n[i].next; down = 1; }
        else { i = dom_n[i].parent; d--; if (i >= 0) leave(i, cl[d < MAXDEPTH + 7 ? d : MAXDEPTH + 7]); down = 0; }
    }
    O[on] = 0; return on;
}

/* =============================== Reader view ===============================
 * Finds the page's article: every paragraph gives points to what holds it (more for longer text and
 * commas, fewer for boxes named like menus, comments or adverts, and for boxes made of links); the
 * best box wins, along with neighbours like it. Then only headings, text, lists, tables and
 * pictures are written. */
static int hint(const Node *e, const char *const *w) {      /* a word in the class or id */
    for (int k = 0; w[k]; k++) if (attr_has(e, "class", w[k]) || attr_has(e, "id", w[k])) return 1;
    return 0;
}
static const char *const bad_words[] = { "comment", "sidebar", "footer", "footnote", "masthead", "menu", "promo", "related", "share", "social", "sponsor", "subscribe", "newsletter", "advert", "ad-", "-ad", "banner", "cookie", "consent", "popup", "modal",
    "breadcrumb", "pagination", "pager", "navbox", "widget", "toolbar", "recommend", "signup", "paywall", "disqus", "skip-", "editsection", "print-only", "screen-reader", "visually-hidden", "sr-only", 0 };
static const char *const good_words[] = { "article", "body", "content", "entry", "main", "page", "post", "text", "blog", "story", "prose", "markdown", 0 };
static s32 *score; 
static int sub_end(int i) { for (; i >= 0; i = dom_n[i].parent) if (dom_n[i].next >= 0) return dom_n[i].next; return dom_count; }   /* children follow their parent */
static u32 text_in(int i, int links_only) {                 /* letters of text in i (or only in its links) */
    if (!links_only || dom_n[i].tag == T_a) return dom_n[i].tlen;
    u32 n = 0; int e = sub_end(i);
    for (int k = i + 1; k < e;) { if (dom_n[k].flags & DF_HIDE) { k = sub_end(k); continue; } if (dom_n[k].tag == T_a) { n += dom_n[k].tlen; k = sub_end(k); } else k++; }
    return n;
}
static u32 commas(const Node *t) { u32 n = 0; for (u32 i = t->a; i < t->b; i++) n += dom_src[i] == ','; return n; }
static int meta_value(const char *const *names, char *out, int max) {
    for (int w = 0; names[w]; w++) for (int i = 0; i < dom_count; i++) {
        const Node *e = &dom_n[i]; char nm[40]; if (e->tag != T_meta || e->type != DN_ELEM) continue;
        if (!((dom_attr(e, "property", nm, sizeof nm) && !mem_cmp(nm, names[w], strlen_(names[w]) + 1)) || (dom_attr(e, "name", nm, sizeof nm) && !mem_cmp(nm, names[w], strlen_(names[w]) + 1)))) continue;
        if (dom_attr(e, "content", out, max) && out[0]) return 1;
    }
    return 0;
}
static void put_text(const char *s) { for (; *s; s++) { if (*s == '<') put("&lt;"); else putc_(*s); } }
static int find_tag(int tag) { for (int i = 0; i < dom_count; i++) if (dom_n[i].tag == tag && dom_n[i].type == DN_ELEM) return i; return -1; }
/* "articleBody":"..." in a page's <script type="application/ld+json"> */
static int ld_body(void) {
    for (int i = 0; i < dom_count; i++) {
        const Node *e = &dom_n[i]; if (e->tag != T_script || e->first < 0 || !attr_has(e, "type", "ld+json")) continue;
        const Node *t = &dom_n[e->first]; const char *key = "\"articleBody\""; u32 p = t->a;
        while (p + 14 < t->b && mem_cmp(dom_src + p, key, 13)) p++;
        if (p + 14 >= t->b) continue;
        p += 13; while (p < t->b && dom_src[p] != '"') p++; p++;
        if (t->b - p < 300) continue;
        put("<p>"); u32 col = 0;
        while (p < t->b && dom_src[p] != '"') {
            u8 c = dom_src[p++];
            if (c == '\\' && p < t->b) {
                c = dom_src[p++];
                if (c == 'n') { if (col) put("</p><p>"); col = 0; continue; } if (c == 'r' || c == 't') c = ' ';
                if (c == 'u' && p + 4 <= t->b) { put("&#x"); raw(p, p + 4); putc_(';'); p += 4; col++; continue; }
            }
            if (c == '<') put("&lt;"); else putc_((char)c);
            col++; if (col > 700 && c == '.' && p < t->b && dom_src[p] == ' ') { put("</p><p>"); col = 0; }
        }
        put("</p>"); return 1;
    }
    return 0;
}
static int good_box(int t) { return t == T_div || t == T_article || t == T_section || t == T_main || t == T_td || t == T_blockquote || t == T_body || t == T_dd || t == T_other || t == T_pre; }
static void write_article(int top) {
    static const char *const a_keep[] = { "href", 0 }, *const c_keep[] = { "colspan", 0 }, *const i_keep[] = { "id", 0 };
    int i = top, down = 1;
    for (;;) {
        const Node *e = &dom_n[i]; const char *t = 0; int drop = 0;
        if (e->type == DN_ELEM) switch (e->tag) {
            case T_p: case T_h1: case T_h2: case T_h3: case T_h4: case T_h5: case T_h6: case T_ul: case T_ol: case T_li: case T_pre: case T_blockquote: case T_table: case T_tr: case T_td: case T_th: case T_a: case T_b: case T_strong: case T_dl: case T_hr: case T_br: t = tag_name[e->tag]; break;
            case T_div: case T_section: case T_article: case T_main: case T_figure: case T_figcaption: case T_dt: case T_dd: case T_header: case T_details: case T_summary: case T_address: case T_caption: case T_hgroup: t = "div"; break;
            case T_nav: case T_aside: case T_footer: case T_form: case T_button: case T_input: case T_select: case T_textarea: case T_iframe: case T_object: case T_embed: case T_audio: case T_canvas: case T_dialog: case T_menu: drop = 1; break;
        }
        if (down) {
            if (e->flags & (DF_HIDE | DF_DROP)) drop = 1;
            if (!drop && e->type == DN_TEXT) raw(e->a, e->b);
            else if (!drop && e->tag == T_img) put_img(e, 0);
            else if (!drop && e->tag == T_video) { char u[256]; if (dom_attr(e, "poster", u, sizeof u) && usable_pic(u)) { put("<img"); put_attr("src", u); put(" alt=\"Video\">"); } drop = 1; }
            else if (!drop && t) { putc_('<'); put(t); copy_attrs(e, e->tag == T_a ? a_keep : e->tag == T_td || e->tag == T_th ? c_keep : i_keep); if (e->tag == T_table) put(" border=1 cellpadding=2 cellspacing=0"); putc_('>'); }
            if (!drop && e->type == DN_ELEM && e->first >= 0) { i = e->first; continue; }
            if (!drop && t && !is_void(e->tag)) { put("</"); put(t); putc_('>'); }
        } else if (t && !is_void(e->tag)) { put("</"); put(t); putc_('>'); }
        if (i == top) return;
        if (e->next >= 0) { i = e->next; down = 1; } else { i = e->parent; down = 0; }
    }
}
u32 reader_emit(char *out, u32 max, const char *host) {
    O = out; on = 0; omax = max;
    if (max < (u32)dom_count * 4 + 4096) return 0;
    omax = max - (u32)dom_count * 4 - 16; score = (s32 *)(((__SIZE_TYPE__)out + omax + 7) & ~(__SIZE_TYPE__)3); memset(score, 0, (u32)dom_count * 4);
    for (int i = 0; i < dom_count; i++) {
        Node *e = &dom_n[i]; e->tlen = 0; e->flags = 0; int hide = e->parent >= 0 && (dom_n[e->parent].flags & DF_HIDE);
        if (e->type == DN_ELEM && !hide) {
            int t = e->tag; hide = t != T_button && never(e);
            if (dom_s[i].hidden || dom_s[i].disp == CD_NONE || t == T_head) hide = 1;
            if (t == T_nav || t == T_aside || t == T_footer || t == T_form || t == T_dialog || t == T_menu) hide = t != T_form || !attr_has(e, "id", "form1");   /* (whole pages inside one form) */
            if (!hide && t != T_body && t != T_html && t != T_article && t != T_main && t != T_a && !(t >= T_h1 && t <= T_h6) && hint(e, bad_words) && !hint(e, good_words)) hide = 1;
            if (attr_has(e, "role", "navigation") || attr_has(e, "role", "complementary") || attr_has(e, "aria-hidden", "true")) if (t != T_body && t != T_img) hide = 1;
        }
        if (hide) e->flags = DF_HIDE;
    }
    measure_tree(); tame_text();
    for (int i = 0; i < dom_count; i++) {                    /* points */
        const Node *e = &dom_n[i]; if (e->flags & DF_HIDE) continue;
        int para = e->type == DN_ELEM && (e->tag == T_p || e->tag == T_pre || e->tag == T_blockquote || e->tag == T_figcaption || e->tag == T_dd || (e->tag == T_li && e->tlen > 80));
        if (e->type == DN_TEXT && e->tlen > 80 && dom_n[e->parent].tag == T_div) para = 1;   /* text straight in a box */
        if (!para || e->tlen < 25) continue;
        s32 pt = 10 + (s32)(e->tlen / 10 > 30 ? 30 : e->tlen / 10); for (int k = e->type == DN_TEXT ? i : e->first; k >= 0; k = e->type == DN_TEXT ? -1 : dom_n[k].next) if (dom_n[k].type == DN_TEXT) pt += (s32)commas(&dom_n[k]) * 3;
        u32 lt = e->type == DN_ELEM ? text_in(i, 1) : 0; if (lt * 2 > e->tlen) continue;
        int p = e->type == DN_TEXT ? e->parent : e->parent, w = 6;
        for (int up = 0; p >= 0 && up < 4; up++, p = dom_n[p].parent) { if (!good_box(dom_n[p].tag)) { up--; if (p == 0) break; continue; } score[p] += pt * w / 6; w = up == 0 ? 3 : up == 1 ? 2 : 1; }
    }
    int best = -1; long long bs = 0; int arts = 0, art = -1, mainp = -1;
    for (int i = 0; i < dom_count; i++) {
        const Node *e = &dom_n[i]; if ((e->flags & DF_HIDE) || e->type != DN_ELEM) continue;
        if (e->tag == T_article && e->tlen > 500) { arts++; if (art < 0 || e->tlen > dom_n[art].tlen) art = i; }
        if ((e->tag == T_main || attr_has(e, "itemprop", "articlebody")) && e->tlen > 500) mainp = i;
        if (!score[i]) continue;
        u32 lt = text_in(i, 1); long long s = (long long)score[i] * (100 - (int)(e->tlen ? lt * 100 / e->tlen : 0));
        if (hint(e, good_words) || e->tag == T_article || e->tag == T_main) s = s * 5 / 4;
        if (e->tag == T_body) s = s * 3 / 5;
        if (s > bs) { bs = s; best = i; }
    }
    if (art >= 0 && (arts == 1 || (best >= 0 && dom_n[art].tlen > dom_n[best].tlen))) { int q = best; while (q >= 0 && q != art) q = dom_n[q].parent; if (best < 0 || q == art) best = art; }
    else if (mainp >= 0 && best >= 0 && dom_n[best].tlen * 2 < dom_n[mainp].tlen) { int q = best; while (q >= 0 && q != mainp) q = dom_n[q].parent; if (q == mainp && text_in(mainp, 1) * 3 < dom_n[mainp].tlen) best = mainp; }
    /* the title, the writer, the site */
    char t[200] = ""; static const char *const tn[] = { "og:title", "twitter:title", 0 }, *const an[] = { "author", "article:author", "parsely-author", 0 }, *const dn[] = { "article:published_time", "date", "parsely-pub-date", 0 }, *const pn[] = { "og:image", "twitter:image", 0 };
    int ti = find_tag(T_title);
    put("<html><head><title>"); if (ti >= 0 && dom_n[ti].first >= 0) raw(dom_n[dom_n[ti].first].a, dom_n[dom_n[ti].first].b); put("</title></head><body hs=\"GFBF8EFC2A2A2A\">");
    int h1 = -1; for (int i = 0; i < dom_count; i++) if (dom_n[i].tag == T_h1 && dom_n[i].tlen > 3 && !(dom_n[i].flags & DF_HIDE)) { h1 = i; break; }
    put("<h1>"); if (h1 >= 0) { int he = sub_end(h1); for (int k = h1 + 1; k < he; k++) { if (dom_n[k].type == DN_TEXT) { raw(dom_n[k].a, dom_n[k].b); putc_(' '); } } }
    else if (meta_value(tn, t, sizeof t)) put_text(t); else if (ti >= 0 && dom_n[ti].first >= 0) raw(dom_n[dom_n[ti].first].a, dom_n[dom_n[ti].first].b);
    put("</h1><p><font color=#8A7A60>"); put(host);
    if (meta_value(an, t, sizeof t) && mem_cmp(t, "http", 4)) { put(" - "); t[60] = 0; put_text(t); }
    if (meta_value(dn, t, sizeof t) && t[0] >= '0' && t[0] <= '9') { t[10] = 0; put(" - "); put_text(t); }
    put("</font></p>");
    u32 body = best >= 0 ? dom_n[best].tlen - text_in(best, 1) : 0;
    if (body < 400) {                                        /* the text may only be in the page's data */
        u32 at = on; if (meta_value(pn, t, sizeof t) && usable_pic(t)) { put("<p><img"); put_attr("src", t); put("></p>"); }
        if (ld_body()) { put("</body></html>"); O[on] = 0; return on; }
        on = at;
    }
    if (best < 0 || dom_n[best].tlen < 250 || bs < 2000) return 0;
    if (h1 >= 0) dom_n[h1].flags |= DF_DROP;                  /* already written on top */
    /* boxes inside the article that are only links */
    for (int i = best + 1; i < dom_count; i++) {
        Node *e = &dom_n[i]; if (e->type != DN_ELEM || (e->flags & DF_HIDE)) continue;
        if ((e->tag == T_div || e->tag == T_section || e->tag == T_ul || e->tag == T_header) && e->tlen && e->tlen < 1500 && !hint(e, good_words)) { u32 lt = text_in(i, 1); int p = e->parent; while (p >= 0 && dom_n[p].tag != T_table && dom_n[p].tag != T_p) p = dom_n[p].parent; if (lt * 10 > e->tlen * 7 && lt > 30 && p < 0 && !has_pic(i)) e->flags |= DF_DROP; }
    }
    int par = dom_n[best].parent;
    if (par >= 0 && dom_n[best].tag != T_body && dom_n[best].tag != T_article && dom_n[best].tag != T_main) {
        for (int k = dom_n[par].first; k >= 0; k = dom_n[k].next) {          /* neighbours like it */
            const Node *e = &dom_n[k]; int same = e->type == DN_ELEM && e->ncls && e->ncls == dom_n[best].ncls && dom_cls[e->cls] == dom_cls[dom_n[best].cls];
            if (k == best || (!(e->flags & DF_HIDE) && e->type == DN_ELEM && ((score[k] > 0 && score[k] * 5 > score[best]) || (same && e->tlen > 60) || (e->tag == T_p && e->tlen > 80 && text_in(k, 1) * 4 < e->tlen) || (e->tag == T_figure && has_pic(k))))) write_article(k);
        }
    } else write_article(best);
    put("</body></html>"); O[on] = 0; return on;
}
