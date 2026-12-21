/* Wikipedia: search, then read articles as plain text in Inbox (the lead picture on top).
 * Words that link to other articles carry a [n]: tap it to read that one; "< Back [1]" goes back.
 * Uses the MediaWiki API (action=query: search, extracts, pageimages, links). */
#include "ui.h"
#include "net.h"
#include "sound.h"
#include "image.h"
#include "page.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
void reader_open_page(const char *title, const char *text, u32 len, void (*link)(int n));
void reader_next_pics(const PagePic *(*get)(int n));
void apps_save_look(void);

#define WW 270
#define WH 190
static const char *const langs[5] = { "en", "simple", "de", "fr", "es" };
static char query[64], status[80];
#define NRES 12
static char res_t[NRES][80], res_s[NRES][120]; static int nres, top, hot = -1;

/* ---- text: UTF-8 and JSON escapes to what the font has ---- */
static const char lat1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
static const char latA[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
static int fold(u32 cp, char *o) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp == 0x2026) { o[0] = o[1] = o[2] = '.'; return 3; }
    char c = cp == 0x2018 || cp == 0x2019 || cp == 0x2032 ? '\'' : cp == 0x201C || cp == 0x201D || cp == 0xAB || cp == 0xBB ? '"' :
             cp == 0x2010 || cp == 0x2011 || cp == 0x2012 || cp == 0x2013 || cp == 0x2014 || cp == 0x2212 ? '-' : cp == 0xA0 || cp == 0x2009 || cp == 0x200A || cp == 0x202F ? ' ' :
             cp == 0xB0 ? '\x7F' : cp == 0xD7 ? 'x' : cp == 0xB7 || cp == 0x2022 ? '*' : (cp >= 0xC0 && cp <= 0xFF) ? lat1[cp - 0xC0] : (cp >= 0x100 && cp <= 0x17F) ? latA[cp - 0x100] :
             cp == 0x200B || cp == 0x200E || cp == 0x200F || cp == 0xAD ? 0 : '?';
    if (!c) return 0;
    o[0] = c; return 1;
}
static u32 hex4(const char *p) { u32 v = 0; for (int i = 0; i < 4; i++) { char h = p[i]; v = v * 16 + (u32)(h <= '9' ? h - '0' : (h | 32) - 'a' + 10); } return v; }
/* a JSON string at p (its opening quote) into o; returns the length. *end: just past the closing quote */
static u32 jstring(const char *p, const char *e, char *o, u32 max, const char **end) {
    u32 k = 0; if (p >= e || *p != '"') { if (end) *end = p; o[0] = 0; return 0; } p++;
    while (p < e && *p != '"') {
        u32 cp; u8 c = (u8)*p;
        if (c == '\\' && p + 1 < e) {
            char x = p[1]; p += 2;
            if (x == 'n') cp = '\n'; else if (x == 't') cp = ' '; else if (x == 'r') cp = ' '; else if (x == 'b' || x == 'f') cp = ' ';
            else if (x == 'u' && p + 4 <= e) { cp = hex4(p); p += 4; if (cp >= 0xD800 && cp < 0xDC00 && p + 6 <= e && p[0] == '\\' && p[1] == 'u') { p += 6; cp = '?'; } }
            else cp = (u8)x;
        } else if (c < 0x80) { cp = c; p++; }
        else {                                                   /* UTF-8 */
            int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0; cp = c & (0x3F >> n); p++;
            for (int i = 0; i < n && p < e; i++) cp = cp << 6 | ((u8)*p++ & 0x3F);
        }
        char t[4]; int m = fold(cp, t);
        for (int i = 0; i < m && k + 1 < max; i++) o[k++] = t[i];
    }
    o[k] = 0; if (end) *end = p < e ? p + 1 : p;
    return k;
}
static const char *jkey(const char *s, const char *e, const char *key) {    /* "key": -> the value */
    int L = strlen_(key);
    for (const char *p = s; p + L + 2 < e; p++) if (*p == '"' && !mem_cmp(p + 1, key, L) && p[1 + L] == '"') { p += L + 2; while (p < e && (*p == ' ' || *p == ':')) p++; return p; }
    return 0;
}
static void strip_tags(char *s) {                                 /* search snippets: <span ...> out, &quot; and friends */
    char *o = s;
    for (char *p = s; *p; p++) {
        if (*p == '<') { while (*p && *p != '>') p++; if (!*p) break; continue; }
        if (*p == '&') { static const char *const ent[5][2] = { { "&quot;", "\"" }, { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&#039;", "'" } };
            int hit = 0; for (int i = 0; i < 5; i++) { int L = strlen_(ent[i][0]); if (!mem_cmp(p, ent[i][0], L)) { *o++ = ent[i][1][0]; p += L - 1; hit = 1; break; } } if (hit) continue; }
        *o++ = *p;
    }
    *o = 0;
}
static void urlenc(char *o, const char *s) {
    static const char hx[] = "0123456789ABCDEF"; int k = strlen_(o);
    for (; *s && k < 380; s++) { u8 c = (u8)*s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') o[k++] = (char)c;
        else if (c == ' ') o[k++] = '_';
        else { o[k++] = '%'; o[k++] = hx[c >> 4]; o[k++] = hx[c & 15]; } }
    o[k] = 0;
}
static void say(const char *m) { status[0] = 0; int k = 0; for (; m[k] && k < 78; k++) status[k] = m[k]; status[k] = 0; ui_draw_now(); }
static const char *host(void) { static char h[40]; h[0] = 0; cat_(h, langs[ui_look.wiki_lang % 5]); cat_(h, ".wikipedia.org"); return h; }
static u8 *heapbuf(void) { u32 hs; return (u8 *)plat_heap(&hs) + (16u << 20); }
static int api(const char *params, u32 *n) {                      /* GET /w/api.php?... into the heap buffer */
    static char path[520]; path[0] = 0; cat_(path, "/w/api.php?format=json&formatversion=2&"); cat_(path, params);
    if (!net_cfg.up) { say("Not online: join Wi-Fi first"); sound_play(SND_ERROR); return 0; }
    u8 *b = heapbuf(); *n = 0;
    int st = http_get(host(), 443, path, b, (3u << 20) - 1, n, 1, 0);
    if (st != 200) { char m[64] = "Wikipedia didn't answer ("; char t[8]; itoa_(st, t); cat_(m, st == -2 ? "certificate" : st <= 0 ? "no connection" : t); cat_(m, ")"); say(m); sound_play(SND_ERROR); return 0; }
    b[*n] = 0; return 1;
}

/* ---- search ---- */
static void search(void) {
    if (!query[0]) return;
    say("Searching..."); top = 0;
    static char p[300]; p[0] = 0; cat_(p, "action=query&list=search&srlimit=12&srprop=snippet&srsearch="); urlenc(p, query);
    u32 n; if (!api(p, &n)) return;
    const char *b = (const char *)heapbuf(), *e = b + n, *s = jkey(b, e, "search"); nres = 0;
    while (s && s < e && nres < NRES) {
        const char *t = jkey(s, e, "title"); if (!t) break;
        const char *after; jstring(t, e, res_t[nres], sizeof res_t[0], &after);
        const char *sn = jkey(after, e, "snippet"), *next = jkey(after, e, "title");
        if (sn && (!next || sn < next)) { jstring(sn, e, res_s[nres], sizeof res_s[0], &after); strip_tags(res_s[nres]); } else res_s[nres][0] = 0;
        nres++; s = after;
    }
    if (!nres) say("Nothing found"); else { char m[40] = ""; char t[6]; itoa_(nres, t); cat_(m, t); cat_(m, " found: tap one to read it"); say(m); }
}

/* ---- an article ---- */
static char art[300 * 1024];                                      /* the text shown in Inbox */
static char cur_title[80], hist[16][80]; static int nh;
#define NLINK 300
static char link_t[NLINK][64]; static int nlink;                 /* link n+2 -> link_t[n] */
static PagePic lead; static int have_lead;
static const PagePic *lead_get(int n) { return n == 900 && have_lead ? &lead : 0; }
static void open_title(const char *t, int push);
static void on_link(int n) {
    if (n == 1 && nh) { nh--; open_title(hist[nh], 0); return; }
    if (n >= 2 && n - 2 < nlink) { static char t[64]; t[0] = 0; cat_(t, link_t[n - 2]); open_title(t, 1); }
}
static int wordch(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
static void open_title(const char *title, int push) {
    say("Getting the article..."); ui_draw_now();
    static char p[520]; p[0] = 0;
    cat_(p, "action=query&redirects=1&prop=extracts%7Cpageimages%7Clinks&explaintext=1&exsectionformat=wiki&piprop=thumbnail&pithumbsize=240&pllimit=max&plnamespace=0&titles=");
    urlenc(p, title);
    u32 n; if (!api(p, &n)) return;
    const char *b = (const char *)heapbuf(), *e = b + n;
    if (jkey(b, e, "missing")) { say("No such article"); sound_play(SND_ERROR); return; }
    const char *tt = jkey(b, e, "title"); static char title2[80]; title2[0] = 0; if (tt) jstring(tt, e, title2, sizeof title2, 0); if (!title2[0]) cat_(title2, title);
    if (push && cur_title[0] && nh < 16) { hist[nh][0] = 0; cat_(hist[nh], cur_title); nh++; }
    else if (push && cur_title[0]) { for (int i = 1; i < 16; i++) { hist[i - 1][0] = 0; cat_(hist[i - 1], hist[i]); } hist[15][0] = 0; cat_(hist[15], cur_title); }
    cur_title[0] = 0; cat_(cur_title, title2);
    /* links (they come after the extract in the reply; read them first) */
    nlink = 0;
    const char *L = jkey(b, e, "links");
    if (L) for (const char *q = L; q < e && nlink < NLINK;) {
        const char *t = jkey(q, e, "title"); if (!t) break;
        const char *after; jstring(t, e, link_t[nlink], sizeof link_t[0], &after); q = after;
        nlink++;
    }
    /* the text */
    static char raw[280 * 1024]; u32 rn = 0;
    const char *x = jkey(b, e, "extract"); if (x) rn = jstring(x, e, raw, sizeof raw, 0);
    if (!rn) { say("That article has no text"); sound_play(SND_ERROR); return; }
    /* the lead picture */
    have_lead = 0;
    const char *th = jkey(b, e, "thumbnail"), *src = th ? jkey(th, e, "source") : 0;
    static char url[400]; url[0] = 0; if (src) jstring(src, e, url, sizeof url, 0);
    /* where the links go: the first time each title appears, as a whole word */
    static u32 at[NLINK]; static u16 which[NLINK]; int nat = 0;
    /* the starts of the words, by first letter (lower case): each title then only looks at those */
    static u32 wpos[60000]; static u32 wfirst[27], wcount[27]; u32 nw = 0;
    { static u32 tmp[60000]; u32 n2 = 0;
      for (u32 j = 0; j < rn && n2 < 60000; j++) if (wordch(raw[j]) && (j == 0 || !wordch(raw[j - 1]))) tmp[n2++] = j;
      for (int b = 0; b < 27; b++) wcount[b] = 0;
      for (u32 q = 0; q < n2; q++) { char c = (char)(raw[tmp[q]] | 32); wcount[c >= 'a' && c <= 'z' ? c - 'a' : 26]++; }
      u32 o = 0; for (int b = 0; b < 27; b++) { wfirst[b] = o; o += wcount[b]; wcount[b] = 0; }
      for (u32 q = 0; q < n2; q++) { char c = (char)(raw[tmp[q]] | 32); int b = c >= 'a' && c <= 'z' ? c - 'a' : 26; wpos[wfirst[b] + wcount[b]++] = tmp[q]; }
      nw = n2; }
    (void)nw;
    for (int i = 0; i < nlink; i++) {
        const char *t = link_t[i]; int tl = strlen_(t); if (tl < 3) continue;
        char f = (char)(t[0] | 32); int bk = f >= 'a' && f <= 'z' ? f - 'a' : 26;
        for (u32 q = 0; q < wcount[bk]; q++) {
            u32 j = wpos[wfirst[bk] + q]; if (j + (u32)tl > rn) continue;
            char c0 = raw[j]; if ((c0 | 32) != (t[0] | 32)) continue;
            if (mem_cmp(raw + j + 1, t + 1, tl - 1)) continue;
            if ((j && wordch(raw[j - 1])) || (j + (u32)tl < rn && wordch(raw[j + (u32)tl]))) continue;
            int clash = 0; for (int k = 0; k < nat; k++) { u32 a = at[k] - (u32)strlen_(link_t[which[k]]); if (j + (u32)tl > a && j < at[k]) { clash = 1; break; } }
            if (clash) continue;
            at[nat] = j + (u32)tl; which[nat] = (u16)i; nat++; break;
        }
    }
    for (int i = 1; i < nat; i++) { u32 a = at[i]; u16 w = which[i]; int j = i - 1; while (j >= 0 && at[j] > a) { at[j + 1] = at[j]; which[j + 1] = which[j]; j--; } at[j + 1] = a; which[j + 1] = w; }
    /* put it together: Back, picture, the text with markers, headings made plain */
    u32 k = 0; art[0] = 0;
    if (nh) { cat_(art, "< Back [1]\n\n"); k = (u32)strlen_(art); }
    if (url[0]) { cat_(art, "[Picture][900]\n\n"); k = (u32)strlen_(art); }
    int ai = 0; u32 lim = sizeof art - 64;
    for (u32 j = 0; j < rn && k < lim; j++) {
        if (raw[j] == '=' && (j == 0 || raw[j - 1] == '\n')) {               /* "== Heading ==" -> the heading, underlined */
            u32 s = j; while (s < rn && raw[s] == '=') s++; while (s < rn && raw[s] == ' ') s++;
            u32 t = s; while (t < rn && raw[t] != '\n') t++;
            u32 te = t; while (te > s && (raw[te - 1] == '=' || raw[te - 1] == ' ')) te--;
            while (ai < nat && at[ai] <= t) ai++;                              /* no links in headings */
            u32 hl = te - s; if (k + 2 * hl + 4 >= lim) break;
            art[k++] = '\n'; for (u32 q = s; q < te; q++) art[k++] = raw[q]; art[k++] = '\n'; for (u32 q = 0; q < hl; q++) art[k++] = '-';
            j = t - 1; continue;
        }
        art[k++] = raw[j];
        while (ai < nat && at[ai] == j + 1 && k + 8 < lim) { char m[10] = " ["; char t[6]; itoa_(which[ai] + 2, t); cat_(m, t); cat_(m, "]"); for (int q = 0; m[q]; q++) art[k++] = m[q]; ai++; }
    }
    art[k] = 0;
    while (k > 1 && art[k - 1] == '\n') art[--k] = 0;
    cat_(art, "\n\nFrom Wikipedia, the free encyclopedia (CC BY-SA). "); k = (u32)strlen_(art);
    /* fetch the picture last (the text is ready) */
    if (url[0] && !mem_cmp(url, "https://", 8)) {
        char h[64]; int i = 0; const char *u = url + 8; while (*u && *u != '/' && i < 63) h[i++] = *u++; h[i] = 0;
        u8 *pb = heapbuf() + (4u << 20); u32 pn = 0;
        if (http_get(h, 443, u, pb, (2u << 20) - 1, &pn, 1, 0) == 200) {
            static u16 px[238 * 170]; ImageInfo inf;
            if (image_decode(pb, pn, px, 238, 120, &inf)) { lead.w = inf.w; lead.h = inf.h; lead.px = px; lead.spacer = 0; have_lead = 1; }
            image_set_background(0xFFFFFF);
        }
    }
    status[0] = 0;                                                /* (no redraw here: the reader lays the new text out first) */
    reader_next_pics(have_lead ? lead_get : 0);
    reader_open_page(cur_title, art, k, on_link);
}

static void random_article(void) {
    say("Picking an article...");
    u32 n; if (!api("action=query&list=random&rnnamespace=0&rnlimit=1", &n)) return;
    const char *b = (const char *)heapbuf(), *e = b + n, *t = jkey(b, e, "title");
    static char title[80]; title[0] = 0; if (t) jstring(t, e, title, sizeof title, 0);
    if (!title[0]) { say("Wikipedia gave no article"); return; }
    open_title(title, 1);
}
static void typed(int ok) { if (ok && query[0]) search(); }

static void w_draw(int cx, int cy) {
    gfx_fill(cx, cy, WW, WH, C_FACE);
    field(cx + 2, cy + 2, 136, 16, C_PAPER); gfx_clip(cx + 3, cy + 2, 134, 16); gfx_text(cx + 6, cy + 6, query[0] ? query : "Tap to search", query[0] ? C_TEXT : C_SHADOW); gfx_noclip(); gfx_clip(cx, cy, WW, WH);
    gfx_button(cx + 140, cy + 2, 44, 16, hot == 1, "Search");
    gfx_button(cx + 186, cy + 2, 46, 16, hot == 2, "Random");
    gfx_button(cx + 234, cy + 2, 34, 16, hot == 3, langs[ui_look.wiki_lang % 5][0] == 's' ? "simp" : langs[ui_look.wiki_lang % 5]);
    int ly = cy + 22, lh = WH - 22 - 16, rows = lh / 24;
    field(cx + 2, ly, WW - 18, lh, C_PAPER);
    if (!nres) {
        gfx_text(cx + 8, ly + 8, "Type a subject and tap Search,", C_SHADOW); gfx_text(cx + 8, ly + 20, "or Random for a surprise.", C_SHADOW);
        gfx_text(cx + 8, ly + 40, "Articles open in Inbox: tap a [n]", C_SHADOW); gfx_text(cx + 8, ly + 52, "to read the article it links to.", C_SHADOW);
    }
    for (int r = 0; r < rows && top + r < nres; r++) {
        int y = ly + 2 + r * 24;
        gfx_clip(cx + 4, y, WW - 22, 23);
        gfx_text(cx + 6, y + 1, res_t[top + r], C_TEXT); gfx_text(cx + 7, y + 1, res_t[top + r], C_TEXT);
        gfx_text(cx + 6, y + 12, res_s[top + r], C_SHADOW);
        gfx_noclip(); gfx_clip(cx, cy, WW, WH);
        gfx_hline(cx + 4, y + 23, WW - 22, RGB(220, 214, 196));
    }
    int sx = cx + WW - 15; gfx_button(sx, ly, 13, lh / 2, 0, "-"); gfx_button(sx, ly + lh / 2, 13, lh - lh / 2, 0, "+");
    gfx_clip(cx + 4, cy + WH - 13, WW - 8, 12); gfx_text(cx + 6, cy + WH - 12, status, RGB(40, 70, 140)); gfx_noclip(); gfx_clip(cx, cy, WW, WH);
}
static void w_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    if (in(x, y, 2, 2, 136, 16)) { hot = 0; ui_keyboard("Search Wikipedia", query, 60, 0, typed); return; }
    if (in(x, y, 140, 2, 44, 16)) { hot = 1; if (query[0]) search(); else ui_keyboard("Search Wikipedia", query, 60, 0, typed); return; }
    if (in(x, y, 186, 2, 46, 16)) { hot = 2; random_article(); return; }
    if (in(x, y, 234, 2, 34, 16)) { hot = 3; ui_look.wiki_lang = (u8)((ui_look.wiki_lang + 1) % 5); apps_save_look(); nres = 0; nh = 0; cur_title[0] = 0; say("Wikipedia in another language"); return; }
    int ly = 22, lh = WH - 22 - 16, rows = lh / 24;
    if (x >= WW - 15 && y >= ly && y < ly + lh) { top += y < ly + lh / 2 ? -rows : rows; if (top > nres - rows) top = nres - rows; if (top < 0) top = 0; return; }
    if (y >= ly && y < ly + rows * 24) { int r = (y - ly - 2) / 24; if (r >= 0 && top + r < nres) { hot = 10 + r; nh = 0; cur_title[0] = 0; open_title(res_t[top + r], 0); } }
}
static void w_release(void) { hot = -1; }
static void w_open(int arg) { (void)arg; }
const char *const icon_wiki[] = {
"................",".....kkkkkk.....","...kkwwwwwwkk...","..kwwkwwwwkwwk..",".kwwkwkwwkwkwwk.",".kwkwwwkkwwwkwk.","kwwkwwwkkwwwkwwk","kwkkkkkkkkkkkkwk","kwwkwwwkkwwwkwwk","kwwkwwwkkwwwkwwk",
".kwkwwwkkwwwkwk.",".kwwkwkwwkwkwwk.","..kwwkwwwwkwwk..","...kkwwwwwwkk...",".....kkkkkk.....","................"};
const App app_wiki = { "Wikipedia", icon_wiki, WW, WH, w_open, w_draw, w_press, 0, w_release, 0 };
