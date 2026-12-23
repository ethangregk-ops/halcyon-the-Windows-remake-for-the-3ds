/* The host of modern pages' scripts: memory, the HTML reader, the event loop, and requests. See webjs.h. */
#include "webjs.h"
#include "platform.h"
#include "bsod.h"
#include "net.h"
#include "html.h"
#include "text.h"
#include "crypto.h"
#include "ui.h"
#include "../../third_party/quickjs/quickjs.h"
extern const char webjs_page_js[]; extern const u32 webjs_page_js_len;     /* src/js/page.js */
#define HEAP_MAX (92u << 20)
#define NET_MAX  (4u << 20)                             /* one reply (unzipping works in the shared heap: 4 MB) */
#define KEEP_MAX (24)                                   /* scripts kept for the site's next page */
static u8 *area; static u32 area_n;
static JSRuntime *rt; static JSContext *cx; static JSValue api;
static int live, stopped, in_run, n_err; static u32 t_end, t_slice; static char err1[96];
static char g_url[1024], g_host[96]; static u16 g_port; static int g_sec;
static void (*say)(int, const char *);
int webjs_ok(void) { if (!area) area = plat_js_area(&area_n); return area && area_n >= HEAP_MAX + NET_MAX + (8u << 20); }
int webjs_live(void) { return live; }

/* ---- memory: blocks with their size before them, free ones listed by size ---- */
typedef struct Blk { u32 prev, size; struct Blk *next, *back; } Blk;       /* sizes with the 8-byte head; bit 0: in use */
#define HEAD 8u
static Blk *bins[64]; static u8 *h_end; static u32 allocs;
static int bin_of(u32 n) { int b = 0; while (n > 31) { n >>= 1; b++; } b = b * 2 + ((n >> 3) & 1); return b > 63 ? 63 : b; }
static Blk *after(Blk *b) { return (Blk *)((u8 *)b + (b->size & ~7u)); }
static void bin_in(Blk *b) { int k = bin_of(b->size); b->back = 0; b->next = bins[k]; if (bins[k]) bins[k]->back = b; bins[k] = b; }
static void bin_out(Blk *b) { if (b->back) b->back->next = b->next; else bins[bin_of(b->size)] = b->next; if (b->next) b->next->back = b->back; }
static void h_init(void) { memset(bins, 0, sizeof bins); Blk *b = (Blk *)area; b->prev = 0; b->size = HEAP_MAX - 32; h_end = area + b->size; Blk *e = (Blk *)h_end; e->prev = b->size; e->size = HEAD | 1; bin_in(b); }
static void trim(Blk *b, u32 need) { u32 have = b->size & ~7u; if (have - need < 32) return; Blk *r = (Blk *)((u8 *)b + need); r->prev = need; r->size = have - need; b->size = need | (b->size & 1); Blk *x = after(r); if (!(x->size & 1)) { bin_out(x); r->size += x->size; x = after(r); } x->prev = r->size; bin_in(r); }
static void *h_malloc(void *o, size_t n) {
    (void)o; if (n > HEAP_MAX) return 0; u32 need = ((u32)n + HEAD + 7) & ~7u; if (need < 24) need = 24; if (sizeof(void *) == 8 && need < 32) need = 32;
    if (!(++allocs & 255)) plat_heartbeat++;
    for (int k = bin_of(need); k < 64; k++) { int tries = 0; for (Blk *b = bins[k]; b && tries < 64; b = b->next, tries++) if (b->size >= need) { bin_out(b); b->size |= 1; trim(b, need); return (u8 *)b + HEAD; } }
    for (int k = bin_of(need); k < 64; k++) for (Blk *b = bins[k]; b; b = b->next) if (b->size >= need) { bin_out(b); b->size |= 1; trim(b, need); return (u8 *)b + HEAD; }   /* nearly full: look at all of them */
    return 0;
}
static void h_free(void *o, void *p) {
    (void)o; if (!p) return; Blk *b = (Blk *)((u8 *)p - HEAD); b->size &= ~1u; Blk *x = after(b); if (!(x->size & 1)) { bin_out(x); b->size += x->size; }
    if (b->prev) { Blk *q = (Blk *)((u8 *)b - b->prev); if (!(q->size & 1)) { bin_out(q); q->size += b->size; b = q; } } after(b)->prev = b->size; bin_in(b);
}
static size_t h_size(const void *p) { return p ? (((const Blk *)((const u8 *)p - HEAD))->size & ~7u) - HEAD : 0; }
static void *h_realloc(void *o, void *p, size_t n) {
    if (!p) return h_malloc(o, n); if (!n) { h_free(o, p); return 0; } Blk *b = (Blk *)((u8 *)p - HEAD); u32 have = b->size & ~7u, need = ((u32)n + HEAD + 7) & ~7u; if (n > HEAP_MAX) return 0; if (need < 32) need = 32;
    if (need <= have) { trim(b, need); return p; } Blk *x = after(b); if (!(x->size & 1) && have + x->size >= need) { bin_out(x); b->size = (have + x->size) | 1; after(b)->prev = b->size & ~7u; trim(b, need); return p; }
    void *q = h_malloc(o, n); if (!q) return 0; memcpy(q, p, have - HEAD); h_free(o, p); return q;
}
#ifdef WEBJS_LIBC                                             /* for the tests: each block from malloc, so that overruns are caught */
#include "webjs_libc.h"
#endif
/* (the engine decides when to tidy up by malloc_size) */
static JSMallocState *msz;
static void *m_malloc(JSMallocState *s, size_t n) { msz = s; void *p = h_malloc(s, n); if (p) s->malloc_size += h_size(p) + HEAD; return p; }
static void m_free(JSMallocState *s, void *p) { if (p) { s->malloc_size -= h_size(p) + HEAD; h_free(s, p); } }
static void *m_realloc(JSMallocState *s, void *p, size_t n) { size_t a = p ? h_size(p) + HEAD : 0; void *q = h_realloc(s, p, n); if (q) s->malloc_size += h_size(q) + HEAD - a; else if (!n) s->malloc_size -= a; return q; }

/* ---- HTML -> a flat list for page.js: 1, tag, number of attributes, name, value...  0 (end)  2, text  3, comment ---- */
typedef struct { JSValue *v; u32 n, max; int bad; } List;
static void put(List *l, JSValue v) {
    if (l->n >= l->max) { u32 m = l->max ? l->max * 2 : 256; JSValue *q = js_realloc(cx, l->v, m * sizeof(JSValue)); if (!q) { l->bad = 1; JS_FreeValue(cx, v); return; } l->v = q; l->max = m; }
    l->v[l->n++] = v;
}
static void puti(List *l, int i) { put(l, JS_NewInt32(cx, i)); }
static int sp_(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
static int al_(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int lo_(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int utf8_put(char *o, u32 c) { if (c < 0x80) { o[0] = (char)c; return 1; } if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; } if (c < 0x10000) { o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; } o[0] = (char)(0xF0 | c >> 18); o[1] = (char)(0x80 | (c >> 12 & 63)); o[2] = (char)(0x80 | (c >> 6 & 63)); o[3] = (char)(0x80 | (c & 63)); return 4; }
static JSValue text_val(const char *s, u32 n) {              /* &amp; and the like decoded (never longer than it was: "&lt" is 3 letters) */
    u32 i = 0; while (i < n && s[i] != '&') i++; if (i == n) return JS_NewStringLen(cx, s, n);
    char *o = js_malloc(cx, n + 4); if (!o) return JS_UNDEFINED; u32 k = 0;
    for (i = 0; i < n;) {
        if (s[i] != '&') { o[k++] = s[i++]; continue; } u32 e = i + 1, c = 0; 
        if (e < n && s[e] == '#') { e++; int hx = e < n && lo_(s[e]) == 'x'; e += (u32)hx; u32 a = e; while (e < n && e < a + 8) { int d = lo_(s[e]); d = d >= '0' && d <= '9' ? d - '0' : hx && d >= 'a' && d <= 'f' ? d - 'a' + 10 : -1; if (d < 0) break; c = c * (hx ? 16u : 10u) + (u32)d; e++; } if (e == a) c = 0; else if (!c || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) c = 0xFFFD; if (e < n && s[e] == ';') e++; }
        else { while (e < n && e < i + 34 && (al_(s[e]) || (s[e] >= '0' && s[e] <= '9'))) e++; if (e < n && s[e] == ';') { c = html_entity(s + i + 1, (int)(e - i - 1)); e++; } else { static const char *const bare[] = { "amp", "lt", "gt", "quot", "nbsp", "copy" }; for (int q = 0; q < 6; q++) { u32 L = (u32)strlen_(bare[q]); if (e - i - 1 == L && !mem_cmp(s + i + 1, bare[q], (int)L)) c = html_entity(bare[q], (int)L); } } }
        if (c && (u32)(c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4) <= e - i) { k += (u32)utf8_put(o + k, c); i = e; } else o[k++] = s[i++];
    }
    JSValue v = JS_NewStringLen(cx, o, k); js_free(cx, o); return v;
}
#define TN 24
static int is1(const char *t, const char *list) {            /* t is one of the words */
    int n = strlen_(t); for (const char *p = list; *p;) { const char *q = p; while (*q && *q != ' ') q++; if (q - p == n && !mem_cmp(p, t, n)) return 1; p = *q ? q + 1 : q; } return 0;
}
#define CLOSES_P "address article aside blockquote center details dialog dir div dl fieldset figcaption figure footer form h1 h2 h3 h4 h5 h6 header hgroup hr main menu nav ol p pre section table ul search summary"
#define VOIDS "area base br col embed hr img input link meta param source track wbr"
#define SCOPE "table td th caption html template svg math object marquee applet"
#define INLINES "a b big code em font i s small strike strong tt u span"
#define HEADS "title meta link base style script noscript template"
typedef struct { List l; char (*st)[TN]; int sp, doc, mode; } Tree;            /* mode (whole pages): 0 nothing yet, 1 in the head, 2 in the body */
static void t_open(Tree *t, const char *tag) { if (t->sp < 500) { int k = 0; for (; tag[k] && k < TN - 1; k++) t->st[t->sp][k] = tag[k]; t->st[t->sp++][k] = 0; } else { puti(&t->l, 0); } }   /* too deep: closed at once */
static void t_plain(Tree *t, const char *tag) { puti(&t->l, 1); put(&t->l, JS_NewString(cx, tag)); puti(&t->l, 0); t_open(t, tag); }
static void t_pop(Tree *t, int to) { while (t->sp > to) { puti(&t->l, 0); t->sp--; } }
static int t_find(Tree *t, const char *want, const char *stop) { for (int k = t->sp - 1; k >= 0; k--) { if (is1(t->st[k], want)) return k; if (is1(t->st[k], stop)) return -1; } return -1; }
static void t_need(Tree *t, int mode) { if (!t->doc) return; if (t->mode < 1) { t_plain(t, "html"); t_plain(t, "head"); t->mode = 1; } if (mode == 2 && t->mode == 1) { t_pop(t, 1); t_plain(t, "body"); t->mode = 2; } }
static JSValue c_parse(JSContext *c, JSValueConst self, int argc, JSValueConst *argv) {
    (void)c; (void)self; (void)argc; size_t n0; const char *s = JS_ToCStringLen(cx, &n0, argv[0]); if (!s) return JS_EXCEPTION; u32 n = (u32)n0, i = 0;
    Tree t; memset(&t, 0, sizeof t); t.doc = JS_ToBool(cx, argv[1]); t.st = js_malloc(cx, 500 * TN); if (!t.st) { JS_FreeCString(cx, s); return JS_EXCEPTION; } List *l = &t.l;
    while (i < n && !l->bad) {
        if (!(i & 1023)) plat_heartbeat++;
        if (s[i] != '<' || i + 1 >= n || !(al_(s[i + 1]) || s[i + 1] == '/' || s[i + 1] == '!' || s[i + 1] == '?')) {
            u32 a = i++; while (i < n && !(s[i] == '<' && i + 1 < n && (al_(s[i + 1]) || s[i + 1] == '/' || s[i + 1] == '!' || s[i + 1] == '?'))) i++;
            u32 w = a; while (w < i && sp_(s[w])) w++; if (t.doc && t.mode < 2) { if (w == i) continue; t_need(&t, 2); a = w; }
            puti(l, 2); put(l, text_val(s + a, i - a)); continue;
        }
        if (s[i + 1] == '!' || s[i + 1] == '?') {
            if (i + 3 < n && s[i + 2] == '-' && s[i + 3] == '-') { u32 a = i + 4, e = a; if (e < n && s[e] == '>') { i = e + 1; continue; } while (e + 2 < n && !(s[e] == '-' && s[e + 1] == '-' && s[e + 2] == '>')) e++; if (e + 2 >= n) e = n; if (!t.doc || t.mode == 2) { puti(l, 3); put(l, JS_NewStringLen(cx, s + a, e - a)); } i = e + 3 > n ? n : e + 3; continue; }
            if (i + 9 < n && !mem_cmp(s + i, "<![CDATA[", 9)) { u32 a = i + 9, e = a; while (e + 2 < n && !(s[e] == ']' && s[e + 1] == ']' && s[e + 2] == '>')) e++; if (e + 2 >= n) e = n; puti(l, 2); put(l, JS_NewStringLen(cx, s + a, e - a)); i = e + 3 > n ? n : e + 3; continue; }
            u32 a = i + 1; int cm = s[a] == '?'; while (i < n && s[i] != '>') i++; if (cm && !t.doc) { puti(l, 3); put(l, JS_NewStringLen(cx, s + a, i - a)); } i++; continue;
        }
        int close = s[i + 1] == '/'; u32 a = i + 1 + (u32)close, e = a; if (close && (a >= n || !al_(s[a]))) { while (i < n && s[i] != '>') i++; i++; continue; }
        while (e < n && !sp_(s[e]) && s[e] != '/' && s[e] != '>') e++; char full[64], tag[TN]; u32 k = 0; for (; k < e - a && k < 63; k++) full[k] = (char)lo_(s[a + k]); full[k] = 0; { u32 q = 0; for (; full[q] && q < TN - 1; q++) tag[q] = full[q]; tag[q] = 0; } i = e;
        if (close) {
            while (i < n && s[i] != '>') i++; i++; if (is1(tag, "html body head")) continue; if (!mem_cmp(tag, "br", 3)) { puti(l, 1); put(l, JS_NewString(cx, "br")); puti(l, 0); puti(l, 0); continue; }
            int f = -1; for (int q = t.sp - 1; q >= 0; q--) { if (!mem_cmp(t.st[q], tag, strlen_(tag) + 1)) { f = q; break; } if (is1(t.st[q], is1(tag, INLINES) ? "table td th template p div li section article button" : is1(tag, "table tbody thead tfoot tr td th template svg") ? (tag[1] == 'a' && tag[2] == 'b' ? "template" : "table template") : SCOPE)) break; }
            if (f >= (t.doc ? 2 : 0)) t_pop(&t, f); continue;
        }
        /* where the tag starts to matter: what it closes, what it needs */
        int merge = 0; if (t.doc) { if (!mem_cmp(tag, "html", 5)) { if (t.mode == 0) { merge = 1; t.mode = 1; } else merge = 3; } else if (!mem_cmp(tag, "head", 5)) { t_need(&t, 1); merge = 3; } else if (!mem_cmp(tag, "body", 5)) { if (t.mode < 2) { t_need(&t, 1); t_pop(&t, 1); t.mode = 2; merge = 2; } else merge = 3; } else if (is1(tag, HEADS)) t_need(&t, 1); else t_need(&t, 2); }
        if (!merge) {
            int q; if (is1(tag, CLOSES_P) && (q = t_find(&t, "p", SCOPE " button")) >= 0) t_pop(&t, q);
            if (!mem_cmp(tag, "li", 3) && (q = t_find(&t, "li", SCOPE " ul ol menu")) >= 0) t_pop(&t, q);
            if (is1(tag, "dt dd") && (q = t_find(&t, "dt dd", SCOPE " dl")) >= 0) t_pop(&t, q);
            if (is1(tag, "option optgroup") && t.sp && !mem_cmp(t.st[t.sp - 1], "option", 7)) t_pop(&t, t.sp - 1);
            if (!mem_cmp(tag, "a", 2) && (q = t_find(&t, "a", SCOPE " div li p section article")) >= 0) t_pop(&t, q);
            if (!mem_cmp(tag, "button", 7) && (q = t_find(&t, "button", SCOPE)) >= 0) t_pop(&t, q);
            if (is1(tag, "td th") && (q = t_find(&t, "td th", "table template tr")) >= 0) t_pop(&t, q);
            if (!mem_cmp(tag, "tr", 3) && (q = t_find(&t, "tr", "table template tbody thead tfoot")) >= 0) t_pop(&t, q);
            if (is1(tag, "tbody thead tfoot") && (q = t_find(&t, "tbody thead tfoot", "table template")) >= 0) t_pop(&t, q);
            if (!mem_cmp(tag, "tr", 3) && t.sp && !mem_cmp(t.st[t.sp - 1], "table", 6)) t_plain(&t, "tbody");
        }
        u32 at = l->n; if (merge != 3) { puti(l, 1); put(l, JS_NewString(cx, full)); puti(l, 0); } int na = 0, self = 0;
        while (i < n && s[i] != '>') {
            if (sp_(s[i])) { i++; continue; } if (s[i] == '/') { self = i + 1 < n && s[i + 1] == '>'; i++; continue; }
            u32 b = i++; while (i < n && !sp_(s[i]) && s[i] != '=' && s[i] != '>' && s[i] != '/') i++; u32 be = i; while (i < n && sp_(s[i])) i++; u32 v = 0, ve = 0;
            if (i < n && s[i] == '=') { i++; while (i < n && sp_(s[i])) i++; if (i < n && (s[i] == '"' || s[i] == '\'')) { char qc = s[i++]; v = i; while (i < n && s[i] != qc) i++; ve = i++; } else { v = i; while (i < n && !sp_(s[i]) && s[i] != '>') i++; ve = i; } }
            if (merge == 3 || be - b > 100) continue; char nm[104]; u32 z = 0; for (; z < be - b; z++) nm[z] = (char)lo_(s[b + z]); put(l, JS_NewStringLen(cx, nm, z)); put(l, ve > v ? text_val(s + v, ve - v) : JS_NewString(cx, "")); na++;
        }
        i++; if (merge == 3) continue; if (at + 2 < l->n || !l->bad) l->v[at + 2] = JS_NewInt32(cx, na);
        if (merge) { t_open(&t, tag); if (merge == 1) t_plain(&t, "head"); continue; }
        int in_svg = t_find(&t, "svg math", "template") >= 0; if ((is1(tag, VOIDS) && !in_svg) || (self && in_svg) || (self && is1(tag, "svg math"))) { puti(l, 0); continue; }
        if (is1(tag, "script style textarea title noscript iframe xmp noembed noframes") && !in_svg) {   /* everything up to its end tag is text */
            u32 b = i, L = (u32)strlen_(tag); if (!mem_cmp(tag, "textarea", 9) && b < n && s[b] == '\n') b++;
            for (i = b; i < n; i++) { if (s[i] != '<' || i + 2 + L > n || s[i + 1] != '/') continue; u32 q = 0; while (q < L && lo_(s[i + 2 + q]) == tag[q]) q++; if (q == L && (i + 2 + L == n || sp_(s[i + 2 + L]) || s[i + 2 + L] == '>' || s[i + 2 + L] == '/')) break; }
            if (i > b) { puti(l, 2); put(l, is1(tag, "textarea title") ? text_val(s + b, i - b) : JS_NewStringLen(cx, s + b, i - b)); } while (i < n && s[i] != '>') i++; i++; puti(l, 0); continue;
        }
        t_open(&t, tag);
    }
    if (t.doc) t_need(&t, 2);
    t_pop(&t, 0); js_free(cx, t.st); JS_FreeCString(cx, s);
    JSValue r = JS_NewArray(cx); for (u32 q = 0; q < l->n; q++) if (l->bad || JS_SetPropertyUint32(cx, r, q, l->v[q]) < 0) l->bad = 1;
    js_free(cx, l->v); if (l->bad) { JS_FreeValue(cx, r); return JS_ThrowOutOfMemory(cx); } return r;
}

/* ---- requests ---- */
static u8 *net_buf(void) { return area + HEAP_MAX; }
static char heads[8192];                                     /* the reply's header lines, in full */
static int hv(const char *name, char *out, int max) {        /* a header's value from heads */
    out[0] = 0; int n = strlen_(name); for (const char *p = heads; *p;) { int k = 0; while (k < n && lo_(p[k]) == name[k]) k++; if (k == n && p[k] == ':') { p += k + 1; while (*p == ' ') p++; int o = 0; while (*p && *p != '\n' && o < max - 1) out[o++] = *p++; while (o && out[o - 1] == ' ') o--; out[o] = 0; return 1; } while (*p && *p != '\n') p++; if (*p) p++; } return 0;
}
static int private_host(const char *h) {                      /* the home network: other sites' pages have no business there */
    int d[4] = { 0, 0, 0, 0 }, k = 0, num = 1, dots = 0; for (const char *p = h; *p; p++) { if (*p == '.') { dots++; if (k < 3) k++; } else if (*p >= '0' && *p <= '9') { if (d[k] < 100000) d[k] = d[k] * 10 + *p - '0'; } else num = 0; }
    { const char *e = h; for (const char *p = h; *p; p++) if (*p == '.' && p[1]) e = p + 1; if (*e >= '0' && *e <= '9' && !num) return 1; }   /* 0x7f.1 and the like */
    int n = strlen_(h); if (!dots || h[0] == '[' || (n > 6 && !mem_cmp(h + n - 6, ".local", 6)) || (n > 4 && !mem_cmp(h + n - 4, ".lan", 4)) || (n > 9 && !mem_cmp(h + n - 9, ".internal", 9)) || (n > 10 && !mem_cmp(h + n - 10, ".localhost", 10))) return 1;
    if (!num) return 0; if (dots != 3) return 1; return d[0] == 0 || d[0] == 10 || d[0] == 127 || d[0] >= 224 || (d[0] == 192 && d[1] == 168) || (d[0] == 172 && d[1] >= 16 && d[1] < 32) || (d[0] == 169 && d[1] == 254) || (d[0] == 100 && d[1] >= 64 && d[1] < 128);
}
static struct { char url[300]; u32 off, len; } kept[KEEP_MAX]; static int nkept; static u32 kept_used;
static u8 *kept_mem(u32 *room) { *room = area_n - HEAP_MAX - NET_MAX; return area + HEAP_MAX + NET_MAX; }
static void origin_of(char *o) { o[0] = 0; cat_(o, g_sec ? "https://" : "http://"); cat_(o, g_host); if (g_port != (g_sec ? 443 : 80)) { char t[8]; itoa_(g_port, t); cat_(o, ":"); cat_(o, t); } }
/* 1: done (st, the data in net_buf); 0: not allowed or failed (why). script: a script file; cors: its answer may only be read if the other site says so */
static int do_fetch(const char *method, const char *url, const char *head, const u8 *body, u32 blen, int script, int cors, char *final, int *st, u32 *len, const u8 **data, const char **why) {
    static char u[1024], path[1024], host[96], extra[2000], ctype[160], v[512], me[128]; u16 port; *len = 0; *st = 0; *why = 0; *data = net_buf(); heads[0] = 0;
    if (mem_cmp(url, "http://", 7) && mem_cmp(url, "https://", 8)) { *why = "not a web address"; return 0; }
    if (strlen_(url) > 1000) { *why = "address too long"; return 0; } u[0] = 0; cat_(u, url); { char *q = u; while (*q && *q != '#') q++; *q = 0; }
    int get = !mem_cmp(method, "GET", 4), simple = get || !mem_cmp(method, "HEAD", 5) || !mem_cmp(method, "POST", 5); for (const char *p = method; *p; p++) if (*p < 'A' || *p > 'Z' || p - method > 9) { *why = "bad method"; return 0; }
    if (script && get && !body) for (int i = 0; i < nkept; i++) if (!mem_cmp(kept[i].url, u, strlen_(u) + 1)) { u32 room; *data = kept_mem(&room) + kept[i].off; *len = kept[i].len; *st = 200; final[0] = 0; cat_(final, u); return 1; }
    /* the page's own header lines; Content-Type goes separately */
    extra[0] = 0; ctype[0] = 0; int custom = 0, auth = 0, xl = 0;
    for (const char *p = head; *p;) { const char *e = p; while (*e && *e != '\n') e++; int n = (int)(e - p); if (n > 13 && !mem_cmp(p, "content-type:", 13)) { int k = 0; const char *q = p + 13; while (*q == ' ') q++; while (q < e && *q != '\r' && k < 159) ctype[k++] = *q++; ctype[k] = 0; if (mem_cmp(ctype, "text/plain", 10) && mem_cmp(ctype, "application/x-www-form-urlencoded", 33) && mem_cmp(ctype, "multipart/form-data", 19)) custom = 1; }
        else if (n > 2) { if (mem_cmp(p, "accept-language:", 16)) custom = 1; if (!mem_cmp(p, "authorization:", 14)) auth = 1; if (xl + n + 200 < (int)sizeof extra) { for (int k = 0; k <= n && p[k]; k++) extra[xl++] = p[k]; extra[xl] = 0; } } p = *e ? e + 1 : e; }
    origin_of(me);
    for (int hop = 0; hop < 6; hop++) {
        int sec = url_split(u, host, sizeof host, &port, path, sizeof path); if (!sec) { *why = "not a web address"; return 0; } sec = sec == 2;
        int same = sec == g_sec && port == g_port && !mem_cmp(host, g_host, strlen_(host) + 1);
        if (!same && private_host(host)) { *why = "a page can't reach the home network"; return 0; } if (g_sec && !sec) { *why = "not secure"; return 0; }
        static char lines[2100]; lines[0] = 0; http_no_cookies = !same; http_no_home = !private_host(g_host); http_as_browser = 1; http_accept = script ? "*/*" : "application/json, text/plain, */*"; http_heads = heads; http_heads_max = sizeof heads;
        if (!same && cors && (custom || !simple)) {            /* ask the other site first */
            cat_(lines, "Origin: "); cat_(lines, me); cat_(lines, "\r\nAccess-Control-Request-Method: "); cat_(lines, method); cat_(lines, "\r\n"); char names[300]; int k = 0; if (custom) { if (ctype[0] && mem_cmp(ctype, "text/plain", 10)) { cat_(names + (names[0] = 0), "content-type"); k = 12; } for (const char *p = extra; *p;) { const char *q = p; if (k && k < 290) names[k++] = ','; while (*q && *q != ':' && k < 290) names[k++] = (char)lo_(*q++); while (*q && *q != '\n') q++; p = *q ? q + 1 : q; } names[k] = 0; cat_(lines, "Access-Control-Request-Headers: "); cat_(lines, names); cat_(lines, "\r\n"); } else names[0] = 0;
            http_auth[0] = 0; cat_(http_auth, lines); int s2 = http_request("OPTIONS", host, port, path, 0, 0, 0, net_buf(), NET_MAX - 1, len, sec, 0); http_auth[0] = 0; int ok = s2 >= 200 && s2 < 300 && hv("access-control-allow-origin", v, sizeof v) && (!mem_cmp(v, "*", 2) || !mem_cmp(v, me, strlen_(me) + 1));
            if (ok && !simple) { hv("access-control-allow-methods", v, sizeof v); int f = 0, L = strlen_(method); for (int q = 0; v[q]; q++) if (!mem_cmp(v + q, method, L)) f = 1; ok = f || v[0] == '*'; }
            if (ok && names[0]) { hv("access-control-allow-headers", v, sizeof v); if (v[0] != '*' || auth) for (const char *p = names; *p && ok;) { int L = 0; while (p[L] && p[L] != ',') L++; int f = 0; for (int q = 0; v[q] && !f; q++) { int z = 0; while (z < L && lo_(v[q + z]) == p[z]) z++; f = z == L && (q == 0 || v[q - 1] == ',' || v[q - 1] == ' ') && (!v[q + L] || v[q + L] == ',' || v[q + L] == ' '); } ok = f; p += L; if (*p) p++; } }
            if (!ok) { http_no_cookies = http_no_home = http_as_browser = 0; http_accept = 0; http_heads = 0; *why = "the other site doesn't allow it"; return 0; } lines[0] = 0; heads[0] = 0;
        }
        if ((!same && cors) || !get) { cat_(lines, "Origin: "); cat_(lines, me); cat_(lines, "\r\n"); } cat_(lines, extra);
        http_auth[0] = 0; cat_(http_auth, lines); int s = http_request(method, host, port, path, body, blen, ctype[0] ? ctype : "text/plain", net_buf(), NET_MAX - 1, len, sec, 0); http_auth[0] = 0; http_no_cookies = http_no_home = http_as_browser = 0; http_accept = 0; http_heads = 0;
        if (s <= 0) { *why = s == -2 ? "certificate not trusted" : "no connection"; return 0; } *st = s;
        if (!same && cors && !(hv("access-control-allow-origin", v, sizeof v) && (!mem_cmp(v, "*", 2) || !mem_cmp(v, me, strlen_(me) + 1)))) { *len = 0; *why = "the other site doesn't allow it"; return 0; }
        if (s >= 300 && s < 400 && s != 304 && http_location[0]) { static char nu[1024]; if (!url_resolve(u, http_location, nu, sizeof nu)) break; if (s == 303 || (s < 303 && !mem_cmp(method, "POST", 5))) { method = "GET"; body = 0; blen = 0; ctype[0] = 0; get = simple = 1; } char h2[96]; u16 p2; static char pa[1024]; int s3 = url_split(nu, h2, sizeof h2, &p2, pa, sizeof pa); if (mem_cmp(h2, host, strlen_(host) + 1) || p2 != port || (s3 == 2) != sec) { extra[0] = 0; custom = 0; } u[0] = 0; cat_(u, nu); { char *q = u; while (*q && *q != '#') q++; *q = 0; } continue; }
        final[0] = 0; cat_(final, u);
        if (script && s == 200 && *len && strlen_(url) < 299) { u32 room; u8 *m = kept_mem(&room); if (*len < room / 2) { if (nkept >= KEEP_MAX || kept_used + *len > room) { nkept = 0; kept_used = 0; } kept[nkept].url[0] = 0; cat_(kept[nkept].url, url); { char *q = kept[nkept].url; while (*q && *q != '#') q++; *q = 0; } kept[nkept].off = kept_used; kept[nkept].len = *len; memcpy(m + kept_used, net_buf(), *len); kept_used += (*len + 15) & ~15u; nkept++; } }
        return 1;
    }
    *why = "too many redirects"; return 0;
}

/* ---- what page.js calls ---- */
static void note(const char *s) { if (!n_err++) { int k = 0; for (; s[k] && k < 95; k++) err1[k] = s[k] == '\n' ? ' ' : s[k]; err1[k] = 0; }
#ifdef WEBJS_TRACE
    { extern int printf(const char *, ...); printf("[js] %s\n", s); }
#endif
}
static JSValue c_log(JSContext *c, JSValueConst t, int n, JSValueConst *a) { (void)t; (void)n; const char *s = JS_ToCString(c, a[0]); if (s) { note(s); JS_FreeCString(c, s); } return JS_UNDEFINED; }
static double now_ms(void) { RtcTime r; plat_rtc(&r); static u32 m0; static double d0; u32 m = plat_ms(); if (!d0) { int y = r.year, mo = r.month; y -= mo <= 2; int era = y / 400, yoe = y - era * 400, doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + r.day - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy; d0 = ((era * 146097 + doe - 719468) * 86400.0 + r.hour * 3600 + r.min * 60 + r.sec) * 1000.0; m0 = m; } return d0 + (double)(u32)(m - m0); }
double webjs_now(void) { return now_ms(); }                  /* the engine's Date */
static JSValue c_now(JSContext *c, JSValueConst t, int n, JSValueConst *a) { (void)t; (void)n; (void)a; return JS_NewFloat64(c, now_ms()); }
static JSValue c_eval(JSContext *c, JSValueConst t, int n, JSValueConst *a) {
    (void)t; (void)n; size_t L; const char *s = JS_ToCStringLen(c, &L, a[0]); if (!s) return JS_EXCEPTION; const char *f = JS_ToCString(c, a[1]); t_slice = plat_ms() + 12000;
    JSValue v = JS_Eval(c, s, L, f ? f : "script", JS_EVAL_TYPE_GLOBAL); JS_FreeCString(c, s); if (f) JS_FreeCString(c, f); if (JS_IsException(v)) return v; JS_FreeValue(c, v); return JS_UNDEFINED;
}
static JSModuleDef *mod_compile(JSContext *c, const char *s, size_t L, const char *name, JSValue *fn) {
    JSValue v = JS_Eval(c, s, L, name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY); if (JS_IsException(v)) return 0; JSModuleDef *m = JS_VALUE_GET_PTR(v); JSValue meta = JS_GetImportMeta(c, m); if (JS_IsException(meta)) return 0;
    JS_SetPropertyStr(c, meta, "url", JS_NewString(c, name)); JS_FreeValue(c, meta); if (fn) *fn = v; else JS_FreeValue(c, v); return m;
}
static JSValue c_module(JSContext *c, JSValueConst t, int n, JSValueConst *a) {
    (void)t; (void)n; size_t L; const char *s = JS_ToCStringLen(c, &L, a[0]), *f = s ? JS_ToCString(c, a[1]) : 0; if (!f) return JS_EXCEPTION; t_slice = plat_ms() + 12000; JSValue fn; char name[1100]; static int inl; name[0] = 0; cat_(name, f); if (strlen_(name) > 1040) name[1040] = 0;
    if (!mem_cmp(f, g_url, strlen_(g_url) + 1)) { char q[12]; cat_(name, "#inline"); itoa_(++inl, q); cat_(name, q); }
    JSModuleDef *m = mod_compile(c, s, L, name, &fn); JS_FreeCString(c, s); JS_FreeCString(c, f); return m ? JS_EvalFunction(c, fn) : JS_EXCEPTION;
}
static char *mod_name(JSContext *c, const char *from, const char *name, void *o) {
    (void)o; JSValue f = JS_GetPropertyStr(c, api, "resolve"), a[2] = { JS_NewString(c, from), JS_NewString(c, name) }, r = JS_Call(c, f, JS_UNDEFINED, 2, a); JS_FreeValue(c, f); JS_FreeValue(c, a[0]); JS_FreeValue(c, a[1]); if (JS_IsException(r)) return 0;
    const char *s = JS_ToCString(c, r); JS_FreeValue(c, r); if (!s) return 0; char *d = js_strdup(c, s); JS_FreeCString(c, s); return d;
}
static int calm;                                             /* giving the page back: B doesn't stop that */
static int out_of_time(void) { u32 m = plat_ms(); if (!calm && (plat_buttons() & BTN_B)) stopped = 1; if ((s32)(m - t_end) > 0) stopped = 1; return stopped; }
static JSModuleDef *mod_load(JSContext *c, const char *name, void *o) {
    (void)o; static char fin[1024]; int st; u32 n; const u8 *d; const char *why; if (out_of_time()) return 0; if (say) say(1, "Scripts: a module...");
    if (!do_fetch("GET", name, "", 0, 0, 1, 1, fin, &st, &n, &d, &why) || st != 200) { JS_ThrowTypeError(c, "Failed to fetch module %s", name); return 0; }
    char *s = js_malloc(c, n + 1); if (!s) return 0; memcpy(s, d, n); s[n] = 0; t_slice = plat_ms() + 12000; JSModuleDef *m = mod_compile(c, s, n, name, 0); js_free(c, s); return m;
}
static JSValue c_utf8(JSContext *c, JSValueConst t, int n, JSValueConst *a) { (void)t; (void)n; size_t L = 0; if (!JS_IsObject(a[0])) return JS_NewString(c, ""); const u8 *d = JS_GetArrayBuffer(c, &L, a[0]); if (!d && L) return JS_EXCEPTION; if (L >= 3 && d[0] == 0xEF && d[1] == 0xBB && d[2] == 0xBF) { d += 3; L -= 3; } return JS_NewStringLen(c, d ? (const char *)d : "", L); }
static JSValue c_bytes(JSContext *c, JSValueConst t, int n, JSValueConst *a) { (void)t; (void)n; size_t L; const char *s = JS_ToCStringLen(c, &L, a[0]); if (!s) return JS_EXCEPTION; JSValue v = JS_NewArrayBufferCopy(c, (const u8 *)s, L); JS_FreeCString(c, s); return v; }
static JSValue c_random(JSContext *c, JSValueConst t, int n, JSValueConst *a) { (void)t; (void)n; int32_t k = 0; JS_ToInt32(c, &k, a[0]); if (k < 0 || k > 65536) return JS_ThrowRangeError(c, "too many bytes"); u8 *b = js_malloc(c, (size_t)k + 1); if (!b) return JS_EXCEPTION; for (int32_t i = 0; i < k; i += 256) plat_random(b + i, (u32)(k - i > 256 ? 256 : k - i)); JSValue v = JS_NewArrayBufferCopy(c, b, (size_t)k); js_free(c, b); return v; }
static JSValue c_cookie(JSContext *c, JSValueConst t, int n, JSValueConst *a) {
    (void)t; const char *u = JS_ToCString(c, a[0]); if (!u) return JS_EXCEPTION; static char host[96], path[1024], ck[1200]; u16 port; ck[0] = 0; int sec = url_split(u, host, sizeof host, &port, path, sizeof path); JS_FreeCString(c, u); if (!sec || mem_cmp(host, g_host, strlen_(host) + 1)) return JS_NewString(c, "");
    if (n > 1) { const char *v = JS_ToCString(c, a[1]); if (v) { ck[0] = 0; int k = 0; for (; v[k] && k < 590; k++) ck[k] = v[k] < 32 ? ' ' : v[k]; ck[k] = 0; http_cookie_js_set(host, path, ck, sec == 2); JS_FreeCString(c, v); } return JS_UNDEFINED; }
    http_cookie_js_get(host, path, sec == 2, ck, sizeof ck); return JS_NewString(c, ck);
}
static int on_tick(JSRuntime *r, void *o) { (void)r; (void)o; plat_heartbeat++; if (out_of_time()) return 1; return (s32)(plat_ms() - t_slice) > 0; }
static void on_reject(JSContext *c, JSValueConst p, JSValueConst why, JS_BOOL handled, void *o) { (void)p; (void)o; if (handled) return; const char *s = JS_ToCString(c, why); if (s) { note(s); JS_FreeCString(c, s); } else JS_FreeValue(c, JS_GetException(c)); }

/* ---- running ---- */
static JSValue call(const char *name, int n, JSValue *a) { JSValue f = JS_GetPropertyStr(cx, api, name), r = JS_Call(cx, f, JS_UNDEFINED, n, a); JS_FreeValue(cx, f); for (int i = 0; i < n; i++) JS_FreeValue(cx, a[i]); if (JS_IsException(r)) { JSValue e = JS_GetException(cx); const char *s = JS_ToCString(cx, e); if (s) { note(s); JS_FreeCString(cx, s); } else JS_FreeValue(cx, JS_GetException(cx)); JS_FreeValue(cx, e); } return r; }
static void jobs(void) { JSContext *c; t_slice = plat_ms() + 12000; for (int k = 0; k < 200000 && !stopped; k++) { int r = JS_ExecutePendingJob(rt, &c); if (!r) return; if (r < 0) { JSValue e = JS_GetException(c); const char *s = JS_ToCString(c, e); if (s) { note(s); JS_FreeCString(c, s); } else JS_FreeValue(c, JS_GetException(c)); JS_FreeValue(c, e); } plat_heartbeat++; } }
static int prop_str(JSValueConst o, const char *k, char *out, int max) { JSValue v = JS_GetPropertyStr(cx, o, k); out[0] = 0; int n = 0; if (!JS_IsUndefined(v) && !JS_IsNull(v)) { size_t L; const char *s = JS_ToCStringLen(cx, &L, v); if (s) { n = (int)L; int i = 0; for (; s[i] && i < max - 1; i++) out[i] = s[i]; out[i] = 0; JS_FreeCString(cx, s); } } JS_FreeValue(cx, v); return n; }
static int prop_int(JSValueConst o, const char *k) { JSValue v = JS_GetPropertyStr(cx, o, k); int32_t i = 0; JS_ToInt32(cx, &i, v); JS_FreeValue(cx, v); return (int)i; }
static void request(JSValueConst q) {
    static char url[1040], head[1600], method[12], kind[12], mode[12], fin[1024]; int L = prop_str(q, "url", url, sizeof url), st = 0; prop_str(q, "head", head, sizeof head); prop_str(q, "method", method, sizeof method); prop_str(q, "kind", kind, sizeof kind); prop_str(q, "mode", mode, sizeof mode); int id = prop_int(q, "id"), script = kind[0] == 's', cors = mem_cmp(mode, "no-cors", 8) != 0;
    if (say) { char m[44] = ""; cat_(m, script ? "Scripts: " : "Asking: "); int k = strlen_(m); const char *p = url; for (const char *x = url; *x && *x != '?'; x++) if (*x == '/' && x[1] && x[1] != '?') p = x + 1; while (*p && *p != '?' && k < 38) m[k++] = *p++; m[k] = 0; say(1, m); }
    JSValue b = JS_GetPropertyStr(cx, q, "body"); const u8 *bd = 0; size_t bl = 0; const char *bs = 0; if (JS_IsString(b)) { bs = JS_ToCStringLen(cx, &bl, b); bd = (const u8 *)bs; } else if (JS_IsObject(b)) bd = JS_GetArrayBuffer(cx, &bl, b);
    u32 n = 0; const u8 *d = 0; const char *why = 0; fin[0] = 0; int ok = L < 1000 ? do_fetch(method, url, head, bd, (u32)bl, script, cors, fin, &st, &n, &d, &why) : (why = "address too long", 0); if (bs) JS_FreeCString(cx, bs); JS_FreeValue(cx, b);
    int opaque = !script && !cors; JSValue a[7] = { JS_NewInt32(cx, id), JS_NewInt32(cx, st), JS_NewString(cx, ok ? fin : url), JS_NewString(cx, opaque ? "opaque" : "basic"), JS_NewString(cx, ok && !opaque ? heads : ""), ok && !opaque ? JS_NewArrayBufferCopy(cx, d, n) : JS_UNDEFINED, ok ? JS_UNDEFINED : JS_NewString(cx, why ? why : "failed") };
    if (!ok && why) { char m[140] = "blocked: "; cat_(m, why); note(m); } JS_FreeValue(cx, call("reply", 7, a));
}
static void loop(int seconds, int ahead_ms) {                 /* until nothing is left to do */
    stopped = 0; t_end = plat_ms() + (u32)seconds * 1000; t_slice = t_end; JSValue a = JS_NewInt32(cx, ahead_ms); JS_FreeValue(cx, call("begin", 1, &a)); jobs();
    while (!out_of_time()) { t_slice = plat_ms() + 12000; JSValue r = call("next", 0, 0); if (JS_IsException(r)) break; if (JS_IsObject(r)) request(r); else { int32_t k = 0; JS_ToInt32(cx, &k, r); if (!k) { JS_FreeValue(cx, r); break; } } JS_FreeValue(cx, r); jobs(); }
    t_end = plat_ms() + 10000; t_slice = t_end; 
}
static JSMallocState *msz; u32 webjs_used(void) { return msz ? (u32)msz->malloc_size : 0; }
static struct { const char *html, *url, *val; char *out; u32 n, max, r; int i; WebJsState *s; } arg;
static void f(const char *name, JSCFunction *fn, int n, JSValue h) { JS_SetPropertyStr(cx, h, name, JS_NewCFunction(cx, fn, name, n)); }
static void do_open(void *x) {
    (void)x; h_init(); live = 0; n_err = 0; err1[0] = 0; stopped = 0; t_end = plat_ms() + 30000; t_slice = t_end; arg.r = 0;
    static const JSMallocFunctions mf = { m_malloc, m_free, m_realloc, h_size }; rt = JS_NewRuntime2(&mf, 0); if (!rt) return; JS_SetMaxStackSize(rt, 800 << 10); JS_SetGCThreshold(rt, 6 << 20); JS_SetStripInfo(rt, JS_STRIP_SOURCE);   /* (each function would keep a copy of its text) */ JS_SetInterruptHandler(rt, on_tick, 0); JS_SetHostPromiseRejectionTracker(rt, on_reject, 0); JS_SetModuleLoaderFunc(rt, mod_name, mod_load, 0);
    cx = JS_NewContext(rt); if (!cx) return; JSValue g = JS_GetGlobalObject(cx), h = JS_NewObject(cx); f("parse", c_parse, 3, h); f("log", c_log, 1, h); f("now", c_now, 0, h); f("eval", c_eval, 2, h); f("module", c_module, 2, h); f("utf8", c_utf8, 1, h); f("bytes", c_bytes, 1, h); f("random", c_random, 1, h); f("cookie", c_cookie, 1, h); JS_SetPropertyStr(cx, h, "version", JS_NewString(cx, HALCYON_VER));
#ifdef WEBJS_TRACE
    JS_SetPropertyStr(cx, h, "trace", JS_NewInt32(cx, 9));
#endif
   
    JSValue fn = JS_Eval(cx, webjs_page_js, webjs_page_js_len, "page", JS_EVAL_TYPE_GLOBAL), a[2] = { h, g }; if (JS_IsException(fn)) { note("page.js"); return; } api = JS_Call(cx, fn, JS_UNDEFINED, 2, a); JS_FreeValue(cx, fn); JS_FreeValue(cx, h); JS_FreeValue(cx, g);
    if (JS_IsException(api)) { JSValue e = JS_GetException(cx); const char *s = JS_ToCString(cx, e); note(s ? s : "page.js"); return; }
    JSValue b[2] = { JS_NewStringLen(cx, arg.html, arg.n), JS_NewString(cx, arg.url) }; JS_FreeValue(cx, call("boot", 2, b)); loop(40, 3000); live = 1; arg.r = 1;
}
static void enter(void (*fn)(void *)) {
    if (in_run) { live = 0; }                                 /* a crash in the middle of a script left things half done: start afresh */
    in_run = 1; fn == do_open || !rt || !live ? (void)0 : JS_UpdateStackTop(rt); plat_js_call(fn, 0); in_run = 0;
}
int webjs_open(const char *html, u32 n, const char *url, void (*log)(int, const char *)) {
    if (!webjs_ok() || strlen_(url) > 1000) return 0; static char path[1024]; int s = url_split(url, g_host, sizeof g_host, &g_port, path, sizeof path); if (!s) return 0; g_sec = s == 2; g_url[0] = 0; cat_(g_url, url); { char *q = g_url; while (*q && *q != '#') q++; *q = 0; }
    in_run = 0; say = log; arg.html = html; arg.n = n; arg.url = url; enter(do_open); say = 0; return (int)arg.r;
}
static void do_html(void *x) {
    (void)x; JS_UpdateStackTop(rt); arg.r = 0; stopped = 0; t_end = plat_ms() + 10000; t_slice = t_end; JSValue v = call("html", 0, 0); if (JS_IsException(v)) return; size_t L; const char *s = JS_ToCStringLen(cx, &L, v); JS_FreeValue(cx, v); if (!s) return; if (L < arg.max) { memcpy(arg.out, s, L); arg.r = (u32)L; } JS_FreeCString(cx, s);
}
u32 webjs_html(char *out, u32 max) { if (!live || in_run) return 0; int st = stopped; arg.out = out; arg.max = max; calm = 1; enter(do_html); calm = 0; stopped = st; return arg.r; }
static void do_tap(void *x) { (void)x; JS_UpdateStackTop(rt); JSValue a[2] = { JS_NewInt32(cx, arg.i), arg.val ? JS_NewString(cx, arg.val) : JS_UNDEFINED }; t_end = plat_ms() + 10000; stopped = 0; t_slice = t_end; JS_FreeValue(cx, call(arg.val ? "typed" : "tap", 2, a)); loop(20, 2000); }
static void (*tap_log)(int, const char *);
void webjs_tap(int n) { if (!live || in_run) return; say = tap_log; arg.i = n; arg.val = 0; enter(do_tap); say = 0; }
void webjs_type(int n, const char *value) { if (!live || in_run) return; arg.i = n; arg.val = value; enter(do_tap); arg.val = 0; }
static void do_state(void *x) {
    (void)x; JS_UpdateStackTop(rt); WebJsState *s = arg.s; t_end = plat_ms() + 5000; t_slice = t_end; int st = stopped; stopped = 0; JSValue v = call("state", 0, 0); if (JS_IsException(v)) return; s->stopped = st; s->changed = prop_int(v, "dirty"); s->back = prop_int(v, "back"); s->scripts = prop_int(v, "count"); prop_str(v, "nav", s->nav, sizeof s->nav); prop_str(v, "url", s->url, sizeof s->url); prop_str(v, "alerts", s->alerts, sizeof s->alerts);
    static char body[4096]; JSValue p = JS_GetPropertyStr(cx, v, "post"); if (JS_IsObject(p)) { int L = prop_str(p, "body", body, sizeof body); if (L < (int)sizeof body) { prop_str(p, "url", s->nav, sizeof s->nav); s->post_body = body; s->post_len = (u32)L; } } JS_FreeValue(cx, p); JS_FreeValue(cx, v);
}
void webjs_state(WebJsState *s) { memset(s, 0, sizeof *s); if (!live || in_run) return; arg.s = s; calm = 1; enter(do_state); calm = 0; s->errors = n_err; cat_(s->error, err1); }
void webjs_close(void) { live = 0; }                         /* (its memory is simply used again) */
