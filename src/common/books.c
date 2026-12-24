/* Books: reads EPUB and plain-text books from /Books on the SD card, on both screens, and gets
 * free classics from Project Gutenberg. A book is turned into plain text once (kept in
 * /halcyon/books), then read from the card a page at a time, so its size doesn't matter and the
 * page is found again at once. Places are kept in BOOKPOS.TXT. */
#include "text.h"
#include "platform.h"
#include "ui.h"
#include "fat.h"
#include "net.h"
#include "inflate.h"
#include "sound.h"
#include "manga.h"
#include "bsod.h"

int apps_sd(void); void fat_now(u16 *fd, u16 *ft); const char *apps_cfg_dir(void);
int update_get(const char *url, u8 *b, u32 max, u32 *n, void (*tick)(u32 have));
#define BW 304
#define BH 196
#define HDR 16384u
#define NCHAP 330
typedef struct { char name[64]; u32 size; } Book;
#define NBOOK 200
#define IS_DIR 0xFFFFFFFFu                                   /* a folder of pictures (its size) */
static Book bk[NBOOK]; static int nbk, scanned, top_, tab, hot = -1, sel_ = -1; static char status[80];
static void copy(char *o, const char *s, int max) { int k = 0; for (; s[k] && k < max - 1; k++) o[k] = s[k]; o[k] = 0; }
static u32 entity(const char *s, int n) {                      /* what's between & and ; */
    if (n < 2 || s[0] != '#') return html_entity(s, n); u32 v = 0; if (s[1] == 'x' || s[1] == 'X') { for (int i = 2; i < n; i++) { int c = s[i]; v = v * 16 + (u32)(c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0'); } } else for (int i = 1; i < n; i++) v = v * 10 + (u32)(s[i] - '0'); return v < 0x110000 ? v : 0;
}
static int same(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int lo(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int ext(const char *n, const char *e) { int a = strlen_(n), b = strlen_(e); if (a <= b) return 0; for (int i = 0; i < b; i++) if (lo(n[a - b + i]) != e[i]) return 0; return 1; }
static void say(const char *m) { copy(status, m, sizeof status); ui_draw_now(); }
static u8 *area(u32 mb) { u32 n; u8 *h = plat_heap(&n); return h ? h + (mb << 20) : 0; }

/* ---- places and settings: "offset|length|file" ---- */
#define NPOS 60
static struct { u32 at, len; char name[64]; } ps[NPOS]; static int nps, ps_ok; static int size_ = 1, paper;     /* text: 0 small, 1 medium, 2 large; paper: 0 white, 1 sepia, 2 night */
static u32 num(const char **p) { u32 v = 0; while (**p >= '0' && **p <= '9') v = v * 10 + (u32)(*(*p)++ - '0'); return v; }
static void ps_load(void) {
    if (ps_ok || !apps_sd_soon()) return; ps_ok = 1; static char t[NPOS * 90]; u32 got = 0; char p[40] = ""; cat_(p, apps_cfg_dir()); if (p[1]) cat_(p, "/"); cat_(p, "BOOKPOS.TXT"); if (!apps_sd() || !fat_read(p, t, sizeof t - 1, &got)) return; t[got] = 0;
    for (char *l = t; *l;) { char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; const char *q = l; if (!mem_cmp(l, "look ", 5)) { q = l + 5; size_ = (int)(num(&q) % 3); if (*q) q++; paper = (int)(num(&q) % 3); if (*q == ' ') { q++; manga_zoom = (int)(num(&q) % 3); if (*q) q++; manga_rtl = (int)(num(&q) & 1); } } else if (nps < NPOS) { u32 a = num(&q), n; if (*q == '|') { q++; n = num(&q); if (*q == '|') { ps[nps].at = a; ps[nps].len = n; copy(ps[nps++].name, q + 1, 64); } } } *e = sv; l = *e ? e + 1 : e; }
}
static void ps_save(void) { static char t[NPOS * 90]; char n[12]; t[0] = 0; cat_(t, "look "); itoa_(size_, n); cat_(t, n); cat_(t, " "); itoa_(paper, n); cat_(t, n); cat_(t, " "); itoa_(manga_zoom, n); cat_(t, n); cat_(t, manga_rtl ? " 1\n" : " 0\n"); for (int i = 0; i < nps; i++) { itoa_((int)ps[i].at, n); cat_(t, n); cat_(t, "|"); itoa_((int)ps[i].len, n); cat_(t, n); cat_(t, "|"); cat_(t, ps[i].name); cat_(t, "\n"); } u16 fd, ft; fat_now(&fd, &ft); if (apps_sd()) fat_save(apps_cfg_dir(), "BOOKPOS.TXT", t, (u32)strlen_(t), fd, ft); }
static int ps_find(const char *n) { ps_load(); for (int i = 0; i < nps; i++) if (same(ps[i].name, n)) return i; return -1; }
static void ps_set(const char *n, u32 at, u32 len) { int i = ps_find(n); if (i < 0) { if (nps == NPOS) { for (int j = 1; j < NPOS; j++) ps[j - 1] = ps[j]; nps--; } i = nps++; copy(ps[i].name, n, 64); } ps[i].at = at; ps[i].len = len; ps_save(); }

/* ---- a ZIP, read from the card as needed ---- */
static char zpath[224]; static u8 *cdir; static u32 cd_n; static int zn;
static u32 g16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 g32(const u8 *p) { return g16(p) | g16(p + 2) << 16; }
static int zip_open(const char *path) {
    copy(zpath, path, 224); u32 got, size = 0; u8 *b = area(50); if (!b || !fat_read_at(path, 0, b, 16, &got, &size) || size < 100) return 0;
    u32 tail = size > 66000 ? 66000 : size; if (!fat_read_at(path, size - tail, b, tail, &got, &size) || got < 22) return 0;
    for (u32 i = got - 22;; i--) { if (g32(b + i) == 0x06054b50) { u32 off = g32(b + i + 16); cd_n = g32(b + i + 12); zn = (int)g16(b + i + 10); if (cd_n > (1u << 20) || off + cd_n > size) return 0; cdir = area(51); return fat_read_at(path, off, cdir, cd_n, &got, &size) && got == cd_n; } if (!i) return 0; }
}
static u8 *zip_get(const char *name, u32 *n) {                /* unpacked at 56 MB (0: missing or bad), zero-terminated */
    int L = strlen_(name); u8 *p = cdir, *e = cdir + cd_n;
    for (int i = 0; i < zn && p + 46 <= e && g32(p) == 0x02014b50; i++) {
        u32 nl = g16(p + 28); if ((int)nl == L && p + 46 + nl <= e && !mem_cmp(p + 46, name, L)) {
            u32 meth = g16(p + 10), cs = g32(p + 20), us = g32(p + 24), off = g32(p + 42), got, size; u8 h[30], *in = area(52), *out = area(56);
            if ((g16(p + 8) & 1) || cs > (4u << 20) || us > (4u << 20) || !fat_read_at(zpath, off, h, 30, &got, &size) || got != 30 || g32(h) != 0x04034b50) return 0;
            if (!fat_read_at(zpath, off + 30 + g16(h + 26) + g16(h + 28), meth ? in : out, cs, &got, &size) || got != cs) return 0;
            int r = meth == 0 ? (int)cs : meth == 8 ? inflate_raw(in, cs, out, 4u << 20, 0) : -1; if (r < 0) return 0; out[r] = 0; *n = (u32)r; return out;
        }
        p += 46 + nl + g16(p + 30) + g16(p + 32);
    }
    return 0;
}

/* how many pictures the open ZIP has (an EPUB of nothing else is a manga) */
static int zip_pics(void) { int k = 0; const u8 *p = cdir, *e = cdir + cd_n; for (int i = 0; i < zn && p + 46 <= e && g32(p) == 0x02014b50; i++) { int l = (int)g16(p + 28); const char *n = (const char *)p + 46; if (p + 46 + l <= e && l > 4 && (!mem_cmp(n + l - 4, ".jpg", 4) || !mem_cmp(n + l - 4, ".png", 4) || !mem_cmp(n + l - 4, "jpeg", 4) || !mem_cmp(n + l - 4, "webp", 4))) k++; p += 46 + l + (int)g16(p + 30) + (int)g16(p + 32); } return k; }

/* ---- to plain text: paragraphs end with \n; \001 starts a heading, \004 a line that isn't indented, \f a new page ---- */
typedef struct { char magic[4]; u32 src, len, nch; char title[80], author[64]; } Head;
typedef struct { u32 off; char t[44]; } Chap;
static u8 *out_, *txt; static u32 on; static Head hd; static Chap *chp; static int new_doc;
#define OUTMAX (7u << 20)
static void o_ch(char c) { if (on < OUTMAX) txt[on++] = (u8)c; }
static void o_end(void) { while (on && txt[on - 1] == ' ') on--; if (on && (txt[on - 1] == 1 || txt[on - 1] == 4)) on--; if (on && txt[on - 1] != '\n' && txt[on - 1] != '\f') o_ch('\n'); }      /* the paragraph is over */
static void chapter(u32 at, const char *t) { if (hd.nch >= NCHAP) return; Chap *c = &chp[hd.nch++]; c->off = at; copy(c->t, t, 44); }
static int tag_is(const char *t, const char *w) { while (*w && lo(*t) == *w) { t++; w++; } return !*w && !((lo(*t) >= 'a' && lo(*t) <= 'z') || (*t >= '0' && *t <= '9')); }
static void html(const char *s, u32 n) {
    const char *e = s + n; int skip = 0, head = 0, body = 0, pre = 0; u32 hs = 0; o_end(); if (on) o_ch('\f'); new_doc = 1; static char ht[120];
    if (n < 6) return;
    while (s < e) {
        if (*s == '<') {
            if (!mem_cmp(s, "<!--", 4)) { s += 4; while (s < e - 2 && mem_cmp(s, "-->", 3)) s++; s += 3; continue; }
            const char *t = s + 1; int close = *t == '/'; if (close) t++; while (s < e && *s != '>') s++; int self = s > t && s[-1] == '/'; if (s < e) s++;
            if (tag_is(t, "body")) { body = !close; continue; }
            if (tag_is(t, "head") || tag_is(t, "style") || tag_is(t, "script") || tag_is(t, "svg") || tag_is(t, "math")) { if (!self) { skip += close ? -1 : 1; if (skip < 0) skip = 0; } continue; }
            if (skip) continue;
            if (tag_is(t, "br")) { if (on && txt[on - 1] != '\n') { while (on && txt[on - 1] == ' ') on--; if (head) o_ch(' '); else { o_ch('\n'); o_ch(4); } } continue; }
            if ((*t == 'h' || *t == 'H') && t[1] >= '1' && t[1] <= '6') {
                if (!close) { o_end(); o_ch(1); hs = on; head = t[1] - '0'; }
                else if (head) { u32 k = 0; while (on > hs && txt[on - 1] == ' ') on--; for (u32 i = hs; i < on && k < 118; i++) ht[k++] = (char)txt[i]; ht[k] = 0; if (k && (head <= 3 || new_doc)) { chapter(hs - 1, ht); new_doc = 0; } head = 0; o_end(); }
                continue;
            }
            if (tag_is(t, "pre")) { pre = !close; o_end(); continue; }
            if (tag_is(t, "li")) { o_end(); if (!close) { o_ch(4); o_ch((char)0xB7); o_ch(' '); } continue; }
            if (tag_is(t, "hr")) { o_end(); o_ch(4); for (int i = 0; i < 5; i++) { o_ch('*'); o_ch(' '); } o_end(); continue; }
            if (tag_is(t, "td") || tag_is(t, "th")) { if (on && txt[on - 1] != '\n' && txt[on - 1] != ' ') o_ch(' '); continue; }
            if (tag_is(t, "p") || tag_is(t, "div") || tag_is(t, "tr") || tag_is(t, "blockquote") || tag_is(t, "ul") || tag_is(t, "ol") || tag_is(t, "table") || tag_is(t, "section") || tag_is(t, "dt") || tag_is(t, "dd") || tag_is(t, "figure") || tag_is(t, "figcaption")) { if (!head) o_end(); continue; }
            continue;
        }
        if (skip || !body) { s++; continue; }
        u32 cp; if (*s == '&') { int k = 1; while (s + k < e && k < 12 && s[k] != ';' && s[k] != ' ' && s[k] != '<') k++; if (s + k < e && s[k] == ';') { cp = entity(s + 1, k - 1); if (cp) s += k + 1; else { cp = '&'; s++; } } else { cp = '&'; s++; } }
        else cp = utf8_get(&s, e);
        if (cp == 0xAD || cp == 0xFEFF || cp == 0x200B) continue;
        if (pre && cp == '\n') { o_ch('\n'); o_ch(4); continue; }
        if (cp <= ' ' || cp == 0xA0) { if (on && txt[on - 1] > ' ') o_ch(' '); continue; }
        char b[8]; int k = font_put(cp, b); for (int i = 0; i < k; i++) o_ch(b[i]);
    }
    o_end();
}
static int attr(const char *t, const char *e, const char *name, char *o, int max) {      /* an attribute of the tag at t */
    int L = strlen_(name); o[0] = 0; for (; t < e && *t != '>'; t++) if ((u8)t[0] <= ' ' && !mem_cmp(t + 1, name, L)) { const char *q = t + 1 + L; while (*q == ' ') q++; if (*q != '=') continue; q++; while (*q == ' ') q++; char d = *q++; if (d != '"' && d != '\'') continue; int k = 0; while (q < e && *q != d && k < max - 1) { if (*q == '&' && !mem_cmp(q, "&amp;", 5)) { o[k++] = '&'; q += 5; } else o[k++] = *q++; } o[k] = 0; return 1; } return 0;
}
static const char *tag(const char *s, const char *e, const char *name) {                 /* the next <name or <x:name */
    int L = strlen_(name); for (; s < e; s++) if (*s == '<') { const char *t = s + 1, *c = t; while (c < e && ((*c >= 'a' && *c <= 'z') || *c == '-')) c++; if (*c == ':') t = c + 1; if (!mem_cmp(t, name, L) && ((u8)t[L] <= ' ' || t[L] == '>' || t[L] == '/')) return t + L; } return 0;
}
static void tag_text(const char *s, const char *e, const char *name, char *o, int max) { const char *t = tag(s, e, name); if (!t) return; while (t < e && *t != '>') t++; t++; char b[300]; u32 k = 0; while (t < e && *t != '<' && k < 280) { if (*t == '&') { int q = 1; while (q < 10 && t[q] != ';') q++; u32 cp = entity(t + 1, q - 1); if (cp && t[q] == ';') { k += (u32)font_put(cp, b + k); t += q + 1; continue; } } u32 cp = utf8_get(&t, e); if (cp < ' ') cp = ' '; k += (u32)font_put(cp, b + k); } b[k] = 0; copy(o, b, max); }
static void resolve(const char *base, const char *href, char *o, int max) {              /* folder of the OPF + href, %20 and ../ undone */
    int k = 0; for (; base[k] && k < max - 1; k++) o[k] = base[k];
    for (const char *h = href; *h && *h != '#' && k < max - 1;) { if (!mem_cmp(h, "../", 3)) { h += 3; if (k) k--; while (k && o[k - 1] != '/') k--; continue; } if (!mem_cmp(h, "./", 2)) { h += 2; continue; }
        if (*h == '%' && h[1] && h[2]) { int v = 0; for (int i = 1; i < 3; i++) { int c = lo(h[i]); v = v * 16 + (c >= 'a' ? c - 'a' + 10 : c - '0'); } o[k++] = (char)v; h += 3; } else o[k++] = *h++; }
    o[k] = 0;
}
static const char *epub(const char *path) {                   /* 0: fine, else what's wrong */
    u32 n; if (!zip_open(path)) return "This isn't a proper EPUB file";
    char opf[200], base[200]; const char *d = (const char *)zip_get("META-INF/container.xml", &n), *t = d ? tag(d, d + n, "rootfile") : 0; if (!t || !attr(t, d + n, "full-path", opf, 200)) return "This isn't a proper EPUB file";
    d = (const char *)zip_get("META-INF/encryption.xml", &n); if (d && tag(d, d + n, "EncryptedKey")) return "This book is copy-protected";
    d = (const char *)zip_get(opf, &n); if (!d) return "The book's contents are missing"; if (n > (2u << 20) - 1) n = (2u << 20) - 1;
    char *m = (char *)area(60); memcpy(m, d, n); m[n] = 0; const char *e = m + n;
    copy(base, opf, 200); { int k = strlen_(base); while (k && base[k - 1] != '/') k--; base[k] = 0; }
    tag_text(m, e, "title", hd.title, 80); tag_text(m, e, "creator", hd.author, 64);
    const char *sp = tag(m, e, "spine"); if (!sp) return "The book has no pages"; int done = 0, bad = 0;
    while ((sp = tag(sp, e, "itemref")) != 0) {
        char id[100], x[100], href[300], full[300]; if (!attr(sp, e, "idref", id, 100)) continue; const char *it = m; href[0] = 0;
        while ((it = tag(it, e, "item")) != 0) if (attr(it, e, "id", x, 100) && same(x, id)) { attr(it, e, "href", href, 300); break; }
        if (!href[0]) continue; resolve(base, href, full, 300); const u8 *c = zip_get(full, &n); if (!c) { bad++; continue; } html((const char *)c, n);
        if (!(++done & 3)) { char s[60] = "Opening it for the first time: part "; char q[8]; itoa_(done, q); cat_(s, q); say(s); }
    }
    return done && on > 20 ? 0 : bad ? "This book is damaged or copy-protected" : "The book has no text";
}
static const char *plain(const char *path) {                  /* a .txt: lines joined into paragraphs again */
    u8 *b = area(50); u32 n = 0; if (!fat_read(path, b, 6u << 20, &n) || !n) return "Can't read it"; b[n] = 0; char *s = (char *)b; if (n >= 3 && !mem_cmp(s, "\xEF\xBB\xBF", 3)) { s += 3; n -= 3; }
    n = text_to_font(s, n); s[n] = 0; char *e = s + n;
    for (char *l = s; l < e;) {
        while (l < e && (*l == '\n' || *l == '\r')) l++; if (l >= e) break;         /* a block of lines, up to an empty one */
        char *p = l; int lines = 0, shorts = 0, last = 0; while (p < e) { int k = 0; while (p < e && *p != '\n') { if (*p != '\r') k++; p++; } int blank = 1; for (char *q = p - k - (p > l && p[-1] == '\r'); q < p; q++) if (q >= l && *q > ' ') blank = 0; if (blank || !k) break; if (lines && last < 48) shorts++; last = k; lines++; if (p < e) p++; }
        int chap = lines <= 2 && (!mem_cmp(l, "CHAPTER", 7) || !mem_cmp(l, "Chapter", 7) || !mem_cmp(l, "BOOK ", 5) || !mem_cmp(l, "PART ", 5)); if (chap && on) o_ch('\f');
        u32 at = on; int join = chap || lines == 1 || shorts * 3 <= lines; if (chap) o_ch(1); else if (!join) o_ch(4);
        char *q = l; for (int i = 0; i < lines; i++) { while (*q == ' ' || *q == '\t') q++; while (q < e && *q != '\n') { if (*q == '\t') *q = ' '; if (*q != '\r' && (u8)*q >= ' ' && !(*q == ' ' && on && txt[on - 1] == ' ')) o_ch(*q); q++; } if (q < e) q++; if (i + 1 < lines) { if (join) o_ch(' '); else { o_ch('\n'); o_ch(4); } } }
        if (chap) { char h[120]; u32 k = 0; for (u32 i = at + 1; i < on && k < 118; i++) h[k++] = (char)txt[i]; h[k] = 0; chapter(at, h); }
        o_end(); if (p <= l) p = l + 1; l = p;
    }
    return on ? 0 : "This file is empty";
}

/* ---- the open book ---- */
static char cache[60], bname[64]; static Chap chaps[NCHAP]; static u32 at, next_, hist[80]; static int nh, menu, ctop; static u32 saved_ms;
static u32 hash(const char *s) { u32 h = 5381; for (; *s; s++) h = h * 33 ^ (u8)*s; return h; }
typedef struct { u8 kind; s16 x, y; char t[64]; } Row;        /* kind 1: heading */
static Row row[64]; static int nrow;
static const u8 adv[3] = { 6, 9, 12 }, lh_[3] = { 11, 16, 21 };
/* lays out the page that starts at `from`; keep: into row[]. Returns where the next one starts */
static u32 layout(u32 from, int keep) {
    static char w[7000]; u32 got = 0, size; u32 a = from ? from - 1 : 0; if (!fat_read_at(cache, HDR + a, w, sizeof w - 1, &got, &size)) got = 0; if (HDR + a + got > HDR + hd.len) got = hd.len > a ? hd.len - a : 0; w[got] = 0;
    char *p = w + (from ? 1 : 0), *e = w + got; int start = !from || w[0] == '\n' || w[0] == '\f'; int n = 0, scr = 0, y = 10, A = adv[size_], H = lh_[size_], any = 0; if (keep) nrow = 0;
    while (p < e) {
        if (*p == '\f') { if (any) break; p++; start = 1; continue; }
        if (*p == '\n') { p++; start = 1; continue; }
        int kind = 0, ind = 0; char *q = p; if (start) { if (*q == 1) { kind = 1; q++; } else if (*q == 4) q++; else ind = 2; } else { char *b = p; while (b > w && b[-1] != '\n' && b[-1] != '\f') b--; if (*b == 1) kind = 1; }
        int wd = scr ? 320 - 20 : 400 - 28, bot = scr ? 480 - 20 : 232, cols = wd / A; if (cols > 62) cols = 62;
        if (kind && start && any && y > (scr ? 254 : 14)) y += H / 2;
        if (y + H > bot) { if (scr) break; scr = 1; y = 246; continue; }                                /* on to the lower screen */
        if (kind && start && scr && y + 3 * H > bot) break;                                           /* no heading alone at the bottom */
        int k = 0, brk = 0; while (q + k < e && q[k] != '\n' && k < cols - ind) { if (q[k] == ' ') brk = k; k++; }
        int len = k, end = q + k >= e || q[k] == '\n'; if (!end && q[k] != ' ') { if (brk) len = brk; else if (k > 1) len = k; }
        if (keep && nrow < 64) { Row *r = &row[nrow++]; r->kind = (u8)kind; int j = 0; for (int i = 0; i < ind; i++) r->t[j++] = ' '; for (int i = 0; i < len && j < 63; i++) r->t[j++] = q[i]; r->t[j] = 0; r->x = (s16)((scr ? 50 : 14) + (kind ? (wd - j * A) / 2 : 0)); r->y = (s16)y; }
        y += H; any = 1; p = q + len; while (p < e && *p == ' ') p++; start = 0; if (p < e && *p == '\n') { p++; start = 1; if (kind) y += H / 2; } n++; if (n > 62) break;
    }
    u32 nx = a + (u32)(p - w); if (nx <= from) nx = from + 1; if (nx > hd.len) nx = hd.len; return nx;
}
static void page(u32 to) { at = to >= hd.len ? (hd.len ? hd.len - 1 : 0) : to; next_ = layout(at, 1); ui_dirty(); if (plat_ms() - saved_ms > 20000) { saved_ms = plat_ms(); ps_set(bname, at, hd.len); } }
static void fwd(void) { if (next_ >= hd.len) return; if (nh == 80) { for (int i = 1; i < 80; i++) hist[i - 1] = hist[i]; nh--; } hist[nh++] = at; page(next_); }
static void back(void) {
    if (!at) return; if (nh) { page(hist[--nh]); return; }
    u32 s = at > 3600 ? at - 3600 : 0; if (s) { static char w[1200]; u32 g = 0, z; fat_read_at(cache, HDR + s, w, sizeof w, &g, &z); u32 i = 0; while (i < g && w[i] != '\n') i++; if (i < g) s += i + 1; }
    for (int g = 0; g < 40; g++) { u32 n = layout(s, 0); if (n >= at) break; s = n; } if (s >= at) s = at - 1; page(s);
}
static void jump(u32 to) { nh = 0; page(to); }
/* the medium and large letters: the small ones enlarged and smoothed, made once */
static u8 big[2][224][20 * 12]; static u8 have_[2][224]; extern const u8 *gfx_glyph(u8 ch, int *rows, int *up);
static void make(int z, u8 ch) {
    int rows, up; const u8 *g = gfx_glyph(ch, &rows, &up); static u8 b[12][8], d[24][16]; memset(b, 0, sizeof b); for (int r = 0; r < rows; r++) for (int i = 0; i < 5; i++) if (g[r] & (0x10 >> i)) b[r + 2 - up][i + 1] = 1;
    #define B(y, x) ((y) < 0 || (y) > 11 || (x) < 0 || (x) > 7 ? 0 : b[y][x])
    for (int y = 0; y < 12; y++) for (int x = 0; x < 8; x++) { int c = B(y, x), u = B(y - 1, x), l = B(y, x - 1), r = B(y, x + 1), w = B(y + 1, x); d[2 * y][2 * x] = (u8)(l == u && l != w && u != r ? l : c); d[2 * y][2 * x + 1] = (u8)(u == r && u != l && r != w ? r : c); d[2 * y + 1][2 * x] = (u8)(w == l && w != r && l != u ? l : c); d[2 * y + 1][2 * x + 1] = (u8)(r == w && r != u && w != l ? r : c); }
    int W = z ? 12 : 9, H = z ? 20 : 15; u8 *o = big[z][ch - 32];                                  /* from 12x20 (columns 2..13) */
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { int s = 0; for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) { int sx = 2 + ((x * 8 + i * 2 + 1) * 12 / W) / 8, sy = ((y * 8 + j * 2 + 1) * 20 / H) / 8; if (sy < 24 && sx < 16) s += d[sy][sx]; } o[y * 12 + x] = (u8)(s * 2); }
    have_[z][ch - 32] = 1;
}
static void text(int x, int y, const char *s, u16 c, u16 bg, int bold) {
    if (!size_) { gfx_text(x, y + 2, s, c); if (bold) gfx_text(x + 1, y + 2, s, c); return; }
    static u16 ramp[33]; for (int i = 0; i <= 32; i++) ramp[i] = gfx_mix(bg, c, i);
    int z = size_ - 1, W = z ? 12 : 9, H = z ? 20 : 15; for (; *s; s++, x += W) { u8 k = (u8)*s; if (k <= 32) continue; if (!have_[z][k - 32]) make(z, k); const u8 *g = big[z][k - 32]; if (x < 0 || x + W + 1 > VW || y < 0 || y + H > VH) continue; for (int j = 0; j < H; j++) { u16 *d = gfx_fb + (y + j) * VW + x; for (int i = 0; i < W; i++) { int a = g[j * 12 + i]; if (a) { if (a > 16 || d[i] == bg) d[i] = ramp[a]; if (bold) d[i + 1] = ramp[a]; } } } }
}
static const u16 papers[3][3] = { { RGB(252,252,248), RGB(24,24,28), RGB(140,140,146) }, { RGB(244,232,206), RGB(66,46,28), RGB(158,132,98) }, { RGB(16,17,22), RGB(196,192,180), RGB(96,98,110) } };      /* paper, ink, faint */
static int chap_now(void) { int c = -1; for (u32 i = 0; i < hd.nch; i++) if (chaps[i].off < next_) c = (int)i; return c; }
static void f_draw(void) {
    const u16 *p = papers[paper]; gfx_noclip(); gfx_fill(0, 0, VW, VH, p[0]); gfx_fill(0, 240, 40, 240, C_BLACK); gfx_fill(360, 240, 40, 240, C_BLACK);
    for (int i = 0; i < nrow; i++) text(row[i].x, row[i].y, row[i].t, p[1], p[0], row[i].kind);
    char t[80] = "", n[8]; itoa_(hd.len ? (int)((unsigned long long)next_ * 100 / hd.len) : 0, n); int c = chap_now(); if (c >= 0) { copy(t, chaps[c].t, 42); } gfx_text(50, 467, t, p[2]); cat_(n, "%"); gfx_text(350 - gfx_textw(n), 467, n, p[2]);
    if (!menu) return;
    gfx_fill(40, 240, 320, 240, C_FACE); gfx_bevel(40, 240, 320, 240, 0); gfx_clip(46, 244, 270, 12); gfx_text(48, 246, hd.title[0] ? hd.title : bname, C_TEXT); gfx_text(49, 246, hd.title[0] ? hd.title : bname, C_TEXT); gfx_noclip(); gfx_clip(46, 256, 270, 12); gfx_text(48, 258, hd.author, C_SHADOW); gfx_noclip(); gfx_button(318, 244, 38, 18, 0, "Back");
    static const char *const sz[3] = { "Small", "Medium", "Large" }, *const pp[3] = { "White", "Sepia", "Night" };
    for (int i = 0; i < 3; i++) { gfx_button(46 + i * 50, 272, 49, 18, size_ == i, sz[i]); gfx_button(204 + i * 50, 272, 49, 18, paper == i, pp[i]); }
    gfx_fill(48, 300, 304, 6, C_SHADOW); int k = hd.len ? (int)((unsigned long long)at * 296 / hd.len) : 0; gfx_fill(48, 300, k + 4, 6, C_SEL); gfx_button(46 + k, 296, 10, 14, 0, 0);
    gfx_fill(46, 316, 292, 138, C_PAPER); gfx_bevel(46, 316, 292, 138, 1); for (int i = 0; i < 9 && ctop + i < (int)hd.nch; i++) { int q = ctop + i, y = 319 + i * 15; if (q == c) gfx_fill(48, y - 1, 288, 14, C_SEL); gfx_clip(48, y, 288, 12); gfx_text(54, y + 2, chaps[q].t, q == c ? C_WHITE : C_TEXT); gfx_noclip(); } if (!hd.nch) gfx_text(54, 324, "This book has no list of chapters", C_SHADOW);
    gfx_button(340, 316, 14, 69, 0, "-"); gfx_button(340, 385, 14, 69, 0, "+"); gfx_button(46, 458, 150, 18, 0, "Close the book"); gfx_button(202, 458, 152, 18, 0, "Go on reading");
}
static void shut(void) { ps_set(bname, at, hd.len); menu = 0; ui_fullscreen(0); ui_dirty(); }
static int slide;
static void slide_to(int x) { int k = x - 51; k = k < 0 ? 0 : k > 296 ? 296 : k; at = (u32)((unsigned long long)hd.len * (u32)k / 296); if (at >= hd.len && hd.len) at = hd.len - 1; }
static void f_press(int x, int y) {
    slide = 0;
    if (!menu) { if (y < 240) return; if (x < 130) back(); else if (x > 270) fwd(); else { menu = 1; int c = chap_now(); ctop = c > 4 ? c - 4 : 0; } return; }
    if (y < 264 && x > 316) { menu = 0; return; } if (y >= 272 && y < 290) { if (x < 196) size_ = (x - 46) / 50 % 3; else if (x >= 204) paper = (x - 204) / 50 % 3; nh = 0; page(at); return; }
    if (y >= 292 && y < 312) { slide = 1; slide_to(x); return; }
    if (y >= 316 && y < 454) { if (x >= 340) { ctop += y < 385 ? -8 : 8; if (ctop > (int)hd.nch - 9) ctop = (int)hd.nch - 9; if (ctop < 0) ctop = 0; return; } int k = ctop + (y - 318) / 15; if (k < (int)hd.nch && k < ctop + 9) { menu = 0; jump(chaps[k].off); } return; }
    if (y >= 458) { if (x < 200) shut(); else menu = 0; }
}
static void f_drag(int x, int y) { (void)y; if (slide) { slide_to(x); ui_dirty(); } }
static void f_release(int x, int y) { (void)x; (void)y; if (slide) { slide = 0; static char w[1200]; u32 g = 0, z; u32 s = at; if (s) { fat_read_at(cache, HDR + s, w, sizeof w, &g, &z); u32 i = 0; while (i < g && w[i] != '\n') i++; if (i + 1 < g) s += i + 1; } jump(s); } }
static void f_keys(u32 d, u32 held, int cx, int cy) {
    (void)cy; static int was; int c = cx > 60 ? 1 : cx < -60 ? -1 : 0; if (d & (BTN_RIGHT | BTN_R | BTN_DOWN) || (c == 1 && was != 1)) { menu = 0; fwd(); } else if (d & (BTN_LEFT | BTN_L | BTN_UP) || (c == -1 && was != -1)) { menu = 0; back(); } was = c;
    if (d & (BTN_X | BTN_START)) menu = !menu; if (d & BTN_B) { if (menu) menu = 0; else shut(); } (void)held;
}
static const UiFull full = { f_draw, f_press, f_drag, f_release, f_keys };
static void manga_closed(int page_, int pages) { ps_set(bname, (u32)page_, (u32)pages); }
static int manga_file(const char *path, int dir) {           /* 1: open */
    say("Opening..."); if (!dir && !zip_open(path)) { say(ext(path, ".cbz") ? "This isn't a proper CBZ file" : "This isn't a proper ZIP file"); sound_play(SND_ERROR); return 0; }
    int i = ps_find(bname); const char *why = manga_open(path, dir, cdir, cd_n, zn, i >= 0 ? (int)ps[i].at - 1 : 0, manga_closed); if (why) { say(why); sound_play(SND_ERROR); return 0; } status[0] = 0; return 1;
}
int books_open_file(const char *path) {
    const char *b = path; for (const char *p = path; *p; p++) if (*p == '/') b = p + 1; copy(bname, b, 64); FatEnt fe; status[0] = 0;
    if (!apps_sd() || !fat_stat(path, &fe)) { say("Can't find that book"); return 0; }
    if (fe.dir || ext(path, ".cbz") || ext(path, ".zip")) return manga_file(path, fe.dir); if (ext(path, ".cbr")) { say("CBR files can't be opened: turn it into CBZ first"); sound_play(SND_ERROR); return 0; }
    copy(cache, "/halcyon/books/", 60); { static const char hx[] = "0123456789ABCDEF"; u32 h = hash(path); int k = strlen_(cache); for (int i = 28; i >= 0; i -= 4) cache[k++] = hx[h >> i & 15]; cache[k] = 0; cat_(cache, ".HBK"); }
    out_ = area(62); if (!out_) return 0; u32 got = 0, size; int ok = fat_read_at(cache, 0, out_, HDR, &got, &size) && got == HDR && !mem_cmp(out_, "HBK2", 4) && ((Head *)out_)->src == fe.size && size == HDR + ((Head *)out_)->len && ((Head *)out_)->nch <= NCHAP;
    if (!ok) {
        say("Opening it for the first time..."); memset(&hd, 0, sizeof hd); memset(out_, 0, HDR); chp = (Chap *)(out_ + 256); txt = out_ + HDR; on = 0; const char *why = ext(path, ".epub") ? epub(path) : plain(path);
        if (ext(path, ".epub") && zn && cdir) { int k = zip_pics(); if (k >= 5 && (why ? !same(why, "This book is copy-protected") : on < (u32)k * 60)) return manga_file(path, 0); }
        if (why) { say(why); sound_play(SND_ERROR); return 0; }
        memcpy(hd.magic, "HBK2", 4); hd.src = fe.size; hd.len = on; memcpy(out_, &hd, sizeof hd); FatEnt x; u16 fd, ft; fat_now(&fd, &ft); if (!fat_stat("/halcyon", &x)) fat_mkdir("/", "halcyon", fd, ft); if (!fat_stat("/halcyon/books", &x)) fat_mkdir("/halcyon", "books", fd, ft);
        if (!fat_save("/halcyon/books", cache + 15, out_, HDR + on, fd, ft)) { char m[80] = "Not opened: "; cat_(m, fat_write_error()); say(m); sound_play(SND_ERROR); return 0; }
    }
    memcpy(&hd, out_, sizeof hd); memcpy(chaps, out_ + 256, sizeof chaps); for (int i = 0; i < NCHAP; i++) chaps[i].t[43] = 0; hd.title[79] = 0; hd.author[63] = 0;
    int i = ps_find(bname); nh = 0; menu = 0; saved_ms = plat_ms(); status[0] = 0; page(i >= 0 && ps[i].at < hd.len ? ps[i].at : 0); ui_fullscreen(&full); return 1;
}

/* ---- the shelf ---- */
static void scan(void) {
    scanned = 1; nbk = 0; top_ = 0; sel_ = -1; FatEnt *e = (FatEnt *)(void *)area(16); int n = apps_sd() ? fat_list("/Books", e, 600) : 0;
    for (int i = 0; i < n && nbk < NBOOK; i++) if (!e[i].dir && e[i].name[0] != '.' && (ext(e[i].name, ".epub") || ext(e[i].name, ".txt") || ext(e[i].name, ".cbz") || ext(e[i].name, ".zip") || ext(e[i].name, ".cbr"))) { copy(bk[nbk].name, e[i].name, 64); bk[nbk++].size = e[i].size; }
        else if (e[i].dir && e[i].name[0] != '.') { char p[80] = "/Books/"; cat_(p, e[i].name); if (manga_is_folder(p)) { copy(bk[nbk].name, e[i].name, 64); bk[nbk++].size = IS_DIR; } }
}
/* free classics (Project Gutenberg's numbers); a search shows others */
typedef struct { u32 id; char t[72], a[40]; } Find; static Find fd_[60]; static int nfd, searched; static char query[60];
static const struct { u16 id; const char *t, *a; } cl[] = {
    { 1342, "Pride and Prejudice", "Jane Austen" }, { 11, "Alice's Adventures in Wonderland", "Lewis Carroll" }, { 1661, "The Adventures of Sherlock Holmes", "Arthur Conan Doyle" }, { 84, "Frankenstein", "Mary Shelley" }, { 345, "Dracula", "Bram Stoker" },
    { 120, "Treasure Island", "Robert Louis Stevenson" }, { 35, "The Time Machine", "H. G. Wells" }, { 36, "The War of the Worlds", "H. G. Wells" }, { 164, "Twenty Thousand Leagues under the Sea", "Jules Verne" }, { 103, "Around the World in Eighty Days", "Jules Verne" },
    { 74, "The Adventures of Tom Sawyer", "Mark Twain" }, { 76, "Adventures of Huckleberry Finn", "Mark Twain" }, { 55, "The Wonderful Wizard of Oz", "L. Frank Baum" }, { 16, "Peter Pan", "J. M. Barrie" }, { 236, "The Jungle Book", "Rudyard Kipling" },
    { 215, "The Call of the Wild", "Jack London" }, { 910, "White Fang", "Jack London" }, { 289, "The Wind in the Willows", "Kenneth Grahame" }, { 113, "The Secret Garden", "Frances Hodgson Burnett" }, { 45, "Anne of Green Gables", "L. M. Montgomery" },
    { 514, "Little Women", "Louisa May Alcott" }, { 46, "A Christmas Carol", "Charles Dickens" }, { 98, "A Tale of Two Cities", "Charles Dickens" }, { 1400, "Great Expectations", "Charles Dickens" }, { 1260, "Jane Eyre", "Charlotte Bronte" },
    { 768, "Wuthering Heights", "Emily Bronte" }, { 2701, "Moby Dick", "Herman Melville" }, { 43, "Dr Jekyll and Mr Hyde", "Robert Louis Stevenson" }, { 2852, "The Hound of the Baskervilles", "Arthur Conan Doyle" }, { 174, "The Picture of Dorian Gray", "Oscar Wilde" },
    { 1184, "The Count of Monte Cristo", "Alexandre Dumas" }, { 1257, "The Three Musketeers", "Alexandre Dumas" }, { 996, "Don Quixote", "Miguel de Cervantes" }, { 2591, "Grimms' Fairy Tales", "The Brothers Grimm" }, { 1727, "The Odyssey", "Homer" },
    { 5200, "Metamorphosis", "Franz Kafka" }, { 1513, "Romeo and Juliet", "William Shakespeare" }, { 1524, "Hamlet", "William Shakespeare" }, { 132, "The Art of War", "Sun Tzu" }, { 2680, "Meditations", "Marcus Aurelius" } };
#define NCL (int)(sizeof cl / sizeof cl[0])
static void classics(void) { nfd = 0; searched = 0; for (int i = 0; i < NCL; i++) { fd_[nfd].id = cl[i].id; copy(fd_[nfd].t, cl[i].t, 72); copy(fd_[nfd++].a, cl[i].a, 40); } }
static char getting[72]; static void tick(u32 have) { char m[80] = "", n[12]; itoa_((int)(have / 1024), n); cat_(m, n); cat_(m, " KB of "); int k = strlen_(m); copy(m + k, getting, 60); say(m); }
static int need_net(void) { if (net_cfg.up) return 1; say("Not online: join Wi-Fi first"); sound_play(SND_ERROR); return 0; }
static void search(int ok) {
    if (!ok || !query[0] || !need_net()) return; static char u[400]; copy(u, "https://www.gutenberg.org/ebooks/search.opds/?query=", 400); int k = strlen_(u); for (const char *q = query; *q && k < 380; q++) k += font_url((u8)*q, u + k); u[k] = 0;
    say("Asking Project Gutenberg..."); u8 *b = area(20); u32 n = 0; int st = update_get(u, b, (2u << 20) - 1, &n, 0); if (st != 200) { say(st > 0 ? "Project Gutenberg can't search right now" : "Can't reach Project Gutenberg"); sound_play(SND_ERROR); return; }
    b[n] = 0; const char *s = (const char *)b, *e = s + n; nfd = 0; searched = 1; top_ = 0;
    while (nfd < 60 && (s = tag(s, e, "entry")) != 0) {        /* each has an id or a link with ebooks/NUMBER in it */
        const char *z = s; while (z < e && mem_cmp(z, "</entry", 7)) z++; u32 id = 0; for (const char *p = s; p < z && !id; p++) if (!mem_cmp(p, "ebooks/", 7) && p[7] >= '0' && p[7] <= '9') { const char *q = p + 7; id = num(&q); if (*q != '.' && *q != '"' && *q != '<' && *q != '/') id = 0; }
        Find *f = &fd_[nfd]; f->t[0] = f->a[0] = 0; tag_text(s, z, "title", f->t, 72); tag_text(s, z, "content", f->a, 40); if (!f->a[0]) tag_text(s, z, "name", f->a, 40); f->id = id; if (id && f->t[0]) nfd++; s = z;
    }
    say(nfd ? "Tap a book to get it" : "Nothing found"); sound_play(SND_DING);
}
static void fetch(int i) {
    if (!need_net()) return; Find *f = &fd_[i]; copy(getting, f->t, 72); char nm[64]; int k = 0; for (const char *p = f->t; *p && k < 52; p++) nm[k++] = *p == '/' || *p == '\\' || *p == ':' || *p == '*' || *p == '?' || *p == '"' || *p == '<' || *p == '>' || *p == '|' ? '-' : *p; while (k && (nm[k - 1] == ' ' || nm[k - 1] == '.')) k--; nm[k] = 0; cat_(nm, ".epub");
    char p[80] = "/Books/"; cat_(p, nm); FatEnt x; if (fat_stat(p, &x)) { books_open_file(p); return; }
    say("Getting it..."); u8 *b = area(50); u32 n = 0; char id[12]; itoa_((int)f->id, id); static char u[160]; int st = 0;
    for (int t = 0; t < 2 && st != 200; t++) { copy(u, "https://www.gutenberg.org/ebooks/", 160); cat_(u, id); cat_(u, t ? ".epub.images" : ".epub.noimages"); st = update_get(u, b, 12u << 20, &n, tick); if (st == 200 && (n < 100 || g32(b) != 0x04034b50)) st = 1; if (st <= 0) break; }
    if (st != 200) { say(st <= 0 ? "Can't reach Project Gutenberg" : "Project Gutenberg didn't give the book"); sound_play(SND_ERROR); return; }
    u16 fd, ft; fat_now(&fd, &ft); if (!fat_stat("/Books", &x)) fat_mkdir("/", "Books", fd, ft); if (!fat_save("/Books", nm, b, n, fd, ft)) { char m[80] = "Not saved: "; cat_(m, fat_write_error()); say(m); sound_play(SND_ERROR); return; }
    scan(); sound_play(SND_DING); books_open_file(p);
}
/* a link to a book or manga in Web: saved to /Books a piece at a time (any size), then opened. B stops. */
int books_download(const char *url) {
    ui_open(APP_BOOKS, 0); if (!need_net()) return 0; if (!apps_sd()) { say("Put an SD card in first"); sound_play(SND_ERROR); return 0; }
    static char u[1024], path[1024], nm[64]; int e = 0, s, k = 0; copy(u, url, 1024); while (u[e] && u[e] != '?' && u[e] != '#') e++; s = e; while (s && u[s - 1] != '/') s--; int dot = e; while (dot > s && u[dot] != '.') dot--;
    for (int i = s; i < dot && k < 54; i++) { int c = (u8)u[i]; if (c == '%' && i + 2 < dot) { int a = lo(u[i + 1]), b = lo(u[i + 2]); a = a >= 'a' ? a - 'a' + 10 : a - '0'; b = b >= 'a' ? b - 'a' + 10 : b - '0'; c = (a & 15) << 4 | (b & 15); i += 2; } if (c == '+') c = ' '; if (c < 32 || c > 126 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '-'; nm[k++] = (char)c; }
    while (k && (nm[k - 1] == ' ' || nm[k - 1] == '.')) k--; if (!k) nm[k++] = 'B'; nm[k] = 0; for (int i = dot; i < e && k < 60; i++) nm[k++] = (char)lo(u[i]); nm[k] = 0;
    static char done[80], part[80]; copy(done, "/Books/", 80); cat_(done, nm); copy(part, "/Books/", 80); cat_(part, "getting.part"); FatEnt x; if (fat_stat(done, &x)) return books_open_file(done);
    u16 fd, ft; fat_now(&fd, &ft); if (!fat_stat("/Books", &x)) fat_mkdir("/", "Books", fd, ft); if (!fat_save("/Books", "getting.part", "", 0, fd, ft)) { char m[80] = "Not saved: "; cat_(m, fat_write_error()); say(m); sound_play(SND_ERROR); return 0; }
    say("Getting it..."); http_stream_take(); u8 *b = area(16); u32 got = 0, fill = 0, total = 0, drawn = 0, last = plat_ms(); int st = 0, tries = 0, ok = 0; const char *why = 0;
    while (!ok && !why) {
        for (int hop = 0; hop < 8; hop++) {                  /* connect (again: from where it was) */
            char host[100]; const char *q = u; int sec = 0, port = 80; st = 0; if (!mem_cmp(q, "https://", 8)) { sec = 1; port = 443; q += 8; } else if (!mem_cmp(q, "http://", 7)) q += 7; else break;
            k = 0; while (*q && *q != '/' && *q != ':' && k < 99) host[k++] = *q++; host[k] = 0; if (*q == ':') { q++; port = (int)num(&q); } k = 0; if (*q != '/') path[k++] = '/'; while (*q && *q != '#' && k < 1023) path[k++] = *q++; path[k] = 0;
            st = http_stream_open2(host, (u16)port, path, got + fill, sec, 0); if (st < 300 || st >= 400 || !http_location[0]) break;
            http_stream_close(); static char t[1024]; t[0] = 0; if (http_location[0] == '/') { cat_(t, sec ? "https:" : "http:"); if (http_location[1] != '/') { cat_(t, "//"); cat_(t, host); } } k = strlen_(t); for (int i = 0; http_location[i] && k < 1023; i++) t[k++] = http_location[i]; t[k] = 0; copy(u, t, 1024); st = 0;
        }
        if (st != 206 && !(st == 200 && !(got + fill))) { http_stream_close(); if (st <= 0 && ++tries < 5) continue; why = st == 404 ? "The site doesn't have that file" : st <= 0 ? "The connection was lost" : "The site didn't give the file"; break; }
        if (http_stream_total) total = http_stream_total; last = plat_ms();
        for (;;) {
            int r = http_stream_read(b + fill, (1u << 20) - fill > 16384 ? 16384 : (1u << 20) - fill, 50); plat_heartbeat++; if (r > 0) { fill += (u32)r; last = plat_ms(); tries = 0; }
            int end = r == 0 && (!total || got + fill >= total); if (fill == 1u << 20 || (end && fill)) { if (!fat_append(part, b, fill)) { why = fat_write_error(); break; } got += fill; fill = 0; }
            if (end) { ok = 1; break; } if (r == 0 || r == -1 || plat_ms() - last > 20000) { http_stream_close(); if (++tries >= 5) why = "The connection was lost"; break; }
            if (plat_buttons() & BTN_B) { why = "Stopped"; break; }
            if (plat_ms() - drawn > 300) { char m[80] = "", n[12]; drawn = plat_ms(); u32 h = (got + fill) / 104858; itoa_((int)(h / 10), n); cat_(m, n); cat_(m, "."); itoa_((int)(h % 10), n); cat_(m, n); if (total) { cat_(m, " of "); itoa_((int)((total + 524288) >> 20), n); cat_(m, n); } cat_(m, " MB (B stops): "); k = strlen_(m); copy(m + k, nm, 80 - k); say(m); }
        }
    }
    http_stream_close(); if (!why) { u8 h[4]; u32 g = 0, z; if (got < 100 || !fat_read_at(part, 0, h, 4, &g, &z) || (h[0] != 'P' && !ext(nm, ".txt"))) why = "The site sent something else, not a book"; else if (!fat_rename(part, nm)) why = "Saved, but it couldn't be renamed"; }
    if (why) { char m[80] = "Not saved: "; k = strlen_(m); copy(m + k, why, 80 - k); if (fat_stat(part, &x)) fat_erase(part, 0); say(m); sound_play(SND_ERROR); return 0; }
    tab = 0; scan(); sound_play(SND_DING); return books_open_file(done);
}
static void b_draw(int cx, int cy) {
    gfx_fill(cx, cy, BW, BH, C_FACE); gfx_button(cx + 2, cy + 2, 76, 16, tab == 0, "My books"); gfx_button(cx + 80, cy + 2, 76, 16, tab == 1, "Get books"); if (tab) gfx_button(cx + 198, cy + 2, 52, 16, hot == 1, "Search"); gfx_button(cx + 252, cy + 2, 50, 16, hot == 2, tab ? "Classics" : "Rescan");
    int n = tab ? nfd : nbk; gfx_fill(cx + 2, cy + 21, BW - 18, 159, C_PAPER); gfx_bevel(cx + 2, cy + 21, BW - 18, 159, 1);
    for (int i = 0; i < 7 && top_ + i < n; i++) {
        int k = top_ + i, y = cy + 24 + i * 22; gfx_clip(cx + 4, y, BW - 22, 22); if (hot == 10 + i) gfx_fill(cx + 4, y - 1, BW - 22, 21, C_SEL); u16 a = hot == 10 + i ? C_WHITE : C_TEXT; char t[80];
        static const u16 sp[5] = { RGB(150,50,44), RGB(40,92,140), RGB(44,120,76), RGB(150,110,40), RGB(100,60,130) }; u16 c = sp[hash(tab ? fd_[k].t : bk[k].name) % 5]; gfx_fill(cx + 7, y, 12, 18, c); gfx_vline(cx + 9, y, 18, gfx_mix(c, C_BLACK, 12)); gfx_fill(cx + 12, y + 4, 5, 2, gfx_mix(c, C_WHITE, 20)); gfx_hline(cx + 8, y + 17, 11, RGB(236,232,216));
        if (tab) { gfx_text(cx + 25, y + 1, fd_[k].t, a); gfx_text(cx + 25, y + 11, fd_[k].a, hot == 10 + i ? a : C_SHADOW); }
        else { copy(t, bk[k].name, 64); int L = strlen_(t); while (L && t[L] != '.') L--; if (L && bk[k].size != IS_DIR) t[L] = 0; gfx_text(cx + 25, y + 1, t, a); int q = ps_find(bk[k].name); char m[30] = ""; if (q < 0 || !ps[q].len) cat_(m, "Not started"); else { int pc = (int)((unsigned long long)ps[q].at * 100 / ps[q].len); itoa_(pc, m); cat_(m, "% read"); gfx_fill(cx + 110, y + 13, 100, 4, gfx_mix(C_PAPER, C_TEXT, 6)); gfx_fill(cx + 110, y + 13, pc, 4, C_SEL); } gfx_text(cx + 25, y + 11, m, hot == 10 + i ? a : C_SHADOW); }
        gfx_noclip();
    }
    if (!n) { gfx_text(cx + 10, cy + 30, tab ? "Tap Search to look for a book." : "No books yet. Tap Get books, or copy EPUB, TXT", C_SHADOW); if (!tab) gfx_text(cx + 10, cy + 42, "or CBZ (manga) files to /Books on the SD card.", C_SHADOW); }
    int sx = cx + BW - 14; gfx_button(sx, cy + 21, 12, 79, 0, 0); gfx_button(sx, cy + 100, 12, 80, 0, 0); for (int k = 0; k < 4; k++) { gfx_hline(sx + 6 - k, cy + 58 + k, 2 * k + 1, C_TEXT); gfx_hline(sx + 6 - k, cy + 142 - k, 2 * k + 1, C_TEXT); }
    gfx_clip(cx + 4, cy + 182, BW - 8, 13); gfx_text(cx + 6, cy + 185, status[0] ? status : tab ? searched ? "Found at Project Gutenberg" : "Free classics from Project Gutenberg" : "In a book: tap a side to turn, the middle: menu", C_SHADOW); gfx_noclip();
}
static void b_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl; int n = tab ? nfd : nbk; if (y < 19) { if (x < 79) tab = 0; else if (x < 158) tab = 1; else if (x >= 252) { hot = 2; if (tab) classics(); else scan(); } else if (x >= 198 && tab) { hot = 1; ui_keyboard("Title or author", query, 50, 0, search); } top_ = 0; status[0] = 0; return; }
    if (y < 21 || y >= 180) return; if (x >= BW - 15) { top_ += y < 100 ? -6 : 6; if (top_ > n - 7) top_ = n - 7; if (top_ < 0) top_ = 0; return; }
    int r = (y - 23) / 22; if (r < 0 || r > 6 || top_ + r >= n) return; hot = 10 + r; ui_draw_now(); if (tab) fetch(top_ + r); else { char p[80] = "/Books/"; cat_(p, bk[top_ + r].name); books_open_file(p); }
}
static void b_release(void) { hot = -1; }
static void b_scroll(int dx, int dy) { (void)dx; static int acc; int n = tab ? nfd : nbk; acc += dy; while (acc >= 22) { acc -= 22; if (top_ + 7 < n) top_++; } while (acc <= -22) { acc += 22; if (top_ > 0) top_--; } ui_dirty(); }
static void b_open(int arg) { (void)arg; ps_load(); if (!scanned) { scan(); if (!nbk) tab = 1; classics(); } }
const char *const icon_books[] = {                               /* an open book */
"................","................",".kkkkkk..kkkkkk.","kwwwwwwkkwwwwwwk","kwkkkkwkkwkkkkwk","kwwwwwwkkwwwwwwk","kwkkkkwkkwkkkkwk","kwwwwwwkkwwwwwwk","kwkkkkwkkwkkkkwk","kwwwwwwkkwwwwwwk","kwkkkwwkkwkkkwwk","kwwwwwwkkwwwwwwk","krrrrrrkkrrrrrrk",".kkkkkkrrkkkkkk.",".......kk.......","................"};
const App app_books = { "Books", icon_books, BW, BH, b_open, b_draw, b_press, 0, b_release, 0, 0, 0, b_scroll };
