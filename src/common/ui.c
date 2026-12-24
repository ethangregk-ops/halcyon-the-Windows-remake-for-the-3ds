/* Halcyon desktop shell: window manager, taskbar, launcher menu. */
#include "ui.h"
#include "hsys.h"
#include "sound.h"
#include "net.h"

#define TB_H   18
#define TB_Y   (VH - TB_H)
#define TITLE_H 13
#define MENU_W 180
#define ITEM_H 18
#include "hstore.h"
int app_left_out(int a); int update_has_new(void); void update_open_new(void); void update_bg_tick(void);
#define TRAY_UPD (update_has_new() ? 15 : 0)     /* a newer Halcyon is out: its icon, first in the tray */
#define TRAY_W (89 + TRAY_UPD)       /* the tray: sound, Wi-Fi, battery, clock */

typedef struct { int open, min, max, x, y, rx, ry, cw, ch; char title[28]; } Win;   /* cw/ch: size set by dragging the corner (0 = the program's own) */   /* max: maximised; rx/ry: where to restore it */
static Win win[NAPPS];
static int zorder[NAPPS], nz;
static void desk_from_look(void);
void ui_home(void);
void (*ui_top_draw)(void);
void (*ui_idle)(void); int ui_idle_quiet;
void (*ui_media)(void), (*ui_spare)(void);
void (*ui_music)(void);
void (*ui_media_extra)(void);
void (*ui_top_plain)(void);
static const UiFull *ui_full;
void ui_fullscreen(const UiFull *f);
int ui_is_fullscreen(void) { return ui_full != 0; }
int ui_is_shown(int a) { return win[a].open && !win[a].min; }            /* zorder[nz-1] = topmost */
static int cur_x = 200, cur_y = 300, accel;
static u32 prev;
static int dirty = 1, dirty_top;
void ui_dirty_top(void) { dirty_top = 1; }
static void depth_update(void);
static int menu_open, menu_hot = -1;
static int dlg_open, dlg_hot = -1;       /* power dialog */
static void request_power(int reboot);
static int drag_win = -1, drag_dx, drag_dy, capture = -1, size_win = -1, size_dx, size_dy;
static int press_btn = -1;               /* chrome button pressed: app*4+kind */
static int sel_icon = -1;
static u32 last_click_ms, now, boot_ms, last_sec = 0xffffffff;
static int last_click_x, last_click_y;
static u16 *wallpaper;
static int speed_mul = 2;
static void fmt_time(char *o);
static u16 tcol1 = C_TITLE1, tcol2 = C_TITLE2;
static RtcTime rtc;
int ui_clock24 = 1;
char ui_user[24] = "Guest";

extern u16 wallpaper_buf[VW * VH];

void ui_dirty(void) { dirty = 1; }
void ui_render(void);
const u16 *ui_render_right(void);
void ui_draw_now(void) { ui_render(); plat_present_stereo(ui_render_right()); }
void ui_warp(int x, int y) { cur_x = x; cur_y = y; dirty = 1; }
u32 ui_uptime_s(void) { return (now - boot_ms) / 1000; }

/* A maximised window fills the screen it is on (the bottom one above the taskbar). */
static int on_top(int a) { return win[a].y < BOT_Y0 - 20; }
static int win_w(int a) { return win[a].max ? (on_top(a) ? VW : BOT_W) : (win[a].cw ? win[a].cw : apps[a]->cw) + 6; }
#define GRIP_H 9                                             /* strip under a resizable window's contents, holding the grip */
static int grip_h(int a) { return apps[a]->resizable && !win[a].max ? GRIP_H : 0; }
static int win_h(int a) { return win[a].max ? (on_top(a) ? BOT_Y0 : TB_Y - BOT_Y0) : (win[a].ch ? win[a].ch : apps[a]->ch) + 6 + TITLE_H + 1 + GRIP_H * !!apps[a]->resizable; }
/* the size grip: bottom-right corner of a resizable, not maximised window */
static int grip_at(int a, int x, int y) { return apps[a]->resizable && !win[a].max && x >= win[a].x + win_w(a) - 16 && y >= win[a].y + win_h(a) - 3 - GRIP_H && x < win[a].x + win_w(a) && y < win[a].y + win_h(a); }
static void resize_to(int a, int right, int bottom) {        /* new bottom-right corner, kept on the window's screen */
    int top = win[a].y < BOT_Y0;
    int maxr = top ? VW : BOT_X0 + BOT_W, maxb = top ? BOT_Y0 : TB_Y;
    if (right > maxr) right = maxr; if (bottom > maxb) bottom = maxb;
    int cw = right - win[a].x - 6, ch = bottom - win[a].y - 6 - TITLE_H - 1 - GRIP_H;
    int minw = apps[a]->cw < 180 ? apps[a]->cw : 180, minh = apps[a]->ch < 90 ? apps[a]->ch : 90;
    if (cw < minw) cw = minw; if (ch < minh) ch = minh;
    win[a].cw = cw; win[a].ch = ch;
}
static int cl_w(int a) { return win_w(a) - 6; }
static int cl_h(int a) { return win_h(a) - 6 - TITLE_H - 1 - grip_h(a); }
/* programs that don't grow are centred in a maximised window */
static int cl_dx(int a) { return apps[a]->resizable ? 0 : (cl_w(a) - (win[a].cw ? win[a].cw : apps[a]->cw)) / 2; }
static int cl_dy(int a) { return apps[a]->resizable ? 0 : (cl_h(a) - (win[a].ch ? win[a].ch : apps[a]->ch)) / 2; }
void ui_client_size(int a, int *w, int *h) { *w = apps[a]->resizable ? cl_w(a) : win[a].cw ? win[a].cw : apps[a]->cw; *h = apps[a]->resizable ? cl_h(a) : win[a].ch ? win[a].ch : apps[a]->ch; }
/* a program that changes its own size (Sweeper's board sizes) */
void ui_set_client(int a, int w, int h) {
    win[a].cw = w; win[a].ch = h;
    if (win[a].max) { dirty = 1; return; }
    int ww = w + 6, wh = h + 6 + TITLE_H + 1, top = on_top(a);              /* keep it on its screen */
    int x0 = top ? 0 : BOT_X0, x1 = top ? VW : BOT_X0 + BOT_W, y0 = top ? 0 : BOT_Y0, y1 = top ? BOT_Y0 : TB_Y;
    if (win[a].x + ww > x1) win[a].x = x1 - ww; if (win[a].x < x0) win[a].x = x0;
    if (win[a].y + wh > y1) win[a].y = y1 - wh; if (win[a].y < y0) win[a].y = y0;
    dirty = 1;
}
static void toggle_max(int a) {
    if (!win[a].max) { win[a].rx = win[a].x; win[a].ry = win[a].y; int top = on_top(a); win[a].max = 1; win[a].x = top ? 0 : BOT_X0; win[a].y = top ? 0 : BOT_Y0; }
    else { win[a].max = 0; win[a].x = win[a].rx; win[a].y = win[a].ry; }
    sound_play(SND_OPEN);
}
static int top_app(void) {
    for (int i = nz - 1; i >= 0; i--) if (!win[zorder[i]].min) return zorder[i];
    return -1;
}
static void raise(int a) {
    int k = -1; for (int i = 0; i < nz; i++) if (zorder[i] == a) k = i;
    if (k < 0) return;
    for (int i = k; i < nz - 1; i++) zorder[i] = zorder[i + 1];
    zorder[nz - 1] = a; win[a].min = 0;
}
void ui_set_title(int a, const char *t) {
    int i = 0; while (t[i] && i < 27) { win[a].title[i] = t[i]; i++; } win[a].title[i] = 0;
}
void ui_open(int a, int arg) {
    if (app_left_out(a)) { ui_notify("That isn't in the demo", 0, 3000); return; }
    if (!win[a].open) {
        win[a].open = 1; win[a].min = 0; zorder[nz++] = a;
        ui_set_title(a, apps[a]->name);
        /* cascade: small windows start on the bottom screen, big ones on top */
        int w = win_w(a), h = win_h(a);
        /* open on the screen the pointer is on (top if it doesn't fit below) */
        if (cur_y >= BOT_Y0 && h <= 240 - TB_H && w <= BOT_W) {
            int room = BOT_W - w; win[a].x = BOT_X0 + (room > 0 ? (a * 37) % room : 0); win[a].y = BOT_Y0 + 4 + (a * 11) % 16;
        } else { win[a].x = 120 + (a * 23) % 90; win[a].y = 6 + (a * 9) % 24; if (win[a].y + h > BOT_Y0) win[a].y = BOT_Y0 - h; }
        if (win[a].x + w > VW) win[a].x = VW - w;
        if (win[a].y + h > TB_Y) win[a].y = TB_Y - h;
        if (win[a].y < 0) win[a].y = 0;
        sound_play(SND_OPEN);
    }
    if (apps[a]->open) apps[a]->open(arg);
    raise(a); dirty = 1;
}
static void close_win(int a) {
    int k = -1; for (int i = 0; i < nz; i++) if (zorder[i] == a) k = i;
    if (k < 0) return;
    for (int i = k; i < nz - 1; i++) zorder[i] = zorder[i + 1];
    nz--; win[a].open = 0; if (capture == a) capture = -1; dirty = 1; sound_play(SND_CLOSE);
    if (apps[a]->close) apps[a]->close();
}
void ui_close(int a) { if (a >= 0 && a < NAPPS && win[a].open) close_win(a); }

/* ---- wallpaper: calm horizon at dusk (original artwork, procedural) ---- */
/* ---- the look (System > Look): palettes ---- */
UiLook ui_look = { 0, 0, 0, 0, 0, 0, 0, "Guest", "", .alarm_hm = 7 * 60, .alarm_daily = 1, .bright = 2, .rv_level = 1, .world = { 7, 11, 12, 24, 26 } };
const char *const look_wall_names[LOOK_WALLS] = { "Horizon", "Plain", "Grid", "Picture", "Violet sky", "Daylight" };
const char *const look_desk_names[LOOK_DESKS] = { "Indigo", "Teal", "Black", "Forest", "Wine", "Grey" };
static const u16 desk_c[LOOK_DESKS][2] = { { RGB(38,52,84), RGB(46,64,100) }, { RGB(0,128,128), RGB(0,110,110) }, { RGB(0,0,0), RGB(30,30,30) },
    { RGB(30,70,40), RGB(40,90,52) }, { RGB(90,24,40), RGB(110,36,54) }, { RGB(110,110,116), RGB(126,126,132) } };
const char *const look_accent_names[LOOK_ACCENTS] = { "Ember", "Jade", "Plum", "Sky", "Rose", "Gold", "Graphite", "Navy" };
static const u16 accent_c[LOOK_ACCENTS][2] = { { RGB(196,92,36), RGB(236,170,64) }, { RGB(30,110,90), RGB(90,190,140) },
    { RGB(96,48,120), RGB(176,110,190) }, { RGB(40,70,140), RGB(110,160,220) }, { RGB(170,46,90), RGB(236,128,164) },
    { RGB(160,110,20), RGB(232,196,80) }, { RGB(56,56,66), RGB(140,140,152) }, { RGB(0,0,128), RGB(16,132,208) } };
const char *const look_face_names[LOOK_FACES] = { "Sand", "Classic grey", "Slate", "Mint", "Night", "Silver", "Frost" };
static const u16 face_c[LOOK_FACES][5] = {                 /* face, light, shadow, dark, paper */
    { RGB(216,203,176), RGB(246,238,220), RGB(134,118,92), RGB(54,44,32), RGB(255,252,244) },
    { RGB(192,192,192), RGB(255,255,255), RGB(128,128,128), RGB(0,0,0), RGB(255,255,255) },
    { RGB(170,182,198), RGB(230,236,246), RGB(96,106,124), RGB(30,36,48), RGB(248,250,255) },
    { RGB(184,214,192), RGB(232,246,236), RGB(104,140,114), RGB(28,52,36), RGB(250,255,250) },
    { RGB(62,64,74), RGB(112,114,126), RGB(34,34,40), RGB(10,10,14), RGB(40,42,48) },
    { RGB(236,236,238), RGB(255,255,255), RGB(160,160,166), RGB(70,70,76), RGB(255,255,255) },
    { RGB(240,242,246), RGB(255,255,255), RGB(158,166,178), RGB(60,70,84), RGB(255,255,255) } };
const char *const look_text_names[LOOK_TEXTS] = { "Brown", "Black", "Navy", "Green", "White", "Amber" };
static const u16 text_c[LOOK_TEXTS] = { RGB(30,24,18), RGB(0,0,0), RGB(20,30,100), RGB(20,90,40), RGB(240,240,240), RGB(250,200,110) };
const char *const look_label_names[LOOK_LABELS] = { "White", "Black", "Yellow" };
static const u16 label_c[LOOK_LABELS][2] = { { RGB(255,255,255), RGB(0,0,0) }, { RGB(0,0,0), RGB(255,255,255) }, { RGB(255,230,90), RGB(0,0,0) } };
static u16 desk1 = RGB(38,52,84), desk2 = RGB(46,64,100), lab_fg = RGB(255,255,255), lab_bg = RGB(0,0,0);
int look_picture(u16 *dst, int w, int h);          /* apps.c: the chosen picture, fitted into w x h (1 = ok) */

/* ---- wallpaper: calm horizon at dusk (original artwork, procedural) ---- */
static s8 wall_z[400 * 240];                      /* 3D: depth of each top-screen wallpaper pixel, -100 far .. +100 near */
static void wall_depth(int style) {
    for (int y = 0; y < 240; y++) for (int x = 0; x < 400; x++) {
        int z = -60;
        if (style == 0) {                             /* the horizon: sky far, sun nearer, sea from far to in front */
            if (y < 180) z = -80;
            else z = -70 + (y - 180) * 115 / 59;
            int dx = x - 300, dy = y - 178;
            if (y < 180 && dx * dx + dy * dy <= 27 * 27) z = -55;
            if (y < 180 && y >= 166 && x < 160) { int h = 14 - (x - 70) * (x - 70) / 400; if (h > 0 && y >= 180 - h) z = -45; }
        }
        wall_z[y * 400 + x] = (s8)z;
    }
    if (style == 0) for (int i = 0; i < 30; i++) wall_z[((i * 53) % 110) * 400 + (i * 131) % 400] = -100;   /* stars: farthest */
}
/* the themes' own skies: ribbons of light, drawn with a fine dither so the colours blend smoothly */
static int wave(int a) { a &= 255; int s = a < 128 ? 1 : -1; a &= 127; return s * (a * (128 - a)) >> 6; }      /* a sine, near enough: -64..64 */
static void sky(int day) {
    static const u8 bay[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    for (int y = 0; y < VH; y++) for (int x = 0; x < VW; x++) {
        int r, g, b, Y = y > 239 ? 239 + (y - 239) / 3 : y;
        if (!day) {                                                   /* violet dusk, brighter low down */
            int t = Y; r = 26 + t * 150 / 320; g = 10 + t * 50 / 320; b = 62 + t * 96 / 320;
            for (int k = 0; k < 3; k++) {
                int c = 70 + k * 46 + wave(x * (3 + k) / 5 + k * 90) / 3 + wave(x * 2 + k * 40) / 9, d = Y - c, l = d < 0 ? 40 + d * 40 / (44 + k * 10) : 40 - d * 5;
                if (l > 0) { r += l * (k == 1 ? 3 : 2); g += l * (k == 2 ? 2 : 1); b += l * 3; }
            }
        } else {                                                      /* a clear blue, lit from the middle */
            int dx = (x - 200) / 2, dy = (Y - 130), d = (dx * dx + dy * dy) / 70; if (d > 255) d = 255;
            r = 104 - d * 94 / 255; g = 190 - d * 128 / 255; b = 238 - d * 96 / 255;
            for (int k = 0; k < 4; k++) {
                int c = 250 - x * (3 + k) / 9 + wave(x * 3 / 5 + k * 34) / 2 - k * 12, e = Y - c, l = e < 0 ? 26 + e : 26 - e * 6;
                if (l > 0) { r += l; g += l * 6 / 5; b += l / 2; }
            }
        }
        int q = bay[y & 3][x & 3]; r += q / 2; g += q / 4; b += q / 2; if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
        gfx_fb[y * VW + x] = RGB(r, g, b);
    }
    if (!day) for (int i = 0; i < 70; i++) { int sx = (i * 131) % 400, sy = (i * 71) % 150; gfx_tint(sx, sy, 1, 1, C_WHITE, 10 + i % 20); if (i % 9 == 0) { gfx_tint(sx - 1, sy, 3, 1, C_WHITE, 8); gfx_tint(sx, sy - 1, 1, 3, C_WHITE, 8); } }
}
static void build_wallpaper(void) {
    u16 *save = gfx_fb; gfx_fb = wallpaper; gfx_noclip();
    int style = ui_look.wall;
    wall_depth(style);
    if (style == 3) {                                  /* a picture on the top screen, the colour below */
        gfx_fill(0, 0, VW, VH, desk1);
        static u16 pic[400 * 240];
        if (look_picture(pic, 400, 240)) { for (int y = 0; y < 240; y++) for (int x = 0; x < 400; x++) wallpaper[y * VW + x] = pic[y * 400 + x]; }
        else style = 1;
    }
    if (style == 3) {}
    else if (style >= 4) sky(style == 5);
    else if (style == 1) { gfx_fill(0, 0, VW, VH, desk1); }
    else if (style == 2) {
        gfx_fill(0, 0, VW, VH, desk1);
        for (int y = 0; y < VH; y += 16) gfx_hline(0, y, VW, desk2);
        for (int x = 0; x < VW; x += 16) gfx_vline(x, 0, VH, desk2);
    } else {
        gfx_vgrad(0, 0, VW, 150, RGB(24, 30, 64), RGB(150, 84, 110));
        gfx_vgrad(0, 150, VW, 30, RGB(150, 84, 110), RGB(238, 156, 96));
        gfx_disc(300, 178, 26, RGB(252, 214, 130));
        gfx_disc(300, 178, 20, RGB(255, 232, 170));
        gfx_vgrad(0, 180, VW, 300, RGB(44, 58, 96), RGB(20, 26, 48));
        /* sun reflection on water */
        for (int i = 0; i < 14; i++) {
            int w = 44 - i * 2 + ((i * 7) % 5) * 3, y = 184 + i * 4 + i * i / 6;
            gfx_hline(300 - w / 2, y, w, i < 6 ? RGB(250, 200, 130) : RGB(170, 130, 120));
        }
        /* gentle swell lines */
        for (int i = 0; i < 40; i++) {
            int y = 200 + (i * 37) % 270, x = (i * 97) % 380, w = 12 + (i * 13) % 30;
            gfx_hline(x, y, w, RGB(66, 84, 128));
        }
        /* distant headland */
        for (int x = 0; x < 160; x++) { int h = 14 - (x - 70) * (x - 70) / 400; if (h > 0) gfx_vline(x, 180 - h, h, RGB(40, 34, 66)); }
        /* a few stars */
        for (int i = 0; i < 30; i++) gfx_pixel((i * 131) % 400, (i * 53) % 110, RGB(220, 220, 255));
    }
    gfx_fb = save;
}

void ui_look_palette(int desk, int accent, int face, int text, u16 *o) {
    o[0] = desk_c[desk][0]; o[1] = desk_c[desk][1]; o[2] = accent_c[accent][0]; o[3] = accent_c[accent][1];
    for (int i = 0; i < 5; i++) o[4 + i] = face_c[face][i];
    o[9] = face == 4 && text <= 3 ? RGB(236,236,240) : text_c[text];            /* dark windows need light text */
}
void ui_look_apply(void) {
    plat_audio_out(ui_look.audio);
    desk_from_look();
    UiLook *L = &ui_look;
    if (L->wall >= LOOK_WALLS) L->wall = 0; if (L->desk >= LOOK_DESKS) L->desk = 0; if (L->accent >= LOOK_ACCENTS) L->accent = 0;
    if (L->face >= LOOK_FACES) L->face = 0; if (L->text >= LOOK_TEXTS) L->text = 0; if (L->label >= LOOK_LABELS) L->label = 0;
    u16 pal[10]; ui_look_palette(L->desk, L->accent, L->face, L->text, pal);
    for (int k = 0; k < 10; k++) if (L->col_on >> k & 1) pal[k] = L->col[k];
    desk1 = pal[0]; desk2 = pal[1]; tcol1 = pal[2]; tcol2 = pal[3]; g_sel = tcol1;
    g_face = pal[4]; g_light = pal[5]; g_shadow = pal[6]; g_dark = pal[7]; g_paper = pal[8]; g_text = pal[9];
    lab_fg = label_c[L->label][0]; lab_bg = label_c[L->label][1];
    if (L->style > 2) L->style = 0; g_style = L->style;
    if (g_style == 1) { g_sel = L->accent == 6 && !(L->col_on & 12) ? RGB(56,112,206) : tcol1; if (L->accent == 6 && !(L->col_on & 12)) { tcol1 = RGB(74,120,196); tcol2 = RGB(120,168,232); } }
    if (g_style == 2) { g_sel = gfx_mix(tcol2, RGB(60,150,240), 10); }
    ui_clock24 = !L->clock12;
    int i = 0; while (L->user[i] && i < 23) { ui_user[i] = L->user[i]; i++; } ui_user[i] = 0; if (!i) { ui_user[0] = 'G'; ui_user[1] = 'u'; ui_user[2] = 'e'; ui_user[3] = 's'; ui_user[4] = 't'; ui_user[5] = 0; }
    build_wallpaper();
    dirty = 1;
}
static void apply_settings(void) {
    char b[24];
    ui_clock24 = ini_int("clock24", 1); ui_look.clock12 = (u8)!ui_clock24;
    speed_mul = ini_int("cursor_speed", 2); if (speed_mul < 1) speed_mul = 1; if (speed_mul > 4) speed_mul = 4;
    const char *u = ini_get("user", "Guest", b, sizeof b);
    int i = 0; while (u[i] && i < 23) { ui_look.user[i] = u[i]; i++; } ui_look.user[i] = 0;
    const char *acc = ini_get("accent", "ember", b, sizeof b);
    ui_look.accent = acc[0] == 'j' ? 1 : acc[0] == 'p' ? 2 : acc[0] == 's' ? 3 : 0;
    const char *wp = ini_get("wallpaper", "horizon", b, sizeof b);
    ui_look.wall = wp[0] == 'p' ? 1 : wp[0] == 'g' ? 2 : 0;
}

void ui_init(void) {
    wallpaper = wallpaper_buf;
    hsys_mount();
    apply_settings();
    ui_look_apply();
    { void apps_early(void); apps_early(); }       /* the saved look, from the SD card */
    sound_init();
    { void apps_sounds(void); apps_sounds(); }     /* sounds from /halcyon/sounds, if the card has them */
    sound_play(SND_STARTUP);
    boot_ms = plat_ms();
    char b[8];
    const char *as = ini_get("autostart", "welcome", b, sizeof b);   /* the Welcome window, unless turned off */
    if (as[0] != 'n' && as[0] != '0' && !ui_look.welcome_off) { ui_open(APP_WELCOME, -1); ui_move_to_bottom(APP_WELCOME); }
}

/* ---------------- geometry helpers ---------------- */
static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static u32 last_input;                        /* the last button, tap or Circle Pad move */
static int kb_open;
u32 ui_last_input_ms(void) { return last_input; }
int ui_quiet(u32 ms) { return plat_ms() - last_input >= ms && !kb_open && !dlg_open && !ui_full; }   /* nothing touched for ms, no keyboard, dialog or full-screen game */
/* the title bar's buttons, where each style puts them: k = 1 close, 2 minimise, 3 maximise */
typedef struct { int x, y, w, h; } Box;
static Box win_btn(int a, int k) {
    int x = win[a].x, y = win[a].y, r = x + win_w(a); Box b;
    if (g_style == 1) { b.x = x + (k == 1 ? 5 : k == 2 ? 18 : 31); b.y = y + 3; b.w = 12; b.h = 12; }
    else if (g_style == 2) { b.x = k == 1 ? r - 29 : k == 3 ? r - 44 : r - 59; b.y = y + 1; b.w = k == 1 ? 25 : 15; b.h = 12; }
    else { b.x = r - 3 - (k == 1 ? 13 : k == 3 ? 26 : 39); b.y = y + 5; b.w = 11; b.h = 9; }
    return b;
}
static int on_btn(int a, int k, int x, int y) { Box b = win_btn(a, k); return in(x, y, b.x, b.y, b.w, b.h); }

/* The app edition (src/app, a demo): programs it doesn't have. It has no Games folder, the system does the updates' and
 * the Wi-Fi's work, and the cameras and the microphone aren't in it yet. */
int app_left_out(int a) {
#ifdef HALCYON_APP
    return a == APP_SOLITAIRE || a == APP_PINBALL || a == APP_SWEEPER || a == APP_REVERSI || a == APP_CHESS || a == APP_UPDATE || a == APP_CAMERA || a == APP_RECORDER || a == APP_STORE;
#else
    (void)a; return 0;
#endif
}
/* the desktop's icons: your choice (SELECT adds or removes them), kept in LOOK.CFG as icons= */
static const char *const app_key[NAPPS] = { "system", "files", "inbox", "abacus", "sketch", "sweeper", "web", "video",
                                            "network", "recycle", "music", "solitaire", "pinball", "recorder", "calendar", "pictures", "help", "welcome", "weather", "camera", "reversi", "news", "radio", "podcasts", "chess", "wikipedia", "maps", "update", "themes", "chat", "books", "youtube", "store" };
static const int desk_default[] = { APP_SYSTEM, APP_NETWORK, APP_INBOX, APP_RECYCLE, APP_FILES, APP_WEB, -1 };
static int desk_apps[NAPPS + 1] = { APP_SYSTEM, APP_NETWORK, APP_INBOX, APP_RECYCLE, APP_FILES, APP_WEB, -1 };
#define DESK_ROWS 4                        /* icons per column on the desktop */
#define DESK_DX 64
#define DESK_DY 57
static void desk_pos(int k, int *ix, int *iy) { *ix = 6 + (k / DESK_ROWS) * DESK_DX; *iy = g_style == 1 ? 14 + (k % DESK_ROWS) * 55 : 6 + (k % DESK_ROWS) * DESK_DY; }
static void desk_from_look(void) {           /* icons= "system,network,..." (empty: the usual set) */
    const char *p = ui_look.icons; int n = 0;
    if (!p[0]) { for (; desk_default[n] >= 0; n++) desk_apps[n] = desk_default[n]; desk_apps[n] = -1; return; }
    if (p[0] == '-') { desk_apps[0] = -1; return; }   /* "-": none */
    while (*p && n < NAPPS) {
        const char *e = p; while (*e && *e != ',') e++;
        for (int a = 0; a < NAPPS; a++) {
            int L = strlen_(app_key[a]);
            if (e - p == L && !mem_cmp(p, app_key[a], L) && !app_left_out(a)) { int dup = 0; for (int k = 0; k < n; k++) if (desk_apps[k] == a) dup = 1; if (!dup) desk_apps[n++] = a; }
        }
        p = *e ? e + 1 : e;
    }
    desk_apps[n] = -1;
}
static void desk_to_look(void) {
    ui_look.icons[0] = 0;
    for (int k = 0; desk_apps[k] >= 0; k++) { if (k) cat_(ui_look.icons, ","); cat_(ui_look.icons, app_key[desk_apps[k]]); }
    if (!ui_look.icons[0]) cat_(ui_look.icons, "-");
    { void apps_save_look(void); apps_save_look(); }
}
static int desk_has(int a) { for (int k = 0; desk_apps[k] >= 0; k++) if (desk_apps[k] == a) return 1; return 0; }
static void desk_toggle(int a) {
    char m[64] = "";
    if (desk_has(a)) {
        int k = 0, j = 0; for (; desk_apps[k] >= 0; k++) if (desk_apps[k] != a) desk_apps[j++] = desk_apps[k]; desk_apps[j] = -1;
        cat_(m, apps[a]->name); cat_(m, " is off the desktop");
        sound_play(SND_MINIMIZE);
    } else {
        int k = 0; while (desk_apps[k] >= 0) k++;
        if (k >= 24) { ui_notify("The desktop is full", 0, 3000); sound_play(SND_ERROR); return; }
        desk_apps[k] = a; desk_apps[k + 1] = -1;
        cat_(m, apps[a]->name); cat_(m, " is on the desktop");
        sound_play(SND_OPEN);
    }
    desk_to_look(); ui_notify(m, 1, 3000); dirty = 1;
}
/* the Start menu: programs, then folders that open to the side (100 = Power..., 200+ = a folder) */
#ifdef HALCYON_APP
static const int menu_items[] = { APP_SYSTEM, APP_FILES, APP_INBOX, APP_NETWORK, APP_WEB, -1, 200, 201, -1, APP_HELP, 100 };
#define NMENU 11
#else
static const int menu_items[] = { APP_UPDATE, APP_SYSTEM, APP_FILES, APP_INBOX, APP_NETWORK, APP_WEB, -1, 200, 201, 202, -1, APP_HELP, 100 };
#define NMENU 13
#endif
static const char *const folder_name[4] = { "Accessories", "Entertainment", "Games", "Apps" };       /* Apps: the Store and what came from it, in Accessories; it opens in its place */
#define GO_SUB 200                                  /* a folder in a folder: this and its number */
#define APP_GOT 1000                                 /* what came from the Store: this and its number */
#ifdef HALCYON_APP
static const int folder_items[3][13] = { { APP_ABACUS, APP_SKETCH, APP_CALENDAR, APP_WEATHER, APP_WIKI, APP_MAPS, APP_BOOKS, APP_CHAT, APP_THEMES, -1 }, { APP_MUSIC, APP_RADIO, APP_PODCASTS, APP_NEWS, APP_VIDEO, APP_YOUTUBE, APP_PICTURES, -1 }, { -1 } };
#else
static const int folder_items[3][13] = { { GO_SUB + 3, APP_ABACUS, APP_SKETCH, APP_RECORDER, APP_CALENDAR, APP_WEATHER, APP_WIKI, APP_MAPS, APP_BOOKS, APP_CHAT, APP_THEMES, -1 }, { APP_MUSIC, APP_RADIO, APP_PODCASTS, APP_NEWS, APP_VIDEO, APP_YOUTUBE, APP_PICTURES, APP_CAMERA, -1 }, { APP_SOLITAIRE, APP_PINBALL, APP_SWEEPER, APP_REVERSI, APP_CHESS, -1 } };
#endif
static int sub_open = -1, sub_hot = -1, menu_pick;     /* pick: the next tap puts a program on (or off) the desktop */
#define SUB_W 124
static int menu_h(void) { int h = 6; for (int i = 0; i < NMENU; i++) h += menu_items[i] < 0 ? 6 : ITEM_H; return h; }
static int menu_y(void) { return TB_Y - menu_h(); }
static int menu_hit(int x, int y) {
    int my = menu_y() + 3;
    if (!in(x, y, BOT_X0, menu_y(), MENU_W, menu_h())) return -2;
    for (int i = 0; i < NMENU; i++) {
        int h = menu_items[i] < 0 ? 6 : ITEM_H;
        if (y >= my && y < my + h && x >= BOT_X0 + 22) return menu_items[i] < 0 ? -1 : i;
        my += h;
    }
    return -1;
}
static int sub_n(int f) { if (f == 3) return 2 + store_menu_n(); int n = 0; while (n < 12 && folder_items[f][n] >= 0) n++; return n; }
static int sub_item(int f, int i) { return f < 3 ? folder_items[f][i] : i > 1 ? APP_GOT + i - 2 : i ? APP_STORE : GO_SUB; }
static int sub_up(int f) { return f == 3 ? 0 : f; }         /* the folder of the Start menu it belongs to */
static void sub_rect(int *x, int *y, int *w, int *h) {
    int my = menu_y() + 3;
    for (int i = 0; i < NMENU; i++) { if (menu_items[i] == 200 + sub_up(sub_open)) break; my += menu_items[i] < 0 ? 6 : ITEM_H; }
    *w = SUB_W; *h = sub_n(sub_open) * ITEM_H + 6; *x = BOT_X0 + MENU_W - 3; *y = my - 3;
    if (*y + *h > TB_Y) *y = TB_Y - *h;
}
static int sub_hit(int x, int y) {               /* -2 outside the folder's menu, -1 its edge, else an item */
    if (sub_open < 0) return -2;
    int sx, sy, sw, sh; sub_rect(&sx, &sy, &sw, &sh);
    if (!in(x, y, sx, sy, sw, sh)) return -2;
    int i = (y - sy - 3) / ITEM_H; return y >= sy + 3 && i < sub_n(sub_open) ? i : -1;
}
static void menu_hover(int x, int y) {          /* the pointer moved over the menu */
    int s = sub_hit(x, y);
    if (s >= -1) { sub_hot = s; return; }
    menu_hot = menu_hit(x, y); sub_hot = -1;
    if (menu_hot >= 0 && menu_items[menu_hot] >= 200) { if (sub_open < 0 || sub_up(sub_open) != menu_items[menu_hot] - 200) sub_open = menu_items[menu_hot] - 200; }
    else if (menu_hot >= 0) sub_open = -1;
}
static int menu_hot_app(void) {                 /* the program the pointer is on, or -1 */
    if (sub_open >= 0 && sub_hot >= 0) { int a = sub_item(sub_open, sub_hot); return a < NAPPS ? a : -1; }
    if (menu_hot >= 0 && menu_items[menu_hot] < NAPPS && menu_items[menu_hot] >= 0) return menu_items[menu_hot];
    return -1;
}
/* task buttons */
static int task_list(int *list) {
    int n = 0;
    if (g_style == 1) {                                  /* the dock: favourites first, open or not, then what else is open */
        static const u8 fav[5] = { APP_FILES, APP_INBOX, APP_WEB, APP_MUSIC, APP_THEMES };
        for (int i = 0; i < 5; i++) list[n++] = fav[i];
        for (int a = 0; a < NAPPS; a++) { int f = 0; for (int i = 0; i < 5; i++) f |= fav[i] == a; if (win[a].open && !f) list[n++] = a; }
        return n;
    }
    for (int a = 0; a < NAPPS; a++) if (win[a].open) list[n++] = a;
    return n;
}
/* ---- the silver themes' dock: a glass shelf in the middle of the bottom screen, with the programs standing
 * on it. Its icons are large while the desktop is clear and small while a window needs the room; under the
 * stylus (or the pointer) they swell and show their names. Sliding along it and letting go opens one. ---- */
enum { DK_START = NAPPS, DK_SOUND, DK_UPD, DK_SEP, DK_MAX = NAPPS + 8 };
#define DK_BIG 28
#define DK_SMALL 15
#define DK_ZOOM 42
static int dk_on, dk_tap = -1, dk_tx, dk_touch, dk_size = DK_BIG * 16, dk_z; static u32 dk_ms, dk_hop_t, dk_tt; static int dk_hop = -1;
static int dk_list(int *l) {
    int n = 0, list[NAPPS], m = task_list(list); l[n++] = DK_START; for (int i = 0; i < m; i++) if (list[i] != APP_RECYCLE) l[n++] = list[i];
    l[n++] = DK_SEP; if (update_has_new()) l[n++] = DK_UPD; l[n++] = DK_SOUND; l[n++] = APP_RECYCLE; return n;
}
/* where everything is: x (in 1/16 pixels) and size of each item, at rest, then as swollen by the pointer */
typedef struct { int n, l[DK_MAX], rx[DK_MAX + 1], x[DK_MAX], sz[DK_MAX]; int left, right, hot; } Dock;
/* the icons swollen around f, a place on the dock at rest; returns where f is then drawn. Growing makes it wider: the
 * other icons give way (then the growing itself does), so it always fits the screen */
static int dk_swell(Dock *d, int S, int gap, int f) {
    int lo = (BOT_X0 + 8) * 16, hi = (BOT_X0 + BOT_W - 8) * 16, n1 = S * 3 / 8, n2 = gap - 16, n3 = DK_ZOOM * 16 - S, g1 = gap, tot = 0, before = 0, R = (S + gap) * 5 / 2;
    if (n2 < 0) n2 = 0; if (n3 < 0) n3 = 0; int gives = n1 + n2 + n3, t = 0, a = 0, b = gives, k_[DK_MAX];
    for (int i = 0; i < d->n; i++) { int far = f - (d->rx[i] + d->rx[i + 1]) / 2; if (far < 0) far = -far; k_[i] = far < R ? (256 - far * 16 / (R / 16)) * dk_z / 32 : 0; }
    for (;;) {                                               /* t: how much gives way; the least that fits */
        int S1 = S - (t < n1 ? t : n1), u = t - n1, Z = DK_ZOOM * 16; g1 = gap; if (u > 0) { g1 -= u < n2 ? u : n2; if (u > n2) Z -= u - n2; }
        tot = before = 0;
        for (int i = 0; i < d->n; i++) {
            int rw = d->rx[i + 1] - d->rx[i], sz = d->l[i] == DK_SEP ? 0 : S1; if (sz && Z > S1) sz += (Z - S1) * k_[i] >> 8;
            d->sz[i] = sz; int nw = sz ? sz + g1 : rw; if (f >= d->rx[i + 1]) before += nw; else if (f >= d->rx[i]) before += nw * (f - d->rx[i]) / rw; tot += nw;
        }
        int fits = tot <= hi - lo; if (a >= b && t == a) break; if (fits) b = t; else a = t + 1; if (a > b) break; t = a >= b ? a : (a + b) / 2;
    }
    int at = f - before; if (at + tot > hi) at = hi - tot; if (at < lo) at = lo; int drawn = at + before;
    d->left = at / 16; for (int i = 0; i < d->n; i++) { d->x[i] = at + g1 / 2; at += d->sz[i] ? d->sz[i] + g1 : d->rx[i + 1] - d->rx[i]; } d->right = at / 16;
    return drawn;
}
static void dk_layout(Dock *out) {
    static Dock keep, *d = &keep; static int was[4], ol[DK_MAX]; int n = dk_list(out->l), same = was[0] == cur_x && was[1] == dk_z && was[2] == dk_size && was[3] == n;
    for (int i = 0; i < n && same; i++) same = ol[i] == out->l[i];
    if (same) { *out = keep; return; } was[0] = cur_x; was[1] = dk_z; was[2] = dk_size; was[3] = n; for (int i = 0; i < n; i++) ol[i] = d->l[i] = out->l[i];
    d->n = n; int S = dk_size, gap = 4 * 16, w = 0, most = (BOT_W - 16) * 16;
    if ((S + gap) * d->n > most) S = most / d->n - gap;
    for (int i = 0; i < d->n; i++) w += d->l[i] == DK_SEP ? 8 * 16 : S + gap;
    int x0 = (BOT_X0 + BOT_W / 2) * 16 - w / 2, x = x0, f = cur_x * 16;
    for (int i = 0; i < d->n; i++) { d->rx[i] = x; x += d->l[i] == DK_SEP ? 8 * 16 : S + gap; } d->rx[d->n] = x;
    if (f < x0) f = x0; if (f > x - 1) f = x - 1;
    int px = f, at = dk_swell(d, S, gap, f);
    if (at != px) {                                          /* held back by the screen's edge: swell around whatever ends up under the pointer */
        int a = x0, b = x - 1; while (a < b) { int m = (a + b) / 2; if (dk_swell(d, S, gap, m) < px) a = m + 1; else b = m; } f = a; dk_swell(d, S, gap, f);
    }
    d->hot = -2; for (int i = 0; i < d->n; i++) if (f >= d->rx[i] && f < d->rx[i + 1]) d->hot = d->l[i] == DK_SEP ? -2 : i;
    *out = keep;
}
static int dk_hit(int x, int y) {                            /* the item there (an index), or -1; -2: on the shelf, between them */
    int top = VH - 4 - (dk_z > 8 ? DK_ZOOM + 14 : dk_size / 16); if (top > TB_Y) top = TB_Y; if (y < top) return -1;
    static Dock d; dk_layout(&d); if (x < d.left - 6 || x >= d.right + 6) return -1;
    if (x == cur_x) return d.hot; for (int i = 0; i < d.n; i++) if (x * 16 >= d.rx[i] && x * 16 < d.rx[i + 1]) return d.l[i] == DK_SEP ? -2 : i; return -2;
}
static int dk_id(int i) { int l[DK_MAX], n = dk_list(l); return i >= 0 && i < n ? l[i] : -1; }
static const char *start_label(void) { return ui_look.startlbl[0] ? ui_look.startlbl : "Start"; }
static int start_w(void) { if (g_style) return 24; int w = (apps_start_icon(0, 0, 0) ? 22 : 8) + gfx_textw(start_label()) + 6; return w < 54 ? 54 : w > 100 ? 100 : w; }
static int task_w(int n) { int avail = BOT_W - (start_w() + 4) - TRAY_W - 2 - 4; int w = n ? avail / n : 0, most = g_style == 1 ? 22 : 64; return w > most ? most : w; }

#define DLG_W 200
#define DLG_H 74
#define DLG_X (BOT_X0 + (BOT_W - DLG_W) / 2)
#define DLG_Y (BOT_Y0 + 60)
static int dlg_hit(int x, int y) {
    for (int i = 0; i < 3; i++) if (in(x, y, DLG_X + 10 + i * 62, DLG_Y + DLG_H - 26, 56, 18)) return i;
    return -1;
}

/* the dock's own movement: it grows and shrinks smoothly */
static void dk_step(void) {
    if (g_style != 1 || ui_full) { dk_on = 0; dk_z = 0; dk_ms = now; return; }
    int dt = (int)(now - dk_ms); dk_ms = now; if (dt > 100) dt = 100;
    int over = menu_open || kb_open; for (int i = 0; i < nz && !over; i++) { int a = zorder[i]; if (!win[a].min && win[a].y + win_h(a) > VH - DK_BIG - 10) over = 1; }
    int want = (over ? DK_SMALL : DK_BIG) * 16, step = dt * 2; if (dk_size != want) { if (dk_size < want) { dk_size += step; if (dk_size > want) dk_size = want; } else { dk_size -= step; if (dk_size < want) dk_size = want; } dirty = 1; }
    int hover = !menu_open && !kb_open && !dlg_open && drag_win < 0 && capture < 0 && size_win < 0 && (dk_on || !dk_touch) && dk_hit(cur_x, cur_y) != -1, z = hover ? 32 : 0;
    if (dk_z != z) { int q = dt / 4 + 1; if (dk_z < z) { dk_z += q; if (dk_z > z) dk_z = z; } else { dk_z -= q; if (dk_z < z) dk_z = z; } dirty = 1; }
    if (dk_hop >= 0) { dirty = 1; if (now - dk_hop_t > 700) dk_hop = -1; }
}

/* ---------------- on-screen keyboard ---------------- */
static int kb_open, kb_max, kb_secret, kb_show, kb_shift, kb_sym, kb_hot = -1;
static char *kb_buf; static char kb_title[40];
static void (*kb_done)(int);
/* live mode (Notes): every key goes straight to the program */
static int kb_live; static void (*kb_key)(int ch); static const char *(*kb_line)(int *cur);
void ui_keyboard_live(const char *title, void (*key)(int ch), const char *(*line)(int *cur), void (*done)(int ok)) {
    static char dummy[2]; dummy[0] = 0;
    kb_open = 1; kb_live = 1; kb_key = key; kb_line = line; kb_buf = dummy; kb_max = 1; kb_secret = 0; kb_show = 0; kb_shift = 0; kb_sym = 0; kb_done = done; kb_hot = -1;
    int i = 0; while (title[i] && i < 39) { kb_title[i] = title[i]; i++; } kb_title[i] = 0;
    menu_open = 0; dirty = 1;
}
/* a window onto the top screen (so the keyboard on the bottom one doesn't hide it) */
static void raise(int a);
void ui_move_to_bottom(int a) {                    /* a window onto the bottom screen (the top one shows a picture) */
    if (!win[a].open) return;
    if (win[a].max) { win[a].max = 0; }
    int w = (win[a].cw ? win[a].cw : apps[a]->cw) + 6, h = (win[a].ch ? win[a].ch : apps[a]->ch) + 6 + TITLE_H + 1 + GRIP_H * !!apps[a]->resizable;
    if (win[a].y < BOT_Y0 || win[a].y + h > TB_Y) {
        win[a].x = BOT_X0 + (BOT_W - w) / 2; if (win[a].x < BOT_X0) win[a].x = BOT_X0;
        win[a].y = BOT_Y0 + (TB_Y - BOT_Y0 - h) / 2; if (win[a].y < BOT_Y0) win[a].y = BOT_Y0;
    }
    win[a].min = 0; raise(a); dirty = 1;
}
void ui_move_to_top(int a) {
    if (!win[a].open) return;
    if (win[a].max) { win[a].max = 0; win[a].x = win[a].rx; win[a].y = win[a].ry; }
    if (win[a].y + 20 >= BOT_Y0 || win[a].y < 0) {
        int w = (win[a].cw ? win[a].cw : apps[a]->cw) + 6, h = (win[a].ch ? win[a].ch : apps[a]->ch) + 6 + TITLE_H + 1 + GRIP_H * !!apps[a]->resizable;
        win[a].x = (VW - w) / 2; if (win[a].x < 0) win[a].x = 0;
        win[a].y = (BOT_Y0 - h) / 2; if (win[a].y < 0) win[a].y = 0;
    }
    win[a].min = 0; raise(a); dirty = 1;
}
#define KB_X (BOT_X0 + 4)
#define KB_Y (BOT_Y0 + 22)
#define KB_W (BOT_W - 8)
#define KB_H 196
#define KEY_W 28                        /* 10 keys + gaps = 298: fits the 312-wide panel with 7 on each side */
#define KEY_H 22
static const char *const kb_rows_l[4] = { "1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm,.-" };
static const char *const kb_rows_s[4] = { "!@#$%^&*()", "_=+[]{}\\|/", ";:\"<>?`~", "" };
static const char *const kb_special[5] = { "Shift", "?123", "Space", "Del", "OK" };
void ui_keyboard(const char *title, char *buf, int maxlen, int secret, void (*done)(int ok)) {
    kb_live = 0; kb_open = 1; kb_buf = buf; kb_max = maxlen; kb_secret = secret; kb_show = 0; kb_shift = 0; kb_sym = 0; kb_done = done; kb_hot = -1;
    int i = 0; while (title[i] && i < 39) { kb_title[i] = title[i]; i++; } kb_title[i] = 0;
    menu_open = 0; dirty = 1;
}
static char kb_char(int r, int c) {
    const char *row = kb_sym ? kb_rows_s[r] : kb_rows_l[r];
    if (c >= strlen_(row)) return 0;
    char ch = row[c];
    if (kb_shift && !kb_sym && ch >= 'a' && ch <= 'z') ch -= 32;
    return ch;
}
/* key id: r*16+c for character keys, 100+i for special keys (Shift, ?123, Space, Del, OK), 110 cancel, 111 show */
static char clip[16384]; static u32 clip_n;
static int kb_key_at(int x, int y) {
    for (int r = 0; r < 4; r++) for (int c = 0; c < 10; c++) {
        int kx = KB_X + 7 + c * (KEY_W + 2), ky = KB_Y + 46 + r * (KEY_H + 3);
        if (kb_char(r, c) && in(x, y, kx, ky, KEY_W, KEY_H)) return r * 16 + c;
    }
    static const int sx[5] = { 0, 48, 96, 196, 246 }, sw[5] = { 46, 46, 98, 48, 52 };
    for (int i = 0; i < 5; i++) if (in(x, y, KB_X + 7 + sx[i], KB_Y + 146, sw[i], KEY_H)) return 100 + i;
    if (in(x, y, KB_X + KB_W - 58, KB_Y + 3, 54, 13)) return 110;
    if (clip_n && in(x, y, KB_X + KB_W - 106, KB_Y + 3, 46, 13)) return 112;
    if (in(x, y, KB_X + KB_W - 44, KB_Y + 20, 40, 18)) return 111;
    return -1;
}
void ui_clip_set(const char *t, u32 n) { if (n > sizeof clip - 1) n = sizeof clip - 1; memcpy(clip, t, n); clip[n] = 0; clip_n = n; }
const char *ui_clip_get(u32 *n) { *n = clip_n; return clip; }
static void kb_finish(int ok) { kb_open = 0; kb_live = 0; dirty = 1; if (kb_done) kb_done(ok); }
void ui_kb_type(const char *t) { if (!kb_open || kb_live) return; int n = strlen_(kb_buf); while (*t && n < kb_max) kb_buf[n++] = *t++; kb_buf[n] = 0; kb_finish(1); }   /* used by the simulator's scripts */
static void kb_type(int k) {
    if (kb_live) {                                   /* Enter in place of OK; the title bar's button is Done */
        if (k < 100) { char ch = kb_char(k / 16, k % 16); if (ch) kb_key(ch); if (kb_shift == 1) kb_shift = 0; }
        else if (k == 100) kb_shift = !kb_shift;
        else if (k == 101) { kb_sym = !kb_sym; kb_shift = 0; }
        else if (k == 102) kb_key(' ');
        else if (k == 103) kb_key(8);
        else if (k == 104) kb_key('\n');
        else if (k == 110 || k == 105) kb_finish(1);
        else if (k == 112) for (u32 i = 0; i < clip_n; i++) if (clip[i] != '\r') kb_key(clip[i]);   /* Paste: typed in */
        sound_play(SND_CLICK); dirty = 1;
        return;
    }
    int n = strlen_(kb_buf);
    if (k < 100) { char ch = kb_char(k / 16, k % 16); if (ch && n < kb_max) { kb_buf[n] = ch; kb_buf[n + 1] = 0; } if (kb_shift == 1) kb_shift = 0; }
    else if (k == 100) kb_shift = !kb_shift;
    else if (k == 101) { kb_sym = !kb_sym; kb_shift = 0; }
    else if (k == 102) { if (n < kb_max) { kb_buf[n] = ' '; kb_buf[n + 1] = 0; } }
    else if (k == 103) { if (n) kb_buf[n - 1] = 0; }
    else if (k == 104) kb_finish(1);
    else if (k == 110) kb_finish(0);
    else if (k == 111) kb_show = !kb_show;
    else if (k == 112) { for (u32 i = 0; i < clip_n && n < kb_max; i++) { char c = clip[i]; if (c == '\n' || c == '\r') { if (n && kb_buf[n - 1] == ' ') continue; c = ' '; } if ((u8)c < 32) continue; kb_buf[n++] = c; } kb_buf[n] = 0; }   /* Paste: one line */
    sound_play(SND_CLICK);
}
static void frame(int x, int y, int w, int h, int active, int round);
static void draw_keyboard(void) {
    if (g_style) gfx_tint(BOT_X0, BOT_Y0, BOT_W, VH - BOT_Y0, C_BLACK, 13); else
    for (int y = BOT_Y0; y < VH; y++) for (int x = BOT_X0 + (y & 1); x < BOT_X0 + BOT_W; x += 2) gfx_fb[y * VW + x] = C_BLACK;
    frame(KB_X, KB_Y, KB_W, KB_H, 1, 1);
    gfx_clip(KB_X + 3, KB_Y + 3, KB_W - (clip_n ? 112 : 64), TITLE_H); gfx_text(KB_X + 7, KB_Y + 5 + !g_style, kb_title, !g_style || g_text > 0xC000 ? C_WHITE : RGB(20,26,40)); gfx_noclip();
    gfx_button(KB_X + KB_W - 58, KB_Y + 3, 54, 13, kb_hot == 110, kb_live ? "Done" : "Cancel");
    if (clip_n) gfx_button(KB_X + KB_W - 106, KB_Y + 3, 46, 13, kb_hot == 112, "Paste");
    /* text field */
    int fx = KB_X + 6, fy = KB_Y + 20, fw = KB_W - 54;
    gfx_fill(fx, fy, fw, 18, C_PAPER); gfx_bevel(fx, fy, fw, 18, 1);
    char shown[72]; int n = strlen_(kb_buf), k = 0;
    if (kb_live) {                                   /* the line being typed, with the cursor */
        int cur = 0; const char *l = kb_line(&cur); int maxc = (fw - 10) / 6, st = cur > maxc - 4 ? cur - (maxc - 4) : 0;
        for (int i = st; l[i] && k < maxc && k < 70; i++) shown[k++] = l[i];
        shown[k] = 0; gfx_text(fx + 4, fy + 5, shown, C_TEXT);
        gfx_vline(fx + 4 + (cur - st) * 6 - 1, fy + 4, 10, C_TEXT);
    } else {
    for (int i = n > 70 ? n - 70 : 0; i < n; i++) shown[k++] = (kb_secret && !kb_show) ? '*' : kb_buf[i];
    shown[k] = 0;
    int maxc = (fw - 10) / 6; const char *vis = k > maxc ? shown + (k - maxc) : shown;
    int ex = gfx_text(fx + 4, fy + 5, vis, C_TEXT);
    gfx_vline(ex, fy + 4, 10, C_TEXT);
    }
    if (kb_secret) gfx_button(KB_X + KB_W - 44, KB_Y + 20, 40, 18, kb_show, kb_show ? "Hide" : "Show");
    /* keys */
    for (int r = 0; r < 4; r++) for (int c = 0; c < 10; c++) {
        char ch = kb_char(r, c); if (!ch) continue;
        char s[2] = { ch, 0 }; int id = r * 16 + c;
        gfx_button(KB_X + 7 + c * (KEY_W + 2), KB_Y + 46 + r * (KEY_H + 3), KEY_W, KEY_H, kb_hot == id, s);
    }
    static const int sx[5] = { 0, 48, 96, 196, 246 }, sw[5] = { 46, 46, 98, 48, 52 };
    for (int i = 0; i < 5; i++) {
        int on = kb_hot == 100 + i || (i == 0 && kb_shift) || (i == 1 && kb_sym);
        gfx_button(KB_X + 7 + sx[i], KB_Y + 146, sw[i], KEY_H, on, i == 1 && kb_sym ? "abc" : i == 4 && kb_live ? "Enter" : kb_special[i]);
    }
    if (kb_live) { gfx_text(KB_X + 8, KB_Y + 176, "B: delete  D-Pad: move  START: done", C_SHADOW); return; }
    char cnt[24]; itoa_(n, cnt); cat_(cnt, " / "); char t[6]; itoa_(kb_max, t); cat_(cnt, t);
    gfx_text(KB_X + 8, KB_Y + 176, cnt, C_SHADOW);
    gfx_text(KB_X + 70, KB_Y + 176, "B: delete  START: OK", C_SHADOW);
}

/* ---------------- input handling ---------------- */
static void sound_next(void) {                               /* automatic, speakers, headphones */
    static const char *const m[3] = { "Sound: automatic (headphones when plugged in)", "Sound: always the speakers", "Sound: always the headphones" };
    ui_look.audio = (u8)((ui_look.audio + 1) % 3); plat_audio_out(ui_look.audio);
    { void apps_save_look(void); apps_save_look(); }
    ui_notify(m[ui_look.audio], 1, 4000); sound_play(SND_CLICK);
}
static void dk_act(int id) {                                 /* let go on this one */
    int mail_has_new(void); void mail_open_new(void);
    if (id == DK_START) { menu_open = 1; menu_hot = -1; sound_play(SND_CLICK); }
    else if (id == DK_SOUND) sound_next(); else if (id == DK_UPD) { sound_play(SND_CLICK); update_open_new(); }
    else if (id == APP_INBOX && mail_has_new()) { sound_play(SND_CLICK); mail_open_new(); }
    else if (id >= 0 && id < NAPPS) { if (!win[id].open) { dk_hop = id; dk_hop_t = now; ui_open(id, -1); } else if (id == top_app() && !win[id].min) { win[id].min = 1; sound_play(SND_MINIMIZE); } else raise(id); }
}
static void press(int x, int y, int btn) {
    int dbl = btn == 0 && now - last_click_ms < 450 && (x - last_click_x) * (x - last_click_x) + (y - last_click_y) * (y - last_click_y) < 36;
    if (btn == 0) { last_click_ms = dbl ? 0 : now; last_click_x = x; last_click_y = y; }
    dirty = 1;
    if (kb_open) { if (btn == 0) { kb_hot = kb_key_at(x, y); if (kb_hot >= 0) kb_type(kb_hot); } return; }
    if (dlg_open) { if (btn == 0) dlg_hot = dlg_hit(x, y); return; }
    if (menu_open) {
        int s = sub_hit(x, y);
        if (s >= 0 && btn == 0) { int a = sub_item(sub_open, s); if (a >= GO_SUB && a < APP_GOT) { sub_open = a - GO_SUB; sub_hot = -1; sound_play(SND_CLICK); return; } if (menu_pick) { if (a < NAPPS) desk_toggle(a); return; } menu_open = 0; sub_open = -1; if (a >= APP_GOT) store_menu_run(a - APP_GOT); else ui_open(a, -1); return; }
        if (s == -1) return;
        int h = menu_hit(x, y);
        if (h >= 0 && btn == 0) {
            int it = menu_items[h];
            if (it >= 200) { sub_open = sub_open >= 0 && sub_up(sub_open) == it - 200 ? -1 : it - 200; sub_hot = -1; menu_hot = h; sound_play(SND_CLICK); return; }
            if (menu_pick && it < NAPPS) { desk_toggle(it); return; }
            menu_open = 0; sub_open = -1; menu_pick = 0;
            if (it == 100) { dlg_open = 1; dlg_hot = -1; sound_play(SND_DING); }
            else ui_open(it, -1);
            return;
        }
        if (h == -1) return;
        menu_open = 0; sub_open = -1; menu_pick = 0;
        if (g_style == 1 ? dk_id(dk_hit(x, y)) == DK_START : in(x, y, BOT_X0 + 2, TB_Y + 2, start_w(), TB_H - 4)) return;   /* toggles closed */
    }
    if (g_style == 1) { if (dk_hit(x, y) != -1) { if (btn == 0) { dk_on = 1; dk_tap = dk_id(dk_hit(x, y)); dk_tx = x; dk_tt = now; } return; } }      /* the dock: something happens when the stylus lets go */
    /* taskbar */
    else if (y >= TB_Y) {
        if (btn != 0) return;
        if (update_has_new() && in(x, y, BOT_X0 + BOT_W - TRAY_W - 2, TB_Y + 2, 16, TB_H - 4)) { sound_play(SND_CLICK); update_open_new(); return; }
        if (in(x, y, BOT_X0 + BOT_W - TRAY_W - 2 + TRAY_UPD, TB_Y + 2, 16, TB_H - 4)) {          /* the sound icon */
            sound_next(); return;
        }
        { int mail_has_new(void); void mail_open_new(void);
          if (mail_has_new() && in(x, y, BOT_X0 + BOT_W - TRAY_W - 2 + TRAY_UPD + 15, TB_Y + 2, 14, TB_H - 4)) { sound_play(SND_CLICK); mail_open_new(); return; } }
        if (in(x, y, BOT_X0 + 2, TB_Y + 2, start_w(), TB_H - 4)) { menu_open = 1; menu_hot = -1; sound_play(SND_CLICK); return; }
        int list[NAPPS], n = task_list(list), w = task_w(n);
        for (int i = 0; i < n; i++)
            if (in(x, y, BOT_X0 + start_w() + 6 + i * w, TB_Y + 2, w - 2, TB_H - 4)) {
                int a = list[i];
                if (!win[a].open) { ui_open(a, -1); return; }   /* a favourite in the dock */
                if (a == top_app() && !win[a].min) { win[a].min = 1; sound_play(SND_MINIMIZE); } else raise(a);
                return;
            }
        return;
    }
    /* windows, top-down */
    for (int i = nz - 1; i >= 0; i--) {
        int a = zorder[i]; if (win[a].min) continue;
        if (!in(x, y, win[a].x, win[a].y, win_w(a), win_h(a))) continue;
        raise(a);
        if (btn == 0) for (int k = 1; k <= 3; k++) if (on_btn(a, k, x, y)) { press_btn = a * 4 + k; return; }
        if (btn == 0 && grip_at(a, x, y)) { size_win = a; size_dx = win[a].x + win_w(a) - x; size_dy = win[a].y + win_h(a) - y; return; }
        if (btn == 0 && in(x, y, win[a].x + 3, win[a].y + 3, win_w(a) - 6, TITLE_H)) {
            if (dbl) { toggle_max(a); dirty = 1; return; }           /* double-tap the title bar: maximise / restore */
            if (!win[a].max) { drag_win = a; drag_dx = x - win[a].x; drag_dy = y - win[a].y; }
            return;
        }
        int cx = win[a].x + 3 + cl_dx(a), cy = win[a].y + 3 + TITLE_H + 1 + cl_dy(a); int cw, ch; ui_client_size(a, &cw, &ch);
        if (in(x, y, cx, cy, cw, ch)) {
            if (apps[a]->press) apps[a]->press(x - cx, y - cy, btn, dbl);
            if (btn == 0) capture = a;
        }
        return;
    }
    /* desktop icons (top screen) */
    sel_icon = -1;
    for (int k = 0; desk_apps[k] >= 0; k++) {
        int a = desk_apps[k], ix, iy; desk_pos(k, &ix, &iy);
        if (in(x, y, ix, iy, 52, 54)) { sel_icon = a; if (dbl && btn == 0) ui_open(a, -1); return; }
    }
}

static void release(int x, int y) {
    if (dk_on) { int id = dk_id(dk_hit(x, y)), mv = x - dk_tx; if (now - dk_tt < 300 && mv > -5 && mv < 5 && y >= TB_Y - 24) id = dk_tap; dk_on = 0;      /* a quick tap: what was there when it landed */
    dirty = 1; dk_act(id); return; }
    if (kb_hot >= 0) { kb_hot = -1; dirty = 1; }
    if (dlg_open && dlg_hot >= 0) {
        int h = dlg_hit(x, y);
        if (h == dlg_hot) { if (h == 0) request_power(0); else if (h == 1) request_power(1); dlg_open = 0; }
        dlg_hot = -1; dirty = 1;
    }
    if (press_btn >= 0) {
        int a = press_btn / 4, k = press_btn % 4;
        if (on_btn(a, k, x, y)) { if (k == 1) close_win(a); else if (k == 3) toggle_max(a); else { win[a].min = 1; sound_play(SND_MINIMIZE); } }
        press_btn = -1; dirty = 1;
    }
    if (capture >= 0 && apps[capture]->release) { apps[capture]->release(); dirty = 1; }
    drag_win = -1; capture = -1; size_win = -1;
}

static int shutting;            /* 0, or ms timestamp when power-off was requested */
static u32 shut_wait(void) { u32 l = sound_length_ms(SND_SHUTDOWN) + 300; return l < 2100 ? 2100 : l > 9000 ? 9000 : l; }
static int shut_reboot;
static int cpad_fx, cpad_fy;    /* sub-pixel accumulators, 1/256 px */
static int was_touch;

static const u16 *shut_pic;
static void request_power(int reboot) {
    shutting = (int)(now | 1); shut_reboot = reboot; menu_open = 0; dlg_open = 0;
    sound_play(SND_SHUTDOWN);
    shut_pic = apps_screen(1, 1);            /* your shutdown picture, if you chose one */
}
/* ---- startup and shutdown screens ---- */
static void top_pic(const u16 *p) { for (int y = 0; y < 240; y++) memcpy(gfx_fb + y * VW, p + y * 400, 800); }
void ui_draw_boot(int pct) {
    gfx_noclip();
    const u16 *p = apps_screen(0, 0);
    if (p) top_pic(p);
    else {
        gfx_vgrad(0, 0, VW, 240, RGB(24, 30, 64), RGB(150, 84, 110));
        gfx_disc(200, 104, 30, RGB(252, 214, 130));
        gfx_disc(200, 104, 24, RGB(255, 232, 170));
        gfx_fill(0, 110, VW, 130, RGB(36, 48, 88));
        for (int i = 0; i < 6; i++) gfx_hline(200 - 28 + i * 3, 116 + i * 5, 56 - i * 6, RGB(250, 200, 130));
        gfx_text2x(200 - 42, 170, "Halcyon", C_WHITE);
        gfx_textc(0, 196, VW, "a calm little operating environment", RGB(200, 200, 230));
    }
    gfx_fill(0, 240, VW, VH - 240, RGB(20, 26, 48));
    gfx_rect(BOT_X0 + 60, BOT_Y0 + 110, 200, 12, RGB(200, 200, 230));
    gfx_fill(BOT_X0 + 62, BOT_Y0 + 112, 196 * pct / 100, 8, C_TITLE2);
    gfx_textc(BOT_X0, BOT_Y0 + 130, BOT_W, pct < 100 ? "Starting..." : "Ready", RGB(200, 200, 230));
}
static void draw_shutdown(const u16 *p, int reboot) {
    gfx_noclip();
    gfx_vgrad(0, 0, VW, VH, RGB(20, 24, 52), RGB(6, 8, 20));
    if (p) top_pic(p);
    else {
        gfx_disc(200, 150, 22, RGB(120, 80, 70));
        gfx_disc(200, 150, 17, RGB(170, 110, 90));
        gfx_fill(0, 150, VW, 90, RGB(14, 18, 40));
        gfx_text2x(200 - 54, 180, "Goodnight", RGB(230, 220, 240));
    }
    gfx_textc(BOT_X0, BOT_Y0 + 110, BOT_W, 
#ifdef HALCYON_APP
        "Back to the HOME Menu..."
#else
        reboot ? "Restarting..." : "Halcyon is powering off..."
#endif
        , RGB(170, 170, 200));
}
static int preview = -1; static u32 preview_t; static const u16 *preview_pic;
void ui_preview_screen(int shutdown) { preview = shutdown; preview_t = now; preview_pic = apps_screen(shutdown, 1); dirty = 1; }

static void move_cursor(int nx, int ny, u32 held) {
    if (ny < 0) ny = 0; if (ny > VH - 1) ny = VH - 1;
    if (ny >= BOT_Y0) { if (nx < BOT_X0) nx = BOT_X0; if (nx > BOT_X0 + BOT_W - 1) nx = BOT_X0 + BOT_W - 1; }
    else { if (nx < 0) nx = 0; if (nx > VW - 1) nx = VW - 1; }
    if (nx == cur_x && ny == cur_y) return;
    cur_x = nx; cur_y = ny; dirty = 1;
    if (held & BTN_A) {
        if (size_win >= 0) { resize_to(size_win, cur_x + size_dx, cur_y + size_dy); dirty = 1; }
        else if (drag_win >= 0) {
            int a = drag_win, wx = cur_x - drag_dx, wy = cur_y - drag_dy;
            if (wy < 0) wy = 0; if (wy > TB_Y - 16) wy = TB_Y - 16;
            if (wx < -win_w(a) + 40) wx = -win_w(a) + 40; if (wx > VW - 40) wx = VW - 40;
            win[a].x = wx; win[a].y = wy;
        } else if (capture >= 0 && apps[capture]->drag) {
            int a = capture;
            apps[a]->drag(cur_x - win[a].x - 3 - cl_dx(a), cur_y - win[a].y - 4 - TITLE_H - cl_dy(a));
        }
    }
    if (menu_open) menu_hover(cur_x, cur_y);
}

int ui_full_touch;                                /* the press a full-screen program gets: 1 the stylus, 0 the A button */
int ui_hold;
void ui_fullscreen(const UiFull *f) { if (!f) ui_hold = 0; ui_full = f; capture = -1; drag_win = -1; menu_open = 0; dirty = 1; }
void apps_boot(void);
void apps_wake(void);
static void go_to_sleep(void) {                       /* what plays is paused first (the sound hardware goes quiet) and can be carried on afterwards */
    void music_yield(void); void netaudio_yield(void); void video_wake(void);
    video_wake(); music_yield(); netaudio_yield(); plat_sleep(); apps_wake();
}
int ui_step(const Input *inp, u32 now_ms) {
    { static int booted; if (!booted && now_ms > 1500) { booted = 1; apps_boot(); } }
    now = now_ms;
    if (preview >= 0) {                     /* System > Screens > Show: until a tap or a key, or 5 s */
        if (now - preview_t > 5000 || (now - preview_t > 500 && (inp->held || inp->touch))) { preview = -1; dirty = 1; return 1; }
        return 0;
    }
    if (shutting) {                          /* let the shutdown sound play, then power off */
        if (now - (u32)shutting > shut_wait()) { plat_power(shut_reboot); shutting = (int)(now | 1); }
        return 0;
    }
    {   /* the screen saver: wakes on any input; starts after the chosen idle time (not during a video) */
        int active = inp->held || inp->touch || inp->cx > 300 || inp->cx < -300 || inp->cy > 300 || inp->cy < -300;
        if (!last_input) last_input = now;
        if (saver_on()) {
            u32 evs = plat_events();
            if (evs & (EVT_LID_CLOSE | EVT_POWER_PRESS)) { saver_end(); go_to_sleep(); last_input = plat_ms(); prev = inp->held | (inp->touch ? BTN_A : 0); was_touch = inp->touch; dirty = 1; return 1; }
            if (active || evs) { saver_end(); last_input = now; prev = inp->held | (inp->touch ? BTN_A : 0); was_touch = inp->touch; dirty = 1; if (evs & EVT_POWER_HELD) request_power(0); return 1; }
            { static u32 ls; if (now / 1000 != ls) { ls = now / 1000; if (ls % 5 == 1) { void mail_bg_tick(void); mail_bg_tick(); } void clocktools_tick(void); clocktools_tick(); } }   /* new mail, even under the screen saver */
            return 1;
        }
        if (active) last_input = now;
        extern int video_busy(void);
        u32 w = saver_wait_ms();
        if (w && now - last_input > w && !kb_open && !dlg_open && !video_busy()) { saver_begin(); return 1; }
    }
    u32 ev = plat_events();
    if (ev & EVT_POWER_HELD) { request_power(0); return 1; }          /* long press: shut down */
    if (ev & EVT_HOME) { if (ui_full && ui_full->home && kb_open) kb_finish(0); else if (ui_full && ui_full->home && !dlg_open) { ui_full->home(); dirty = 1; } else ui_home(); return 1; }
    if (ev & (EVT_POWER_PRESS | EVT_LID_CLOSE)) {                     /* short press or lid: sleep */
        go_to_sleep();
        prev = inp->held | (inp->touch ? BTN_A : 0);                  /* ignore buttons held while waking */
        was_touch = inp->touch; drag_win = -1; capture = -1; press_btn = -1; size_win = -1; dk_on = 0;
        dirty = 1; return 1;
    }
    depth_update();
    { extern int ui_live_redraw; static u32 live_ms; if (ui_live_redraw && now - live_ms >= 50) { live_ms = now; dirty = 1; } }
    if (ui_media) ui_media();
    if (ui_music) ui_music();
    { extern void (*ui_netaudio)(void); if (ui_netaudio) ui_netaudio(); }   /* Radio, Podcasts */
    { void chat_step(void); chat_step(); }
    { void viz_step(void); viz_step(); }                              /* the visualizations, while something plays */
    if (ui_media_extra) ui_media_extra();
    if (ui_full && !kb_open && !dlg_open) {  /* full-screen program: it gets the input */
        u32 fh = inp->held | (inp->touch ? BTN_A : 0), fd = fh & ~prev, fu = prev & ~fh;
        if (inp->touch) {
            int tx = BOT_X0 + inp->tx, ty = BOT_Y0 + inp->ty;
            if (tx != cur_x || ty != cur_y) { cur_x = tx; cur_y = ty; if (was_touch && (fh & BTN_A) && ui_full->drag) ui_full->drag(tx, ty); }   /* every handler is optional */
        }
        was_touch = inp->touch;
        ui_full_touch = inp->touch != 0;
        if ((fd & BTN_A) && ui_full->press) ui_full->press(cur_x, cur_y);
        if ((fu & BTN_A) && ui_full && ui_full->release) ui_full->release(cur_x, cur_y);
        prev = fh;
        if (ui_full && ui_full->keys) ui_full->keys(fd, fh, inp->cx, inp->cy);
        dirty = 1;
        if (ui_idle && !fh && !kb_open && !ui_hold) ui_idle();
        goto tick;
    }
    u32 held = inp->held;
    if (inp->touch) held |= BTN_A;           /* the stylus is the primary button */
    if (inp->touch) dk_touch = 1; else if ((held & (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)) || inp->cx > 20 || inp->cx < -20 || inp->cy > 20 || inp->cy < -20) dk_touch = 0;
    u32 down = held & ~prev, up = prev & ~held;

    /* touch: the pointer jumps to the stylus before any press is processed */
    if (inp->touch) {
        int tx = BOT_X0 + inp->tx, ty = BOT_Y0 + inp->ty;
        if (!was_touch) { int was = sub_open; cur_x = tx; cur_y = ty; dirty = 1; if (menu_open) { menu_hover(cur_x, cur_y); if (menu_hot >= 0 && menu_items[menu_hot] >= 200) sub_open = was; } }   /* a folder: press() opens it */
        else move_cursor(tx, ty, held);
    }
    was_touch = inp->touch;

    if (kb_open && kb_live) {                        /* D-Pad: move the cursor (held: repeats) */
        static u32 rep_ms; static u32 last_dir;
        u32 dir = held & (BTN_LEFT | BTN_RIGHT | BTN_UP | BTN_DOWN);
        int fire = (down & dir) != 0;
        if (dir && dir == last_dir && now - rep_ms > 380) { fire = 1; rep_ms = now - 300; }
        if (down & dir) rep_ms = now;
        last_dir = dir;
        if (fire) { kb_key(dir & BTN_LEFT ? 0x11 : dir & BTN_RIGHT ? 0x12 : dir & BTN_UP ? 0x13 : 0x14); dirty = 1; }
        held &= ~(BTN_LEFT | BTN_RIGHT | BTN_UP | BTN_DOWN);
    }
    /* D-Pad with acceleration */
    int dx = 0, dy = 0;
    if (held & BTN_LEFT) dx--; if (held & BTN_RIGHT) dx++;
    if (held & BTN_UP) dy--;   if (held & BTN_DOWN) dy++;
    int nx = cur_x, ny = cur_y;
    if (dx || dy) {
        if (accel < 40) accel++;
        int sp = 1 + accel * speed_mul / 16; if (held & BTN_R) sp *= 3; if (held & BTN_L) sp = 1;
        nx += dx * sp; ny += dy * sp;
    } else accel = 0;

    /* Circle Pad: analogue speed, quadratic response for fine control */
    if (inp->cx || inp->cy) {
        int mul = (held & BTN_R) ? 3 : (held & BTN_L) ? 1 : 2;
        int vx = inp->cx * (inp->cx < 0 ? -inp->cx : inp->cx) / 1024, vy = inp->cy * (inp->cy < 0 ? -inp->cy : inp->cy) / 1024;
        cpad_fx += vx * speed_mul * mul * 2 / 4; cpad_fy -= vy * speed_mul * mul * 2 / 4;
        nx += cpad_fx / 256; ny += cpad_fy / 256; cpad_fx %= 256; cpad_fy %= 256;
    } else cpad_fx = cpad_fy = 0;
    move_cursor(nx, ny, held);

    if (kb_open && (down & BTN_B)) { kb_type(103); down &= ~BTN_B; dirty = 1; }
    if (kb_open && (down & BTN_START)) { kb_type(kb_live ? 105 : 104); down &= ~BTN_START; dirty = 1; }
    if (kb_open) down &= ~(BTN_X | BTN_Y | BTN_SELECT); else if (dlg_open) down &= ~(BTN_X | BTN_Y | BTN_SELECT | BTN_START);     /* nothing behind them moves */
    if (down & BTN_A) press(cur_x, cur_y, 0);
    if (down & BTN_B) press(cur_x, cur_y, 1);
    if (up & BTN_A) release(cur_x, cur_y);
    if (down & BTN_START) { menu_open = !menu_open; menu_hot = -1; sub_open = -1; sub_hot = -1; menu_pick = 0; dirty = 1; if (menu_open) sound_play(SND_CLICK); }
    if (down & BTN_SELECT) {                    /* on the Start menu or a desktop icon: on / off the desktop; else the next window */
        int a = menu_open && !was_touch ? menu_hot_app() : -1;
        if (a >= 0 && !menu_pick) desk_toggle(a);
        else if (menu_open) { menu_pick = !menu_pick; sound_play(SND_CLICK); dirty = 1; }
        else if (!menu_open && sel_icon >= 0) { desk_toggle(sel_icon); sel_icon = -1; }
        else if (nz) { int w = zorder[0]; raise(w); dirty = 1; }
    }
    if (down & BTN_X && !kb_open) { int a = top_app(); if (a >= 0) close_win(a); }
    {   /* New 3DS: ZR brings the next window to the front, ZL the one before; the C-stick scrolls it */
        static int zprev; PlatExtra e; plat_extra(&e);
        static int cs_on = -1; if (cs_on < 0) cs_on = ini_int("cstick_scroll", 1);
        if (cs_on && e.ok && !kb_open && !menu_open) {
            int x = EXTRA_CX(e), y = EXTRA_CY(e), a = top_app();
            x = x > 24 ? x - 24 : x < -24 ? x + 24 : 0; y = y > 24 ? y - 24 : y < -24 ? y + 24 : 0;   /* dead zone */
            static int lock;                                  /* one direction at a time: 1 up/down, 2 sideways */
            if (!x && !y) lock = 0;
            else if (!lock) lock = (y < 0 ? -y : y) >= (x < 0 ? -x : x) ? 1 : 2;
            if (lock == 1) x = 0; else if (lock == 2) y = 0;
            if ((x || y) && a >= 0 && apps[a]->scroll) apps[a]->scroll(x / 8, -y / 8);
        }
        int z = e.ok ? e.raw[1] & (EXTRA_ZL | EXTRA_ZR) : 0, zd = z & ~zprev; zprev = z;
        if (zd && nz > 1 && !kb_open && !menu_open) {
            if (zd & EXTRA_ZR) raise(zorder[0]);              /* the bottom-most comes up */
            else { int a = zorder[nz - 1]; for (int i = nz - 1; i > 0; i--) zorder[i] = zorder[i - 1]; zorder[0] = a; }
            dirty = 1; sound_play(SND_CLICK);
        }
    }
    if (down & BTN_Y) { int a = top_app(); if (a >= 0) { win[a].min = 1; dirty = 1; sound_play(SND_MINIMIZE); } }
    if ((held & (BTN_L | BTN_R)) == (BTN_L | BTN_R) && (down & (BTN_L | BTN_R))) {     /* L + R: a screenshot */
        void apps_screenshot(void); ui_render(); apps_screenshot(); dirty = 1;
    }
    prev = held;
    if (ui_idle && !held && !kb_open && !dlg_open) { ui_idle_quiet = 0; ui_idle(); if (!ui_idle_quiet) dirty = 1; }   /* background work between frames, not while a button is held */
tick:;
    dk_step();
    {   static int was = -1; int hp = plat_headphones_in();
        if (was >= 0 && hp != was) {
            ui_notify(hp ? (plat_audio_out(-1) == 2 ? "Headphones plugged in" : "Headphones plugged in (sound stays on the speakers)")
                         : (plat_audio_out(-1) == 2 ? "Headphones unplugged (sound stays on the headphones)" : "Headphones unplugged: sound is on the speakers"), 1, 4000);
            dirty = 1;
        }
        was = hp;
    }
    u32 sec = now / 1000;
    if (sec != last_sec) {
        last_sec = sec; plat_rtc(&rtc); dirty = 1;
        if (sec % 30 == 3) { void calendar_remind(void); calendar_remind(); }     /* today's notes: a balloon, once a day */
        if (sec % 5 == 1) { void mail_bg_tick(void); mail_bg_tick(); update_bg_tick(); }           /* new mail (every few minutes, when idle) */
        { void clocktools_tick(void); clocktools_tick(); }                         /* the alarm and the timer */
        if (sec % 20 == 0) {                         /* the battery: a warning at 20%, 10% and 5% */
            static int warned = 101; int b = plat_battery();
            if (b >= 0) {
                if (b > warned + 5) warned = 101;    /* charged since */
                int lvl = b <= 5 ? 5 : b <= 10 ? 10 : b <= 20 ? 20 : 101;
                if (lvl < warned) {
                    char m[64] = "Battery low: "; char t[8]; itoa_(b, t); cat_(m, t); cat_(m, "%");
                    cat_(m, lvl == 5 ? " - save your work and charge now" : lvl == 10 ? " - charge soon" : " left");
                    ui_notify(m, 0, lvl == 5 ? 20000 : 10000); sound_play(SND_ERROR); warned = lvl;
                }
            }
        }
        for (int a = 0; a < NAPPS; a++) if (win[a].open && apps[a]->tick && !(ui_hold && a == APP_WEB)) apps[a]->tick();
    }
    int d = (dirty ? 1 : 0) | (dirty_top ? 2 : 0); dirty = 0; dirty_top = 0; return d;   /* 2: the top screen's picture (alone: only that is drawn) */
}

/* ---------------- rendering ---------------- */
static const char *const cursor_art[] = {
    "k..........", "kk.........", "kwk........", "kwwk.......", "kwwwk......", "kwwwwk.....",
    "kwwwwwk....", "kwwwwwwk...", "kwwwwwwwk..", "kwwwwwwwwk.", "kwwwwwkkkkk", "kwwkwwk....",
    "kwk.kwwk...", "kk..kwwk...", "k....kwwk..", ".....kkk...",
};
static int icon_dx, cur_dx;                       /* 3D: shifts for the icons and the pointer */
static void draw_cursor(void) {
    int cx = cur_x + (cur_y < BOT_Y0 ? cur_dx : 0);
    for (int j = 0; j < 16; j++) for (int i = 0; i < 11; i++) {
        char c = cursor_art[j][i];
        if (c == 'k') gfx_pixel(cx + i, cur_y + j, C_BLACK);
        else if (c == 'w') gfx_pixel(cx + i, cur_y + j, C_WHITE);
    }
}
static void icon2x(int x, int y, const char *const *art) {
    /* 2x scale through a temp clip-aware pixel loop */
    extern void gfx_icon_scaled(int, int, const char *const *, int);
    gfx_icon_scaled(x, y, art, 2);
}
/* an app's icon: a picture from /halcyon/icons when there is one, else its drawing */
static void app_icon(int a, int x, int y, int big) {
    const u16 *p = apps_icon_pic(a);
    if (!p) { if (big && g_style) gfx_icon_smooth(x, y, apps_icon_art(a)); else if (big) icon2x(x, y, apps_icon_art(a)); else gfx_icon(x, y, apps_icon_art(a)); return; }
    if (big) { for (int j = 0; j < 32; j++) for (int i = 0; i < 32; i++) { u16 c = p[j * 32 + i]; if (c != ICON_CLEAR) gfx_pixel(x + i, y + j, c); } return; }
    for (int j = 0; j < 16; j++) for (int i = 0; i < 16; i++) {          /* 2x2 average for the small size */
        int r = 0, g = 0, b = 0, n = 0;
        for (int v = 0; v < 2; v++) for (int u = 0; u < 2; u++) { u16 c = p[(2 * j + v) * 32 + 2 * i + u]; if (c == ICON_CLEAR) continue; r += c >> 11; g += (c >> 5) & 63; b += c & 31; n++; }
        if (n >= 2) gfx_pixel(x + i, y + j, (u16)((r / n) << 11 | (g / n) << 5 | (b / n)));
    }
}
static void desk_label(int cx, int y, const char *n, int sel) {
    char l1[40], l2[40]; int k = 0, sp = -1, len = strlen_(n);
    if (len > 39) len = 39;
    if (gfx_textw(n) > 58) for (int i = 0; i < len; i++) if (n[i] == ' ' && (sp < 0 || (i - len / 2) * (i - len / 2) < (sp - len / 2) * (sp - len / 2))) sp = i;
    for (k = 0; k < len && k != sp; k++) l1[k] = n[k]; l1[k] = 0;
    l2[0] = 0; if (sp >= 0) { int m = 0; for (k = sp + 1; k < len; k++) l2[m++] = n[k]; l2[m] = 0; }
    const char *ls[2] = { l1, l2 };
    for (int i = 0; i < 2 && ls[i][0]; i++) {
        int tw = gfx_textw(ls[i]), tx = cx - tw / 2, ty = y + i * 10; if (tx < 2) tx = 2;
        if (sel) { gfx_fill(tx - 2, ty - 1, tw + 4, 10, tcol1); gfx_text(tx, ty, ls[i], C_WHITE); }
        else { gfx_text(tx + 1, ty + 1, ls[i], lab_bg); gfx_text(tx, ty, ls[i], lab_fg); }
    }
}
static void draw_desktop_icons(void) {
    for (int k = 0; desk_apps[k] >= 0; k++) {
        int a = desk_apps[k], ix, iy; desk_pos(k, &ix, &iy); ix += icon_dx;
        app_icon(a, ix + 10, iy, 1);
        desk_label(ix + 26, iy + 35, apps[a]->name, sel_icon == a);
    }
}
/* ---- window frames, one per style ---- */
#define FRAME_T (TITLE_H + 4)                                    /* the title bar with its edge */
static const u8 round_in[4] = { 4, 2, 1, 1 };                    /* how far each corner row is cut in */
static u16 corner_px[32];
static void corners(int put, int x, int y, int w, int h, int bottom, u16 edge) {   /* keep what's behind the corners; put it back */
    int n = 0;
    for (int e = 0; e < (bottom ? 2 : 1); e++) for (int j = 0; j < 4; j++) for (int side = 0; side < 2; side++) {
        int py = e ? y + h - 1 - j : y + j;
        for (int i = 0; i < round_in[j]; i++, n++) {
            int px = side ? x + w - 1 - i : x + i; if (px < 0 || px >= VW || py < 0 || py >= VH) continue;
            if (put) gfx_fb[py * VW + px] = corner_px[n]; else corner_px[n] = gfx_fb[py * VW + px];
        }
        if (put) { gfx_pixel(side ? x + w - 1 - round_in[j] : x + round_in[j], py, edge); if (!j) gfx_pixel(side ? x + w - 4 : x + 3, e ? py - 1 : py + 1, edge); }
    }
}
static void shadow(int x, int y, int w, int h, int strong) {     /* soft, falling downwards */
    static const u8 k[6] = { 11, 8, 6, 4, 2, 1 };
    for (int d = 0; d < 6; d++) { int a = strong ? k[d] : k[d] / 2, X = x - d - 1, Y = y - d + 1, W = w + 2 * d + 2, H = h + 2 * d; if (!a) continue;
        gfx_tint(X + 2, Y, W - 4, 1, C_BLACK, a); gfx_tint(X + 2, Y + H, W - 4, 1, C_BLACK, a); gfx_tint(X, Y + 2, 1, H - 3, C_BLACK, a); gfx_tint(X + W - 1, Y + 2, 1, H - 3, C_BLACK, a); }
}
static void glass(int x, int y, int w, int h, u16 c, int k) {    /* what's behind, frosted and coloured, with a shine across it */
    gfx_blur(x, y, w, h, 4); gfx_tint(x, y, w, h, c, k);
    for (int j = 0; j < h / 2; j++) gfx_tint(x, y + j, w, 1, C_WHITE, 11 - j * 7 / (h / 2 + 1));
    for (int j = 0; j < h; j++) { gfx_tint(x + 34 + h - j, y + j, 26, 1, C_WHITE, 4); gfx_tint(x + 70 + h - j, y + j, 9, 1, C_WHITE, 4); if (w > 200) gfx_tint(x + w - 90 + h - j, y + j, 18, 1, C_WHITE, 4); }
}
static u16 glass_c(void) { return gfx_mix(tcol2, tcol1, 10); }
static void frame(int x, int y, int w, int h, int active, int round) {   /* everything but the title and the buttons */
    if (!g_style) {
        gfx_fill(x, y, w, h, C_FACE); gfx_bevel(x, y, w, h, 0);
        if (active) gfx_hgrad(x + 3, y + 3, w - 6, TITLE_H, tcol1, tcol2); else gfx_hgrad(x + 3, y + 3, w - 6, TITLE_H, C_ITITLE1, C_ITITLE2);
        return;
    }
    if (round) { shadow(x, y, w, h, active); corners(0, x, y, w, h, g_style == 2, 0); }
    int night = g_text > 0xC000;
    if (g_style == 1) {
        gfx_fill(x, y + FRAME_T, w, h - FRAME_T, C_FACE);
        if (night) gfx_vgrad(x, y, w, FRAME_T, active ? RGB(104,106,116) : RGB(76,78,86), active ? RGB(62,64,72) : RGB(60,62,68));
        else gfx_vgrad(x, y, w, FRAME_T, active ? RGB(222,222,224) : RGB(246,246,246), active ? RGB(170,170,174) : RGB(226,226,228));
        u16 e = active ? RGB(104,104,110) : RGB(160,160,166); gfx_hline(x, y + 1, w, night ? RGB(140,142,152) : C_WHITE); gfx_hline(x, y + FRAME_T - 1, w, e); gfx_rect(x, y, w, h, e);
        if (round) corners(1, x, y, w, h, 0, e);
    } else {
        u16 gc = glass_c(); int k = active ? 15 : 9;
        gfx_clip(x, y, w, h);
        glass(x, y, w, FRAME_T, gc, k);
        gfx_noclip();
        gfx_tint(x, y + FRAME_T, 3, h - FRAME_T, gc, 20); gfx_tint(x + w - 3, y + FRAME_T, 3, h - FRAME_T, gc, 20); gfx_tint(x + 3, y + h - 3, w - 6, 3, gc, 20);
        gfx_fill(x + 3, y + FRAME_T, w - 6, h - FRAME_T - 3, C_FACE);
        u16 e = active ? RGB(28,40,58) : RGB(90,100,116);
        gfx_rect(x, y, w, h, e); gfx_tint(x + 1, y + 1, w - 2, 1, C_WHITE, 24); gfx_tint(x + 1, y + 2, 1, h - 3, C_WHITE, 16); gfx_tint(x + w - 2, y + 2, 1, h - 3, C_WHITE, 16);
        if (round) corners(1, x, y, w, h, 1, e);
    }
}
static void title_text(int x, int y, int w, const char *t, int active, int a) {   /* a: the program's icon, -1 none; w: the room for both */
    int tw = gfx_textw(t), ic = a >= 0 ? 18 : 0;
    if (g_style == 1) {                                        /* in the middle, pressed into the metal */
        int tx = x + (w - tw - ic) / 2; if (tx < x + 46) tx = x + 46; gfx_clip(x + 45, y, w - 48, FRAME_T);
        if (a >= 0) app_icon(a, tx, y, 0); tx += ic; int night = g_text > 0xC000;
        gfx_text(tx, y + 6, t, night ? RGB(30,30,34) : RGB(250,250,250)); gfx_text(tx, y + 5, t, night ? (active ? C_WHITE : RGB(170,172,180)) : active ? RGB(40,40,46) : RGB(130,130,138));
    } else {
        gfx_clip(x + 3, y + 1, w - (g_style ? 64 : 48), g_style ? FRAME_T : TITLE_H + 2);
        if (a >= 0) app_icon(a, x + 4, y + 1, 0); int tx = x + 4 + ic;
        if (g_style == 2) { for (int d = 0; d < 4; d++) gfx_tint(tx - 5 + d, y + 3 + (d > 1), tw + 10 - 2 * d, 12 - 2 * (d > 1), C_WHITE, active ? 7 : 4);   /* the glow */
                            gfx_text(tx, y + 5, t, active ? RGB(10,16,30) : RGB(60,68,84)); }
        else gfx_text(tx, y + 6, t, active ? C_WHITE : C_FACE);
    }
    gfx_noclip();
}
static void win_button(int a, int k, int active) {
    Box b = win_btn(a, k); int down = press_btn == a * 4 + k, x = b.x, y = b.y;
    if (g_style == 1) {                                        /* three drops of glass */
        static const u16 c[4] = { 0, RGB(236,88,76), RGB(242,184,60), RGB(98,190,76) };
        u16 col = active ? c[k] : RGB(196,196,200); if (down) col = gfx_mix(col, C_BLACK, 9);
        gfx_disc(x + 5, y + 5, 5, gfx_mix(col, C_BLACK, 13)); gfx_disc(x + 5, y + 5, 4, col); gfx_tint(x + 3, y + 7, 5, 2, C_WHITE, 12); gfx_tint(x + 3, y + 2, 5, 2, C_WHITE, 22);
        if (down) { u16 m = gfx_mix(col, C_BLACK, 22); gfx_hline(x + 3, y + 5, 5, m); if (k == 3) gfx_vline(x + 5, y + 3, 5, m); if (k == 1) { gfx_line(x + 3, y + 3, x + 7, y + 7, m); gfx_line(x + 7, y + 3, x + 3, y + 7, m); } }
        return;
    }
    if (g_style == 2) {
        u16 t = k == 1 && active ? RGB(214,74,54) : gfx_mix(glass_c(), C_WHITE, 14); if (down) t = gfx_mix(t, C_BLACK, 9);
        gfx_vgrad(x, y, b.w, 6, gfx_mix(t, C_WHITE, 20), gfx_mix(t, C_WHITE, 8)); gfx_vgrad(x, y + 6, b.w, 6, gfx_mix(t, C_BLACK, 6), gfx_mix(t, C_WHITE, 6));
        gfx_vline(x - 1, y, 11, RGB(50,60,78)); gfx_hline(x, y + 12, b.w - (k == 1), RGB(50,60,78)); if (k == 1) gfx_vline(x + b.w - 1, y, 11, RGB(50,60,78));
        int mx = x + b.w / 2 - 3, my = y + 2; u16 o = RGB(40,46,60);
        for (int p = 1; p >= 0; p--) { u16 c = p ? o : C_WHITE; int X = mx + p, Y = my + p;
            if (k == 1) for (int d = 0; d < 2; d++) { gfx_line(X + d, Y, X + 6 + d, Y + 6, c); gfx_line(X + 6 + d, Y, X + d, Y + 6, c); }
            else if (k == 2) gfx_fill(X, Y + 5, 7, 2, c);
            else if (!win[a].max) { gfx_rect(X, Y, 7, 7, c); gfx_hline(X, Y + 1, 7, c); }
            else { gfx_rect(X + 2, Y, 5, 5, c); gfx_rect(X, Y + 2, 5, 5, c); } }
        return;
    }
    gfx_button(x, y, 11, 9, down, 0);
    if (k == 1) { gfx_line(x + 3, y + 2, x + 7, y + 6, C_TEXT); gfx_line(x + 7, y + 2, x + 3, y + 6, C_TEXT); }
    else if (k == 2) gfx_hline(x + 3, y + 6, 5, C_TEXT);
    else if (!win[a].max) { gfx_rect(x + 2, y + 1, 7, 6, C_TEXT); gfx_hline(x + 2, y + 2, 7, C_TEXT); }   /* maximise: one box */
    else { gfx_rect(x + 4, y + 1, 5, 4, C_TEXT); gfx_hline(x + 4, y + 2, 5, C_TEXT);               /* restore: two boxes */
           gfx_fill(x + 2, y + 3, 5, 4, C_FACE); gfx_rect(x + 2, y + 3, 5, 4, C_TEXT); gfx_hline(x + 2, y + 4, 5, C_TEXT); }
}
/* menus: a panel, and the bar under the chosen line (the colour its text needs) */
static void panel(int x, int y, int w, int h) {
    if (!g_style) { gfx_fill(x, y, w, h, C_FACE); gfx_bevel(x, y, w, h, 0); return; }
    shadow(x, y, w, h, 1); gfx_blur(x, y, w, h, 5); gfx_tint(x, y, w, h, gfx_mix(C_FACE, C_PAPER, 20), 28); gfx_rect(x, y, w, h, gfx_mix(C_SHADOW, C_DARK, 10));
}
static u16 hot_bar(int x, int y, int w, int h) {
    if (g_style == 1) { gfx_vgrad(x, y, w, h, gfx_mix(g_sel, C_WHITE, 8), g_sel); return C_WHITE; }
    if (g_style == 2) { gfx_vgrad(x + 1, y + 1, w - 2, h - 2, gfx_mix(g_sel, C_WHITE, 27), gfx_mix(g_sel, C_WHITE, 18)); gfx_rect(x, y, w, h, gfx_mix(g_sel, C_WHITE, 9)); return RGB(10,16,30); }
    gfx_fill(x, y, w, h, tcol1); return C_WHITE;
}
static void draw_window(int a, int active) {
    int x = win[a].x, y = win[a].y, w = win_w(a), h = win_h(a);
    frame(x, y, w, h, active, !win[a].max);
    title_text(x, y, w, win[a].title, active, a);
    for (int k = 1; k <= 3; k++) win_button(a, k, active);
    int cx = x + 3, cy = y + 3 + TITLE_H + 1, cw, ch; ui_client_size(a, &cw, &ch);
    cx += cl_dx(a); cy += cl_dy(a);
    gfx_clip(cx, cy, cw, ch);
    apps[a]->draw(cx, cy);
    gfx_noclip();
    if (apps[a]->resizable && !win[a].max) {                     /* size grip: three diagonal ridges */
        int gx = x + w - 3, gy = y + h - 3;
        for (int k = 0; k < 3; k++) {
            int d = 3 + k * 3;
            gfx_line(gx - d, gy - 1, gx - 1, gy - d, C_WHITE);
            gfx_line(gx - d + 1, gy - 1, gx - 1, gy - d + 1, C_SHADOW);
            gfx_line(gx - d + 2, gy - 1, gx - 1, gy - d + 2, C_SHADOW);
        }
    }
    gfx_noclip();
}
static void fmt_time(char *o) {
    if (!rtc.ok) { cat_(o, "--:--"); return; }
    int h = rtc.hour; char t[4];
    if (!ui_clock24) { h %= 12; if (!h) h = 12; }
    itoa_(h, t); if (h < 10 && ui_clock24) cat_(o, "0"); cat_(o, t); cat_(o, ":");
    if (rtc.min < 10) cat_(o, "0"); itoa_(rtc.min, t); cat_(o, t);
    if (!ui_clock24) cat_(o, rtc.hour < 12 ? "a" : "p");
}
static const char *const *icon_sun_(void) { extern const char *const icon_sun[]; return icon_sun; }
/* the icons as 32x32 pictures with soft edges, kept, so they can be drawn at any size */
static u16 dk_rgb[NAPPS + 3][1024]; static u8 dk_al[NAPPS + 3][1024]; static const void *dk_key[NAPPS + 3]; static u8 dk_half[NAPPS + 3];
static void dk_icon(int id) {
    if (id == DK_UPD) { gfx_disc(16, 16, 15, RGB(150,80,20)); gfx_disc(16, 15, 14, RGB(240,150,50)); gfx_disc(16, 11, 9, RGB(250,186,96)); for (int k = 0; k < 7; k++) gfx_hline(16 - k, 24 - k, 2 * k + 1, C_WHITE); gfx_fill(14, 7, 5, 11, C_WHITE); }
    else if (id == DK_SOUND) {                               /* a round button of metal with a speaker, or headphones */
        gfx_disc(16, 16, 15, RGB(70,74,84)); for (int k = 0; k < 14; k++) gfx_disc(16, 15 + k / 3, 14 - k, gfx_mix(RGB(150,156,170), C_WHITE, k + 4)); u16 c = RGB(44,50,64);
        if (plat_audio_out(-1) == 2) { for (int k = 0; k < 3; k++) { gfx_hline(11, 7 + k, 11, c); gfx_vline(7 + k, 11, 8, c); gfx_vline(23 + k, 11, 8, c); gfx_line(7 + k, 11, 11, 7 + k, c); gfx_line(23 + k, 11, 21, 7 + k, c); } gfx_fill(6, 17, 6, 8, c); gfx_fill(21, 17, 6, 8, c); }
        else { gfx_fill(7, 13, 5, 7, c); for (int k = 0; k < 6; k++) gfx_vline(12 + k, 12 - k, 9 + 2 * k, c); gfx_vline(20, 13, 7, c); gfx_vline(21, 13, 7, c); gfx_vline(24, 10, 13, c); gfx_vline(25, 10, 13, c); }
        if (ui_look.audio) gfx_disc(24, 25, 3, RGB(56,112,206));                                   /* chosen by hand */
    } else if (id == DK_START) { if (ui_look.startico % 8 == 0 || ui_look.startico % 8 == 6) gfx_icon_smooth(0, 0, icon_sun_()); else { apps_start_icon(0, 0, 1); dk_half[id] = 1; } }
    else app_icon(id, 0, 0, 1);
}
static void dk_sprite(int id) {                              /* drawn on black and on white: the difference is how see-through it is */
    static const int keys[8] = { 0 }; const void *k = id == DK_SOUND ? (const void *)&keys[(plat_audio_out(-1) == 2) * 2 + !!ui_look.audio] : id == DK_START ? 0 : id == DK_UPD ? (const void *)&keys[7] : apps_icon_pic(id) ? (const void *)apps_icon_pic(id) : (const void *)apps_icon_art(id);
    static u32 dk_sum[NAPPS + 3]; u32 sum = 0; const u16 *pic = id < NAPPS ? apps_icon_pic(id) : 0; if (pic) for (int i = 0; i < 1024; i += 5) sum = sum * 31 + pic[i];      /* a theme may bring another picture */
    if (k && dk_key[id] == k && dk_sum[id] == sum) return; dk_key[id] = k; dk_sum[id] = sum; dk_half[id] = 0; static u16 pad[VW * 40]; u16 *fb = gfx_fb; gfx_fb = pad; gfx_noclip();
    for (int pass = 0; pass < 2; pass++) { for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) pad[y * VW + x] = pass ? C_WHITE : C_BLACK; dk_icon(id); for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) { u16 c = pad[y * VW + x]; int i = y * 32 + x; if (!pass) dk_rgb[id][i] = c; else { int a = 63 - ((c >> 5 & 63) - (dk_rgb[id][i] >> 5 & 63)); dk_al[id][i] = (u8)(a > 60 ? 64 : a < 3 ? 0 : a); } } }
    gfx_fb = fb;
}
static void dk_draw_icon(int id, int x, int y, int sz, int fade) {      /* sz pixels square, bottom at y; and its reflection below */
    dk_sprite(id); if (sz < 4) return; int span = (dk_half[id] ? 16 : 32) * 256, st = span / sz; const u16 *rgb = dk_rgb[id]; const u8 *al = dk_al[id];
    for (int j = -5; j < sz; j++) {
        int v = j < 0 ? -1 - j : j, yy = y - 1 - v; if (j < 0) yy = y + v; if (yy < 0 || yy >= VH) continue; int sy = (sz - 1 - v) * st;      /* v: up from the shelf */
        for (int i = 0; i < sz; i++) {
            int xx = x + i; if (xx < BOT_X0 || xx >= BOT_X0 + BOT_W) continue; int sx = i * st, R = 0, G = 0, B = 0, A = 0;
            for (int q = 0; q < 4; q++) { int k = ((sy + (q >> 1) * st / 2 + st / 4) >> 8) * 32 + ((sx + (q & 1) * st / 2 + st / 4) >> 8); u16 c = rgb[k & 1023]; R += c >> 11; G += c >> 5 & 63; B += c & 31; A += al[k & 1023]; }
            if (!A) continue; if (j < 0) { int f = 4 - v; R = R * f / 14; G = G * f / 14; B = B * f / 14; A = A * f / 14; } else if (fade) { R = R * 3 / 5; G = G * 3 / 5; B = B * 3 / 5; A = A * 3 / 5; }
            u16 *d = &gfx_fb[yy * VW + xx]; int I = 256 - A; R = (R * 64 + (*d >> 11) * I) >> 8; G = (G * 64 + (*d >> 5 & 63) * I) >> 8; B = (B * 64 + (*d & 31) * I) >> 8; *d = (u16)((R > 31 ? 31 : R) << 11 | (G > 63 ? 63 : G) << 5 | (B > 31 ? 31 : B));
        }
    }
}
static void draw_dock(void) {
    static Dock d; dk_layout(&d); gfx_noclip(); int ta = top_app(), hop = 0, H = 10 + dk_size / 16 / 4, y0 = VH - H, base = VH - 5; int mail_has_new(void);
    gfx_blur(d.left - 6, y0, d.right - d.left + 12, H, 3);
    for (int j = 0; j < H; j++) {                            /* the shelf, wider towards you */
        int in_ = (H - 1 - j) * 6 / H, x = d.left - 6 + in_, w = d.right - d.left + 12 - 2 * in_; gfx_tint(x, y0 + j, w, 1, gfx_mix(RGB(250,252,255), RGB(158,166,190), j * 32 / H), j > H - 3 ? 28 : 21);
        gfx_tint(x, y0 + j, 1, 1, C_WHITE, 18); gfx_tint(x + w - 1, y0 + j, 1, 1, C_WHITE, 18); if (!j || j == H - 2) gfx_tint(x, y0 + j, w, 1, C_WHITE, 20);
    }
    if (dk_hop >= 0) { int t = (int)(now - dk_hop_t) % 350; hop = t * (350 - t) * 12 / (175 * 175); }
    int hot = dk_z > 8 ? dk_hit(cur_x, cur_y) : -1;
    for (int i = 0; i < d.n; i++) {
        int id = d.l[i], x = d.x[i] / 16, sz = d.sz[i] / 16;
        if (id == DK_SEP) { for (int j = 2; j < H - 3; j += 3) gfx_tint(x, y0 + j, 2, 2, RGB(60,66,86), 20); continue; }
        dk_draw_icon(id, x, base - (id == dk_hop ? hop : 0), sz, (id < NAPPS && win[id].open && win[id].min) || (id == DK_START && menu_open));
        if (id < NAPPS && win[id].open) { int m = x + sz / 2; gfx_tint(m - 3, VH - 3, 7, 3, RGB(120,220,255), 14); gfx_fill(m - 1, VH - 2, 3, 2, id == ta ? C_WHITE : RGB(170,226,250)); }      /* it's running */
        if (id == APP_INBOX && mail_has_new()) { int r = sz / 6 + 1; gfx_disc(x + sz - r, base - sz + r, r + 1, C_WHITE); gfx_disc(x + sz - r, base - sz + r, r, RGB(214,40,36)); }
        if (i == hot) { const char *n = id == DK_START ? start_label() : id == DK_SOUND ? "Sound" : id == DK_UPD ? "New version" : apps[id]->name; int w = gfx_textw(n) + 12, lx = x + sz / 2 - w / 2, ly = base - sz - 17; if (lx < BOT_X0 + 2) lx = BOT_X0 + 2; if (lx + w > BOT_X0 + BOT_W - 2) lx = BOT_X0 + BOT_W - 2 - w;
            gfx_tint(lx + 1, ly, w - 2, 14, C_BLACK, 20); gfx_tint(lx, ly + 1, 1, 12, C_BLACK, 20); gfx_tint(lx + w - 1, ly + 1, 1, 12, C_BLACK, 20); for (int k = 0; k < 4; k++) gfx_tint(x + sz / 2 - 3 + k, ly + 14 + k, 7 - 2 * k, 1, C_BLACK, 20); gfx_text(lx + 6, ly + 3, n, C_WHITE); }
    }
    if (ui_top_draw && d.right < BOT_X0 + BOT_W - 48) { char t[12] = ""; fmt_time(t); int x = BOT_X0 + BOT_W - gfx_textw(t) - 5; gfx_text(x + 1, VH - 11, t, C_BLACK); gfx_text(x, VH - 12, t, C_WHITE); }      /* the menu bar is hidden: the time, down here */
}
static void draw_taskbar(void) {
    u16 C = C_TEXT;                                          /* what the tray is drawn in */
    int list[NAPPS], n = task_list(list), w = task_w(n), ta = top_app(), sw = start_w();
    int tx = BOT_X0 + BOT_W - TRAY_W - 2;
    if (g_style == 1) { draw_dock(); return; }
    if (g_style == 2) {                               /* a strip of glass, and a round, glowing Start button */
        gfx_clip(BOT_X0, TB_Y, BOT_W, TB_H); gfx_blur(BOT_X0, TB_Y, BOT_W, TB_H, 4); gfx_tint(BOT_X0, TB_Y, BOT_W, TB_H, gfx_mix(tcol1, C_BLACK, 12), 17);
        gfx_tint(BOT_X0, TB_Y, BOT_W, 8, C_WHITE, 5); gfx_hline(BOT_X0, TB_Y, BOT_W, RGB(20,30,46)); gfx_tint(BOT_X0, TB_Y + 1, BOT_W, 1, C_WHITE, 14);
        for (int d = 0; d < 9; d++) gfx_disc(BOT_X0 + 13, TB_Y + 9 + (d > 4), 9 - d, d == 0 ? RGB(14,26,46) : gfx_mix(gfx_mix(tcol1, C_BLACK, 8), menu_open ? C_WHITE : tcol2, 6 + d * (menu_open ? 2 : 3)));
        gfx_tint(BOT_X0 + 7, TB_Y + 3, 13, 5, C_WHITE, 11);
        if (!apps_start_icon(BOT_X0 + 5, TB_Y + 1, 1)) gfx_icon(BOT_X0 + 5, TB_Y + 1, icon_sun_());
        gfx_noclip(); C = C_WHITE;
        for (int i = 0; i < n; i++) {
            int a = list[i], bx = BOT_X0 + sw + 6 + i * w, on = a == ta;
            gfx_tint(bx + 1, TB_Y + 2, w - 4, TB_H - 3, C_WHITE, on ? 15 : 6); gfx_tint(bx + 1, TB_Y + 2, w - 4, 7, C_WHITE, on ? 10 : 5);
            gfx_rect(bx, TB_Y + 1, w - 2, TB_H - 1, RGB(24,34,52)); if (on) gfx_tint(bx + 1, TB_Y + TB_H - 4, w - 4, 3, RGB(150,230,255), 16);
            gfx_clip(bx + 2, TB_Y + 1, w - 6, TB_H - 1); app_icon(a, bx + 2, TB_Y + 1, 0);
            gfx_text(bx + 21, TB_Y + 6, apps[a]->name, RGB(16,24,40)); gfx_text(bx + 20, TB_Y + 5, apps[a]->name, C_WHITE); gfx_noclip();
        }
    } else {
    gfx_fill(BOT_X0, TB_Y, BOT_W, TB_H, C_FACE);
    gfx_hline(BOT_X0, TB_Y, BOT_W, C_LIGHT);
    int ic = apps_start_icon(BOT_X0 + 4 + menu_open, TB_Y + 1 + menu_open, 0);
    gfx_button(BOT_X0 + 2, TB_Y + 2, sw, TB_H - 4, menu_open, 0);
    gfx_clip(BOT_X0 + 4, TB_Y + 2, sw - 4, TB_H - 4);
    apps_start_icon(BOT_X0 + 4 + menu_open, TB_Y + 1 + menu_open, 1);
    { const char *l = start_label(); int tw = gfx_textw(l), lx = ic ? BOT_X0 + 22 : BOT_X0 + 2 + (sw - tw) / 2; gfx_text(lx + menu_open, TB_Y + 5 + menu_open, l, C_TEXT); }
    gfx_noclip();
    for (int i = 0; i < n; i++) {
        int a = list[i], bx = BOT_X0 + sw + 6 + i * w, on = a == ta;
        gfx_button(bx, TB_Y + 2, w - 2, TB_H - 4, on, 0);
        if (on) for (int yy = TB_Y + 4; yy < TB_Y + TB_H - 4; yy++) for (int xx = bx + 2 + (yy & 1); xx < bx + w - 4; xx += 2) gfx_pixel(xx, yy, C_LIGHT);
        gfx_clip(bx + 2, TB_Y + 2, w - 6, TB_H - 4);
        gfx_text(bx + 4 + on, TB_Y + 5 + on, apps[a]->name, C_TEXT);
        gfx_noclip();
    }
    gfx_fill(tx, TB_Y + 2, TRAY_W, TB_H - 4, C_FACE);
    gfx_bevel(tx, TB_Y + 2, TRAY_W, TB_H - 4, 1);
    }
    /* tray */
    if (TRAY_UPD) {                                  /* a newer Halcyon: the sun with an arrow down (tap it) */
        int ux = tx + 9, uy = TB_Y + 9; gfx_disc(ux, uy, 5, RGB(240, 150, 50)); gfx_vline(ux, uy - 3, 6, C_WHITE); gfx_vline(ux + 1, uy - 3, 6, C_WHITE);
        gfx_hline(ux - 2, uy + 1, 6, C_WHITE); gfx_hline(ux - 1, uy + 2, 4, C_WHITE); tx += TRAY_UPD;
    }
    {   /* sound: a speaker, or headphones; a dot when the choice is fixed (not automatic) */
        int sx = tx + 3, sy = TB_Y + 5; u16 c = C;
        if (plat_audio_out(-1) == 2) {
            gfx_hline(sx + 2, sy, 6, c); gfx_pixel(sx + 1, sy + 1, c); gfx_pixel(sx + 8, sy + 1, c);
            gfx_vline(sx, sy + 2, 4, c); gfx_vline(sx + 9, sy + 2, 4, c);
            gfx_fill(sx - 1, sy + 5, 3, 5, c); gfx_fill(sx + 8, sy + 5, 3, 5, c);
        } else {
            gfx_fill(sx, sy + 3, 3, 4, c); gfx_line(sx + 3, sy + 3, sx + 6, sy, c); gfx_line(sx + 3, sy + 6, sx + 6, sy + 9, c); gfx_vline(sx + 6, sy, 10, c);
            gfx_vline(sx + 8, sy + 3, 4, c); gfx_vline(sx + 10, sy + 1, 8, c);
        }
        if (ui_look.audio) gfx_fill(sx + 10, sy + 8, 2, 2, RGB(60, 110, 200));
    }
    tx += 15;
    { int mail_has_new(void);
      if (mail_has_new()) {                          /* new mail: an envelope in Wi-Fi's place (tap it to read) */
          int ex = tx + 3, ey = TB_Y + 5; gfx_fill(ex, ey, 13, 9, C_WHITE); gfx_rect(ex, ey, 13, 9, RGB(20, 60, 160));
          gfx_line(ex, ey, ex + 6, ey + 5, RGB(20, 60, 160)); gfx_line(ex + 12, ey, ex + 6, ey + 5, RGB(20, 60, 160));
      } else
      for (int b = 0; b < 3; b++)                     /* Wi-Fi: blue bars when online, grey when not */
          gfx_fill(tx + 4 + b * 4, TB_Y + 12 - b * 3, 3, 2 + b * 3, net_cfg.up ? (g_style == 2 ? RGB(150,220,255) : RGB(60, 110, 200)) : C_SHADOW); }
    tx += 14;
    int bat = plat_battery();
    gfx_rect(tx + 4, TB_Y + 6, 12, 7, C); gfx_vline(tx + 16, TB_Y + 8, 3, C);
    if (bat >= 0) gfx_fill(tx + 5, TB_Y + 7, (bat * 10 + 50) / 100, 5, bat < 20 ? RGB(200, 50, 40) : RGB(70, 160, 80));
    char t[12] = ""; fmt_time(t);
    gfx_text(tx + 22, TB_Y + 5, t, C);
}
/* A short message in a balloon above the tray (e.g. joining Wi-Fi at start-up). */
static char note_text[92]; static int note_ok; static u32 note_until;
/* HOME: hide every window on both screens (the desktop shows); pressed again, they come back */
static u8 home_hid[NAPPS]; static int home_on;
void ui_home(void) {
    menu_open = 0; dlg_open = 0; if (kb_open) kb_finish(0);
    int any = 0; for (int a = 0; a < NAPPS; a++) if (win[a].open && !win[a].min) any = 1;
    if (any) {
        for (int a = 0; a < NAPPS; a++) { home_hid[a] = win[a].open && !win[a].min; if (home_hid[a]) win[a].min = 1; }
        home_on = 1; sound_play(SND_MINIMIZE);
    } else if (home_on) {
        for (int a = NAPPS - 1; a >= 0; a--) if (home_hid[a] && win[a].open) { win[a].min = 0; }
        home_on = 0; sound_play(SND_OPEN);
    }
    ui_full = 0; dirty = 1;
}
const char *ui_front_name(void) { int a = top_app(); return a >= 0 ? apps[a]->name : ""; }
/* after the blue error screen: close the program in front and tidy up */
void ui_recover(void) {
    gfx_noclip();
    menu_open = 0; dlg_open = 0; kb_open = 0; capture = -1; drag_win = -1; size_win = -1; press_btn = -1; preview = -1;
    ui_full = 0; { extern int ui_live_redraw; ui_live_redraw = 0; }
    int a = top_app();
    if (a >= 0) {
        char m[64] = ""; cat_(m, apps[a]->name); cat_(m, " was closed after an error");
        close_win(a); ui_notify(m, 0, 8000);
    } else ui_notify("Halcyon carried on after an error", 0, 6000);
    dirty = 1;
}
void ui_notify(const char *m, int ok, u32 ms) {
    int k = 0; while (m[k] && k < 91) { note_text[k] = m[k]; k++; } note_text[k] = 0;
    note_ok = ok; note_until = now + ms; dirty = 1;
}
static void draw_note(void) {
    if (!note_text[0]) return;
    if ((s32)(now - note_until) > 0) { note_text[0] = 0; dirty = 1; return; }
    char a[92], *b = a; int k = 0; for (; note_text[k]; k++) a[k] = note_text[k]; a[k] = 0;
    if (gfx_textw(a) > BOT_W - 36) { int cut = 46; while (cut > 20 && a[cut] != ' ') cut--; if (cut > 20) { a[cut] = 0; b = a + cut + 1; } }      /* a long one: two lines */
    int two = b != a, h = two ? 31 : 20, wa = gfx_textw(a), wb = gfx_textw(b), w = (wa > wb ? wa : wb) + 26; if (w > BOT_W - 8) w = BOT_W - 8;
    int x = BOT_X0 + BOT_W - w - 4, y = TB_Y - 24 - (g_style == 1 && dk_size > (DK_SMALL + 2) * 16 ? 20 : 0);
    gfx_fill(x, y - (h - 20), w, h, RGB(255, 253, 225)); gfx_rect(x, y - (h - 20), w, h, C_TEXT);
    for (int i = 0; i < 5; i++) gfx_hline(x + w - 30 + i, y + 20 + i, 9 - 2 * i, i ? RGB(255, 253, 225) : C_TEXT);
    gfx_line(x + w - 30, y + 20, x + w - 26, y + 24, C_TEXT); gfx_line(x + w - 22, y + 20, x + w - 26, y + 24, C_TEXT);
    gfx_icon(x + 3, y + 2 - (h - 20) / 2, icon_network); u16 c = note_ok ? C_TEXT : RGB(170, 40, 30);
    if (two) gfx_text(x + 22, y - 5, a, c); gfx_text(x + 22, y + 6, b, c);
}
static void draw_menu(void) {
    int y0 = menu_y(), h = menu_h();
    panel(BOT_X0, y0, MENU_W, h);
    if (g_style == 1) gfx_hgrad(BOT_X0 + 1, y0 + 1, 20, h - 2, RGB(150,152,160), RGB(196,198,204)); else gfx_vgrad(BOT_X0 + 3, y0 + 3, 18, h - 6, tcol2, tcol1);
    /* vertical wordmark, drawn letter by letter */
    const char *wm = "HALCYON";
    for (int i = 0; i < 7; i++) { char s[2] = { wm[i], 0 }; gfx_text(BOT_X0 + 9, y0 + h - 4 - (7 - i) * 10, s, C_WHITE); }
    int my = y0 + 3;
    for (int i = 0; i < NMENU; i++) {
        int it = menu_items[i];
        if (it < 0) { gfx_hline(BOT_X0 + 24, my + 2, MENU_W - 28, C_SHADOW); gfx_hline(BOT_X0 + 24, my + 3, MENU_W - 28, C_LIGHT); my += 6; continue; }
        int hot = menu_hot == i;
        u16 hc = hot ? hot_bar(BOT_X0 + 22, my, MENU_W - 25, ITEM_H) : C_TEXT;
        if (it >= 200 && sub_open >= 0 && sub_up(sub_open) == it - 200 && !hot) gfx_fill(BOT_X0 + 22, my, MENU_W - 25, ITEM_H, C_LIGHT);
        const char *label = it == 100 ? "Power..." : it >= 200 ? folder_name[it - 200] : apps[it]->name;
        if (it == 100) gfx_icon(BOT_X0 + 25, my + 1, icon_power); else if (it >= 200) gfx_icon(BOT_X0 + 25, my + 1, icon_folder); else app_icon(it, BOT_X0 + 25, my + 1, 0);
        gfx_text(BOT_X0 + 46, my + 5, label, hc);
        if (it >= 200) for (int k = 0; k < 4; k++) gfx_vline(BOT_X0 + MENU_W - 12 + k, my + 5 + k, 8 - 2 * k, hc);   /* the arrow */
        else if (it < NAPPS && desk_has(it)) gfx_fill(BOT_X0 + MENU_W - 10, my + 8, 3, 3, hot ? hc : C_SHADOW);                 /* on the desktop */
        my += ITEM_H;
    }
    if (sub_open >= 0) {                          /* the folder's programs */
        int sx, sy, sw, sh; sub_rect(&sx, &sy, &sw, &sh);
        panel(sx, sy, sw, sh);
        for (int i = 0; i < sub_n(sub_open); i++) {
            int a = sub_item(sub_open, i), yy = sy + 3 + i * ITEM_H, h2 = sub_hot == i;
            u16 hc = h2 ? hot_bar(sx + 3, yy, sw - 6, ITEM_H) : C_TEXT;
            if (a >= GO_SUB && a < APP_GOT) {            /* into the folder, or back out of it */
                int in_ = a > GO_SUB; gfx_icon(sx + 6, yy + 1, icon_folder); gfx_text(sx + 26, yy + 5, in_ ? folder_name[a - GO_SUB] : "Back", hc); for (int k = 0; k < 4; k++) gfx_vline(sx + sw - 9 + (in_ ? k : 3 - k), yy + 5 + k, 8 - 2 * k, hc); continue;
            }
            if (a >= APP_GOT) store_menu_icon(a - APP_GOT, sx + 6, yy + 1); else app_icon(a, sx + 6, yy + 1, 0);
            gfx_clip(sx, yy, sw - 4, ITEM_H); gfx_text(sx + 26, yy + 5, a >= APP_GOT ? store_menu_name(a - APP_GOT) : apps[a]->name, hc); gfx_noclip();
            if (a < NAPPS && desk_has(a)) gfx_fill(sx + sw - 9, yy + 8, 3, 3, h2 ? hc : C_SHADOW);
        }
    }
    if (menu_pick || menu_hot_app() >= 0) {      /* a hint above the menu */
        const char *t = menu_pick ? "Tap a program: on / off the desktop (SELECT: done)" : desk_has(menu_hot_app()) ? "SELECT: take it off the desktop" : "SELECT: put it on the desktop";
        int tw = gfx_textw(t) + 8; gfx_fill(BOT_X0, y0 - 13, tw, 12, RGB(255, 255, 225)); gfx_rect(BOT_X0, y0 - 13, tw, 12, C_TEXT); gfx_text(BOT_X0 + 4, y0 - 11, t, C_TEXT);
    }
}
static void draw_dialog(void) {
    /* dim the bottom screen: with a checker, or softly */
    if (g_style) gfx_tint(BOT_X0, BOT_Y0, BOT_W, VH - BOT_Y0, C_BLACK, 13); else
    for (int y = BOT_Y0; y < VH; y++) for (int x = BOT_X0 + (y & 1); x < BOT_X0 + BOT_W; x += 2) gfx_fb[y * VW + x] = C_BLACK;
    frame(DLG_X, DLG_Y, DLG_W, DLG_H, 1, 1); title_text(DLG_X, DLG_Y, DLG_W, "Power", 1, -1);
    gfx_icon(DLG_X + 10, DLG_Y + 22, icon_power);
    gfx_text(DLG_X + 32, DLG_Y + 26, "What should Halcyon do?", C_TEXT);
    #ifdef HALCYON_APP
    const char *l[3] = { "Exit", 0, "Cancel" };
#else
    const char *l[3] = { "Power off", "Restart", "Cancel" };
#endif
    for (int i = 0; i < 3; i++) if (l[i]) gfx_button(DLG_X + 10 + i * 62, DLG_Y + DLG_H - 26, 56, 18, dlg_hot == i, l[i]);
}

/* Only the top screen's program picture changed (a video): draw just that, when nothing else
 * covers it. 0 = can't (a window, menu or dialog is on the top screen): draw everything. */
int ui_render_top(void) {
    if (shutting || ui_full || !ui_top_draw || ui_top_draw != ui_top_plain || menu_open || dlg_open || kb_open) return 0;
    for (int i = 0; i < nz; i++) { int a = zorder[i]; if (!win[a].min && win[a].y < BOT_Y0) return 0; }
    gfx_noclip(); ui_top_draw();
    if (cur_y < BOT_Y0) draw_cursor();
    return 1;
}
/* ---- 3D: the 3D slider sets the depth; the wallpaper goes behind the screen, top-screen
 * windows come a little in front. The right eye's picture is a second render. ---- */
int ui_3d_test;
static int depth3d, eye;                          /* eye: +1 left, -1 right, 0 flat */
static u16 right_buf[VW * VH];
static void depth_update(void) {
    PlatExtra e; plat_extra(&e);
    int d = e.slider3d < 24 ? 0 : (e.slider3d - 24) * 10 / 231 + 1;
    /* A New 3DS drives its 3D barrier through an undocumented chip (the head-tracking IO expander),
     * so the barrier stays off and a 3D picture only looks doubled: stay flat unless asked. */
    { static int n3ds = -1; if (n3ds < 0) { const char *m = plat_model(); n3ds = m[0] == 'N' && m[1] == 'e' && m[2] == 'w' && !ini_int("new3ds_3d", 0); } if (n3ds) d = 0; }
    if (d != depth3d) { depth3d = d; dirty = 1; }
}
/* the sideways shift for something at depth z (-100 behind .. +100 in front of the screen) */
static int z_dx(int z) { return eye * z * depth3d * 7 / 1000; }
int ui_depth3d(void) { return depth3d; }
void ui_render(void);
const u16 *ui_render_right(void) {
    if (!depth3d || shutting || ui_full) return 0;
    u16 *keep = gfx_fb; gfx_fb = right_buf; eye = -1;
    ui_render();
    gfx_fb = keep; eye = 0;
    return right_buf;
}
static void eye_left(void) { if (gfx_fb != right_buf) eye = depth3d ? 1 : 0; }
void ui_render(void) {
    eye_left();
    if (shutting) { draw_shutdown(shut_pic, shut_reboot); return; }
    if (saver_on()) { saver_draw(); return; }
    if (preview >= 0) {
        if (preview) draw_shutdown(preview_pic, 0);
        else { ui_draw_boot(100); if (preview_pic) top_pic(preview_pic); }
        gfx_textc(BOT_X0, BOT_Y0 + 200, BOT_W, "(a preview - tap to go back)", RGB(150, 150, 180));
        return;
    }
    if (ui_full) {                                 /* full screen: the program draws everything */
        gfx_noclip(); if (ui_full->draw) ui_full->draw();
        if (kb_open) draw_keyboard();
        if (!was_touch) draw_cursor();
        return;
    }
    u32 *d = (u32 *)gfx_fb, *s = (u32 *)wallpaper;
    if (!eye) for (int i = 0; i < VW * VH / 2; i++) d[i] = s[i];
    else {                                          /* 3D: each wallpaper pixel shifted by its depth */
        static s8 sh[256]; for (int z = -128; z < 128; z++) sh[z + 128] = (s8)z_dx(z);
        for (int y = 0; y < BOT_Y0; y++) {
            const u16 *sr = wallpaper + y * VW; const s8 *zr = wall_z + y * 400; u16 *dr = gfx_fb + y * VW;
            for (int x = 0; x < VW; x++) { int sx = x - sh[zr[x] + 128]; dr[x] = sr[sx < 0 ? 0 : sx >= VW ? VW - 1 : sx]; }
        }
        for (int i = BOT_Y0 * VW / 2; i < VW * VH / 2; i++) d[i] = s[i];
    }
    gfx_noclip();
    icon_dx = z_dx(60); draw_desktop_icons(); icon_dx = 0;          /* 3D: icons float in front */
    if (ui_top_draw) ui_top_draw();
    /* status line on the top screen (not over a video) */
    char line[48] = "Halcyon  |  "; cat_(line, ui_user);
    if (g_style == 1 && !ui_top_draw) {                 /* a menu bar: the program in front, you, and the time */
        int f = top_app(); const char *fn = f >= 0 ? apps[f]->name : "Desktop"; gfx_blur(0, 0, VW, 12, 3); gfx_tint(0, 0, VW, 12, C_WHITE, 24); gfx_tint(0, 12, VW, 1, C_BLACK, 12);
        gfx_disc(9, 6, 4, RGB(240,150,50)); gfx_text(20, 2, fn, RGB(20,20,24)); gfx_text(21, 2, fn, RGB(20,20,24));
        char r_[48] = ""; fmt_time(r_); cat_(r_, "   "); cat_(r_, ui_user); int x = VW - gfx_textw(r_) - 6, bat = plat_battery(); u16 k = RGB(20,20,24); gfx_text(x, 2, r_, k);
        x -= 26; gfx_rect(x, 2, 15, 8, k); gfx_vline(x + 15, 4, 4, k); if (bat >= 0) gfx_fill(x + 2, 4, (bat * 11 + 50) / 100, 4, bat < 20 ? RGB(200,50,40) : RGB(40,130,60));
        x -= 20; for (int b = 0; b < 3; b++) gfx_fill(x + b * 4, 7 - b * 2, 3, 3 + b * 2, net_cfg.up ? RGB(30,80,180) : RGB(150,152,160));
    } else if (!ui_top_draw || ui_top_draw != ui_top_plain) gfx_text(VW - gfx_textw(line) - 6 + z_dx(50), 4, line, RGB(230, 220, 240));
    int ta = top_app();
    for (int i = 0; i < nz; i++) { int a = zorder[i]; if (win[a].min) continue;
        int pop = eye && win[a].y + win_h(a) <= BOT_Y0 ? z_dx(35) : 0;   /* 3D: windows wholly on the top screen stand out */
        win[a].x += pop;
        draw_window(a, a == ta);
        win[a].x -= pop; }
    draw_taskbar();
    draw_note();
    if (menu_open) draw_menu();
    if (dlg_open) draw_dialog();
    if (kb_open) draw_keyboard();
    cur_dx = z_dx(70); draw_cursor(); cur_dx = 0;
    if (ui_3d_test) {                               /* System > Controls > 3D test: a different word for each eye */
        const char *w = eye < 0 ? "RIGHT EYE" : depth3d ? "LEFT EYE" : "3D is off (raise the 3D slider)";
        gfx_fill(60, 90, 280, 50, eye < 0 ? RGB(30, 60, 200) : RGB(200, 40, 30));
        gfx_text2x(200 - gfx_textw(w), 106, w, C_WHITE);
    }
}
