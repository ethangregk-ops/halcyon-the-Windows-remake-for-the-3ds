/* Radio and Podcasts: two windows on the network audio player (netaudio.c).
 * Radio: stations (RADIO.TXT, "Name|address" a line). Podcasts: podcast feeds (PODCASTS.TXT),
 * their episodes, each played from where you left it (PODPOS.TXT). Both keep playing while you
 * use other programs; closing the window stops it. */
#include "text.h"
#include "ui.h"
#include "net.h"
#include "fat.h"
#include "sound.h"
#include "netaudio.h"
#include "music.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
const char *apps_cfg_dir(void); int apps_sd(void); void fat_now(u16 *fd, u16 *ft);
u32 news_clean(const char *s, u32 n, char *o, u32 max, int strip_tags);
int news_element(const char *s, const char *e, const char *name, const char **ts, u32 *tl);
int news_attr(const char *s, u32 n, const char *name, char *out, int max);

/* ---- lists of "Name|address" kept on the card ---- */
#define LMAX 20
typedef struct { const char *file; char name[LMAX][36], url[LMAX][512]; int n, loaded; } List;
static void l_add(List *L, const char *line) {
    if (L->n >= LMAX) return;
    const char *bar = line; while (*bar && *bar != '|') bar++; if (!*bar) return;
    int k = 0; for (const char *p = line; p < bar && k < 35; p++) L->name[L->n][k++] = *p; L->name[L->n][k] = 0;
    k = 0; for (const char *p = bar + 1; *p && *p != '\r' && *p != '\n' && k < 511; p++) L->url[L->n][k++] = *p; L->url[L->n][k] = 0;
    if (L->url[L->n][0]) L->n++;
}
static void l_save(List *L) {
    static char t[LMAX * 560]; t[0] = 0;
    cat_(t, "# one a line: Name|address\n");
    for (int i = 0; i < L->n; i++) { cat_(t, L->name[i]); cat_(t, "|"); cat_(t, L->url[i]); cat_(t, "\n"); }
    u16 fd, ft; fat_now(&fd, &ft); if (apps_sd()) fat_save(apps_cfg_dir(), L->file, t, (u32)strlen_(t), fd, ft);
}
static void l_load(List *L, const char *const *defaults) {
    if (L->loaded) return; if (apps_sd_soon()) { L->loaded = 1; L->n = 0; }     /* no card yet: the usual list, and look again */
    static char t[LMAX * 560 + 64]; u32 got = 0;
    char path[40] = ""; cat_(path, apps_cfg_dir()); if (path[1]) cat_(path, "/"); cat_(path, L->file);
    if (apps_sd() && fat_read(path, t, sizeof t - 1, &got)) {
        t[got] = 0;
        for (char *l = t; *l;) { char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; if (l[0] != '#') l_add(L, l); *e = sv; l = *e ? e + 1 : e; }
    }
    if (!L->n) for (int i = 0; defaults[i]; i++) l_add(L, defaults[i]);
}
static void l_remove(List *L, int i) { for (int j = i; j + 1 < L->n; j++) { memcpy(L->name[j], L->name[j + 1], 36); memcpy(L->url[j], L->url[j + 1], 512); } if (L->n) L->n--; l_save(L); }

/* ---- the now-playing bar, shared ---- */
static int source;                                     /* who started what's playing: 1 Radio, 2 Podcasts */
static void two(char *o, u32 v) { char t[12]; if (v < 10) cat_(o, "0"); itoa_((int)v, t); cat_(o, t); }
static void hms(char *o, u32 ms) { u32 s = ms / 1000; if (s >= 3600) { char t[8]; itoa_((int)(s / 3600), t); cat_(o, t); cat_(o, ":"); two(o, s / 60 % 60); } else { char t[8]; itoa_((int)(s / 60), t); cat_(o, t); } cat_(o, ":"); two(o, s % 60); }
static const char *state_text(void) {
    switch (na_state()) {
    case NA_CONNECTING: return "Connecting..."; case NA_BUFFERING: return "Loading..."; case NA_PLAYING: return "Playing";
    case NA_PAUSED: return "Paused"; case NA_ERROR: return na_why(); case NA_ENDED: return "Finished"; }
    return "";
}
static int playing_here(int who) { return source == who && na_state() != NA_OFF; }
static void dl_bar(int cx, int y, int w); static void dl_pause(void);
static void bar_draw(int cx, int y, int w, int who, int hot) {     /* 40 pixels tall */
    gfx_fill(cx + 2, y, w - 4, 40, RGB(36, 40, 56)); gfx_bevel(cx + 2, y, w - 4, 40, 1);
    int mine = playing_here(who);
    gfx_clip(cx + 6, y + 3, w - 12, 12); gfx_text(cx + 8, y + 5, mine ? na_title() : "Nothing playing", RGB(230, 232, 240)); gfx_noclip();
    char t[320] = ""; if (mine) { cat_(t, state_text()); if (!na_live() && (na_state() == NA_PLAYING || na_state() == NA_PAUSED)) { cat_(t, "  "); hms(t, na_pos_ms()); if (na_total_ms()) { cat_(t, " / "); hms(t, na_total_ms()); } } }
    gfx_clip(cx + 6, y + 15, w - (mine && na_state() == NA_ERROR ? 64 : 12), 10); gfx_text(cx + 8, y + 16, t, na_state() == NA_ERROR && mine ? RGB(250, 150, 140) : RGB(170, 180, 210)); gfx_noclip();
    if (mine && na_state() == NA_ERROR) gfx_button(cx + w - 56, y + 2, 50, 12, hot == 90, "Details");
    else if (na_sleep_left()) { char z[16] = "Sleep "; char n[6]; itoa_(na_sleep_left(), n); cat_(z, n); cat_(z, " min"); gfx_text(cx + w - 8 - gfx_textw(z), y + 5, z, RGB(250, 220, 140)); }
    if (who == 2 && !mine) dl_bar(cx, y, w);
}
void reader_open_text(const char *title, const char *text, u32 len);
static int details_press(int x, int y, int w, int bar_y, int who) {   /* the Details button: the connection log in Inbox */
    if (!(playing_here(who) && na_state() == NA_ERROR && in(x, y, w - 56, bar_y + 2, 50, 12))) return 0;
    reader_open_text("Connection details", na_log(), (u32)strlen_(na_log())); return 1;
}
static void restore_clip(int cx, int cy, int w, int h) { gfx_clip(cx, cy, w, h); }

/* ================================ Radio ================================ */
static List stations = { "RADIO.TXT" };
static const char *const st_def[] = {
    "SomaFM Groove Salad|https://ice2.somafm.com/groovesalad-128-mp3", "SomaFM Drone Zone|https://ice2.somafm.com/dronezone-128-mp3",
    "SomaFM Indie Pop Rocks|https://ice2.somafm.com/indiepop-128-mp3", "SomaFM Secret Agent|https://ice2.somafm.com/secretagent-128-mp3",
    "Radio Paradise|https://stream.radioparadise.com/mp3-128", "KEXP Seattle|https://kexp-mp3-128.streamguys1.com/kexp128.mp3", 0 };
static int r_top, r_hot = -1, r_cur = -1, r_mode; static u32 r_armed;   /* r_mode 1: the stations found */
#define NFOUND 20
static char f_name[NFOUND][36], f_url[NFOUND][512], f_info[NFOUND][28]; static int nfound; static char r_status[64];
#define R_W 290
#define R_H 186
#define R_ROW 16
static int r_rows(void) { return (R_H - 22 - 44) / R_ROW; }
static void r_play(int i) { dl_pause(); r_cur = i; source = 1; na_play(stations.url[i], stations.name[i], 0); }
static void sleep_next(void) {                         /* Off, 15, 30, 60, 90 minutes */
    static const int m[5] = { 0, 15, 30, 60, 90 }; int cur = na_sleep_left(), k = 0;
    if (cur) for (k = 1; k < 5 && m[k] < cur; k++) ;
    k = cur ? (k + 1) % 5 : 1; na_sleep(m[k]);
    char t[48] = "Sleep timer: "; if (m[k]) { char n[6]; itoa_(m[k], n); cat_(t, n); cat_(t, " minutes"); } else cat_(t, "off"); ui_notify(t, 1, 2500);
}
/* the alarm's station (System > Clock): by name */
int radio_count(void) { l_load(&stations, st_def); return stations.n; }
const char *radio_name(int i) { return i >= 0 && i < stations.n ? stations.name[i] : ""; }
int radio_wake(const char *name) {                     /* 1 = it's starting */
    l_load(&stations, st_def);
    for (int i = 0; i < stations.n; i++) if (!mem_cmp(stations.name[i], name, strlen_(name) + 1)) {
        if (!net_cfg.up) return 0;
        na_volume(na_get_volume() < 50 ? 50 : na_get_volume());
        r_play(i); return na_state() == NA_BUFFERING || na_state() == NA_PLAYING;
    }
    return 0;
}
static char r_new_url[200], r_new_name[36];
static void no_bar(char *s) { for (; *s; s++) if (*s == '|') *s = '/'; }     /* it parts the name from the address in the file */
static int l_full(const List *L) { if (L->n < LMAX) return 0; ui_notify("The list is full: remove one first", 0, 5000); sound_play(SND_ERROR); return 1; }
static void r_name_done(int ok) { if (!ok || l_full(&stations)) return; no_bar(r_new_name); if (!r_new_name[0]) cat_(r_new_name, "My station"); char l[240] = ""; cat_(l, r_new_name); cat_(l, "|"); cat_(l, r_new_url); l_add(&stations, l); l_save(&stations); r_play(stations.n - 1); }
/* JSON from the station directory: "key":"value" (with \u and \" escapes) or "key":number */
static int jstr(const char *s, const char *e, const char *key, char *out, int max) {
    int L = strlen_(key);
    for (const char *p = s; p + L + 3 < e; p++) {
        if (*p != '"' || mem_cmp(p + 1, key, L) || p[1 + L] != '"') continue;
        const char *q = p + 2 + L; while (q < e && (*q == ' ' || *q == ':')) q++;
        int k = 0;
        if (*q == '"') { for (q++; q < e && *q != '"' && k < max - 1; q++) {
            if (*q == '\\' && q + 1 < e) { q++; if (*q == 'u' && q + 4 < e) { u32 cp = 0; for (int i = 1; i <= 4; i++) { char c = q[i]; cp = cp * 16 + (u32)(c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0'); } q += 4; { char f = font_ch(cp); if (f) out[k++] = f; } continue; }
                                    out[k++] = *q == 'n' ? ' ' : *q; continue; }
            out[k++] = *q; } }
        else while (q < e && *q != ',' && *q != '}' && k < max - 1) out[k++] = *q++;
        out[k] = 0; text_to_font(out, (u32)k); return 1;
    }
    out[0] = 0; return 0;
}
static void r_say(const char *m) { r_status[0] = 0; int k = 0; for (; m[k] && k < 62; k++) r_status[k] = m[k]; r_status[k] = 0; ui_draw_now(); }
static void r_find(const char *q) {
    if (!net_cfg.up) { r_say("Not online: join Wi-Fi first"); sound_play(SND_ERROR); return; }
    static char path[200]; static const char *const hosts[3] = { "de1.api.radio-browser.info", "nl1.api.radio-browser.info", "at1.api.radio-browser.info" };
    if (na_state() != NA_OFF) na_stop();                 /* one connection at a time: the search needs it */
    u32 hs; u8 *b = (u8 *)plat_heap(&hs) + (16u << 20); u32 n = 0; int st = 0;
    int other = 0;                                        /* found, but in a format Halcyon can't play */
    for (int pass = 0; pass < 1; pass++) {
        path[0] = 0; cat_(path, "/json/stations/search?limit=60&hidebroken=true&order=clickcount&reverse=true&name=");
        int k = strlen_(path); for (const char *c = q; *c && k < 190; c++) { u8 v = (u8)*c; if ((v >= 'A' && v <= 'Z') || (v >= 'a' && v <= 'z') || (v >= '0' && v <= '9') || v == '.' || v == '-') path[k++] = (char)v; else k += font_url(v, path + k); } path[k] = 0;
        r_say("Looking for stations...");
        for (int h = 0; h < 3; h++) { st = http_get(hosts[h], 443, path, b, (1u << 20) - 1, &n, 1, 0); http_close(); if (st == 200) break; }
        if (st != 200) { char m[48] = "The station directory didn't answer ("; char t[8]; itoa_(st, t); cat_(m, t); cat_(m, ")"); r_say(m); sound_play(SND_ERROR); return; }
        b[n] = 0; nfound = 0; const char *e = (const char *)b + n;
        for (const char *p = (const char *)b; p < e && nfound < NFOUND; p++) {
            if (*p != '{') continue;
            const char *z = p; int d = 0; for (; z < e; z++) { if (*z == '{') d++; else if (*z == '}' && --d == 0) break; }
            char codec[12], br[8], cc[8];
            jstr(p, z, "name", f_name[nfound], 36); jstr(p, z, "url_resolved", f_url[nfound], 512); if (!f_url[nfound][0]) jstr(p, z, "url", f_url[nfound], 512);
            jstr(p, z, "codec", codec, sizeof codec); jstr(p, z, "bitrate", br, sizeof br); jstr(p, z, "countrycode", cc, sizeof cc);
            f_info[nfound][0] = 0; cat_(f_info[nfound], codec); if (br[0] && br[0] != '0') { cat_(f_info[nfound], " "); cat_(f_info[nfound], br); cat_(f_info[nfound], "k"); } if (cc[0]) { cat_(f_info[nfound], " "); cat_(f_info[nfound], cc); }
            int ok_codec = 0; { char u[12]; int i = 0; for (; codec[i] && i < 11; i++) u[i] = (char)(codec[i] >= 'a' && codec[i] <= 'z' ? codec[i] - 32 : codec[i]); u[i] = 0;
                                if (!mem_cmp(u, "MP3", 4) || !mem_cmp(u, "AAC", 4) || !mem_cmp(u, "AAC+", 5)) ok_codec = 1; }
            if (f_name[nfound][0] && f_url[nfound][0]) { if (ok_codec) nfound++; else other++; }
            p = z;
        }
        if (!nfound) { if (other) { char m[64] = ""; char t[6]; itoa_(other, t); cat_(m, t); cat_(m, " found, but none send MP3 or AAC"); r_say(m); } else r_say("No station by that name"); sound_play(SND_ERROR); return; }
    }
    r_mode = 1; r_top = 0; char m[48] = ""; char t[6]; itoa_(nfound, t); cat_(m, t); cat_(m, " found: tap one to add and play it"); r_say(m);
}
static void r_pick(int i) {                               /* a station found: keep it, play it */
    if (l_full(&stations)) return; no_bar(f_name[i]);
    static char l[560]; l[0] = 0; cat_(l, f_name[i]); cat_(l, "|"); cat_(l, f_url[i]); l_add(&stations, l); l_save(&stations);
    r_mode = 0; r_status[0] = 0; r_play(stations.n - 1);
}
static int looks_like_address(const char *s) {
    if (!mem_cmp(s, "http://", 7) || !mem_cmp(s, "https://", 8)) return 1;
    int dot = 0; for (const char *c = s; *c; c++) { if (*c == ' ') return 0; if (*c == '.') dot = 1; }
    for (const char *c = s; *c; c++) if (*c == '/' ) return dot;
    return 0;
}
static void r_url_done(int ok) {
    if (!ok || !r_new_url[0]) return;
    if (!looks_like_address(r_new_url)) { ui_draw_now(); r_find(r_new_url); return; }   /* a name: look it up */
    if (mem_cmp(r_new_url, "http", 4)) { char t[200] = "http://"; cat_(t, r_new_url); r_new_url[0] = 0; cat_(r_new_url, t); }
    r_new_name[0] = 0; ui_keyboard("The station's name", r_new_name, 34, 0, r_name_done);
}
static void r_draw(int cx, int cy) {
    gfx_fill(cx, cy, R_W, R_H, C_FACE);
    static const char *const lab[7] = { "Play", "Stop", "Vol -", "Vol +", "Add", "Remove", "Sleep" }; static const s16 bx[7] = { 2, 44, 86, 128, 170, 212, 256 }, bw[7] = { 40, 40, 40, 40, 40, 42, 32 };
    for (int i = 0; i < 7; i++) gfx_button(cx + bx[i], cy + 2, bw[i], 16, r_hot == i || (i == 0 && playing_here(1) && na_state() == NA_PLAYING), i == 0 && playing_here(1) && na_state() == NA_PLAYING ? "Pause" : lab[i]);
    int ly = cy + 22, lh = r_rows() * R_ROW;
    field(cx + 2, ly, R_W - 18, lh + 2, C_PAPER);
    if (r_mode) {                                          /* stations found: name, then format and country */
        gfx_fill(cx, cy, R_W, 20, C_FACE); gfx_button(cx + 2, cy + 2, 60, 16, r_hot == 0, "< Back");
        gfx_clip(cx + 66, cy + 2, R_W - 70, 16); gfx_text(cx + 68, cy + 6, r_status, C_TEXT); gfx_noclip(); restore_clip(cx, cy, R_W, R_H);
        for (int r = 0; r < r_rows() && r_top + r < nfound; r++) {
            int i = r_top + r, y = ly + 2 + r * R_ROW;
            gfx_clip(cx + 4, y, R_W - 22, R_ROW); gfx_text(cx + 8, y + 4, f_name[i], C_TEXT); gfx_text(cx + R_W - 22 - 6 - gfx_textw(f_info[i]), y + 4, f_info[i], C_SHADOW); gfx_noclip(); restore_clip(cx, cy, R_W, R_H);
        }
    } else
    for (int r = 0; r < r_rows() && r_top + r < stations.n; r++) {
        int i = r_top + r, y = ly + 2 + r * R_ROW, on = i == r_cur && playing_here(1);
        if (on) gfx_fill(cx + 4, y, R_W - 22, R_ROW - 1, RGB(200, 220, 250));
        gfx_clip(cx + 4, y, R_W - 22, R_ROW); gfx_text(cx + 8, y + 4, stations.name[i], C_TEXT); if (on) gfx_text(cx + 9, y + 4, stations.name[i], C_TEXT); gfx_noclip(); restore_clip(cx, cy, R_W, R_H);
    }
    int sx = cx + R_W - 15;
    gfx_button(sx, ly, 13, lh / 2 + 1, 0, "-"); gfx_button(sx, ly + lh / 2 + 1, 13, lh - lh / 2 + 1, 0, "+");
    bar_draw(cx, cy + R_H - 42, R_W, 1, r_hot);
    if (!r_mode && r_status[0] && !playing_here(1)) { gfx_clip(cx + 6, cy + R_H - 27, R_W - 60, 10); gfx_text(cx + 8, cy + R_H - 26, r_status, RGB(250, 200, 120)); gfx_noclip(); restore_clip(cx, cy, R_W, R_H); }
    char v[16] = "Volume "; char t[6]; itoa_(na_get_volume(), t); cat_(v, t); cat_(v, "%"); gfx_text(cx + R_W - 8 - gfx_textw(v), cy + R_H - 14, v, RGB(170, 180, 210));
    restore_clip(cx, cy, R_W, R_H);
}
static void r_press(int x, int y, int btn, int dbl) {
    (void)dbl;
    if (details_press(x, y, R_W, R_H - 42, 1)) { r_hot = 90; return; }
    if (r_mode) { if (btn == 1 || in(x, y, 2, 2, 60, 16)) { r_mode = 0; r_hot = 0; return; }
                  int r = (y - 24) / R_ROW; if (y >= 24 && r < r_rows() && r_top + r < nfound) { r_hot = 20; r_pick(r_top + r); } return; }
    static const s16 bx[7] = { 2, 44, 86, 128, 170, 212, 256 }, bw[7] = { 40, 40, 40, 40, 40, 42, 32 };
    for (int i = 0; i < 7; i++) if (in(x, y, bx[i], 2, bw[i], 16)) {
        r_hot = i;
        if (i == 6) { sleep_next(); return; }
        if (i == 0) { if (playing_here(1) && (na_state() == NA_PLAYING || na_state() == NA_BUFFERING)) na_stop(); else if (r_cur >= 0) r_play(r_cur); else if (stations.n) r_play(0); }
        else if (i == 1) { if (source == 1) na_stop(); }
        else if (i == 2) na_volume(na_get_volume() - 10);
        else if (i == 3) na_volume(na_get_volume() + 10);
        else if (i == 4) { r_new_url[0] = 0; ui_keyboard("Station name (e.g. WNYC) or address", r_new_url, 190, 0, r_url_done); }
        else if (r_cur >= 0) { if (plat_ms() - r_armed > 3000) { r_armed = plat_ms(); ui_notify("Tap Remove again to remove the station", 1, 3000); } else { r_armed = 0; if (source == 1) na_stop(); l_remove(&stations, r_cur); r_cur = -1; } }
        return;
    }
    int lh = r_rows() * R_ROW;
    if (x >= R_W - 15 && y >= 22 && y < 22 + lh) { r_top += y < 22 + lh / 2 ? -r_rows() : r_rows(); if (r_top > stations.n - r_rows()) r_top = stations.n - r_rows(); if (r_top < 0) r_top = 0; return; }
    if (y >= 24 && y < 22 + lh) { int r = (y - 24) / R_ROW; if (r_top + r < stations.n) r_play(r_top + r); }
}
static void r_release(void) { r_hot = -1; }
static void r_open(int arg) { (void)arg; l_load(&stations, st_def); }
static void r_close(void) { if (source == 1) na_stop(); }
const char *const icon_radio[] = {
"................","..........k.....",".........k......","........k.......",".kkkkkkkkkkkkkk.",".kooooooooooook.",".kokkkkkoowwwok.",".kokwkwkoowkwok.",
".kokkkkkoowwwok.",".kokwkwkooooook.",".kokkkkkoorrrok.",".kooooooooooook.",".kkkkkkkkkkkkkk.","..k..........k..","................","................"};
const App app_radio = { "Radio", icon_radio, R_W, R_H, r_open, r_draw, r_press, 0, r_release, 0, 0, r_close, 0 };

/* =============================== Podcasts =============================== */
static List feeds = { "PODCASTS.TXT" };
static const char *const pf_def[] = {
    "NPR News Now|https://feeds.npr.org/500005/podcast.xml", "Up First (NPR)|https://feeds.npr.org/510318/podcast.xml",
    "Planet Money (NPR)|https://feeds.npr.org/510289/podcast.xml", "The Daily (NYT)|https://feeds.simplecast.com/54nAGcIl", 0 };
#define NEP 40
typedef struct { char title[100], url[1024], date[20], dur[10]; } Ep;
static Ep eps[NEP]; static int nep, p_cur, p_top, p_hot = -1, p_loaded = -1, p_busy, p_playing = -1; static u32 p_armed;
static char p_status[64];
#define P_W 290
#define P_H 186
#define P_ROW 22
static int p_rows(void) { return (P_H - 22 - 44) / P_ROW; }
/* where each episode was left: PODPOS.TXT, "bytes|address" */
#define NPOS 30
static char pos_url[NPOS][1024]; static u32 pos_at[NPOS]; static int npos, pos_loaded;
static void pos_load(void) {
    if (pos_loaded || !apps_sd_soon()) return; pos_loaded = 1;
    static char t[NPOS * 1040]; u32 got = 0; char path[40] = ""; cat_(path, apps_cfg_dir()); if (path[1]) cat_(path, "/"); cat_(path, "PODPOS.TXT");
    if (!apps_sd() || !fat_read(path, t, sizeof t - 1, &got)) return; t[got] = 0;
    for (char *l = t; *l && npos < NPOS;) {
        char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0;
        u32 v = 0; char *q = l; while (*q >= '0' && *q <= '9') v = v * 10 + (u32)(*q++ - '0');
        if (*q == '|') { int k = 0; for (q++; *q && *q != '\r' && k < 1023; q++) pos_url[npos][k++] = *q; pos_url[npos][k] = 0; pos_at[npos++] = v; }
        *e = sv; l = *e ? e + 1 : e;
    }
}
static int pos_find(const char *u) { for (int i = 0; i < npos; i++) if (!mem_cmp(pos_url[i], u, strlen_(u) + 1)) return i; return -1; }
static void pos_set(const char *u, u32 at) {
    pos_load(); int i = pos_find(u); if (i >= 0 && pos_at[i] == at) return;     /* (paused: nothing new to write) */
    if (i < 0) { if (npos == NPOS) { for (int j = 1; j < NPOS; j++) { memcpy(pos_url[j - 1], pos_url[j], 1024); pos_at[j - 1] = pos_at[j]; } npos--; } i = npos++; int k = 0; for (; u[k] && k < 1023; k++) pos_url[i][k] = u[k]; pos_url[i][k] = 0; }
    pos_at[i] = at;
    static char t[NPOS * 1040]; t[0] = 0;
    for (int j = 0; j < npos; j++) { char n[12]; itoa_((int)pos_at[j], n); cat_(t, n); cat_(t, "|"); cat_(t, pos_url[j]); cat_(t, "\n"); }
    u16 fd, ft; fat_now(&fd, &ft); if (apps_sd()) fat_save(apps_cfg_dir(), "PODPOS.TXT", t, (u32)strlen_(t), fd, ft);
}
static char p_play_url[1024];                          /* what plays: the list may show another podcast by now */
static void keep_position(void) { if (source == 2 && p_play_url[0] && !na_live() && na_state() != NA_OFF && na_state() != NA_ERROR) pos_set(p_play_url, na_state() == NA_ENDED ? 0 : na_pos_bytes()); }
static void p_say(const char *m) { p_status[0] = 0; int k = 0; for (; m[k] && k < 62; k++) p_status[k] = m[k]; p_status[k] = 0; ui_draw_now(); }
static struct { int on, ep, tries; u32 got, total, bn, shown; char url[1024], part[160], done[160], title[100]; } dl;
static void p_parse(const char *x, u32 n) {
    nep = 0; p_top = 0; const char *end = x + n;
    for (const char *p = x; p < end && nep < NEP;) {
        const char *is; u32 il; if (news_element(p, end, "item", &is, &il) != 1) break;
        const char *ie = is + il, *ts; u32 tl; Ep *e = &eps[nep];
        e->title[0] = e->url[0] = e->date[0] = e->dur[0] = 0;
        if (news_element(is, ie, "title", &ts, &tl) == 1) news_clean(ts, tl, e->title, sizeof e->title, 1);
        if (news_element(is, ie, "enclosure", &ts, &tl)) news_attr(ts, tl, "url", e->url, sizeof e->url);
        { int k = 0; char *q = e->url; static char d[1024]; for (int i = 0; q[i] && k < 1023; i++) { if (q[i] == '&' && !mem_cmp(q + i, "&amp;", 5)) { d[k++] = '&'; i += 4; } else d[k++] = q[i]; } d[k] = 0; memcpy(e->url, d, (u32)k + 1); }
        if (news_element(is, ie, "pubDate", &ts, &tl) == 1) { char d[40] = ""; news_clean(ts, tl, d, sizeof d, 1); const char *q = d; if (q[3] == ',') q += 5; int k = 0; for (; q[k] && k < 11; k++) e->date[k] = q[k]; e->date[k] = 0; }
        if (news_element(is, ie, "itunes:duration", &ts, &tl) == 1) {
            char d[16]; news_clean(ts, tl, d, sizeof d, 1); int colon = 0; for (int i = 0; d[i]; i++) if (d[i] == ':') colon = 1;
            if (colon) { int k = 0; for (; d[k] && k < 9; k++) e->dur[k] = d[k]; e->dur[k] = 0; }
            else { u32 s = 0; for (int i = 0; d[i] >= '0' && d[i] <= '9' && s < 36000; i++) s = s * 10 + (u32)(d[i] - '0'); hms(e->dur, s * 1000); }
        }
        if (e->title[0] && e->url[0]) nep++;
        p = ie;
    }
    p_playing = -1; dl.ep = -1;                          /* find them again in the new list */
    for (int i = 0; i < nep; i++) { int n = strlen_(eps[i].url) + 1; if (p_play_url[0] && !mem_cmp(eps[i].url, p_play_url, n)) p_playing = i; if (dl.on && !mem_cmp(eps[i].url, dl.url, n)) dl.ep = i; }
}
static void p_fetch(void) {
    if (!net_cfg.up) { p_say("Not online: join Wi-Fi first"); sound_play(SND_ERROR); return; }
    if (p_cur < 0 || p_cur >= feeds.n) return;
    static char url[1024]; url[0] = 0; cat_(url, feeds.url[p_cur]);
    u32 hs; u8 *b = (u8 *)plat_heap(&hs) + (16u << 20); u32 n = 0; int st = 0;
    p_busy = 1; p_say("Getting the episodes...");
    for (int hop = 0; hop < 5; hop++) {
        char host[100]; static char path[1024]; int port = 80, sec = 0; const char *u = url;
        if (!mem_cmp(u, "https://", 8)) { sec = 1; port = 443; u += 8; } else if (!mem_cmp(u, "http://", 7)) u += 7; else break;
        int k = 0; while (*u && *u != '/' && *u != ':' && k < 99) host[k++] = *u++; host[k] = 0;
        if (*u == ':') { port = 0; for (u++; *u >= '0' && *u <= '9'; u++) port = port * 10 + (*u - '0'); }
        k = 0; if (*u != '/') path[k++] = '/'; while (*u && k < 1023) path[k++] = *u++; path[k] = 0;
        st = http_get(host, (u16)port, path, b, (3u << 20) - 1, &n, sec, 0); http_close();
        if (st >= 300 && st < 400 && http_location[0]) { if (http_location[0] == '/') { static char t[1024]; t[0] = 0; cat_(t, sec ? "https://" : "http://"); cat_(t, host); int q = strlen_(t); for (int i = 0; http_location[i] && q < 1023; i++) t[q++] = http_location[i]; t[q] = 0; url[0] = 0; cat_(url, t); } else { int q = 0; for (; http_location[q] && q < 1023; q++) url[q] = http_location[q]; url[q] = 0; } continue; }
        break;
    }
    p_busy = 0;
    if (st != 200) { char m[48] = "Couldn't get the feed ("; char k[8]; itoa_(st, k); cat_(m, st == -2 ? "certificate not trusted" : st < 0 ? "no connection" : k); cat_(m, ")"); p_say(m); sound_play(SND_ERROR); return; }
    b[n] = 0; p_parse((const char *)b, n); p_loaded = p_cur;
    if (!nep) { p_say("No episodes with sound found"); sound_play(SND_ERROR); return; }
    char m[40] = ""; char k[8]; itoa_(nep, k); cat_(m, k); cat_(m, " episodes"); p_say(m);
}
static int ep_saved(int i); static void ep_file(const char *title, char *out, const char *ext); static void dl_start(int i);
static void p_play(int i) {
    if (ep_saved(i)) {                                  /* saved: Music plays it from the card */
        keep_position(); if (source == 2) na_stop(); p_playing = i; p_play_url[0] = 0; cat_(p_play_url, eps[i].url);
        char f[160]; ep_file(eps[i].title, f, ".mp3"); if (!music_open_file(f)) { p_say("Media Player couldn't open the saved file"); sound_play(SND_ERROR); }
        return;
    }
    dl_pause();
    keep_position();
    pos_load(); int f = pos_find(eps[i].url); u32 from = f >= 0 ? pos_at[f] : 0;
    p_playing = i; source = 2; p_play_url[0] = 0; cat_(p_play_url, eps[i].url); na_play(eps[i].url, eps[i].title, from);
}
static char p_new_url[200], p_new_name[36];
static void p_name_done(int ok) { if (!ok || l_full(&feeds)) return; no_bar(p_new_name); if (!p_new_name[0]) cat_(p_new_name, "My podcast"); char l[240] = ""; cat_(l, p_new_name); cat_(l, "|"); cat_(l, p_new_url); l_add(&feeds, l); l_save(&feeds); p_cur = feeds.n - 1; ui_draw_now(); p_fetch(); }
static void p_url_done(int ok) { if (!ok || !p_new_url[0]) return; if (mem_cmp(p_new_url, "http", 4)) { char t[200] = "https://"; cat_(t, p_new_url); p_new_url[0] = 0; cat_(p_new_url, t); } p_new_name[0] = 0; ui_keyboard("A short name for this podcast", p_new_name, 34, 0, p_name_done); }

/* ---- saving episodes to the card (/Podcasts), a piece at a time, while nothing plays ----
 * Written as "<title>.part" and renamed to "<title>.mp3" when complete; a .part carries on
 * from where it stopped (Range), so a lost connection or a Radio station only pauses it. */
static u8 dl_buf[96 * 1024];
static void ep_file(const char *title, char *out, const char *ext) {    /* /Podcasts/<title><ext> */
    out[0] = 0; cat_(out, "/Podcasts/"); int k = strlen_(out), n = 0;
    for (const char *t = title; *t && n < 60; t++) {
        char c = *t; if ((u8)c < 32 || c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = ' ';
        if (c == ' ' && (!n || out[k - 1] == ' ')) continue;
        out[k++] = c; n++;
    }
    while (n && out[k - 1] == ' ') { k--; n--; } if (!n) { out[k++] = 'E'; out[k++] = 'p'; }
    out[k] = 0; cat_(out, ext);
}
static int ep_saved(int i) { char f[160]; FatEnt e; ep_file(eps[i].title, f, ".mp3"); return apps_sd() && fat_stat(f, &e) && e.size > 0; }
static void dl_say(const char *m) { p_say(m); ui_dirty(); }
static void dl_flush(void) {
    if (!dl.bn) return;
    if (!fat_append(dl.part, dl_buf, dl.bn)) { char m[64] = "Not saved: "; cat_(m, fat_write_error()); dl.on = 0; http_stream_close(); ui_netaudio = 0; dl_say(m); sound_play(SND_ERROR); dl.bn = 0; return; }
    dl.got += dl.bn; dl.bn = 0;
}
static int dl_connect(void) {                         /* follow redirections; the stream is open from dl.got */
    static char u[1024]; u[0] = 0; cat_(u, dl.url);
    for (int hop = 0; hop < 8; hop++) {
        char host[100]; static char path[1024]; int port = 80, sec = 0; const char *q = u;
        if (!mem_cmp(q, "https://", 8)) { sec = 1; port = 443; q += 8; } else if (!mem_cmp(q, "http://", 7)) q += 7; else return 0;
        int k = 0; while (*q && *q != '/' && *q != ':' && k < 99) host[k++] = *q++; host[k] = 0;
        if (*q == ':') { port = 0; for (q++; *q >= '0' && *q <= '9'; q++) port = port * 10 + (*q - '0'); }
        k = 0; if (*q != '/') path[k++] = '/'; while (*q && k < 1023) path[k++] = *q++; path[k] = 0;
        int st = http_stream_open2(host, (u16)port, path, dl.got, sec, 0);
        if (st >= 300 && st < 400 && http_location[0]) {
            http_stream_close();
            if (http_location[0] == '/') { static char t[1024]; t[0] = 0; cat_(t, sec ? "https://" : "http://"); cat_(t, host); int n = strlen_(t); for (int i = 0; http_location[i] && n < 1023; i++) t[n++] = http_location[i]; t[n] = 0; u[0] = 0; cat_(u, t); }
            else { int n = 0; for (; http_location[n] && n < 1023; n++) u[n] = http_location[n]; u[n] = 0; }
            continue;
        }
        if (st == 206 && dl.got) { dl.total = http_stream_total; return 1; }
        if (st == 200) {                                    /* from the start (the server ignored Range) */
            if (dl.got) { u16 fd, ft; fat_now(&fd, &ft); char nm[100]; const char *b = dl.part + 10; int i = 0; for (; b[i] && i < 99; i++) nm[i] = b[i]; nm[i] = 0;
                          if (!fat_save("/Podcasts", nm, "", 0, fd, ft)) return 0; dl.got = 0; }
            dl.total = http_stream_total; return 1;
        }
        http_stream_close(); return 0;
    }
    return 0;
}
static void dl_finish(void) {
    http_stream_close(); ui_netaudio = 0; dl.on = 0;
    char nm[100]; const char *b = dl.done + 10; int i = 0; for (; b[i] && i < 99; i++) nm[i] = b[i]; nm[i] = 0;
    FatEnt e; if (fat_stat(dl.done, &e)) fat_erase(dl.done, 0);
    if (!fat_rename(dl.part, nm)) { dl_say("Saved, but it couldn't be renamed"); return; }
    char m[64] = "Saved: "; cat_(m, nm); dl_say(m); sound_play(SND_DING);
}
static void dl_step(void) {                           /* every frame while saving */
    if (!dl.on) { ui_netaudio = 0; return; }
    if (http_stream_state() != 1) {                       /* lost (or another program needed the line): carry on */
        dl_flush(); if (!dl.on) return;
        if (++dl.tries > 6) { dl.on = 0; ui_netaudio = 0; dl_say("Saving stopped: the connection keeps failing (Save carries on later)"); sound_play(SND_ERROR); return; }
        if (!dl_connect()) return;
    }
    u32 t0 = plat_ms();
    while (plat_ms() - t0 < 25 && dl.bn < sizeof dl_buf - 16384) {
        int r = http_stream_read(dl_buf + dl.bn, sizeof dl_buf - dl.bn, 8);
        if (r > 0) { dl.bn += (u32)r; dl.tries = 0; continue; }
        if (r == 0) { dl_flush(); if (dl.on) dl_finish(); return; }
        if (r == -1) { http_stream_close(); break; }
        break;                                              /* -2: nothing yet */
    }
    if (dl.bn >= 64 * 1024) dl_flush();
    if (plat_ms() - dl.shown > 500) { dl.shown = plat_ms(); ui_dirty(); }
}
static void dl_pause(void) {                          /* Radio or an episode wants the line: keep the .part */
    if (!dl.on) return;
    dl_flush(); http_stream_close(); dl.on = 0; ui_netaudio = 0; ui_notify("Saving paused: tap Save again to carry on", 1, 4000);
}
static void dl_start(int i) {
    if (!apps_sd()) { p_say("No SD card"); sound_play(SND_ERROR); return; }
    if (!net_cfg.up) { p_say("Not online: join Wi-Fi first"); sound_play(SND_ERROR); return; }
    if (dl.on) { if (dl.ep == i) { dl_pause(); return; } dl_pause(); }
    if (ep_saved(i)) { p_say("Already saved: tap the episode to play it"); return; }
    if (playing_here(2) || playing_here(1)) { keep_position(); na_stop(); }
    u16 fd, ft; fat_now(&fd, &ft); FatEnt e;
    if (!fat_stat("/Podcasts", &e)) fat_mkdir("/", "Podcasts", fd, ft);
    dl.url[0] = 0; cat_(dl.url, eps[i].url); dl.title[0] = 0; cat_(dl.title, eps[i].title);
    ep_file(eps[i].title, dl.part, ".part"); ep_file(eps[i].title, dl.done, ".mp3");
    dl.got = 0; dl.bn = 0; dl.total = 0; dl.tries = 0; dl.ep = i;
    if (fat_stat(dl.part, &e)) dl.got = e.size;          /* carry on */
    else { char nm[100]; const char *b = dl.part + 10; int k = 0; for (; b[k] && k < 99; k++) nm[k] = b[k]; nm[k] = 0;
           if (!fat_save("/Podcasts", nm, "", 0, fd, ft)) { char m[64] = "Not saved: "; cat_(m, fat_write_error()); p_say(m); sound_play(SND_ERROR); return; } }
    p_say("Saving: connecting..."); ui_draw_now();
    if (!dl_connect()) { p_say("Saving failed: couldn't connect (try again)"); sound_play(SND_ERROR); return; }
    if (dl.total && dl.got >= dl.total) { dl.on = 1; dl_finish(); return; }
    dl.on = 1; dl.shown = 0; ui_netaudio = dl_step; p_say("");
}
static void dl_bar(int cx, int y, int w) {             /* in the now-playing bar while saving */
    if (!dl.on) return;
    u32 have = dl.got + dl.bn; char t[64] = "Saving ";
    if (dl.total) { char n[8]; itoa_((int)((unsigned long long)have * 100 / dl.total), n); cat_(t, n); cat_(t, "%  "); }
    char n[12]; itoa_((int)(have >> 20), n); cat_(t, n); cat_(t, "."); itoa_((int)((have & 0xFFFFF) * 10 >> 20), n); cat_(t, n);
    if (dl.total) { cat_(t, " of "); itoa_((int)((dl.total + (1 << 19)) >> 20), n); cat_(t, n); } cat_(t, " MB");
    gfx_fill(cx + 4, y + 2, w - 8, 24, RGB(36, 40, 56));
    gfx_clip(cx + 6, y + 3, w - 12, 22); gfx_text(cx + 8, y + 5, dl.title, RGB(230, 232, 240)); gfx_text(cx + 8, y + 16, t, RGB(170, 210, 170)); gfx_noclip();
    if (dl.total) { int bw = (int)((unsigned long long)(w - 16) * have / dl.total); gfx_fill(cx + 8, y + 26, bw, 2, RGB(120, 200, 120)); }
}
static void p_draw(int cx, int cy) {
    gfx_fill(cx, cy, P_W, P_H, C_FACE);
    gfx_button(cx + 2, cy + 2, 16, 16, p_hot == 0, "<");
    field(cx + 20, cy + 2, 122, 16, C_PAPER); gfx_clip(cx + 21, cy + 2, 120, 16); gfx_text(cx + 24, cy + 6, feeds.n ? feeds.name[p_cur] : "(none)", C_TEXT); gfx_noclip(); restore_clip(cx, cy, P_W, P_H);
    gfx_button(cx + 144, cy + 2, 16, 16, p_hot == 1, ">");
    gfx_button(cx + 164, cy + 2, 30, 16, p_hot == 2 || p_busy, "Get");
    gfx_button(cx + 196, cy + 2, 30, 16, p_hot == 3, "Add");
    gfx_button(cx + 228, cy + 2, 60, 16, p_hot == 4, "Remove");
    int ly = cy + 22, lh = p_rows() * P_ROW;
    field(cx + 2, ly, P_W - 18, lh + 2, C_PAPER);
    if (p_loaded != p_cur || !nep) gfx_text(cx + 8, ly + 8, p_busy ? "Getting the episodes..." : p_status[0] ? p_status : "Tap Get for the episodes.", C_SHADOW);
    else for (int r = 0; r < p_rows() && p_top + r < nep; r++) {
        const Ep *e = &eps[p_top + r]; int y = ly + 2 + r * P_ROW, on = p_top + r == p_playing && playing_here(2);
        if (on) gfx_fill(cx + 4, y, P_W - 22, P_ROW - 1, RGB(200, 220, 250));
        gfx_clip(cx + 4, y, P_W - 22, P_ROW - 1);
        gfx_text(cx + 6, y + 2, e->title, C_TEXT); gfx_text(cx + 7, y + 2, e->title, C_TEXT);
        char t[40] = ""; cat_(t, e->date); if (e->dur[0]) { cat_(t, "  "); cat_(t, e->dur); }
        pos_load(); int f = pos_find(e->url); if (ep_saved(p_top + r)) cat_(t, "  (saved)"); else if (dl.on && dl.ep == p_top + r) cat_(t, "  (saving)"); if (f >= 0 && pos_at[f]) cat_(t, "  (started)");
        gfx_text(cx + 6, y + 12, t, C_SHADOW);
        gfx_noclip(); restore_clip(cx, cy, P_W, P_H);
    }
    int sx = cx + P_W - 15;
    gfx_button(sx, ly, 13, lh / 2 + 1, 0, "-"); gfx_button(sx, ly + lh / 2 + 1, 13, lh - lh / 2 + 1, 0, "+");
    int by = cy + P_H - 42; bar_draw(cx, by, P_W, 2, p_hot);
    static const char *const lab[7] = { "-30s", "Pause", "+30s", "Stop", "Vol", "Save", "Sleep" };
    for (int i = 0; i < 7; i++) {
        const char *l = i == 1 && na_state() == NA_PAUSED && source == 2 ? "Play" : i == 4 ? (na_get_volume() >= 100 ? "Vol" : "Vol+") : i == 5 && dl.on ? "Hold" : lab[i];
        gfx_button(cx + 4 + i * 40, by + 26, 38, 12, p_hot == 10 + i, l);
    }
    restore_clip(cx, cy, P_W, P_H);
}
static void p_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    if (p_busy) return;
    if (details_press(x, y, P_W, P_H - 42, 2)) { p_hot = 90; return; }
    if (in(x, y, 2, 2, 16, 16) && feeds.n) { p_hot = 0; p_cur = (p_cur + feeds.n - 1) % feeds.n; if (net_cfg.up) { ui_draw_now(); p_fetch(); } return; }
    if (in(x, y, 144, 2, 16, 16) && feeds.n) { p_hot = 1; p_cur = (p_cur + 1) % feeds.n; if (net_cfg.up) { ui_draw_now(); p_fetch(); } return; }
    if (in(x, y, 164, 2, 30, 16)) { p_hot = 2; ui_draw_now(); p_fetch(); return; }
    if (in(x, y, 196, 2, 30, 16)) { p_hot = 3; p_new_url[0] = 0; ui_keyboard("Podcast feed address (https://...)", p_new_url, 190, 0, p_url_done); return; }
    if (in(x, y, 228, 2, 60, 16) && feeds.n) {
        p_hot = 4; if (plat_ms() - p_armed > 3000) { p_armed = plat_ms(); p_say("Tap Remove again to remove this podcast"); return; }
        p_armed = 0; l_remove(&feeds, p_cur); if (p_cur >= feeds.n) p_cur = feeds.n ? feeds.n - 1 : 0; p_loaded = -1; nep = 0; p_say("Removed"); return;
    }
    int by = P_H - 42;
    for (int i = 0; i < 7; i++) if (in(x, y, 4 + i * 40, by + 26, 38, 12)) {
        p_hot = 10 + i;
        if (i == 6) { sleep_next(); return; }
        if (i == 5) { if (dl.on) dl_pause(); else if (p_playing >= 0 && p_loaded == p_cur) dl_start(p_playing); else p_say("Tap an episode, then Save to keep it on the card"); return; }
        if (source != 2 && i != 4) return;
        if (i == 0) na_skip(-30); else if (i == 2) na_skip(30);
        else if (i == 1) { if (na_state() == NA_PLAYING || na_state() == NA_BUFFERING) { keep_position(); na_pause(); } else if (na_state() == NA_PAUSED) na_pause(); else if (p_playing >= 0) p_play(p_playing); }
        else if (i == 3) { keep_position(); na_stop(); }
        else na_volume(na_get_volume() >= 100 ? 30 : na_get_volume() + 10);
        return;
    }
    int lh = p_rows() * P_ROW;
    if (x >= P_W - 15 && y >= 22 && y < 22 + lh) { p_top += y < 22 + lh / 2 ? -p_rows() : p_rows(); if (p_top > nep - p_rows()) p_top = nep - p_rows(); if (p_top < 0) p_top = 0; return; }
    if (y >= 24 && y < 22 + lh && p_loaded == p_cur) { int r = (y - 24) / P_ROW; if (p_top + r < nep) p_play(p_top + r); }
}
static void p_release(void) { p_hot = -1; }
static void p_keep_before_sleep(void);
static void p_open(int arg) { (void)arg; na_before_sleep = p_keep_before_sleep; l_load(&feeds, pf_def); if (p_loaded != p_cur && net_cfg.up) { ui_draw_now(); p_fetch(); } }
static void p_close(void) { keep_position(); if (source == 2) na_stop(); }
static void p_keep_before_sleep(void) { keep_position(); }
static void p_tick(void) { static int n; if (++n % 15 == 0) keep_position(); }   /* every 15 s: remember where it is */
const char *const icon_podcast[] = {
"................","......kkkk......",".....kppppk.....","....kppwwppk....","....kppwwppk....","....kppwwppk....","....kppppppk....",".....kppppk.....",
"..k...kkkk...k..","..k....kk....k..","...k...kk...k...","....kk.kk.kk....","......kkkk......","........k.......",".....kkkkkk.....","................"};
const App app_podcasts = { "Podcasts", icon_podcast, P_W, P_H, p_open, p_draw, p_press, 0, p_release, p_tick, 0, p_close, 0 };
