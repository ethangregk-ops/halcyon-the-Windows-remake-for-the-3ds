/* News: headlines from news feeds (RSS and Atom). Choose a feed, tap a headline to read its
 * summary in Inbox; [1] there opens the whole article in Web. The feeds are kept in NEWS.TXT
 * (one "Name|address" a line): a few to start with, and any you add. */
#include "ui.h"
#include "net.h"
#include "fat.h"
#include "sound.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
const char *apps_cfg_dir(void); int apps_sd(void); void fat_now(u16 *fd, u16 *ft);
void reader_open_page(const char *title, const char *text, u32 len, void (*link)(int n));
void web_open_url(const char *url);

/* ---- the feeds ---- */
#define NFEED 16
static char f_name[NFEED][32], f_url[NFEED][200]; static int nfeed, cur;
static const char *const defaults[] = {
    "BBC News|https://feeds.bbci.co.uk/news/rss.xml", "NPR News|https://feeds.npr.org/1001/rss.xml",
    "NASA|https://www.nasa.gov/news-release/feed/", "Hacker News|https://hnrss.org/frontpage",
    "The Verge|https://www.theverge.com/rss/index.xml", 0 };
static void add_line(const char *l) {
    if (nfeed >= NFEED) return;
    const char *bar = l; while (*bar && *bar != '|') bar++; if (!*bar) return;
    int k = 0; for (const char *p = l; p < bar && k < 31; p++) f_name[nfeed][k++] = *p; f_name[nfeed][k] = 0;
    k = 0; for (const char *p = bar + 1; *p && *p != '\r' && *p != '\n' && k < 199; p++) f_url[nfeed][k++] = *p; f_url[nfeed][k] = 0;
    if (f_url[nfeed][0]) nfeed++;
}
static void save(void) {
    static char t[NFEED * 240]; t[0] = 0;
    cat_(t, "# Halcyon News: one feed a line, Name|address\n");
    for (int i = 0; i < nfeed; i++) { cat_(t, f_name[i]); cat_(t, "|"); cat_(t, f_url[i]); cat_(t, "\n"); }
    u16 fd, ft; fat_now(&fd, &ft); if (apps_sd()) fat_save(apps_cfg_dir(), "NEWS.TXT", t, (u32)strlen_(t), fd, ft);
}
static void load(void) {
    static int done; if (done) return; done = 1;
    static char t[NFEED * 240 + 64]; u32 got = 0;
    char path[40] = ""; cat_(path, apps_cfg_dir()); if (path[1]) cat_(path, "/"); cat_(path, "NEWS.TXT");
    if (apps_sd() && fat_read(path, t, sizeof t - 1, &got)) {
        t[got] = 0;
        for (char *l = t; *l;) { char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; if (l[0] != '#') add_line(l); *e = sv; l = *e ? e + 1 : e; }
    }
    if (!nfeed) for (int i = 0; defaults[i]; i++) add_line(defaults[i]);
}

/* ---- the headlines ---- */
#define NITEM 40
typedef struct { char title[160], link[240], date[28]; u32 doff, dlen; } Item;
static Item items[NITEM]; static int nitem, top, hot = -1, busy, loaded = -1;
static char descs[NITEM * 3000]; static u32 dused;          /* the summaries */
static char status[64];
static void say(const char *m) { status[0] = 0; int k = 0; for (; m[k] && k < 62; k++) status[k] = m[k]; status[k] = 0; ui_draw_now(); }

/* text of XML: CDATA kept, entities decoded, tags dropped (summaries are often HTML), UTF-8 to plain letters */
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int ieq(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if (lower((u8)a[i]) != lower((u8)b[i])) return 0; return 1; }
static u32 utf8(u32 cp, char *o) {                           /* a code point to what the font has */
    char c = cp == 0x2018 || cp == 0x2019 ? '\'' : cp == 0x201C || cp == 0x201D ? '"' : cp == 0x2013 || cp == 0x2014 ? '-' : cp == 0x2026 ? '.' : cp == 0xA0 ? ' ' :
             (cp >= 0xC0 && cp <= 0xFF) ? "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy"[cp - 0xC0] : cp == 0xB0 ? '\x7F' : cp < 0x80 ? (char)cp : '?';
    if (cp == 0x2026) { o[0] = o[1] = o[2] = '.'; return 3; }
    o[0] = c; return 1;
}
u32 news_clean(const char *s, u32 n, char *o, u32 max, int strip_tags);
static u32 clean(const char *s, u32 n, char *o, u32 max, int strip_tags) { return news_clean(s, n, o, max, strip_tags); }
u32 news_clean(const char *s, u32 n, char *o, u32 max, int strip_tags) {
    u32 k = 0; int tag = 0, space = 0;
    for (u32 i = 0; i < n && k + 4 < max; i++) {
        if (i + 9 <= n && !mem_cmp(s + i, "<![CDATA[", 9)) { i += 8; continue; }
        if (i + 3 <= n && !mem_cmp(s + i, "]]>", 3)) { i += 2; continue; }
        char c = s[i];
        if (c == '<' && strip_tags) {
            tag = 1;
            if (i + 3 < n && (ieq(s + i, "<p", 2) || ieq(s + i, "<br", 3) || ieq(s + i, "<li", 3) || ieq(s + i, "</p", 3) || ieq(s + i, "<h", 2) || ieq(s + i, "<div", 4))) { if (k && o[k - 1] != '\n') o[k++] = '\n'; if (ieq(s + i, "<p", 2) && k > 1 && o[k - 2] != '\n') o[k++] = '\n'; space = 0; }
            continue;
        }
        if (tag) { if (c == '>') tag = 0; continue; }
        if (c == '&') {                                       /* &amp; &lt; &#39; &#x2019; ... */
            u32 e = i + 1; while (e < n && e < i + 10 && s[e] != ';') e++;
            if (e < n && s[e] == ';') {
                const char *t = s + i + 1; u32 L = e - i - 1; u32 cp = 0;
                if (L && t[0] == '#') { if (L > 1 && (t[1] | 32) == 'x') for (u32 j = 2; j < L; j++) { int h = t[j]; cp = cp * 16 + (u32)(h >= 'a' ? h - 'a' + 10 : h >= 'A' ? h - 'A' + 10 : h - '0'); } else for (u32 j = 1; j < L; j++) cp = cp * 10 + (u32)(t[j] - '0'); }
                else if (L == 3 && !mem_cmp(t, "amp", 3)) cp = '&'; else if (L == 2 && !mem_cmp(t, "lt", 2)) cp = '<'; else if (L == 2 && !mem_cmp(t, "gt", 2)) cp = '>';
                else if (L == 4 && !mem_cmp(t, "quot", 4)) cp = '"'; else if (L == 4 && !mem_cmp(t, "apos", 4)) cp = '\''; else if (L == 4 && !mem_cmp(t, "nbsp", 4)) cp = ' ';
                else if (L == 5 && (!mem_cmp(t, "rsquo", 5) || !mem_cmp(t, "lsquo", 5))) cp = '\''; else if (L == 5 && (!mem_cmp(t, "rdquo", 5) || !mem_cmp(t, "ldquo", 5))) cp = '"';
                else if (L == 5 && !mem_cmp(t, "mdash", 5)) cp = '-'; else if (L == 5 && !mem_cmp(t, "ndash", 5)) cp = '-'; else if (L == 6 && !mem_cmp(t, "hellip", 6)) cp = 0x2026;
                if (cp) {
                    if (cp == '<' && strip_tags) {   /* an escaped tag inside an escaped HTML summary: drop it (a paragraph or line: a break) */
                        u32 g = e + 1; while (g + 3 < n && mem_cmp(s + g, "&gt;", 4)) g++;
                        if (g + 3 < n) {
                            const char *tn = s + e + 1; if (*tn == '/') tn++;
                            int para = lower((u8)tn[0]) == 'p' && (tn[1] == '&' || tn[1] == ' '), brk = ieq(tn, "br", 2) || ieq(tn, "li", 2) || ieq(tn, "div", 3) || (lower((u8)tn[0]) == 'h' && tn[1] >= '1' && tn[1] <= '6');
                            if ((para || brk) && k && o[k - 1] != '\n') o[k++] = '\n';
                            if (para && k > 1 && o[k - 2] != '\n') o[k++] = '\n';
                            if (para || brk) space = 1;
                            i = g + 3; continue;
                        }
                    }
                    char u[4]; u32 m = utf8(cp, u); for (u32 j = 0; j < m; j++) o[k++] = u[j]; i = e; space = 0; continue;
                }
            }
        }
        if ((u8)c >= 0x80) {                                   /* UTF-8 */
            u32 cp = 0; int more = (u8)c >= 0xF0 ? 3 : (u8)c >= 0xE0 ? 2 : (u8)c >= 0xC0 ? 1 : 0; cp = (u8)c & (0x3F >> more);
            for (int j = 0; j < more && i + 1 < n; j++) cp = cp << 6 | ((u8)s[++i] & 0x3F);
            char u[4]; u32 m = utf8(cp, u); for (u32 j = 0; j < m; j++) o[k++] = u[j]; space = 0; continue;
        }
        if (c == '\r') continue;
        if (c == ' ' || c == '\t' || c == '\n') { if (!space && k && o[k - 1] != '\n') o[k++] = ' '; space = 1; continue; }
        o[k++] = c; space = 0;
    }
    while (k && (o[k - 1] == ' ' || o[k - 1] == '\n')) k--;
    o[k] = 0; return k;
}
/* <name ...>text</name> inside [s, e): the text, or (for Atom links) the href */
int news_element(const char *s, const char *e, const char *name, const char **ts, u32 *tl);
static int element(const char *s, const char *e, const char *name, const char **ts, u32 *tl) { return news_element(s, e, name, ts, tl); }
int news_element(const char *s, const char *e, const char *name, const char **ts, u32 *tl) {
    int L = strlen_(name);
    for (const char *p = s; p + L + 2 < e; p++) {
        if (p[0] != '<' || !ieq(p + 1, name, L) || (p[1 + L] != '>' && p[1 + L] != ' ' && p[1 + L] != '/')) continue;
        const char *gt = p; while (gt < e && *gt != '>') gt++; if (gt >= e) return 0;
        if (gt[-1] == '/') { *ts = p; *tl = (u32)(gt - p); return 2; }            /* <link href="..."/> */
        const char *q = gt + 1;
        for (const char *c = q; c + L + 3 <= e; c++) if (c[0] == '<' && c[1] == '/' && ieq(c + 2, name, L) && c[2 + L] == '>') { *ts = q; *tl = (u32)(c - q); return 1; }
        return 0;
    }
    return 0;
}
int news_attr(const char *s, u32 n, const char *name, char *out, int max);
static int attr(const char *s, u32 n, const char *name, char *out, int max) { return news_attr(s, n, name, out, max); }
int news_attr(const char *s, u32 n, const char *name, char *out, int max) {   /* name="value" in a tag */
    int L = strlen_(name);
    for (u32 i = 0; i + (u32)L + 2 < n; i++) if (ieq(s + i, name, L) && s[i + L] == '=' && (s[i + L + 1] == '"' || s[i + L + 1] == '\'')) {
        char q = s[i + L + 1]; u32 j = i + (u32)L + 2; int k = 0; while (j < n && s[j] != q && k < max - 1) out[k++] = s[j++]; out[k] = 0; return 1; }
    return 0;
}
static void parse(const char *x, u32 n) {
    nitem = 0; dused = 0; top = 0;
    const char *end = x + n;
    for (const char *p = x; p < end && nitem < NITEM;) {
        const char *is; u32 il; int atom = 0;
        int r = element(p, end, "item", &is, &il); const char *ri = r ? is : 0;
        const char *ae; u32 al; int ra = element(p, end, "entry", &ae, &al);
        if (ra && (!r || ae < ri)) { is = ae; il = al; atom = 1; r = ra; }
        if (r != 1) break;
        const char *ie = is + il; Item *it = &items[nitem];
        const char *ts; u32 tl; int k;
        it->title[0] = 0; if (element(is, ie, "title", &ts, &tl) == 1) clean(ts, tl, it->title, sizeof it->title, 1);
        it->link[0] = 0;
        if (atom) {                                          /* <link rel="alternate" href="..."/> (the first one without rel, or alternate) */
            for (const char *q = is; q < ie;) { int lr = element(q, ie, "link", &ts, &tl); if (!lr) break;
                char rel[16] = ""; attr(ts, tl, "rel", rel, sizeof rel);
                if (!rel[0] || !mem_cmp(rel, "alternate", 9)) { attr(ts, tl, "href", it->link, sizeof it->link); break; }
                q = ts + tl + 1; }
        } else if (element(is, ie, "link", &ts, &tl) == 1) clean(ts, tl, it->link, sizeof it->link, 1);
        it->date[0] = 0;
        if (element(is, ie, "pubDate", &ts, &tl) == 1 || element(is, ie, "published", &ts, &tl) == 1 || element(is, ie, "updated", &ts, &tl) == 1 || element(is, ie, "dc:date", &ts, &tl) == 1) {
            char d[48]; clean(ts, tl, d, sizeof d, 1);
            if (d[0] >= '0' && d[0] <= '9' && d[4] == '-') { k = 0; for (int i = 0; d[i] && i < 16 && k < 27; i++) it->date[k++] = d[i] == 'T' ? ' ' : d[i]; it->date[k] = 0; }   /* 2026-12-21T07:30 */
            else { k = 0; const char *q = d; if (q[3] == ',') q += 5; for (int i = 0; q[i] && i < 17 && k < 27; i++) it->date[k++] = q[i]; it->date[k] = 0; }   /* "21 Dec 2026 07:30" */
        }
        it->doff = dused; it->dlen = 0;
        if (element(is, ie, "content:encoded", &ts, &tl) == 1 || element(is, ie, "description", &ts, &tl) == 1 || element(is, ie, "summary", &ts, &tl) == 1 || element(is, ie, "content", &ts, &tl) == 1) {
            u32 room = sizeof descs - dused; if (room > 3000) room = 3000;
            if (room > 16) { it->dlen = clean(ts, tl, descs + dused, room, 1); dused += it->dlen + 1; }
        }
        if (it->title[0]) nitem++;
        p = ie;
    }
}
static int split_url(const char *u, char *host, int *port, char *path, int *secure) {
    *secure = 0; *port = 80;
    if (!mem_cmp(u, "https://", 8)) { *secure = 1; *port = 443; u += 8; } else if (!mem_cmp(u, "http://", 7)) u += 7; else return 0;
    int k = 0; while (*u && *u != '/' && *u != ':' && k < 99) host[k++] = *u++; host[k] = 0;
    if (*u == ':') { int v = 0; for (u++; *u >= '0' && *u <= '9'; u++) v = v * 10 + (*u - '0'); *port = v; }
    k = 0; if (*u != '/') path[k++] = '/'; while (*u && k < 399) path[k++] = *u++; path[k] = 0;
    return host[0] != 0;
}
static void fetch(void) {
    if (!net_cfg.up) { say("Not online: join Wi-Fi first"); sound_play(SND_ERROR); return; }
    if (cur < 0 || cur >= nfeed) return;
    static char url[256]; url[0] = 0; cat_(url, f_url[cur]);
    u32 hs; u8 *b = (u8 *)plat_heap(&hs) + (16u << 20); u32 n = 0; int st = 0;
    busy = 1; say("Getting the headlines...");
    for (int hop = 0; hop < 5; hop++) {                  /* follow moved feeds */
        char host[100], path[400]; int port, sec;
        if (!split_url(url, host, &port, path, &sec)) { busy = 0; say("That feed address doesn't look right"); return; }
        st = http_get(host, (u16)port, path, b, (2u << 20) - 1, &n, sec, 0); http_close();
        if ((st == 301 || st == 302 || st == 303 || st == 307 || st == 308) && http_location[0]) {
            if (http_location[0] == '/') { char t[256] = ""; cat_(t, sec ? "https://" : "http://"); cat_(t, host); int k = strlen_(t); for (int i = 0; http_location[i] && k < 255; i++) t[k++] = http_location[i]; t[k] = 0; url[0] = 0; cat_(url, t); }
            else { url[0] = 0; int k = 0; for (; http_location[k] && k < 255; k++) url[k] = http_location[k]; url[k] = 0; }
            continue;
        }
        break;
    }
    busy = 0;
    if (st != 200) { char m[48] = "Couldn't get the feed ("; char k[8]; itoa_(st, k); cat_(m, st == -2 ? "certificate not trusted" : st < 0 ? "no connection" : k); cat_(m, ")"); say(m); sound_play(SND_ERROR); return; }
    b[n] = 0; parse((const char *)b, n); loaded = cur;
    if (!nitem) { say("No headlines found in that feed"); sound_play(SND_ERROR); return; }
    char m[40] = ""; char k[8]; itoa_(nitem, k); cat_(m, k); cat_(m, " headlines"); say(m);
}
/* reading one: the summary in Inbox; [1] opens the article in Web */
static int reading = -1;
static void open_link(int n) { if (n == 1 && reading >= 0 && items[reading].link[0]) web_open_url(items[reading].link); }
static void read_item(int i) {
    static char t[3600]; Item *it = &items[i]; t[0] = 0;
    cat_(t, it->title); cat_(t, "\n"); if (it->date[0]) { cat_(t, it->date); cat_(t, "  -  "); } cat_(t, f_name[loaded >= 0 ? loaded : 0]); cat_(t, "\n\n");
    u32 k = (u32)strlen_(t); for (u32 j = 0; j < it->dlen && k + 60 < sizeof t; j++) t[k++] = descs[it->doff + j]; t[k] = 0;
    if (!it->dlen) cat_(t, "(No summary in the feed.)");
    if (it->link[0]) cat_(t, "\n\nRead the whole article in Web [1]");
    reading = i; reader_open_page(f_name[loaded >= 0 ? loaded : 0], t, (u32)strlen_(t), it->link[0] ? open_link : 0);
}

/* ---- the window ---- */
#define N_W 290
#define N_H 186
#define ROW 24
#define LIST_Y 22
static int rows(void) { return (N_H - LIST_Y - 14) / ROW; }
static char new_url[200], new_name[32];
static void name_done(int ok) {
    if (!ok || nfeed >= NFEED) return;
    if (!new_name[0]) { const char *h = new_url; if (!mem_cmp(h, "https://", 8)) h += 8; else if (!mem_cmp(h, "http://", 7)) h += 7; int k = 0; while (h[k] && h[k] != '/' && k < 31) { new_name[k] = h[k]; k++; } new_name[k] = 0; }
    char l[240] = ""; cat_(l, new_name); cat_(l, "|"); cat_(l, new_url); add_line(l); save();
    cur = nfeed - 1; ui_draw_now(); fetch();
}
static void url_done(int ok) {
    if (!ok || !new_url[0]) return;
    if (mem_cmp(new_url, "http", 4)) { char t[200] = "https://"; cat_(t, new_url); new_url[0] = 0; cat_(new_url, t); }
    new_name[0] = 0; ui_keyboard("A short name for this feed", new_name, 30, 0, name_done);
}
static void n_open(int arg) { (void)arg; load(); if (loaded != cur && net_cfg.up) { ui_draw_now(); fetch(); } }
static void n_draw(int cx, int cy) {
    gfx_fill(cx, cy, N_W, N_H, C_FACE);
    gfx_button(cx + 2, cy + 2, 16, 16, hot == 0, "<");
    field(cx + 20, cy + 2, 122, 16, C_PAPER); gfx_clip(cx + 21, cy + 2, 120, 16); gfx_text(cx + 24, cy + 6, nfeed ? f_name[cur] : "(no feeds)", C_TEXT); gfx_noclip(); gfx_clip(cx, cy, N_W, N_H);
    gfx_button(cx + 144, cy + 2, 16, 16, hot == 1, ">");
    gfx_button(cx + 164, cy + 2, 30, 16, hot == 2 || busy, "Get");
    gfx_button(cx + 196, cy + 2, 30, 16, hot == 3, "Add");
    gfx_button(cx + 228, cy + 2, 60, 16, hot == 4, "Remove");
    int ly = cy + LIST_Y, lh = rows() * ROW;
    field(cx + 2, ly, N_W - 18, lh + 2, C_PAPER);
    if (loaded != cur || !nitem) gfx_text(cx + 8, ly + 8, busy ? "Getting the headlines..." : net_cfg.up ? "Tap Get for the headlines." : "Not online: join Wi-Fi, then tap Get.", C_SHADOW);
    else for (int r = 0; r < rows() && top + r < nitem; r++) {
        const Item *it = &items[top + r]; int y = ly + 2 + r * ROW;
        gfx_clip(cx + 4, y, N_W - 22, ROW - 1);
        gfx_text(cx + 6, y + 2, it->title, C_TEXT); gfx_text(cx + 7, y + 2, it->title, C_TEXT);
        gfx_text(cx + 6, y + 12, it->date[0] ? it->date : "", C_SHADOW);
        gfx_noclip(); gfx_clip(cx, cy, N_W, N_H);
        gfx_hline(cx + 4, y + ROW - 1, N_W - 22, C_FACE);
    }
    int sx = cx + N_W - 15;
    gfx_button(sx, ly, 13, lh / 2 + 1, hot == 5, 0); gfx_button(sx, ly + lh / 2 + 1, 13, lh - lh / 2 + 1, hot == 6, 0);
    for (int i = 0; i < 4; i++) { gfx_hline(sx + 6 - i, ly + lh / 4 + i, 2 * i + 1, C_TEXT); gfx_hline(sx + 6 - i, ly + 3 * lh / 4 - i, 2 * i + 1, C_TEXT); }
    gfx_clip(cx + 2, cy + N_H - 12, N_W - 4, 11); gfx_text(cx + 4, cy + N_H - 11, status, C_SHADOW); gfx_noclip(); gfx_clip(cx, cy, N_W, N_H);
}
static void scroll(int d) { int most = nitem - rows(); if (most < 0) most = 0; top += d; if (top > most) top = most; if (top < 0) top = 0; }
static void n_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    if (busy || !nfeed) { if (in(x, y, 196, 2, 30, 16)) { new_url[0] = 0; ui_keyboard("Feed address (https://...)", new_url, 190, 0, url_done); } return; }
    if (in(x, y, 2, 2, 16, 16)) { hot = 0; cur = (cur + nfeed - 1) % nfeed; if (net_cfg.up) { ui_draw_now(); fetch(); } return; }
    if (in(x, y, 144, 2, 16, 16)) { hot = 1; cur = (cur + 1) % nfeed; if (net_cfg.up) { ui_draw_now(); fetch(); } return; }
    if (in(x, y, 164, 2, 30, 16)) { hot = 2; ui_draw_now(); fetch(); return; }
    if (in(x, y, 196, 2, 30, 16)) { hot = 3; new_url[0] = 0; ui_keyboard("Feed address (https://...)", new_url, 190, 0, url_done); return; }
    if (in(x, y, 228, 2, 60, 16)) {
        hot = 4; static u32 armed; if (plat_ms() - armed > 3000) { armed = plat_ms(); say("Tap Remove again to remove this feed"); return; }
        armed = 0; for (int i = cur; i + 1 < nfeed; i++) { memcpy(f_name[i], f_name[i + 1], 32); memcpy(f_url[i], f_url[i + 1], 200); }
        nfeed--; if (cur >= nfeed) cur = nfeed ? nfeed - 1 : 0; loaded = -1; nitem = 0; save(); say("Removed"); return;
    }
    int lh = rows() * ROW;
    if (x >= N_W - 15 && y >= LIST_Y) { hot = y < LIST_Y + lh / 2 ? 5 : 6; scroll(y < LIST_Y + lh / 2 ? -rows() : rows()); return; }
    if (y >= LIST_Y && y < LIST_Y + lh && loaded == cur) { int r = (y - LIST_Y - 2) / ROW; if (top + r < nitem) read_item(top + r); }
}
static void n_release(void) { hot = -1; }
static void n_cstick(int dx, int dy) { static int acc; (void)dx; acc += dy; int l = acc / 12; if (l) { scroll(l); acc -= l * 12; ui_dirty(); } }
const char *const icon_news[] = {
"................",".kkkkkkkkkkkkk..",".kwwwwwwwwwwwk..",".kwkkkkkkkkkwkk.",".kwwwwwwwwwwwkwk",".kwbbbbwsssswkwk",".kwbbbbwwwwwwkwk",".kwbbbbwsssswkwk",
".kwwwwwwwwwwwkwk",".kwssssssssswkwk",".kwwwwwwwwwwwkwk",".kwssssssssswkwk",".kwwwwwwwwwwwkwk",".kkkkkkkkkkkkkwk","..kkkkkkkkkkkkk.","................"};
const App app_news = { "News", icon_news, N_W, N_H, n_open, n_draw, n_press, 0, n_release, 0, 0, 0, n_cstick };
