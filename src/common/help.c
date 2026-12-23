/* Help: the topics of HELP.TXT (on HSYS: "# Title" starts a topic), a list and then a page,
 * with Find across all of them.
 * Welcome: the window shown at start-up - a "did you know" tip, What's New, Help, Next tip,
 * and "Show this at start-up" (LOOK.CFG welcome=). Both are Halcyon's own designs. */
#include "ui.h"
#include "hsys.h"
#include "sound.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
void apps_save_look(void);

/* ================================ Help ================================ */
const char *const icon_help[] = {
"................","..kkkkkkkkkkk...",".ktttttttttttk..",".ktttyyyyytttkk.",".kttyykttyyttkk.",".ktttkkttyyttkk.",
".kttttttyytttkk.",".ktttttyyttttkk.",".ktttttyyttttkk.",".ktttttkktttttkk.",".ktttttyytttttkk.",".ktttttyytttttkk.",
".kkkkkkkkkkkkkwk","..kwwwwwwwwwwwk.","...kkkkkkkkkkk..","................"};
#define HP_MAXT 40
#define HP_MAXL 1200
static const char *hp_src; static u32 hp_srclen;
static u32 hp_tstart[HP_MAXT], hp_tend[HP_MAXT]; static char hp_tname[HP_MAXT][40]; static int hp_nt;
static int hp_topic = -1, hp_top, hp_ltop, hp_hot = -1;
static u32 hp_line[HP_MAXL]; static u16 hp_llen[HP_MAXL]; static int hp_nl, hp_wrapw;
static int hp_cw = 270, hp_ch = 186;
static char hp_word[48]; static u32 hp_fpos, hp_flen;
#define HP_TB 18
#define HP_COLS ((hp_cw - 22) / 6)
#define HP_ROWS ((hp_ch - HP_TB - 6) / 10)
static void hp_load(void) {
    if (hp_src) return;
    int i = hsys_find("HELP.TXT"); if (i < 0) return;
    hp_src = hsys_data(i, &hp_srclen);
    for (u32 p = 0; p < hp_srclen && hp_nt < HP_MAXT;) {
        u32 e = p; while (e < hp_srclen && hp_src[e] != '\n') e++;
        if (hp_src[p] == '#' && p + 1 < hp_srclen && hp_src[p + 1] == ' ') {
            if (hp_nt) hp_tend[hp_nt - 1] = p;
            int k = 0; for (u32 q = p + 2; q < e && k < 39; q++) if (hp_src[q] != '\r') hp_tname[hp_nt][k++] = hp_src[q];
            hp_tname[hp_nt][k] = 0; hp_tstart[hp_nt++] = e < hp_srclen ? e + 1 : e;
        }
        p = e + 1;
    }
    if (hp_nt) hp_tend[hp_nt - 1] = hp_srclen;
}
static void hp_wrap(void) {
    hp_nl = 0; hp_wrapw = hp_cw; if (hp_topic < 0) return;
    u32 i = hp_tstart[hp_topic], end = hp_tend[hp_topic];
    while (end > i && (hp_src[end - 1] == '\n' || hp_src[end - 1] == '\r')) end--;
    while (i < end && hp_nl < HP_MAXL) {
        u32 s = i, sp = 0; int n = 0;
        while (i < end && hp_src[i] != '\n' && n < HP_COLS) { if (hp_src[i] == ' ') sp = i; i++; n++; }
        if (i < end && hp_src[i] != '\n' && sp > s) { i = sp + 1; n = (int)(sp - s); }
        hp_line[hp_nl] = s; hp_llen[hp_nl++] = (u16)n;
        if (i < end && hp_src[i] == '\n') i++;
    }
}
static void hp_title(void) { char t[48] = "Help"; if (hp_topic >= 0) { cat_(t, " - "); cat_(t, hp_tname[hp_topic]); } t[30] = 0; ui_set_title(APP_HELP, t); }
static void hp_show(int t) { hp_topic = t; hp_top = 0; hp_flen = 0; hp_wrap(); hp_title(); ui_dirty(); }
static void hp_scroll(int d) {
    int n = hp_topic >= 0 ? hp_nl : hp_nt, most = n - (hp_topic >= 0 ? HP_ROWS : (hp_ch - HP_TB - 22) / 13); if (most < 0) most = 0;
    int *v = hp_topic >= 0 ? &hp_top : &hp_ltop; *v += d; if (*v > most) *v = most; if (*v < 0) *v = 0;
}
static void hp_open(int arg) {
    hp_load();
    if (arg >= 0 && arg < hp_nt) hp_show(arg); else if (arg == -1) { hp_topic = -1; hp_title(); }
}
static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static void hp_find_done(int ok) {
    if (!ok || !hp_word[0] || !hp_src) return;
    int n = strlen_(hp_word);
    u32 from = hp_flen ? hp_fpos + 1 : hp_topic >= 0 ? hp_tstart[hp_topic] : 0;
    for (int pass = 0; pass < 2; pass++) {
        u32 a = pass ? 0 : from, b = pass ? from : hp_srclen;
        for (u32 i = a; i + (u32)n <= hp_srclen && i < b; i++) {
            int j = 0; while (j < n && lc((u8)hp_src[i + j]) == lc((u8)hp_word[j])) j++;
            if (j < n) continue;
            int t = -1; for (int k = 0; k < hp_nt; k++) if (i >= hp_tstart[k] && i < hp_tend[k]) t = k;
            if (t < 0) continue;                              /* in a topic's title line: take the next one */
            if (t != hp_topic) { hp_topic = t; hp_wrap(); hp_title(); }
            hp_fpos = i; hp_flen = (u32)n;
            int r = 0; for (int k = 0; k < hp_nl; k++) { if (hp_line[k] <= i) r = k; else break; }
            if (r < hp_top || r >= hp_top + HP_ROWS - 1) { hp_top = r - HP_ROWS / 3; hp_scroll(0); }
            ui_dirty(); return;
        }
    }
    hp_flen = 0; sound_play(SND_ERROR); ui_notify("Help: not found", 0, 3000); ui_dirty();
}
static void hp_draw(int cx, int cy) {
    { int w, h; ui_client_size(APP_HELP, &w, &h); if (w != hp_cw || h != hp_ch) { hp_cw = w; hp_ch = h; if (hp_wrapw != w) hp_wrap(); hp_scroll(0); } }
    gfx_fill(cx, cy, hp_cw, HP_TB, C_FACE);
    gfx_button(cx + 2, cy + 2, 48, 14, hp_hot == 0 || hp_topic < 0, "Topics");
    gfx_button(cx + 52, cy + 2, 34, 14, hp_hot == 1, "Find");
    gfx_button(cx + 88, cy + 2, 34, 14, hp_hot == 2, "Prev");
    gfx_button(cx + 124, cy + 2, 34, 14, hp_hot == 3, "Next");
    int y0 = cy + HP_TB, ah = hp_ch - HP_TB;
    field(cx, y0, hp_cw - 14, ah, C_PAPER);
    gfx_clip(cx + 2, y0 + 2, hp_cw - 18, ah - 4);
    if (!hp_src) gfx_text(cx + 6, y0 + 6, "HELP.TXT is missing.", C_SHADOW);
    else if (hp_topic < 0) {                                     /* the topics */
        gfx_text(cx + 6, y0 + 5, "Choose a topic:", C_SHADOW);
        int rows = (ah - 22) / 13;
        for (int r = 0; r < rows && hp_ltop + r < hp_nt; r++) {
            int y = y0 + 18 + r * 13;
            gfx_fill(cx + 7, y + 2, 7, 8, RGB(0, 128, 128)); gfx_rect(cx + 6, y + 1, 9, 10, C_TEXT); gfx_fill(cx + 9, y + 4, 3, 3, RGB(246, 210, 70));
            gfx_text(cx + 20, y + 2, hp_tname[hp_ltop + r], RGB(20, 60, 160));
            gfx_hline(cx + 20, y + 10, gfx_textw(hp_tname[hp_ltop + r]), RGB(20, 60, 160));
        }
    } else {
        for (int r = 0; r < HP_ROWS && hp_top + r < hp_nl; r++) {
            u32 a = hp_line[hp_top + r]; int n = hp_llen[hp_top + r];
            if (hp_flen && hp_fpos < a + (u32)n && hp_fpos + hp_flen > a) {
                u32 s0 = hp_fpos > a ? hp_fpos : a, e0 = hp_fpos + hp_flen < a + (u32)n ? hp_fpos + hp_flen : a + (u32)n;
                gfx_fill(cx + 5 + (int)(s0 - a) * 6, y0 + 3 + r * 10, (int)(e0 - s0) * 6, 10, RGB(255, 230, 90));
            }
            char ln[120]; int k = 0; for (int j = 0; j < n && k < 119; j++) { char c = hp_src[a + j]; if (c != '\r') ln[k++] = c; } ln[k] = 0;
            gfx_text(cx + 5, y0 + 4 + r * 10, ln, C_TEXT);
        }
    }
    gfx_noclip(); gfx_clip(cx, cy, hp_cw, hp_ch);
    int sx = cx + hp_cw - 14;                                   /* up / down */
    gfx_button(sx, y0, 14, ah / 2, 0, 0); gfx_button(sx, y0 + ah / 2, 14, ah - ah / 2, 0, 0);
    for (int i = 0; i < 4; i++) { gfx_hline(sx + 7 - i, y0 + ah / 4 + i, 2 * i + 1, C_TEXT); gfx_hline(sx + 7 - i, y0 + 3 * ah / 4 - i, 2 * i + 1, C_TEXT); }
}
static void hp_press(int x, int y, int btn, int dbl) {
    (void)dbl;
    if (btn == 1) { if (hp_topic >= 0) { hp_topic = -1; hp_title(); } return; }
    if (in(x, y, 2, 2, 48, 14)) { hp_hot = 0; hp_topic = -1; hp_flen = 0; hp_title(); return; }
    if (in(x, y, 52, 2, 34, 14)) { hp_hot = 1; ui_keyboard("Find in Help (OK again: next)", hp_word, 40, 0, hp_find_done); return; }
    if (in(x, y, 88, 2, 34, 14)) { hp_hot = 2; hp_show(hp_topic > 0 ? hp_topic - 1 : hp_nt - 1); return; }
    if (in(x, y, 124, 2, 34, 14)) { hp_hot = 3; hp_show(hp_topic + 1 < hp_nt ? hp_topic + 1 : 0); return; }
    if (y < HP_TB) return;
    int ah = hp_ch - HP_TB;
    if (x >= hp_cw - 14) { int page = hp_topic >= 0 ? HP_ROWS - 1 : (ah - 22) / 13; hp_scroll(y - HP_TB < ah / 2 ? -page : page); return; }
    if (hp_topic < 0) { int r = (y - HP_TB - 18) / 13; if (y - HP_TB >= 18 && hp_ltop + r < hp_nt) hp_show(hp_ltop + r); }
}
static void hp_release(void) { hp_hot = -1; }
static void hp_cstick(int dx, int dy) { static int acc; (void)dx; acc += dy; int l = acc / 10; if (l) { hp_scroll(l); acc -= l * 10; ui_dirty(); } }
const App app_help = { "Help", icon_help, 270, 186, hp_open, hp_draw, hp_press, 0, hp_release, 0, 1, 0, hp_cstick };
int help_topic(const char *name) { hp_load(); for (int i = 0; i < hp_nt; i++) if (!mem_cmp(hp_tname[i], name, strlen_(name))) return i; return -1; }

/* =============================== Welcome =============================== */
static const char *const tips[] = {
    "Press SELECT on a Start menu item to put that program on the desktop - or to take it off again.",
#ifndef HALCYON_APP
    "Press HOME to hide every window at once. Press it again and they all come back.",
#endif
    "Press L and R together to take a screenshot of both screens. It goes in /Screenshots.",
    "Windows can live on either screen: drag a title bar off the bottom of the top screen.",
    "Double-tap a title bar to make the window fill its screen. Double-tap again to put it back.",
    "Inbox reads your email. Tap Mail, then Account, to set it up.",
    "Find is in Inbox, Web and Help: tap OK again to jump to the next match.",
    "Put your own animated GIFs in /halcyon/screensavers to use them as screen savers.",
    "Pictures named after a program, like WEB.PNG, in /halcyon/icons replace its icon.",
    "WAV files in /halcyon/sounds replace Halcyon's sounds: STARTUP.WAV, DING.WAV, CLOSE.WAV...",
    "Media Player keeps playing while you use other programs. Put MP3 or M4A files in /Music.",
    "Media Player > Visuals chooses what the top screen shows while music plays.",
    "Themes changes the whole look at once: try Daylight Glass or Violet Silver.",
    "Books has free classics: tap Get books, then a title.",
    "YouTube (Start > Entertainment) has a quality button at the top right: 240p fits the top screen.",
    "Tap the sound icon in the taskbar to choose speakers, headphones or automatic.",
    "Hold R while moving the pointer to go faster, or L to move one pixel at a time.",
    "Deleted files wait in the Recycle Bin. Open it to put one back.",
    "Calendar notes pop up in a balloon when Halcyon starts on that day.",
#ifndef HALCYON_APP
    "Pinball: finish missions to climb from Stargazer to Nebula Master.",
#endif
    "Web's Proxy button shows old-style sites through Protoweb, the web as it was in the 1990s.",
    "Anything you read in Inbox can be written on: tap Type to edit a copy.",
    "In Sketch, Undo takes back up to 8 steps.",
    "System > Screens chooses your own startup and shutdown pictures.",
    "The C-stick on a New 3DS scrolls Web, Inbox and Help.",
    "Press X to close the window in front, Y to minimise it.",
};
#define NTIPS ((int)(sizeof tips / sizeof *tips))
static int wl_tip, wl_hot = -1;
#define WL_W 276
#define WL_H 168
static void wl_open(int arg) {
    (void)arg;
    static int seeded; if (!seeded) { RtcTime r; plat_rtc(&r); wl_tip = (int)((r.ok ? (u32)(r.day * 7 + r.hour * 3 + r.min) : plat_ms()) % (u32)NTIPS); seeded = 1; }
    else wl_tip = (wl_tip + 1) % NTIPS;
}
static void wrap_text(int x, int y, int w, const char *s, u16 c) {   /* word-wrapped, 10-pixel lines */
    int cols = w / 6; char ln[64];
    while (*s) {
        int n = 0, sp = -1; while (s[n] && n < cols) { if (s[n] == ' ') sp = n; n++; }
        if (s[n] && sp > 0) n = sp;
        int k = 0; for (int i = 0; i < n && k < 63; i++) ln[k++] = s[i]; ln[k] = 0;
        gfx_text(x, y, ln, c); y += 10; s += n; while (*s == ' ') s++;
    }
}
static void sun(int cx, int cy, int r) {                     /* Halcyon's sun: a disc with rays */
    static const s8 d[8][2] = { { 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 } };
    for (int i = 0; i < 8; i++) { int a = r + 3, b = r + 7; if (d[i][0] && d[i][1]) { a = a * 7 / 10; b = b * 7 / 10; }
        gfx_line(cx + d[i][0] * a, cy + d[i][1] * a, cx + d[i][0] * b, cy + d[i][1] * b, RGB(250, 200, 60)); }
    gfx_disc(cx, cy, r, RGB(250, 200, 60)); gfx_disc(cx - r / 3, cy - r / 3, r / 3, RGB(255, 236, 150));
}
static void wl_draw(int cx, int cy) {
    gfx_fill(cx, cy, WL_W, WL_H, C_FACE);
    /* the banner: a sky from deep blue to teal, the sun rising over the horizon */
    gfx_vgrad(cx + 4, cy + 4, WL_W - 8, 40, RGB(20, 30, 110), RGB(0, 140, 150));
    gfx_bevel(cx + 4, cy + 4, WL_W - 8, 40, 1);
    gfx_clip(cx + 5, cy + 5, WL_W - 10, 38); sun(cx + WL_W - 34, cy + 40, 12); gfx_noclip(); gfx_clip(cx, cy, WL_W, WL_H);
    gfx_hline(cx + 5, cy + 40, WL_W - 10, RGB(250, 200, 60));
    gfx_text(cx + 12, cy + 9, "Welcome to", RGB(200, 230, 255));
    gfx_text2x(cx + 12, cy + 19, "Halcyon", C_WHITE); gfx_text2x(cx + 13, cy + 19, "Halcyon", C_WHITE);
    gfx_text(cx + 108, cy + 28, HALCYON_VER, RGB(200, 230, 255));
    /* the tip card */
    int ty = cy + 50, th = 76;
    field(cx + 4, ty, WL_W - 8, th, RGB(255, 252, 228));
    gfx_disc(cx + 18, ty + 14, 7, RGB(246, 210, 70)); gfx_disc(cx + 18, ty + 14, 4, RGB(255, 240, 170));
    gfx_text(cx + 18 - 2, ty + 10, "i", RGB(120, 80, 0)); gfx_text(cx + 18 - 1, ty + 10, "i", RGB(120, 80, 0));
    gfx_text(cx + 32, ty + 6, "Did you know...", C_TEXT); gfx_text(cx + 33, ty + 6, "Did you know...", C_TEXT);
    char n[16] = ""; char k[6]; itoa_(wl_tip + 1, k); cat_(n, k); cat_(n, " of "); itoa_(NTIPS, k); cat_(n, k);
    gfx_text(cx + WL_W - 10 - gfx_textw(n), ty + 6, n, C_SHADOW);
    gfx_hline(cx + 32, ty + 17, WL_W - 44, RGB(220, 200, 140));
    wrap_text(cx + 32, ty + 24, WL_W - 44, tips[wl_tip], C_TEXT);
    /* the buttons, and Show this at start-up */
    static const char *const lab[4] = { "What's New", "Help", "Next tip", "Close" }; static const s16 bx[4] = { 4, 74, 120, 186 }, bw[4] = { 68, 44, 64, 86 };
    for (int i = 0; i < 4; i++) gfx_button(cx + bx[i], cy + 132, bw[i], 16, wl_hot == i, lab[i]);
    field(cx + 5, cy + 154, 10, 10, C_PAPER);
    if (!ui_look.welcome_off) for (int i = 0; i < 3; i++) { gfx_line(cx + 7, cy + 158 + i, cx + 9, cy + 160 + i, C_TEXT); gfx_line(cx + 9, cy + 160 + i, cx + 13, cy + 156 + i, C_TEXT); }
    gfx_text(cx + 20, cy + 155, "Show this window when Halcyon starts", C_TEXT);
}
static void wl_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    static const s16 bx[4] = { 4, 74, 120, 186 }, bw[4] = { 68, 44, 64, 86 };
    for (int i = 0; i < 4; i++) if (in(x, y, bx[i], 132, bw[i], 16)) {
        wl_hot = i;
        if (i == 0) { int h = hsys_find("CHANGES.TXT"); if (h >= 0) ui_open(APP_READER, h); }
        else if (i == 1) ui_open(APP_HELP, help_topic("Getting started"));
        else if (i == 2) wl_tip = (wl_tip + 1) % NTIPS;
        else ui_close(APP_WELCOME);
        return;
    }
    if (in(x, y, 2, 150, 240, 16)) { ui_look.welcome_off = !ui_look.welcome_off; apps_save_look(); }
}
static void wl_release(void) { wl_hot = -1; }
static const char *const icon_welcome[] = {
"................",".......y........","..y....y....y...","...y.......y....","......yyy.......",".....yyyyy......",
"..y.yyyyyyy.y...",".....yyyyy......","bbbbbbyyybbbbbbb","bccbbbbbbbbbccbb","bbbbccbbbccbbbbb","cbbbbbbbbbbbbbcb",
"bbbcbbbbbcbbbbbb","bbbbbbbbbbbbbbbb","................","................"};
const App app_welcome = { "Welcome", icon_welcome, WL_W, WL_H, wl_open, wl_draw, wl_press, 0, wl_release, 0, 0, 0, 0 };
