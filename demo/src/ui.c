/* Halcyon desktop shell: window manager, taskbar, launcher menu. */
#include "ui.h"
#include "hsys.h"
#include "sound.h"

#define TB_H   18
#define TB_Y   (VH - TB_H)
#define TITLE_H 13
#define MENU_W 132
#define ITEM_H 18

typedef struct { int open, min, x, y; char title[28]; } Win;
static Win win[NAPPS];
static int zorder[NAPPS], nz;            /* zorder[nz-1] = topmost */
static int cur_x = 200, cur_y = 300, accel;
static u32 prev;
static int dirty = 1;
static int menu_open, menu_hot = -1;
static int dlg_open, dlg_hot = -1;       /* power dialog */
static void request_power(int reboot);
static int drag_win = -1, drag_dx, drag_dy, capture = -1;
static int press_btn = -1;               /* chrome button pressed: app*4+kind */
static int sel_icon = -1;
static u32 last_click_ms, now, boot_ms, last_sec = 0xffffffff;
static int last_click_x, last_click_y;
static u16 *wallpaper;
static int speed_mul = 2;
static u16 tcol1 = C_TITLE1, tcol2 = C_TITLE2;
static RtcTime rtc;
int ui_clock24 = 1;
char ui_user[24] = "Guest";

extern u16 wallpaper_buf[VW * VH];

void ui_dirty(void) { dirty = 1; }
void ui_warp(int x, int y) { cur_x = x; cur_y = y; dirty = 1; }
u32 ui_uptime_s(void) { return (now - boot_ms) / 1000; }

static int win_w(int a) { return apps[a]->cw + 6; }
static int win_h(int a) { return apps[a]->ch + 6 + TITLE_H + 1; }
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
}

/* ---- wallpaper: calm horizon at dusk (original artwork, procedural) ---- */
static void build_wallpaper(void) {
    u16 *save = gfx_fb; gfx_fb = wallpaper; gfx_noclip();
    char b[16]; const char *style = ini_get("wallpaper", "horizon", b, sizeof b);
    if (style[0] == 'p') { gfx_fill(0, 0, VW, VH, C_DESK1); }
    else if (style[0] == 'g') {
        gfx_fill(0, 0, VW, VH, C_DESK1);
        for (int y = 0; y < VH; y += 16) gfx_hline(0, y, VW, C_DESK2);
        for (int x = 0; x < VW; x += 16) gfx_vline(x, 0, VH, C_DESK2);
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

static void apply_settings(void) {
    char b[24];
    ui_clock24 = ini_int("clock24", 1);
    speed_mul = ini_int("cursor_speed", 2); if (speed_mul < 1) speed_mul = 1; if (speed_mul > 4) speed_mul = 4;
    const char *u = ini_get("user", "Guest", b, sizeof b);
    int i = 0; while (u[i] && i < 23) { ui_user[i] = u[i]; i++; } ui_user[i] = 0;
    const char *acc = ini_get("accent", "ember", b, sizeof b);
    if (acc[0] == 'j') { tcol1 = RGB(30, 110, 90); tcol2 = RGB(90, 190, 140); }
    else if (acc[0] == 'p') { tcol1 = RGB(96, 48, 120); tcol2 = RGB(176, 110, 190); }
    else if (acc[0] == 's') { tcol1 = RGB(40, 70, 140); tcol2 = RGB(110, 160, 220); }
}

void ui_init(void) {
    wallpaper = wallpaper_buf;
    hsys_mount();
    apply_settings();
    build_wallpaper();
    sound_init();
    sound_play(SND_STARTUP);
    boot_ms = plat_ms();
    char b[8];
    if (ini_get("autostart", "", b, sizeof b)[0] == 'r') ui_open(APP_READER, hsys_find("WELCOME.TXT"));
}

/* ---------------- geometry helpers ---------------- */
static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void close_btn(int a, int *x, int *y) { *x = win[a].x + win_w(a) - 3 - 13; *y = win[a].y + 5; }
static void min_btn(int a, int *x, int *y) { *x = win[a].x + win_w(a) - 3 - 26; *y = win[a].y + 5; }

static const int menu_items[] = { APP_SYSTEM, APP_FILES, APP_READER, APP_ABACUS, APP_SKETCH, APP_SWEEPER, APP_CLOCK, -1, 100 };
#define NMENU 9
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
/* task buttons */
static int task_list(int *list) { int n = 0; for (int a = 0; a < NAPPS; a++) if (win[a].open) list[n++] = a; return n; }
static int task_w(int n) { int avail = BOT_W - 58 - 62 - 4; int w = n ? avail / n : 0; return w > 64 ? 64 : w; }

#define DLG_W 200
#define DLG_H 74
#define DLG_X (BOT_X0 + (BOT_W - DLG_W) / 2)
#define DLG_Y (BOT_Y0 + 60)
static int dlg_hit(int x, int y) {
    for (int i = 0; i < 3; i += 2) if (in(x, y, DLG_X + 10 + i * 62, DLG_Y + DLG_H - 26, 56, 18)) return i;
    return -1;
}

/* ---------------- input handling ---------------- */
static void press(int x, int y, int btn) {
    int dbl = btn == 0 && now - last_click_ms < 450 && (x - last_click_x) * (x - last_click_x) + (y - last_click_y) * (y - last_click_y) < 36;
    if (btn == 0) { last_click_ms = dbl ? 0 : now; last_click_x = x; last_click_y = y; }
    dirty = 1;
    if (dlg_open) { if (btn == 0) dlg_hot = dlg_hit(x, y); return; }
    if (menu_open) {
        int h = menu_hit(x, y);
        if (h >= 0 && btn == 0) {
            menu_open = 0;
            if (menu_items[h] == 100) { dlg_open = 1; dlg_hot = -1; sound_play(SND_DING); }
            else ui_open(menu_items[h], -1);
            return;
        }
        if (h == -1) return;
        menu_open = 0;
        if (in(x, y, BOT_X0 + 2, TB_Y + 2, 54, TB_H - 4)) return;   /* toggles closed */
    }
    /* taskbar */
    if (y >= TB_Y) {
        if (btn != 0) return;
        if (in(x, y, BOT_X0 + 2, TB_Y + 2, 54, TB_H - 4)) { menu_open = 1; menu_hot = -1; sound_play(SND_CLICK); return; }
        int list[NAPPS], n = task_list(list), w = task_w(n);
        for (int i = 0; i < n; i++)
            if (in(x, y, BOT_X0 + 60 + i * w, TB_Y + 2, w - 2, TB_H - 4)) {
                int a = list[i];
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
        int bx, by;
        close_btn(a, &bx, &by); if (btn == 0 && in(x, y, bx, by, 11, 9)) { press_btn = a * 4 + 1; return; }
        min_btn(a, &bx, &by);   if (btn == 0 && in(x, y, bx, by, 11, 9)) { press_btn = a * 4 + 2; return; }
        if (btn == 0 && in(x, y, win[a].x + 3, win[a].y + 3, win_w(a) - 6, TITLE_H)) {
            if (dbl) return;
            drag_win = a; drag_dx = x - win[a].x; drag_dy = y - win[a].y; return;
        }
        int cx = win[a].x + 3, cy = win[a].y + 3 + TITLE_H + 1;
        if (in(x, y, cx, cy, apps[a]->cw, apps[a]->ch)) {
            if (apps[a]->press) apps[a]->press(x - cx, y - cy, btn, dbl);
            if (btn == 0) capture = a;
        }
        return;
    }
    /* desktop icons (top screen) */
    sel_icon = -1;
    for (int a = 0; a < NAPPS; a++) {
        int ix = 6 + (a / 5) * 56, iy = 6 + (a % 5) * 46;
        if (in(x, y, ix, iy, 52, 44)) { sel_icon = a; if (dbl && btn == 0) ui_open(a, -1); return; }
    }
}

static void release(int x, int y) {
    if (dlg_open && dlg_hot >= 0) {
        int h = dlg_hit(x, y);
        if (h == dlg_hot) { if (h == 0) request_power(0); if (h != 1) dlg_open = 0; }
        dlg_hot = -1; dirty = 1;
    }
    if (press_btn >= 0) {
        int a = press_btn / 4, k = press_btn % 4, bx, by;
        if (k == 1) { close_btn(a, &bx, &by); if (in(x, y, bx, by, 11, 9)) close_win(a); }
        else { min_btn(a, &bx, &by); if (in(x, y, bx, by, 11, 9)) { win[a].min = 1; sound_play(SND_MINIMIZE); } }
        press_btn = -1; dirty = 1;
    }
    if (capture >= 0 && apps[capture]->release) { apps[capture]->release(); dirty = 1; }
    drag_win = -1; capture = -1;
}

static int shutting;            /* 0, or ms timestamp when power-off was requested */
static int shut_reboot;
static int cpad_fx, cpad_fy;    /* sub-pixel accumulators, 1/256 px */
static int was_touch;

static void request_power(int reboot) {
    shutting = (int)(now | 1); shut_reboot = reboot; menu_open = 0; dlg_open = 0;
    sound_play(SND_SHUTDOWN);
}

static void move_cursor(int nx, int ny, u32 held) {
    if (ny < 0) ny = 0; if (ny > VH - 1) ny = VH - 1;
    if (ny >= BOT_Y0) { if (nx < BOT_X0) nx = BOT_X0; if (nx > BOT_X0 + BOT_W - 1) nx = BOT_X0 + BOT_W - 1; }
    else { if (nx < 0) nx = 0; if (nx > VW - 1) nx = VW - 1; }
    if (nx == cur_x && ny == cur_y) return;
    cur_x = nx; cur_y = ny; dirty = 1;
    if (held & BTN_A) {
        if (drag_win >= 0) {
            int a = drag_win, wx = cur_x - drag_dx, wy = cur_y - drag_dy;
            if (wy < 0) wy = 0; if (wy > TB_Y - 16) wy = TB_Y - 16;
            if (wx < -win_w(a) + 40) wx = -win_w(a) + 40; if (wx > VW - 40) wx = VW - 40;
            win[a].x = wx; win[a].y = wy;
        } else if (capture >= 0 && apps[capture]->drag) {
            int a = capture;
            apps[a]->drag(cur_x - win[a].x - 3, cur_y - win[a].y - 4 - TITLE_H);
        }
    }
    if (menu_open) menu_hot = menu_hit(cur_x, cur_y);
}

int ui_step(const Input *inp, u32 now_ms) {
    now = now_ms;
    if (shutting) {                          /* let the shutdown sound play, then power off */
        if (now - (u32)shutting > 2100) { plat_power(shut_reboot); shutting = (int)(now | 1); }
        return 0;
    }
    u32 held = inp->held;
    if (inp->touch) held |= BTN_A;           /* the stylus is the primary button */
    u32 down = held & ~prev, up = prev & ~held;

    /* touch: the pointer jumps to the stylus before any press is processed */
    if (inp->touch) {
        int tx = BOT_X0 + inp->tx, ty = BOT_Y0 + inp->ty;
        if (!was_touch) { cur_x = tx; cur_y = ty; dirty = 1; if (menu_open) menu_hot = menu_hit(cur_x, cur_y); }
        else move_cursor(tx, ty, held);
    }
    was_touch = inp->touch;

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

    if (down & BTN_A) press(cur_x, cur_y, 0);
    if (down & BTN_B) press(cur_x, cur_y, 1);
    if (up & BTN_A) release(cur_x, cur_y);
    if (down & BTN_START) { menu_open = !menu_open; menu_hot = -1; dirty = 1; if (menu_open) sound_play(SND_CLICK); }
    if (down & BTN_SELECT && nz) { int a = zorder[0]; raise(a); dirty = 1; }
    if (down & BTN_X) { int a = top_app(); if (a >= 0) close_win(a); }
    if (down & BTN_Y) { int a = top_app(); if (a >= 0) { win[a].min = 1; dirty = 1; sound_play(SND_MINIMIZE); } }
    prev = held;

    u32 sec = now / 1000;
    if (sec != last_sec) {
        last_sec = sec; plat_rtc(&rtc); dirty = 1;
        for (int a = 0; a < NAPPS; a++) if (win[a].open && apps[a]->tick) apps[a]->tick();
    }
    int d = dirty; dirty = 0; return d;
}

/* ---------------- rendering ---------------- */
static const char *const cursor_art[] = {
    "k..........", "kk.........", "kwk........", "kwwk.......", "kwwwk......", "kwwwwk.....",
    "kwwwwwk....", "kwwwwwwk...", "kwwwwwwwk..", "kwwwwwwwwk.", "kwwwwwkkkkk", "kwwkwwk....",
    "kwk.kwwk...", "kk..kwwk...", "k....kwwk..", ".....kkk...",
};
static void draw_cursor(void) {
    for (int j = 0; j < 16; j++) for (int i = 0; i < 11; i++) {
        char c = cursor_art[j][i];
        if (c == 'k') gfx_pixel(cur_x + i, cur_y + j, C_BLACK);
        else if (c == 'w') gfx_pixel(cur_x + i, cur_y + j, C_WHITE);
    }
}
static void icon2x(int x, int y, const char *const *art) {
    /* 2x scale through a temp clip-aware pixel loop */
    extern void gfx_icon_scaled(int, int, const char *const *, int);
    gfx_icon_scaled(x, y, art, 2);
}
static void draw_desktop_icons(void) {
    for (int a = 0; a < NAPPS; a++) {
        int ix = 6 + (a / 5) * 56, iy = 6 + (a % 5) * 46;
        icon2x(ix + 10, iy, apps[a]->icon);
        const char *n = apps[a]->name; int tw = gfx_textw(n);
        int tx = ix + 26 - tw / 2;
        if (sel_icon == a) { gfx_fill(tx - 2, iy + 34, tw + 4, 10, tcol1); gfx_text(tx, iy + 35, n, C_WHITE); }
        else { gfx_text(tx + 1, iy + 36, n, C_BLACK); gfx_text(tx, iy + 35, n, C_WHITE); }
    }
}
static void draw_window(int a, int active) {
    int x = win[a].x, y = win[a].y, w = win_w(a), h = win_h(a), bx, by;
    gfx_fill(x, y, w, h, C_FACE);
    gfx_bevel(x, y, w, h, 0);
    if (active) gfx_hgrad(x + 3, y + 3, w - 6, TITLE_H, tcol1, tcol2);
    else gfx_hgrad(x + 3, y + 3, w - 6, TITLE_H, C_ITITLE1, C_ITITLE2);
    gfx_clip(x + 3, y + 3, w - 34, TITLE_H);
    gfx_icon(x + 4, y + 1, apps[a]->icon);
    gfx_text(x + 22, y + 6, win[a].title, active ? C_WHITE : C_FACE);
    gfx_noclip();
    close_btn(a, &bx, &by);
    gfx_button(bx, by, 11, 9, press_btn == a * 4 + 1, 0);
    gfx_line(bx + 3, by + 2, bx + 7, by + 6, C_TEXT); gfx_line(bx + 7, by + 2, bx + 3, by + 6, C_TEXT);
    min_btn(a, &bx, &by);
    gfx_button(bx, by, 11, 9, press_btn == a * 4 + 2, 0);
    gfx_hline(bx + 3, by + 6, 5, C_TEXT);
    int cx = x + 3, cy = y + 3 + TITLE_H + 1;
    gfx_clip(cx, cy, apps[a]->cw, apps[a]->ch);
    apps[a]->draw(cx, cy);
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
static void draw_taskbar(void) {
    gfx_fill(BOT_X0, TB_Y, BOT_W, TB_H, C_FACE);
    gfx_hline(BOT_X0, TB_Y, BOT_W, C_LIGHT);
    gfx_button(BOT_X0 + 2, TB_Y + 2, 54, TB_H - 4, menu_open, 0);
    gfx_icon(BOT_X0 + 4 + menu_open, TB_Y + 1 + menu_open, icon_sun);
    gfx_text(BOT_X0 + 20 + menu_open, TB_Y + 5 + menu_open, "Begin", C_TEXT);
    int list[NAPPS], n = task_list(list), w = task_w(n), ta = top_app();
    for (int i = 0; i < n; i++) {
        int a = list[i], bx = BOT_X0 + 60 + i * w, on = a == ta;
        gfx_button(bx, TB_Y + 2, w - 2, TB_H - 4, on, 0);
        if (on) for (int yy = TB_Y + 4; yy < TB_Y + TB_H - 4; yy++) for (int xx = bx + 2 + (yy & 1); xx < bx + w - 4; xx += 2) gfx_pixel(xx, yy, C_LIGHT);
        gfx_clip(bx + 2, TB_Y + 2, w - 6, TB_H - 4);
        gfx_text(bx + 4 + on, TB_Y + 5 + on, apps[a]->name, C_TEXT);
        gfx_noclip();
    }
    /* tray */
    int tx = BOT_X0 + BOT_W - 62;
    gfx_fill(tx, TB_Y + 2, 60, TB_H - 4, C_FACE);
    gfx_bevel(tx, TB_Y + 2, 60, TB_H - 4, 1);
    int bat = plat_battery();
    gfx_rect(tx + 4, TB_Y + 6, 12, 7, C_TEXT); gfx_vline(tx + 16, TB_Y + 8, 3, C_TEXT);
    if (bat >= 0) gfx_fill(tx + 5, TB_Y + 7, (bat * 10 + 50) / 100, 5, bat < 20 ? RGB(200, 50, 40) : RGB(70, 160, 80));
    char t[12] = ""; fmt_time(t);
    gfx_text(tx + 22, TB_Y + 5, t, C_TEXT);
}
static void draw_menu(void) {
    int y0 = menu_y(), h = menu_h();
    gfx_fill(BOT_X0, y0, MENU_W, h, C_FACE);
    gfx_bevel(BOT_X0, y0, MENU_W, h, 0);
    gfx_vgrad(BOT_X0 + 3, y0 + 3, 18, h - 6, tcol2, tcol1);
    /* vertical wordmark, drawn letter by letter */
    const char *wm = "HALCYON";
    for (int i = 0; i < 7; i++) { char s[2] = { wm[i], 0 }; gfx_text(BOT_X0 + 9, y0 + h - 4 - (7 - i) * 10, s, C_WHITE); }
    int my = y0 + 3;
    for (int i = 0; i < NMENU; i++) {
        int it = menu_items[i];
        if (it < 0) { gfx_hline(BOT_X0 + 24, my + 2, MENU_W - 28, C_SHADOW); gfx_hline(BOT_X0 + 24, my + 3, MENU_W - 28, C_LIGHT); my += 6; continue; }
        int hot = menu_hot == i;
        if (hot) gfx_fill(BOT_X0 + 22, my, MENU_W - 25, ITEM_H, tcol1);
        const char *label = it == 100 ? "Power..." : apps[it]->name;
        gfx_icon(BOT_X0 + 25, my + 1, it == 100 ? icon_power : apps[it]->icon);
        gfx_text(BOT_X0 + 46, my + 5, label, hot ? C_WHITE : C_TEXT);
        my += ITEM_H;
    }
}
static void draw_dialog(void) {
    /* dim the bottom screen with a checker */
    for (int y = BOT_Y0; y < VH; y++) for (int x = BOT_X0 + (y & 1); x < BOT_X0 + BOT_W; x += 2) gfx_fb[y * VW + x] = C_BLACK;
    gfx_fill(DLG_X, DLG_Y, DLG_W, DLG_H, C_FACE); gfx_bevel(DLG_X, DLG_Y, DLG_W, DLG_H, 0);
    gfx_hgrad(DLG_X + 3, DLG_Y + 3, DLG_W - 6, TITLE_H, tcol1, tcol2);
    gfx_text(DLG_X + 7, DLG_Y + 6, "Power", C_WHITE);
    gfx_icon(DLG_X + 10, DLG_Y + 22, icon_power);
    gfx_text(DLG_X + 32, DLG_Y + 26, "What should Halcyon do?", C_TEXT);
    const char *l[3] = { "Exit", 0, "Cancel" };
    for (int i = 0; i < 3; i++) if (l[i]) gfx_button(DLG_X + 10 + i * 62, DLG_Y + DLG_H - 26, 56, 18, dlg_hot == i, l[i]);
}

void ui_render(void) {
    if (shutting) {
        gfx_noclip();
        gfx_vgrad(0, 0, VW, VH, RGB(20, 24, 52), RGB(6, 8, 20));
        gfx_disc(200, 150, 22, RGB(120, 80, 70));
        gfx_disc(200, 150, 17, RGB(170, 110, 90));
        gfx_fill(0, 150, VW, 90, RGB(14, 18, 40));
        gfx_text2x(200 - 54, 180, "Goodnight", RGB(230, 220, 240));
        gfx_textc(BOT_X0, BOT_Y0 + 110, BOT_W, "Back to the HOME Menu...", RGB(170, 170, 200));
        return;
    }
    u32 *d = (u32 *)gfx_fb, *s = (u32 *)wallpaper;
    for (int i = 0; i < VW * VH / 2; i++) d[i] = s[i];
    gfx_noclip();
    draw_desktop_icons();
    /* status line on the top screen */
    char line[48] = "Halcyon  |  "; cat_(line, ui_user);
    gfx_text(VW - gfx_textw(line) - 6, 4, line, RGB(230, 220, 240));
    int ta = top_app();
    for (int i = 0; i < nz; i++) { int a = zorder[i]; if (!win[a].min) draw_window(a, a == ta); }
    draw_taskbar();
    if (menu_open) draw_menu();
    if (dlg_open) draw_dialog();
    draw_cursor();
}
