/* YouTube: search, categories, channels and videos with their thumbnails; the Video program plays them.
 * It asks YouTube's own service (youtubei) for lists and for a video's streams, without an account.
 * YOUTUBE.CFG on the SD card holds the quality and how the program introduces itself (YouTube changes what it accepts:
 * the lines can be edited without a new Halcyon). Subscriptions and history are kept on the card, nowhere else. */
#include "text.h"
#include "ui.h"
#include "net.h"
#include "fat.h"
#include "sound.h"
#include "image.h"
#include "video.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static void copy(char *d, const char *s, int max) { int k = 0; for (; s[k] && k < max - 1; k++) d[k] = s[k]; d[k] = 0; }
static void add(char *d, const char *s, int max) { int k = strlen_(d); for (int i = 0; s[i] && k < max - 1; i++) d[k++] = s[i]; d[k] = 0; }
const char *apps_cfg_dir(void); int apps_sd(void); void fat_now(u16 *fd, u16 *ft); int webjs_ok(void); int video_busy(void);
void reader_open_text(const char *title, const char *text, u32 len);

/* ---- JSON, just enough: values are found in the text as it came ---- */
static const char *ws(const char *p, const char *e) { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t' || *p == ',' || *p == ':')) p++; return p; }
static const char *str_end(const char *p, const char *e) { for (p++; p < e && *p != '"'; p++) if (*p == '\\') p++; return p < e ? p + 1 : e; }
static const char *skip(const char *p, const char *e) {        /* past one value */
    if (p >= e) return e;
    if (*p == '"') return str_end(p, e);
    if (*p != '{' && *p != '[') { while (p < e && *p != ',' && *p != '}' && *p != ']') p++; return p; }
    int d = 0; while (p < e) { if (*p == '"') { p = str_end(p, e); continue; } if (*p == '{' || *p == '[') d++; else if ((*p == '}' || *p == ']') && !--d) return p + 1; p++; }
    return e;
}
static const char *get(const char *p, const char *e, const char *path) {       /* "title.runs.0.text": the value, or 0 */
    while (p && *path) {
        char k[48]; int n = 0; while (*path && *path != '.') { if (n < 47) k[n++] = *path; path++; } k[n] = 0; if (*path) path++;
        p = ws(p, e); if (p >= e) return 0;
        if (*p == '[') { int i = 0; for (int q = 0; q < n; q++) i = i * 10 + k[q] - '0'; p = ws(p + 1, e); while (i-- > 0 && p < e && *p != ']') p = ws(skip(p, e), e); if (p >= e || *p == ']') return 0; continue; }
        if (*p != '{') return 0;
        p = ws(p + 1, e); int hit = 0;
        while (p < e && *p == '"') { const char *a = p + 1; p = str_end(p, e); int L = (int)(p - a) - 1; const char *v = ws(p, e); if (L == n && !mem_cmp(a, k, n)) { p = v; hit = 1; break; } p = ws(skip(v, e), e); }
        if (!hit) return 0;
    }
    return p;
}
static int hexd(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 0; }
static int text(const char *p, const char *e, char *o, int max, int font) {    /* a string; font: as the screen's letters, else as it is */
    int k = 0; o[0] = 0; if (!p || p >= e || *p != '"') return 0;
    for (p++; p < e && *p != '"' && k + 4 < max;) {
        u32 c = (u8)*p; if (c == '\\' && p + 1 < e) { c = (u8)p[1]; p += 2; if (c == 'n') c = '\n'; else if (c == 't' || c == 'r') c = ' ';
                if (c == 'u' && p + 4 <= e) { c = 0; for (int i = 0; i < 4; i++) c = c * 16 + (u32)hexd(*p++); if (c >= 0xD800 && c < 0xDC00 && p + 6 <= e && p[0] == '\\' && p[1] == 'u') { u32 d = 0; for (int i = 2; i < 6; i++) d = d * 16 + (u32)hexd(p[i]); p += 6; c = 0x10000 + ((c & 1023) << 10) + (d & 1023); } } }
        else if (font && c >= 0x80) c = utf8_get(&p, e); else p++;
        if (font && (c == 0xA0 || c == 0x3000)) c = ' ';
        if (font && c > 0xFF00 && c < 0xFF5F) c -= 0xFEE0;                                  /* wide letters */
        if (font && (c >= 0x1F000 || c == 0x200D || c == 0xFE0F || (c >= 0x2600 && c < 0x27C0))) { if (k && o[k - 1] == ' ' && p < e && *p == ' ') p++; continue; }   /* small pictures */
        if (font && c >= 0x80) k += font_put(c, o + k); else if (c) o[k++] = (char)c;
    }
    o[k] = 0;
    if (font) { int n = 0; for (int i = 0; i < k; i++) { if (o[i] == '_' && o[i + 1] == '_') { while (o[i + 1] == '_') i++; if (n && o[n - 1] == ' ' && o[i + 1] == ' ') i++; } else o[n++] = o[i]; } o[k = n] = 0; }      /* "__": pictures YouTube left out */
    return k;
}
static int words(const char *p, const char *e, char *o, int max) {              /* any of the shapes YouTube writes text in */
    o[0] = 0; if (!p) return 0;
    const char *v; if (*p == '"') return text(p, e, o, max, 1);
    if ((v = get(p, e, "simpleText")) || (v = get(p, e, "content"))) return text(v, e, o, max, 1);
    if (!(v = get(p, e, "runs"))) return 0;
    int k = 0; const char *q = ws(v + 1, e); while (q < e && *q == '{' && k + 4 < max) { k += text(get(q, e, "text"), e, o + k, max - k, 1); q = ws(skip(q, e), e); } return k;
}
static u32 number(const char *p, const char *e) { u32 v = 0; if (p && p < e && *p == '"') p++; while (p && p < e && *p >= '0' && *p <= '9') v = v * 10 + (u32)(*p++ - '0'); return v; }
static const char *find(const char *p, const char *e, const char *w) { int L = strlen_(w); for (; p + L <= e; p++) if (*p == *w && !mem_cmp(p, w, L)) return p; return 0; }

/* ---- pages ---- */
#define NIT 40
#define TOKEN 2400
typedef struct { char id[28], title[104], who[44], chan[28], info[44], len[14]; u8 kind; } Item;      /* kind: 1 video, 2 channel */
enum { P_HOME, P_SEARCH, P_CHANNEL, P_VIDEO, P_SUBS, P_HISTORY };
typedef struct { int kind, n, top, cat; char arg[64], title[104], who[44], chan[28], info[60], len[14]; Item it[NIT]; } Page;
#define DEPTH 4
static Page pg[DEPTH]; static int cur = -1;                            /* pg[cur]: on show; the ones before it: Back */
static char token[TOKEN]; static int token_for = -1;                 /* "more" for the page on show */
static char about[3000]; static char about_id[16];
static char status[80]; static int hot = -1, busy; static char query[64];
static int qual = 0;                                                   /* 144, 240, 360 */
static const char *const cats[] = { "Music", "Gaming", "News", "Sports", "Science", "Movies", "Cooking" };
#define NCAT 7
static const char *const cat_q[NCAT] = { "music", "gaming", "news", "sports", "science", "movie trailers", "cooking" };
static void say(const char *m) { copy(status, m, sizeof status); ui_dirty(); }
static void fail(const char *m) { say(m); sound_play(SND_ERROR); }

/* ---- the settings ---- */
static char c_host[64] = "www.youtube.com", c_name[24] = "VISIONOS", c_num[8] = "101", c_ver[24] = "1.02", c_web[24] = "2.20261201.00.00",
    c_more[300] = "\"deviceMake\":\"Apple\",\"deviceModel\":\"RealityDevice17,1\",\"osName\":\"visionOS\",\"osVersion\":\"26.5.23O471\"",
    c_agent[200] = "Mozilla/5.0 (Macintosh; Intel Mac OS X 15_7_3) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15";
static const struct { const char *key; char *v; int max; } cfg[] = { { "host", c_host, 64 }, { "client", c_name, 24 }, { "number", c_num, 8 }, { "version", c_ver, 24 }, { "details", c_more, 300 }, { "agent", c_agent, 200 }, { "web_version", c_web, 24 } };
static int cfg_mine;                                                   /* the card's file has lines of its own for these */
static void path_of(char *p, const char *f) { p[0] = 0; cat_(p, apps_cfg_dir()); if (p[1]) cat_(p, "/"); cat_(p, f); }
static int cfg_ok, subs_ok;                                              /* the card's files have been read (or aren't there): they may be written */
static void save_file(const char *name, const char *t) { u16 d, m; fat_now(&d, &m); if (apps_sd()) fat_save(apps_cfg_dir(), name, t, (u32)strlen_(t), d, m); }
static void save_cfg(void) {
    static char t[1600]; char n[8]; t[0] = 0; cat_(t, "# Halcyon YouTube. quality: 144, 240 or 360\nquality="); itoa_(qual, n); cat_(t, n);
    cat_(t, "\n# How the program introduces itself when it asks for a video. If videos stop playing, new values can go here\n# (take away the # in front).\n");
    for (int i = 0; i < 7; i++) { if (!(cfg_mine >> i & 1)) cat_(t, "#"); cat_(t, cfg[i].key); cat_(t, "="); cat_(t, cfg[i].v); cat_(t, "\n"); }
    if (cfg_ok) save_file("YOUTUBE.CFG", t);
}
static void load_cfg(void) {
    static char t[3000]; u32 got = 0; char p[48]; path_of(p, "YOUTUBE.CFG"); qual = plat_model()[0] == 'N' && plat_model()[1] == 'e' ? 240 : 144;
    if (!apps_sd()) return; if (!fat_read(p, t, sizeof t - 1, &got)) { FatEnt e; cfg_ok = !fat_stat(p, &e); return; } cfg_ok = 1;
    t[got] = 0;
    for (char *l = t; *l;) {
        char *e = l; while (*e && *e != '\n') e++; char *nx = *e ? e + 1 : e; while (e > l && (e[-1] == '\r' || e[-1] == ' ')) e--; *e = 0;
        if (l[0] != '#') { if (!mem_cmp(l, "quality=", 8)) { int q = 0; for (char *d = l + 8; *d >= '0' && *d <= '9'; d++) q = q * 10 + *d - '0'; if (q == 144 || q == 240 || q == 360) qual = q; }
            for (int i = 0; i < 7; i++) { int L = strlen_(cfg[i].key); if (!mem_cmp(l, cfg[i].key, L) && l[L] == '=' && l[L + 1]) { copy(cfg[i].v, l + L + 1, cfg[i].max); cfg_mine |= 1 << i; } } }
        l = nx;
    }
}
/* ---- subscriptions and history: one a line, fields between | ---- */
#define NSUB 60
#define NHIST 60
static struct { char id[28], name[44]; } subs[NSUB]; static int nsub;
static void bar(char *t, const char *s, int max) { int k = strlen_(t); for (int i = 0; s[i] && k < max - 2; i++) t[k++] = s[i] == '|' || s[i] == '\n' ? '/' : s[i]; t[k++] = '|'; t[k] = 0; }
static void load_subs(void) {
    static char t[NSUB * 76]; u32 got = 0; char p[48]; path_of(p, "YTSUBS.TXT"); nsub = 0; if (!apps_sd()) return; if (!fat_read(p, t, sizeof t - 1, &got)) { FatEnt e; subs_ok = !fat_stat(p, &e); return; } subs_ok = 1;
    t[got] = 0; for (char *l = t; *l && nsub < NSUB;) { char *e = l; while (*e && *e != '\n') e++; char *nx = *e ? e + 1 : e; *e = 0; char *b = l; while (*b && *b != '|') b++; if (*b && l[0] == 'U') { *b++ = 0; char *c = b; while (*c && *c != '|' && *c != '\r') c++; *c = 0; copy(subs[nsub].id, l, 28); copy(subs[nsub++].name, b, 44); } l = nx; }
}
static void save_subs(void) { static char t[NSUB * 76]; t[0] = 0; for (int i = 0; i < nsub; i++) { bar(t, subs[i].id, sizeof t); bar(t, subs[i].name, sizeof t); cat_(t, "\n"); } if (subs_ok) save_file("YTSUBS.TXT", t); }
static int sub_at(const char *id) { for (int i = 0; i < nsub; i++) if (same(subs[i].id, id)) return i; return -1; }
static void sub_toggle(const char *id, const char *name) {
    int i = sub_at(id); if (!id[0]) return;
    if (i >= 0) { for (; i + 1 < nsub; i++) subs[i] = subs[i + 1]; nsub--; say("Unsubscribed"); }
    else if (nsub < NSUB) { copy(subs[nsub].id, id, 28); copy(subs[nsub++].name, name, 44); say("Subscribed (kept on your SD card)"); } else { fail("That's as many as fit"); return; }
    save_subs();
}
/* short-lived buffers are in the 4 MB work area: a thumbnail's file in its first MB, these after it */
#define HTXT (NHIST * 250)
static char *work(u32 at) { u32 n; return (char *)plat_big_area(&n) + (1u << 20) + at; }
#define htxt (work(0))
#define hwas ((Item *)(void *)work(1u << 16))
#define thpx ((u16 *)(void *)work(2u << 16))
static int hist_items(Item *o, int max) {                              /* the newest first */
    u32 got = 0; char p[48]; path_of(p, "YTHIST.TXT"); int n = 0; if (!apps_sd() || !fat_read(p, htxt, HTXT - 1, &got)) return 0;
    htxt[got] = 0;
    for (char *l = htxt; *l && n < max;) {
        char *e = l; while (*e && *e != '\n') e++; char *nx = *e ? e + 1 : e; *e = 0; Item *it = &o[n]; memset(it, 0, sizeof *it);
        char *f[5]; int k = 0; for (char *q = l; k < 5; k++) { f[k] = q; while (*q && *q != '|') q++; if (!*q) break; *q++ = 0; }
        if (k == 5 && strlen_(f[0]) == 11) { it->kind = 1; copy(it->id, f[0], 28); copy(it->title, f[1], 104); copy(it->who, f[2], 44); copy(it->chan, f[3], 28); copy(it->len, f[4], 14); n++; }
        l = nx;
    }
    return n;
}
static void hist_add(const Page *v) {
    Item *h = hwas; int n = hist_items(h, NIT); htxt[0] = 0; bar(htxt, v->arg, HTXT); bar(htxt, v->title, HTXT); bar(htxt, v->who, HTXT); bar(htxt, v->chan, HTXT); bar(htxt, v->len, HTXT); cat_(htxt, "\n");
    for (int i = 0; i < n && i < NIT - 1; i++) if (!same(h[i].id, v->arg)) { bar(htxt, h[i].id, HTXT); bar(htxt, h[i].title, HTXT); bar(htxt, h[i].who, HTXT); bar(htxt, h[i].chan, HTXT); bar(htxt, h[i].len, HTXT); cat_(htxt, "\n"); }
    save_file("YTHIST.TXT", htxt);
}

/* ---- asking ---- */
static char visitor[200];                                              /* YouTube numbers its visitors: the one it gave, for this session */
static char *rbuf(void) { u32 hs; return (char *)plat_heap(&hs) + (16u << 20); }
#define RMAX ((2u << 20) - 16)
static void jput(char *o, int max, const char *s) {                    /* text into JSON */
    int k = strlen_(o); for (; *s && k < max - 8; s++) { char u[4]; if (*s == '"' || *s == '\\') { o[k++] = '\\'; o[k++] = *s; } else if ((u8)*s >= 0x80) { int m = font_utf8((u8)*s, u); for (int i = 0; i < m; i++) o[k++] = u[i]; } else if ((u8)*s >= 32) o[k++] = *s; }
    o[k] = 0;
}
static int ask(const char *what, const char *body, int player, u32 *len) {       /* the status */
    static char j[4600], hd[700], pa[80]; char L[16]; j[0] = hd[0] = 0; (void)L;
    add(j, "{\"context\":{\"client\":{\"clientName\":\"", sizeof j); add(j, player ? c_name : "WEB", sizeof j); add(j, "\",\"clientVersion\":\"", sizeof j); add(j, player ? c_ver : c_web, sizeof j); add(j, "\",", sizeof j);
    if (player && c_more[0]) { add(j, c_more, sizeof j); add(j, ",", sizeof j); }
    if (player) { add(j, "\"userAgent\":\"", sizeof j); add(j, c_agent, sizeof j); add(j, "\",\"timeZone\":\"UTC\",\"utcOffsetMinutes\":0,", sizeof j); }
    if (visitor[0]) { add(j, "\"visitorData\":\"", sizeof j); add(j, visitor, sizeof j); add(j, "\",", sizeof j); }
    add(j, "\"hl\":\"en\",\"gl\":\"US\"}},", sizeof j); add(j, body, sizeof j); add(j, "}", sizeof j);
    const char *host = player ? c_host : "youtubei.googleapis.com";
    add(hd, "X-YouTube-Client-Name: ", sizeof hd); add(hd, player ? c_num : "1", sizeof hd); add(hd, "\r\nX-YouTube-Client-Version: ", sizeof hd); add(hd, player ? c_ver : c_web, sizeof hd); add(hd, "\r\n", sizeof hd);
    if (player) { add(hd, "Origin: https://", sizeof hd); add(hd, host, sizeof hd); add(hd, "\r\n", sizeof hd); }
    if (visitor[0]) { add(hd, "X-Goog-Visitor-Id: ", sizeof hd); add(hd, visitor, sizeof hd); add(hd, "\r\n", sizeof hd); }
    pa[0] = 0; cat_(pa, "/youtubei/v1/"); cat_(pa, what); cat_(pa, "?prettyPrint=false");
    *len = 0; http_auth[0] = 0; cat_(http_auth, hd); http_no_cookies = 1; http_accept = "*/*"; if (player) http_agent = c_agent;
    int st = http_request("POST", host, 443, pa, (const u8 *)j, (u32)strlen_(j), "application/json", (u8 *)rbuf(), RMAX, len, 1, 0);
    http_auth[0] = 0; http_no_cookies = 0; http_accept = 0; http_agent = 0; if (*len > RMAX) *len = RMAX; rbuf()[*len] = 0;
    if (st == 200 && !visitor[0]) { const char *e = rbuf() + *len, *v = get(rbuf(), e, "responseContext.visitorData"); text(v, e, visitor, sizeof visitor, 0); }
    return st;
}
static void sorry(int st) { char m[80] = "", n[8]; if (st == -2) cat_(m, "YouTube's certificate isn't trusted (is the clock right?)"); else if (st <= 0) cat_(m, "Can't reach YouTube"); else { cat_(m, "YouTube answered with error "); itoa_(st, n); cat_(m, n); } fail(m); }
static int online(void) { if (net_cfg.up) return 1; fail("Not online: join Wi-Fi in System > Network first"); return 0; }

/* the videos and channels in a reply, whatever part of it they are in */
static void short_views(char *t) { int k = 0; for (; t[k]; k++) if (t[k] == ' ') return; if (k && t[0] >= '0' && t[0] <= '9') cat_(t, " views"); }
static void join(char *o, int max, const char *a, const char *b) { copy(o, a, max); if (a[0] && b[0]) add(o, " - ", max); add(o, b, max); }
static void collect(Page *g, const char *b, const char *e, const char *not_id) {
    for (const char *p = b; p < e && g->n < NIT; p++) {
        if (*p != '"') continue;
        int k = !mem_cmp(p, "\"videoRenderer\":{", 17) ? 1 : !mem_cmp(p, "\"lockupViewModel\":{", 19) ? 2 : !mem_cmp(p, "\"channelRenderer\":{", 19) ? 3 : !mem_cmp(p, "\"compactVideoRenderer\":{", 24) ? 4 : 0; if (!k) continue;
        while (*p != '{') p++;
        const char *z = skip(p, e), *v; Item *it = &g->it[g->n]; memset(it, 0, sizeof *it); char a[44], c[44]; a[0] = c[0] = 0;
        if (k == 3) { it->kind = 2; text(get(p, z, "channelId"), z, it->id, sizeof it->id, 0); words(get(p, z, "title"), z, it->title, sizeof it->title); words(get(p, z, "videoCountText"), z, a, sizeof a); if (!find(a, a + strlen_(a), "subscriber")) a[0] = 0; copy(it->info, a, sizeof it->info); copy(it->chan, it->id, 28); copy(it->who, "Channel", 44); }
        else if (k == 2) {
            char ty[40]; text(get(p, z, "contentType"), z, ty, sizeof ty, 0); if (!same(ty, "LOCKUP_CONTENT_TYPE_VIDEO")) { p = z - 1; continue; }
            it->kind = 1; text(get(p, z, "contentId"), z, it->id, sizeof it->id, 0); const char *m = get(p, z, "metadata.lockupMetadataViewModel");
            words(m ? get(m, z, "title") : 0, z, it->title, sizeof it->title); m = m ? get(m, z, "metadata.contentMetadataViewModel.metadataRows") : 0;
            const char *r1 = m ? get(m, z, "1.metadataParts") : 0, *r0 = m ? get(m, z, "0.metadataParts") : 0; if (r1) { words(get(r0, z, "0.text"), z, it->who, sizeof it->who); r0 = r1; } else copy(it->who, g->who, sizeof it->who);
            if (r0) { words(get(r0, z, "0.text"), z, a, 30); short_views(a); words(get(r0, z, "1.text"), z, c, sizeof c); } join(it->info, sizeof it->info, a, c);
            if ((v = find(p, z, "\"thumbnailBadgeViewModel\":"))) text(get(v + 26, z, "text"), z, it->len, sizeof it->len, 1);
            if ((v = find(p, z, "\"browseId\":\"UC"))) text(v + 11, z, it->chan, sizeof it->chan, 0); else copy(it->chan, g->chan, 28);
        } else {
            it->kind = 1; text(get(p, z, "videoId"), z, it->id, sizeof it->id, 0); words(get(p, z, "title"), z, it->title, sizeof it->title);
            if (!(v = get(p, z, "ownerText"))) { v = get(p, z, "longBylineText"); } words(v, z, it->who, sizeof it->who); words(get(p, z, "lengthText"), z, it->len, sizeof it->len);
            if (!words(get(p, z, "shortViewCountText"), z, a, sizeof a)) words(get(p, z, "viewCountText"), z, a, sizeof a); words(get(p, z, "publishedTimeText"), z, c, sizeof c); join(it->info, sizeof it->info, a, c);
            if (v) text(get(v, z, "runs.0.navigationEndpoint.browseEndpoint.browseId"), z, it->chan, sizeof it->chan, 0);
            if (!it->len[0] && find(p, z, "BADGE_STYLE_TYPE_LIVE_NOW")) copy(it->len, "LIVE", 14);
        }
        int dup = 0; for (int i = 0; i < g->n; i++) if (same(g->it[i].id, it->id)) dup = 1;
        if (it->id[0] && it->title[0] && !dup && (it->kind == 2 || strlen_(it->id) == 11) && !(not_id && same(not_id, it->id))) g->n++;
        p = z - 1;
    }
    /* what to ask for more: the last mark of its kind in the list */
    token[0] = 0; token_for = -1; static const char *const kinds[2] = { "CONTINUATION_REQUEST_TYPE_SEARCH", "CONTINUATION_REQUEST_TYPE_BROWSE" };
    for (const char *p = b; (p = find(p, e, "\"continuationItemRenderer\":{")); p += 28) {
        const char *q = p + 27, *z = skip(q, e), *c = get(q, z, "continuationEndpoint.continuationCommand"); char ty[48]; if (!c) continue;
        text(get(c, z, "request"), z, ty, sizeof ty, 0); if (!same(ty, kinds[g->kind == P_CHANNEL])) continue;
        const char *tv = get(c, z, "token"); if (!tv || str_end(tv, z) - tv > TOKEN - 8) continue; text(tv, z, token, sizeof token, 0); token_for = cur; break;
    }
}
static Page *fresh(int kind, const char *arg) {                        /* a new page on top (the oldest is let go) */
    if (cur == DEPTH - 1) { for (int i = 0; i + 1 < DEPTH; i++) pg[i] = pg[i + 1]; } else cur++;
    Page *g = &pg[cur]; memset(g, 0, sizeof *g); g->kind = kind; g->cat = -1; copy(g->arg, arg, sizeof g->arg); token[0] = 0; token_for = -1; return g;
}
static void enough(Page *g, const char *none) { if (!g->n) fail(none); else say(""); }
static int wait_line(void) {                                           /* a request would stop the video that is loading */
    if (!video_busy_net() || video_net_spare()) return 1;
    fail("The video is loading: try again in a moment"); return 0;
}
static void go_search(const char *q, int cat) {
    if (!online() || !wait_line()) return;
    static char b[500]; u32 n; busy = 1; say("Searching..."); ui_draw_now(); b[0] = 0; cat_(b, "\"query\":\""); jput(b, 460, q); cat_(b, "\""); if (cat >= 0) cat_(b, ",\"params\":\"CAMSBAgDEAE=\"");     /* a category: this week's videos, most watched first */
    int st = ask("search", b, 0, &n); busy = 0; if (st != 200) { sorry(st); return; }
    Page *g = cur >= 0 && pg[cur].kind == (cat >= 0 ? P_HOME : P_SEARCH) ? &pg[cur] : fresh(cat >= 0 ? P_HOME : P_SEARCH, q); g->n = g->top = 0; g->cat = cat; copy(g->arg, q, sizeof g->arg);
    collect(g, rbuf(), rbuf() + n, 0); enough(g, "Nothing found");
}
static void go_channel(const char *id, const char *name) {
    if (!id[0] || !online() || !wait_line()) return;
    char b[120] = "\"browseId\":\""; u32 n; busy = 1; say("Opening the channel..."); ui_draw_now(); cat_(b, id); cat_(b, "\",\"params\":\"EgZ2aWRlb3PyBgQKAjoA\"");
    int st = ask("browse", b, 0, &n); busy = 0; if (st != 200) { sorry(st); return; }
    static char nm[44]; copy(nm, name, 44); static char ci[28]; copy(ci, id, 28);
    Page *g = fresh(P_CHANNEL, ci); copy(g->chan, ci, 28); const char *e = rbuf() + n, *h = find(rbuf(), e, "\"pageHeaderViewModel\":{"); if (h) words(get(h + 22, e, "title.dynamicTextViewModel.text"), e, g->who, sizeof g->who); if (!g->who[0]) copy(g->who, nm, 44);
    collect(g, rbuf(), e, 0); enough(g, "This channel has no videos to show");
}
static void go_video(const Item *it0) {
    if (!online() || !wait_line()) return;
    static Item it; it = *it0; char b[40] = "\"videoId\":\""; u32 n; busy = 1; say("Opening..."); ui_draw_now(); cat_(b, it.id); cat_(b, "\"");
    int st = ask("next", b, 0, &n); busy = 0; if (st != 200) { sorry(st); return; }
    Page *g = fresh(P_VIDEO, it.id); copy(g->title, it.title, sizeof g->title); copy(g->who, it.who, sizeof g->who); copy(g->chan, it.chan, 28); copy(g->len, it.len, 14); copy(g->info, it.info, sizeof g->info);
    const char *e = rbuf() + n, *v; char a[40] = "", d[32] = "";
    if ((v = find(rbuf(), e, "\"videoPrimaryInfoRenderer\":{"))) { v += 27; const char *z = skip(v, e); words(get(v, z, "viewCount.videoViewCountRenderer.viewCount"), z, a, sizeof a); words(get(v, z, "dateText"), z, d, sizeof d); if (a[0] || d[0]) join(g->info, sizeof g->info, a, d); if (!g->title[0]) words(get(v, z, "title"), z, g->title, sizeof g->title); }
    if ((v = find(rbuf(), e, "\"videoOwnerRenderer\":{"))) { v += 21; const char *z = skip(v, e); char w[44]; if (words(get(v, z, "title"), z, w, sizeof w)) copy(g->who, w, 44); if ((v = find(v, z, "\"browseId\":\"UC"))) text(v + 11, z, g->chan, 28, 0); }
    about[0] = 0; copy(about_id, it.id, sizeof about_id); if ((v = find(rbuf(), e, "\"attributedDescription\":{"))) words(v + 24, e, about, sizeof about);
    char who[44]; copy(who, g->who, 44); g->who[0] = 0; collect(g, rbuf(), e, it.id); copy(g->who, who, 44); say("");
}
static void go_more(void) {
    if (cur < 0 || token_for != cur || !token[0] || !online() || !wait_line()) return;
    Page *g = &pg[cur]; static char b[TOKEN + 40]; b[0] = 0; cat_(b, "\"continuation\":\""); cat_(b, token); cat_(b, "\""); u32 n; busy = 1; say("Getting more..."); ui_draw_now();
    int st = ask(g->kind == P_CHANNEL ? "browse" : "search", b, 0, &n); busy = 0; if (st != 200) { sorry(st); return; }
    if (g->n > NIT - 12) { int cut = g->n - 8; for (int i = 0; i < 8; i++) g->it[i] = g->it[cut + i]; g->n = 8; g->top -= cut; if (g->top < 0) g->top = 0; }      /* room: the earlier ones go */
    int had = g->n; collect(g, rbuf(), rbuf() + n, 0); if (g->n > had) { g->top = had; say(""); } else fail("That's all");
}
static void local_page(int kind) {
    Page *g = cur >= 0 && pg[cur].kind == kind ? &pg[cur] : fresh(kind, ""); g->n = g->top = 0;
    if (kind == P_HISTORY) { g->n = hist_items(g->it, NIT); say(g->n ? "" : "Nothing watched yet"); }
    else { for (int i = 0; i < nsub && g->n < NIT; i++) { Item *it = &g->it[g->n++]; memset(it, 0, sizeof *it); it->kind = 2; copy(it->id, subs[i].id, 28); copy(it->chan, subs[i].id, 28); copy(it->title, subs[i].name, 104); copy(it->who, "Channel", 44); } say(nsub ? "" : "Channels you subscribe to are listed here"); }
}

/* ---- playing ---- */
static VideoTrack tv, ta;
static int pick(const char *f, const char *e, int sound, VideoTrack *o) {       /* the best stream for the quality chosen: its height (sound: 1), 0 none */
    int best = 0, bi = 0, bf = 0; o->url[0] = 0; const char *p = ws(f + 1, e);
    for (; p < e && *p == '{'; p = ws(skip(p, e), e)) {
        const char *z = skip(p, e), *u = get(p, z, "url"), *ix = get(p, z, "indexRange.end"); char mt[80]; text(get(p, z, "mimeType"), z, mt, sizeof mt, 0); if (!u || !ix) continue;
        if (str_end(u, z) - u >= VIDEO_URL * 3) continue;
        int h = (int)number(get(p, z, "height"), z), w = (int)number(get(p, z, "width"), z), it = (int)number(get(p, z, "itag"), z), fps = (int)number(get(p, z, "fps"), z), better;
        if (sound) { if (!find(mt, mt + strlen_(mt), "mp4a.40.2")) continue; const char *d = get(p, z, "audioTrack.audioIsDefault"); int def = !d || *d == 't'; h = 1 + (it == 140) + 2 * def; better = h > best; }
        else { if (!find(mt, mt + strlen_(mt), "avc1")) continue; int s = w < h ? w : h; h = s; int fits = h <= qual + 8, bfits = best && best <= qual + 8; better = !best || (fits && !bfits) || (fits == bfits && (fits ? h > best : h < best)) || (h == best && fps < bf); }
        if (better) { static char t[VIDEO_URL + 8]; if (text(u, z, t, sizeof t, 0) >= VIDEO_URL - 1) continue; best = h; bf = fps; bi = it; copy(o->url, t, VIDEO_URL); o->index_end = number(ix, z); }
    }
    (void)bi; return best;
}
static void play(void) {
    Page *g = &pg[cur]; if (g->kind != P_VIDEO || !online()) return;
    char b[100] = "\"videoId\":\""; u32 n; busy = 1; say("Asking YouTube for the video..."); ui_draw_now(); cat_(b, g->arg); cat_(b, "\",\"contentCheckOk\":true,\"racyCheckOk\":true");
    int st = ask("player", b, 1, &n); busy = 0; if (st != 200) { sorry(st); return; }
    const char *e = rbuf() + n, *s = get(rbuf(), e, "playabilityStatus"); char ok[32] = "", why[80] = ""; if (s) { text(get(s, e, "status"), e, ok, sizeof ok, 0); words(get(s, e, "reason"), e, why, sizeof why); }
    if (!same(ok, "OK")) { char m[80]; m[0] = 0; add(m, "YouTube says: ", 80); add(m, why[0] ? why : ok[0] ? ok : "nothing useful", 80); fail(m); return; }
    const char *f = get(rbuf(), e, "streamingData.adaptiveFormats"); u32 secs = number(get(rbuf(), e, "videoDetails.lengthSeconds"), e);
    if (!f || *f != '[' || !pick(f, e, 0, &tv) || !pick(f, e, 1, &ta)) { fail(get(rbuf(), e, "streamingData.hlsManifestUrl") && !secs ? "Live videos can't be played" : "No stream Halcyon can play"); return; }
    hist_add(g); say("Playing in Video (the picture is on the top screen)"); video_open_tracks(g->title, &tv, &ta, secs * 1000, c_agent);
}

/* ---- thumbnails: fetched one at a time while nothing else happens ---- */
#define TW 80
#define TH 45
#define NTH 64
static struct { char id[16]; u32 sum, used; u8 st; } th[NTH]; static u32 th_clock, th_wait; static int th_fails;       /* st: 1 there, 2 no picture */
static u16 *th_px(int i) { u32 hs; return (u16 *)(void *)((u8 *)plat_heap(&hs) + (38u << 20)) + i * TW * TH; }
static u32 th_sum(int i) { const u32 *p = (const u32 *)(const void *)th_px(i); u32 s = 1; for (int k = 0; k < TW * TH / 2; k++) s = (s << 1 | s >> 31) ^ p[k]; return s; }
static int th_find(const char *id) { for (int i = 0; i < NTH; i++) if (th[i].st && same(th[i].id, id)) return i; return -1; }
static void th_get(const char *id) {
    u32 n = 0, bs; u8 *b = plat_big_area(&bs); u16 *px = thpx; char pa[48] = "/vi/"; cat_(pa, id); cat_(pa, "/mqdefault.jpg");
    http_no_cookies = 1; int st = http_get("i.ytimg.com", 443, pa, b, (1u << 20) - 16, &n, 1, 0); http_no_cookies = 0;
    if (st <= 0) { th_fails++; th_wait = plat_ms() + (th_fails > 4 ? 60000u : 4000u * (u32)th_fails); return; }
    int o = 0; for (int i = 0; i < NTH; i++) if (!th[i].st) { o = i; break; } else if (th[i].used < th[o].used) o = i;
    copy(th[o].id, id, 16); th[o].used = ++th_clock; th[o].st = 2; ImageInfo inf; image_set_background(0);
    if (st == 200 && image_decode(b, n, px, 160, 90, &inf) && inf.w > 0 && inf.h > 0) {
        u16 *d = th_px(o); for (int y = 0; y < TH; y++) for (int x = 0; x < TW; x++) {         /* half size, each point the average of four */
            int sx = x * inf.w / TW, sy = y * inf.h / TH, s2 = sx + 1 < inf.w ? sx + 1 : sx, y2 = sy + 1 < inf.h ? sy + 1 : sy; const u16 *a = px + sy * inf.w, *c = px + y2 * inf.w; d[y * TW + x] = gfx_mix(gfx_mix(a[sx], a[s2], 16), gfx_mix(c[sx], c[s2], 16), 16); }
        th[o].sum = th_sum(o); th[o].st = 1; th_fails = 0;
    }
    image_set_background(0xFFFFFF);
}
#define Y_W 312
#define Y_H 196
#define ROW 48
static int list_y(const Page *g) { return g->kind == P_VIDEO ? 88 : g->kind == P_CHANNEL ? 40 : 38; }
static int rows(const Page *g) { return (Y_H - 12 - list_y(g)) / ROW; }
static void yt_step(void) {
    ui_idle_quiet = 1;                                    /* (a new thumbnail calls ui_dirty itself) */
    if (cur < 0 || busy || !ui_is_shown(APP_YOUTUBE)) { ui_idle = 0; return; }
    if (!net_cfg.up || (video_busy_net() && (video_busy() || !video_net_spare())) || (s32)(plat_ms() - th_wait) < 0) return;
    Page *g = &pg[cur]; if (g->kind == P_VIDEO && th_find(g->arg) < 0) { th_get(g->arg); ui_dirty(); return; }
    for (int i = g->top; i < g->n && i <= g->top + rows(g); i++) if (g->it[i].kind == 1 && th_find(g->it[i].id) < 0) { th_get(g->it[i].id); ui_dirty(); return; }
}
static void idle_on(void) { if (!ui_idle) ui_idle = yt_step; }
static void thumb(int x, int y, const char *id, const char *len) {
    int i = th_find(id); if (i >= 0 && th[i].st == 1 && th_sum(i) != th[i].sum) { th[i].st = 0; i = -1; }        /* another program used the memory: again */
    if (i >= 0 && th[i].st == 1) { th[i].used = ++th_clock; const u16 *p = th_px(i); for (int r = 0; r < TH; r++) for (int c = 0; c < TW; c++) gfx_pixel(x + c, y + r, p[r * TW + c]); }
    else { gfx_fill(x, y, TW, TH, RGB(70, 72, 80)); for (int k = 0; k < 7; k++) gfx_vline(x + 37 + k, y + 15 + k, 15 - 2 * k, RGB(130, 132, 140)); }
    if (len[0]) { int w = gfx_textw(len) + 4; gfx_fill(x + TW - w - 1, y + TH - 11, w, 10, C_BLACK); gfx_text(x + TW - w + 1, y + TH - 10, len, C_WHITE); }
}

/* ---- the window ---- */
static int wrap(int x, int y, int w, int lines, const char *t, u16 c) {          /* in at most `lines` lines; how many it took */
    int n = 0; while (*t && n < lines) {
        char l[64]; int k = 0, sp = 0; while (t[k] && t[k] != '\n' && k < 62) { l[k] = t[k]; l[k + 1] = 0; if (gfx_textw(l) > w) break; if (t[k] == ' ') sp = k; k++; }
        if (t[k] && t[k] != '\n' && n + 1 < lines && sp > 0) k = sp;
        if (!k) k = 1;
        l[k] = 0; if (n + 1 == lines && t[k] && k > 2) { l[k - 1] = '.'; l[k - 2] = '.'; }
        gfx_text(x, y + n * 10, l, c); t += k; while (*t == ' ' || *t == '\n') t++; n++; }
    return n;
}
static const char *const tab_name[3] = { "Home", "Channels", "History" };
static void y_draw(int cx, int cy) {
    gfx_fill(cx, cy, Y_W, Y_H, C_FACE); idle_on();
    gfx_button(cx + 2, cy + 2, 18, 16, hot == 0, "<");
    field(cx + 22, cy + 2, 120, 16, C_PAPER); gfx_clip(cx + 24, cy + 2, 116, 16); gfx_text(cx + 26, cy + 6, query[0] ? query : "Search YouTube", query[0] ? C_TEXT : C_SHADOW); gfx_noclip(); gfx_clip(cx, cy, Y_W, Y_H);
    int tx = cx + 145, tw[3] = { 36, 54, 46 }, k = cur >= 0 ? pg[cur].kind : -1; for (int i = 0; i < 3; i++) { gfx_button(tx, cy + 2, tw[i], 16, hot == 1 + i || (i == 0 && k == P_HOME) || (i == 1 && k == P_SUBS) || (i == 2 && k == P_HISTORY), tab_name[i]); tx += tw[i] + 1; }
    char q[8]; itoa_(qual, q); cat_(q, "p"); gfx_button(cx + Y_W - 28, cy + 2, 26, 16, hot == 4, q);
    if (cur < 0) { gfx_textc(cx, cy + 90, Y_W, net_cfg.up ? "Tap Home, or search" : "Not online: join Wi-Fi in System > Network first", C_TEXT); goto foot; }
    Page *g = &pg[cur]; int y = cy + 20, ly = cy + list_y(g), n = rows(g);
    if (g->kind == P_HOME) { int x = cx + 2; for (int i = 0; i < NCAT; i++) { int w = gfx_textw(cats[i]) + 8; gfx_button(x, y, w, 15, g->cat == i || hot == 20 + i, cats[i]); x += w + 1; } }
    else if (g->kind == P_VIDEO) {
        gfx_bevel(cx + 2, y, TW + 2, TH + 2, 1); thumb(cx + 3, y + 1, g->arg, g->len);
        int l = wrap(cx + 88, y + 1, Y_W - 92, 2, g->title, C_TEXT); wrap(cx + 89, y + 1, Y_W - 92, 2, g->title, C_TEXT); wrap(cx + 88, y + 3 + l * 10, Y_W - 92, 1, g->who, C_TEXT); wrap(cx + 88, y + 13 + l * 10, Y_W - 92, 1, g->info, C_SHADOW);
        static const char *const bt[4] = { "Play", "Channel", "", "About" }; int bw[4] = { 60, 60, 76, 60 }, x = cx + 2;
        for (int i = 0; i < 4; i++) { gfx_button(x, cy + 69, bw[i], 17, hot == 10 + i, i == 2 ? sub_at(g->chan) >= 0 ? "Unsubscribe" : "Subscribe" : bt[i]); x += bw[i] + 2; }
    } else if (g->kind == P_CHANNEL) { gfx_text(cx + 4, y + 5, g->who, C_TEXT); gfx_text(cx + 5, y + 5, g->who, C_TEXT); gfx_button(cx + Y_W - 80, y, 78, 17, hot == 12, sub_at(g->chan) >= 0 ? "Unsubscribe" : "Subscribe"); }
    else { char t[100] = ""; if (g->kind == P_SEARCH) { cat_(t, "Results for \""); add(t, g->arg, 90); cat_(t, "\""); } else cat_(t, g->kind == P_SUBS ? "Your channels" : "Watched on this 3DS"); wrap(cx + 4, y + 4, Y_W - 70, 1, t, C_TEXT); if (g->kind == P_HISTORY && g->n) gfx_button(cx + Y_W - 60, y, 58, 15, hot == 13, "Clear"); }
    field(cx + 2, ly - 1, Y_W - 18, n * ROW + 2, C_PAPER);
    for (int r = 0; r < n && g->top + r < g->n; r++) {
        const Item *it = &g->it[g->top + r]; int yy = ly + r * ROW; gfx_clip(cx + 3, yy, Y_W - 20, ROW); if (hot == 100 + r) gfx_fill(cx + 3, yy, Y_W - 20, ROW, gfx_mix(C_PAPER, C_SEL, 8));
        int x = cx + 90;
        if (it->kind == 1) thumb(cx + 5, yy + 2, it->id, it->len);
        else { gfx_fill(cx + 5, yy + 2, TW, TH, gfx_mix(C_PAPER, C_SEL, 10)); gfx_disc(cx + 45, yy + 18, 8, C_SEL); gfx_disc(cx + 45, yy + 46, 17, C_SEL); gfx_fill(cx + 5, yy + 47, TW, 2, C_PAPER); }
        int l = wrap(x, yy + 3, Y_W - 112, 2, it->title, C_TEXT); wrap(x, yy + 6 + l * 10, Y_W - 112, 1, it->who, C_TEXT); wrap(x, yy + 16 + l * 10, Y_W - 112, 1, it->info, C_SHADOW);
        gfx_noclip(); gfx_clip(cx, cy, Y_W, Y_H); gfx_hline(cx + 4, yy + ROW - 1, Y_W - 22, C_FACE);
    }
    int sx = cx + Y_W - 15, lh = n * ROW; gfx_button(sx, ly - 1, 13, lh / 2 + 1, hot == 5, 0); gfx_button(sx, ly + lh / 2, 13, lh - lh / 2 + 1, hot == 6, 0);
    for (int i = 0; i < 4; i++) { gfx_hline(sx + 6 - i, ly + lh / 4 + i - 2, 2 * i + 1, C_TEXT); gfx_hline(sx + 6 - i, ly + 3 * lh / 4 + 2 - i, 2 * i + 1, C_TEXT); }
foot:;
    char m[100]; copy(m, status, sizeof m); if (!m[0] && cur >= 0 && pg[cur].n) { Page *p = &pg[cur]; char t[8]; itoa_(p->top + 1, t); cat_(m, t); cat_(m, "-"); int z = p->top + rows(p); if (z > p->n) z = p->n; itoa_(z, t); cat_(m, t); cat_(m, " of "); itoa_(p->n, t); cat_(m, t); if (token_for == cur && token[0]) cat_(m, " (more at the end)"); if (p->kind == P_VIDEO) cat_(m, " related videos"); }
    gfx_clip(cx + 2, cy + Y_H - 11, Y_W - 4, 11); gfx_text(cx + 4, cy + Y_H - 9, m, C_SHADOW); gfx_noclip(); gfx_clip(cx, cy, Y_W, Y_H);
}
static void scroll(int d) {
    if (cur < 0) return;
    Page *g = &pg[cur]; int most = g->n - rows(g); if (most < 0) most = 0;
    if (d > 0 && g->top >= most && token_for == cur && token[0]) { go_more(); return; }
    g->top += d; if (g->top > most) g->top = most;
    if (g->top < 0) g->top = 0;
    status[0] = 0; ui_dirty();
}
static void search_done(int ok) { if (ok && query[0]) { ui_draw_now(); go_search(query, -1); } }
static void home(int cat) { char q[40]; copy(q, cat_q[cat], 40); go_search(q, cat); }
static void y_open(int arg) { (void)arg; static int once; if (once < 2) { int sd = apps_sd_soon(); if (sd || !once) { load_cfg(); load_subs(); } once = sd ? 2 : 1; } idle_on(); th_fails = 0; if (cur < 0 && net_cfg.up && !video_busy_net()) { ui_draw_now(); home(0); } }
static void y_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl; if (busy) return;
    if (in(x, y, 2, 2, 18, 16)) { hot = 0; if (cur > 0) { cur--; token[0] = 0; token_for = -1; status[0] = 0; } else say("This is the first page"); return; }
    if (in(x, y, 22, 2, 120, 16)) { ui_keyboard("Search YouTube", query, 60, 0, search_done); return; }
    if (in(x, y, 145, 2, 36, 16)) { hot = 1; home(cur >= 0 && pg[cur].kind == P_HOME && pg[cur].cat >= 0 ? pg[cur].cat : 0); return; }
    if (in(x, y, 182, 2, 54, 16)) { hot = 2; local_page(P_SUBS); return; }
    if (in(x, y, 237, 2, 46, 16)) { hot = 3; local_page(P_HISTORY); return; }
    if (in(x, y, Y_W - 28, 2, 26, 16)) { hot = 4; qual = qual == 144 ? 240 : qual == 240 ? 360 : 144; save_cfg(); say(qual == 144 ? "144p: for a slow connection or an Old 3DS" : qual == 240 ? "240p: fits the top screen" : "360p: sharper, but it may skip pictures"); return; }
    if (cur < 0) return;
    Page *g = &pg[cur]; int ly = list_y(g), lh = rows(g) * ROW;
    if (g->kind == P_HOME && y >= 20 && y < 36) { int bx = 2; for (int i = 0; i < NCAT; i++) { int w = gfx_textw(cats[i]) + 8; if (x >= bx && x < bx + w) { hot = 20 + i; home(i); return; } bx += w + 1; } return; }
    if (g->kind == P_VIDEO && in(x, y, 2, 20, TW + 2, TH + 2)) { hot = 10; play(); return; }
    if (g->kind == P_VIDEO && y >= 69 && y < 86) {
        if (x < 62) { hot = 10; play(); } else if (x >= 64 && x < 124) { hot = 11; go_channel(g->chan, g->who); } else if (x >= 126 && x < 202) { hot = 12; sub_toggle(g->chan, g->who); }
        else if (x >= 204 && x < 264) { hot = 13; if (same(about_id, g->arg) && about[0]) reader_open_text("About this video", about, (u32)strlen_(about)); else say("There is no description"); }
        return; }
    if (g->kind == P_CHANNEL && in(x, y, Y_W - 80, 20, 78, 17)) { hot = 12; sub_toggle(g->chan, g->who); return; }
    if (g->kind == P_HISTORY && in(x, y, Y_W - 60, 20, 58, 15)) { hot = 13; save_file("YTHIST.TXT", "\n"); g->n = g->top = 0; say("History cleared"); return; }
    if (x >= Y_W - 15 && y >= ly) { int up = y < ly + lh / 2; hot = up ? 5 : 6; scroll(up ? -rows(g) : rows(g)); return; }
    if (y >= ly && y < ly + lh && x < Y_W - 16) { int r = (y - ly) / ROW; if (g->top + r < g->n) { hot = 100 + r; ui_draw_now(); const Item *it = &g->it[g->top + r]; if (it->kind == 1) go_video(it); else go_channel(it->id, it->title); } }
}
static void y_release(void) { hot = -1; }
static void y_cstick(int dx, int dy) { static int acc; (void)dx; acc += dy; int l = acc / 24; if (l) { if (cur >= 0 && l > 0 && pg[cur].top >= pg[cur].n - rows(&pg[cur])) l = 0; if (l) scroll(l); acc = 0; } }
static void y_close(void) { if (ui_idle == yt_step) ui_idle = 0; }
/* a television with a picture on it */
const char *const icon_youtube[] = {
"....k......k....",".....k....k.....","......k..k......",".kkkkkkkkkkkkkk.",".kssssssssssssk.",".ksbbbbbbbbbbsk.",".ksbbbwwbbbbbsk.",".ksbbbwwwwbbbsk.",
".ksbbbwwwwbbbsk.",".ksbbbwwbbbbbsk.",".ksbbbbbbbbbbsk.",".kssssssssssssk.",".kkkkkkkkkkkkkk.","...kk......kk...","................","................"};
const App app_youtube = { "YouTube", icon_youtube, Y_W, Y_H, y_open, y_draw, y_press, 0, y_release, 0, 0, y_close, y_cstick };
