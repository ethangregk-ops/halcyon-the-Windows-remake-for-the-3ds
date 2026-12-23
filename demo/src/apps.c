/* Halcyon built-in applications */
#include "ui.h"
#include "hsys.h"
#include "sound.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
static void two(char *o, int v) { char t[4]; if (v < 10) cat_(o, "0"); itoa_(v, t); cat_(o, t); }

/* =============================== System =============================== */
static void sys_draw(int cx, int cy) {
    gfx_fill(cx, cy, 220, 150, C_FACE);
    gfx_vgrad(cx + 8, cy + 8, 60, 60, RGB(40, 40, 90), RGB(236, 150, 90));
    gfx_disc(cx + 38, cy + 50, 13, RGB(255, 224, 150));
    gfx_fill(cx + 8, cy + 52, 60, 16, RGB(40, 56, 96));
    for (int i = 0; i < 4; i++) gfx_hline(cx + 26 + i * 2, cy + 55 + i * 3, 24 - i * 4, RGB(250, 200, 130));
    gfx_bevel(cx + 7, cy + 7, 62, 62, 1);
    gfx_text2x(cx + 78, cy + 10, "Halcyon", C_TEXT);
    gfx_text(cx + 78, cy + 30, "Version 1.1", C_TEXT);
    gfx_text(cx + 78, cy + 42, "The first one: a demo", C_SHADOW);
    char b[48]; int y = cy + 80;
    b[0] = 0; cat_(b, "Machine:  "); cat_(b, plat_model()); gfx_text(cx + 10, y, b, C_TEXT); y += 11;
    b[0] = 0; cat_(b, "CPU:      "); cat_(b, plat_cpu()); gfx_text(cx + 10, y, b, C_TEXT); y += 11;
    char t[12]; itoa_(plat_ram_mb(), t);
    b[0] = 0; cat_(b, "Memory:   "); cat_(b, t); cat_(b, " MB FCRAM"); gfx_text(cx + 10, y, b, C_TEXT); y += 11;
    int bat = plat_battery();
    b[0] = 0; cat_(b, "Battery:  "); if (bat < 0) cat_(b, "unknown"); else { itoa_(bat, t); cat_(b, t); cat_(b, "%"); }
    gfx_text(cx + 10, y, b, C_TEXT); y += 11;
    u32 up = ui_uptime_s();
    b[0] = 0; cat_(b, "Uptime:   "); two(b, up / 3600); cat_(b, ":"); two(b, up / 60 % 60); cat_(b, ":"); two(b, up % 60);
    gfx_text(cx + 10, y, b, C_TEXT); y += 11;
    itoa_(hsys_count(), t);
    b[0] = 0; cat_(b, "System:   HSYS, "); cat_(b, t); cat_(b, " files"); gfx_text(cx + 10, y, b, C_TEXT);
}
static const App app_system = { "System", icon_system, 220, 150, 0, sys_draw, 0, 0, 0, 0 };

/* =============================== Files ================================ */
static int files_sel = -1, files_top = 0;
#define FROWS 9
static void files_open(int arg) { (void)arg; }
static void files_draw(int cx, int cy) {
    gfx_fill(cx, cy, 200, 128, C_FACE);
    gfx_text(cx + 4, cy + 3, "HSYS:\\  (system volume)", C_TEXT);
    field(cx + 2, cy + 13, 196, FROWS * 11 + 4, C_PAPER);
    gfx_text(cx + 26, cy + 16, "Name", C_SHADOW); gfx_text(cx + 150, cy + 16, "Size", C_SHADOW);
    for (int r = 0; r < FROWS - 1 && files_top + r < hsys_count(); r++) {
        int i = files_top + r, y = cy + 27 + r * 11; u32 sz; char t[12];
        hsys_data(i, &sz);
        if (i == files_sel) gfx_fill(cx + 4, y - 1, 192, 10, C_SEL);
        u16 c = i == files_sel ? C_WHITE : C_TEXT;
        gfx_icon_scaled(cx + 6, y - 1, icon_doc, -1);
        gfx_text(cx + 26, y, hsys_name(i), c);
        itoa_((int)sz, t); gfx_text(cx + 150, y, t, c);
    }
    gfx_button(cx + 2, cy + 112, 60, 15, 0, "Open");
    char t[24]; itoa_(hsys_count(), t); cat_(t, " object(s)");
    gfx_text(cx + 70, cy + 116, t, C_TEXT);
}
static void files_press(int x, int y, int btn, int dbl) {
    (void)btn;
    if (in(x, y, 4, 26, 192, (FROWS - 1) * 11)) {
        int i = files_top + (y - 26) / 11;
        if (i < hsys_count()) { if (dbl && i == files_sel) ui_open(APP_READER, i); files_sel = i; }
    } else if (in(x, y, 2, 112, 60, 15) && files_sel >= 0) ui_open(APP_READER, files_sel);
}
extern void gfx_icon_scaled(int, int, const char *const *, int);
static const App app_files = { "Files", icon_files, 200, 128, files_open, files_draw, files_press, 0, 0, 0 };

/* =============================== Reader =============================== */
#define RD_W 260
#define RD_H 196
#define RD_COLS ((RD_W - 20) / 6)
#define RD_ROWS ((RD_H - 6) / 10)
static const char *rd_text; static u32 rd_len;
static u32 rd_line[600]; static u16 rd_llen[600]; static int rd_nlines, rd_top;
static void rd_wrap(void) {
    rd_nlines = 0; u32 i = 0;
    while (i < rd_len && rd_nlines < 600) {
        u32 s = i, last_sp = 0; int n = 0;
        while (i < rd_len && rd_text[i] != '\n' && n < RD_COLS) { if (rd_text[i] == ' ') last_sp = i; i++; n++; }
        if (i < rd_len && rd_text[i] != '\n' && last_sp > s) { i = last_sp + 1; n = (int)(last_sp - s); }
        rd_line[rd_nlines] = s; rd_llen[rd_nlines++] = (u16)n;
        if (i < rd_len && rd_text[i] == '\n') i++;
    }
}
static void rd_open(int arg) {
    if (arg < 0) arg = hsys_find("WELCOME.TXT");
    if (arg < 0) { rd_text = "No document."; rd_len = 12; }
    else { rd_text = hsys_data(arg, &rd_len); char t[40] = "Reader - "; cat_(t, hsys_name(arg)); ui_set_title(APP_READER, t); }
    rd_top = 0; rd_wrap();
}
static void rd_draw(int cx, int cy) {
    field(cx, cy, RD_W - 14, RD_H, C_PAPER);
    for (int r = 0; r < RD_ROWS && rd_top + r < rd_nlines; r++) {
        char ln[64]; int n = rd_llen[rd_top + r]; const char *p = rd_text + rd_line[rd_top + r];
        int k = 0; for (int j = 0; j < n; j++) if (p[j] != '\r') ln[k++] = p[j]; ln[k] = 0;
        gfx_text(cx + 4, cy + 4 + r * 10, ln, C_TEXT);
    }
    int sx = cx + RD_W - 14;
    gfx_fill(sx, cy, 14, RD_H, C_LIGHT);
    for (int y = cy + 14; y < cy + RD_H - 14; y++) for (int x = sx + (y & 1); x < sx + 14; x += 2) gfx_pixel(x, y, C_FACE);
    gfx_button(sx, cy, 14, 14, 0, 0); gfx_button(sx, cy + RD_H - 14, 14, 14, 0, 0);
    for (int i = 0; i < 4; i++) { gfx_hline(sx + 7 - i, cy + 5 + i, 2 * i + 1, C_TEXT); gfx_hline(sx + 7 - i, cy + RD_H - 6 - i, 2 * i + 1, C_TEXT); }
    int maxtop = rd_nlines - RD_ROWS; if (maxtop < 1) maxtop = 1;
    int track = RD_H - 28 - 16, ty = cy + 14 + track * rd_top / maxtop;
    gfx_button(sx, ty, 14, 16, 0, 0);
}
static void rd_scroll(int d) { rd_top += d; if (rd_top > rd_nlines - RD_ROWS) rd_top = rd_nlines - RD_ROWS; if (rd_top < 0) rd_top = 0; }
static void rd_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    if (x < RD_W - 14) return;
    if (y < 14) rd_scroll(-3); else if (y >= RD_H - 14) rd_scroll(3); else rd_scroll(y < RD_H / 2 ? -RD_ROWS : RD_ROWS);
}
static const App app_reader = { "Reader", icon_reader, RD_W, RD_H, rd_open, rd_draw, rd_press, 0, 0, 0 };

/* =============================== Abacus =============================== */
static int ab_acc, ab_cur, ab_op, ab_fresh = 1, ab_err, ab_hot = -1;
static const char *const ab_keys[20] = { "7", "8", "9", "/", "C", "4", "5", "6", "*", "+-", "1", "2", "3", "-", "%", "0", "00", "=", "+", "<" };
static void ab_apply(void) {
    long long a = ab_acc, b = ab_cur, r = b;
    switch (ab_op) {
    case '+': r = a + b; break; case '-': r = a - b; break; case '*': r = a * b; break;
    case '/': if (!b) { ab_err = 1; r = 0; } else r = a / b; break;
    case '%': if (!b) { ab_err = 1; r = 0; } else r = a % b; break;
    }
    if (r > 999999999 || r < -999999999) ab_err = 1;
    if (ab_err) sound_play(SND_ERROR);
    ab_cur = (int)r;
}
static void ab_key(const char *k) {
    if (k[0] == 'C') { ab_acc = ab_cur = ab_op = ab_err = 0; ab_fresh = 1; return; }
    if (ab_err) return;
    if (k[0] >= '0' && k[0] <= '9') {
        for (const char *p = k; *p; p++) {
            if (ab_fresh) { ab_cur = 0; ab_fresh = 0; }
            if (ab_cur < 100000000 && ab_cur > -100000000) ab_cur = ab_cur * 10 + (ab_cur < 0 ? -(*p - '0') : (*p - '0'));
        }
    } else if (k[0] == '<') { ab_cur /= 10; }
    else if (k[0] == '+' && k[1] == '-') { ab_cur = -ab_cur; }
    else if (k[0] == '=') { ab_apply(); ab_op = 0; ab_fresh = 1; }
    else { if (ab_op && !ab_fresh) ab_apply(); ab_acc = ab_cur; ab_op = k[0]; ab_fresh = 1; }
}
static void ab_draw(int cx, int cy) {
    gfx_fill(cx, cy, 150, 128, C_FACE);
    field(cx + 4, cy + 4, 142, 18, C_PAPER);
    char t[16]; if (ab_err) { t[0] = 'E'; t[1] = 'r'; t[2] = 'r'; t[3] = 0; } else itoa_(ab_cur, t);
    gfx_text(cx + 140 - gfx_textw(t), cy + 9, t, C_TEXT);
    if (ab_op) { char o[2] = { (char)ab_op, 0 }; gfx_text(cx + 8, cy + 9, o, C_SHADOW); }
    for (int i = 0; i < 20; i++) {
        int bx = cx + 4 + (i % 5) * 29, by = cy + 28 + (i / 5) * 25;
        gfx_button(bx, by, 26, 22, ab_hot == i, ab_keys[i]);
    }
}
static void ab_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    for (int i = 0; i < 20; i++) if (in(x, y, 4 + (i % 5) * 29, 28 + (i / 5) * 25, 26, 22)) { ab_hot = i; ab_key(ab_keys[i]); }
}
static void ab_release(void) { ab_hot = -1; }
static const App app_abacus = { "Abacus", icon_abacus, 150, 128, 0, ab_draw, ab_press, 0, ab_release, 0 };

/* =============================== Sketch =============================== */
#define SK_W 176
#define SK_H 110
static u8 sk_px[SK_W * SK_H];
static int sk_col = 1, sk_lx = -1, sk_ly, sk_size = 1;
static const u16 sk_pal[12] = { RGB(255,255,255), RGB(0,0,0), RGB(128,128,128), RGB(200,50,40), RGB(236,140,40), RGB(246,210,70),
                                RGB(70,160,80), RGB(110,200,220), RGB(60,110,200), RGB(150,80,170), RGB(130,90,50), RGB(255,180,190) };
static void sk_open(int arg) { (void)arg; static int init; if (!init) { init = 1; memset(sk_px, 0, sizeof sk_px); } }
static void sk_dot(int x, int y) {
    for (int j = -sk_size + 1; j < sk_size; j++) for (int i = -sk_size + 1; i < sk_size; i++) {
        int px = x + i, py = y + j; if (px >= 0 && py >= 0 && px < SK_W && py < SK_H) sk_px[py * SK_W + px] = (u8)sk_col;
    }
}
static void sk_lineto(int x, int y) {
    int x0 = sk_lx, y0 = sk_ly, dx = x > x0 ? x - x0 : x0 - x, dy = y > y0 ? y - y0 : y0 - y, n = dx > dy ? dx : dy;
    if (!n) { sk_dot(x, y); return; }
    for (int k = 0; k <= n; k++) sk_dot(x0 + (x - x0) * k / n, y0 + (y - y0) * k / n);
}
static void sk_draw(int cx, int cy) {
    gfx_fill(cx, cy, SK_W + 40, SK_H + 8, C_FACE);
    for (int i = 0; i < 12; i++) {
        int px = cx + 4 + (i % 2) * 14, py = cy + 4 + (i / 2) * 14;
        gfx_fill(px, py, 12, 12, sk_pal[i]); gfx_bevel(px, py, 12, 12, 1);
        if (i == sk_col) gfx_rect(px - 1, py - 1, 14, 14, C_TEXT);
    }
    gfx_button(cx + 4, cy + 90, 26, 12, 0, sk_size == 1 ? "1px" : "3px");
    gfx_button(cx + 4, cy + 104, 26, 12, 0, "New");
    int ox = cx + 36, oy = cy + 4;
    gfx_bevel(ox - 2, oy - 2, SK_W + 4, SK_H + 4, 1);
    for (int y = 0; y < SK_H; y++) for (int x = 0; x < SK_W; x++) gfx_pixel(ox + x, oy + y, sk_pal[sk_px[y * SK_W + x]]);
}
static void sk_press(int x, int y, int btn, int dbl) {
    (void)dbl;
    for (int i = 0; i < 12; i++) if (in(x, y, 4 + (i % 2) * 14, 4 + (i / 2) * 14, 12, 12)) { sk_col = i; return; }
    if (in(x, y, 4, 90, 26, 12)) { sk_size = sk_size == 1 ? 2 : 1; return; }
    if (in(x, y, 4, 104, 26, 12)) { memset(sk_px, 0, sizeof sk_px); return; }
    x -= 36; y -= 4;
    if (x >= 0 && y >= 0 && x < SK_W && y < SK_H) {
        if (btn == 1) { sk_col = sk_px[y * SK_W + x]; return; }   /* B = pick colour */
        sk_lx = x; sk_ly = y; sk_dot(x, y);
    }
}
static void sk_drag(int x, int y) { if (sk_lx < 0) return; x -= 36; y -= 4; sk_lineto(x, y); sk_lx = x; sk_ly = y; }
static void sk_release(void) { sk_lx = -1; }
static const App app_sketch = { "Sketch", icon_sketch, SK_W + 40, SK_H + 8, sk_open, sk_draw, sk_press, sk_drag, sk_release, 0 };

/* =============================== Sweeper ============================== */
#define SW_N 9
#define SW_MINES 10
#define SW_C 12
static u8 sw_mine[SW_N][SW_N], sw_state[SW_N][SW_N];   /* state 0 hidden 1 open 2 flag */
static int sw_over, sw_won, sw_time, sw_started, sw_flags;
static u32 sw_rng = 0x1234567;
static u32 rnd(void) { sw_rng ^= sw_rng << 13; sw_rng ^= sw_rng >> 17; sw_rng ^= sw_rng << 5; return sw_rng; }
static void sw_new(void) {
    memset(sw_mine, 0, sizeof sw_mine); memset(sw_state, 0, sizeof sw_state);
    sw_over = sw_won = sw_time = sw_started = sw_flags = 0;
}
static void sw_place(int sx, int sy) {
    sw_rng ^= plat_ms() * 2654435761u;
    for (int k = 0; k < SW_MINES;) {
        int x = rnd() % SW_N, y = rnd() % SW_N;
        if (sw_mine[y][x] || (x - sx <= 1 && sx - x <= 1 && y - sy <= 1 && sy - y <= 1)) continue;
        sw_mine[y][x] = 1; k++;
    }
}
static int sw_count(int x, int y) {
    int n = 0;
    for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
        int a = x + i, b = y + j; if (a >= 0 && b >= 0 && a < SW_N && b < SW_N) n += sw_mine[b][a];
    }
    return n;
}
static void sw_reveal(int x, int y) {
    if (x < 0 || y < 0 || x >= SW_N || y >= SW_N || sw_state[y][x]) return;
    sw_state[y][x] = 1;
    if (sw_mine[y][x]) { sw_over = 1; return; }
    if (!sw_count(x, y)) for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) sw_reveal(x + i, y + j);
}
static void sw_check(void) {
    int hidden = 0; for (int y = 0; y < SW_N; y++) for (int x = 0; x < SW_N; x++) if (sw_state[y][x] != 1) hidden++;
    if (hidden == SW_MINES && !sw_over) sw_won = sw_over = 1;
}
static void sw_open(int arg) { (void)arg; static int init; if (!init) { init = 1; sw_new(); } }
static const u16 sw_numc[9] = { 0, RGB(40,80,200), RGB(40,130,60), RGB(200,50,40), RGB(30,30,120), RGB(120,30,30), RGB(30,120,120), C_BLACK, C_SHADOW };
static void sw_draw(int cx, int cy) {
    int W = SW_N * SW_C + 8;
    gfx_fill(cx, cy, W, SW_N * SW_C + 30, C_FACE);
    char t[8];
    field(cx + 4, cy + 3, 26, 14, C_BLACK); itoa_(SW_MINES - sw_flags, t); gfx_text(cx + 8, cy + 6, t, RGB(255, 80, 60));
    field(cx + W - 30, cy + 3, 26, 14, C_BLACK); itoa_(sw_time, t); gfx_text(cx + W - 26, cy + 6, t, RGB(255, 80, 60));
    gfx_button(cx + W / 2 - 18, cy + 2, 36, 16, 0, sw_won ? "Calm" : sw_over ? "Oops" : "New");
    int ox = cx + 4, oy = cy + 22;
    gfx_bevel(ox - 1, oy - 1, SW_N * SW_C + 2, SW_N * SW_C + 2, 1);
    for (int y = 0; y < SW_N; y++) for (int x = 0; x < SW_N; x++) {
        int px = ox + x * SW_C, py = oy + y * SW_C, st = sw_state[y][x];
        if (st == 1 || (sw_over && sw_mine[y][x])) {
            gfx_fill(px, py, SW_C, SW_C, st == 1 && sw_mine[y][x] ? RGB(220, 80, 60) : C_LIGHT);
            gfx_rect(px, py, SW_C + 1, SW_C + 1, C_SHADOW);
            if (sw_mine[y][x]) gfx_disc(px + 6, py + 6, 3, C_BLACK);
            else { int n = sw_count(x, y); if (n) { char s[2] = { (char)('0' + n), 0 }; gfx_text(px + 4, py + 2, s, sw_numc[n]); } }
        } else {
            gfx_fill(px, py, SW_C, SW_C, C_FACE); gfx_bevel(px, py, SW_C, SW_C, 0);
            if (st == 2) { gfx_vline(px + 5, py + 3, 7, C_BLACK); gfx_fill(px + 6, py + 3, 3, 3, RGB(200, 50, 40)); }
        }
    }
}
static void sw_press(int x, int y, int btn, int dbl) {
    (void)dbl;
    int W = SW_N * SW_C + 8;
    if (in(x, y, W / 2 - 18, 2, 36, 16)) { sw_new(); return; }
    if (sw_over) return;
    x = (x - 4) / SW_C; y = (y - 22) / SW_C;
    if (x < 0 || y < 0 || x >= SW_N || y >= SW_N) return;
    if (btn == 1) { if (sw_state[y][x] == 0) { sw_state[y][x] = 2; sw_flags++; } else if (sw_state[y][x] == 2) { sw_state[y][x] = 0; sw_flags--; } return; }
    if (sw_state[y][x] == 2) return;
    if (!sw_started) { sw_started = 1; sw_place(x, y); }
    sw_reveal(x, y); sw_check();
    if (sw_won) sound_play(SND_TADA); else if (sw_over) sound_play(SND_ERROR);
}
static void sw_tick(void) { if (sw_started && !sw_over && sw_time < 999) sw_time++; }
static const App app_sweeper = { "Sweeper", icon_sweeper, SW_N * SW_C + 8, SW_N * SW_C + 30, sw_open, sw_draw, sw_press, 0, 0, sw_tick };

/* =============================== Clock ================================ */
static const s16 sin16[16] = { 0, 107, 213, 316, 416, 512, 602, 685, 761, 828, 887, 935, 974, 1002, 1018, 1024 };
static int isin(int i) { i %= 60; if (i < 0) i += 60; if (i <= 15) return sin16[i]; if (i <= 30) return sin16[30 - i]; if (i <= 45) return -sin16[i - 30]; return -sin16[60 - i]; }
static void hand(int cx, int cy, int pos60, int len, u16 c, int thick) {
    int ex = cx + isin(pos60) * len / 1024, ey = cy - isin(pos60 + 15) * len / 1024;
    gfx_line(cx, cy, ex, ey, c);
    if (thick) { gfx_line(cx + 1, cy, ex + 1, ey, c); gfx_line(cx, cy + 1, ex, ey + 1, c); }
}
static void clk_draw(int cx, int cy) {
    RtcTime t; plat_rtc(&t);
    gfx_fill(cx, cy, 130, 150, C_FACE);
    int ox = cx + 65, oy = cy + 58;
    gfx_disc(ox, oy, 52, C_SHADOW); gfx_disc(ox, oy, 50, C_PAPER);
    for (int i = 0; i < 60; i++) {
        int r0 = i % 5 ? 46 : 40;
        gfx_line(ox + isin(i) * r0 / 1024, oy - isin(i + 15) * r0 / 1024, ox + isin(i) * 48 / 1024, oy - isin(i + 15) * 48 / 1024, i % 5 ? C_SHADOW : C_TEXT);
    }
    if (t.ok) {
        hand(ox, oy, (t.hour % 12) * 5 + t.min / 12, 26, C_TEXT, 1);
        hand(ox, oy, t.min, 38, C_TEXT, 1);
        hand(ox, oy, t.sec, 42, C_TITLE1, 0);
    }
    gfx_disc(ox, oy, 2, C_TITLE1);
    char b[24] = "";
    if (t.ok) { two(b, t.hour); cat_(b, ":"); two(b, t.min); cat_(b, ":"); two(b, t.sec); } else cat_(b, "RTC unavailable");
    gfx_textc(cx, cy + 116, 130, b, C_TEXT);
    b[0] = 0;
    if (t.ok) { char y[8]; itoa_(t.year, y); cat_(b, y); cat_(b, "-"); two(b, t.month); cat_(b, "-"); two(b, t.day); }
    gfx_textc(cx, cy + 130, 130, b, C_SHADOW);
}
static void clk_tick(void) { ui_dirty(); }
static const App app_clock = { "Clock", icon_clock, 130, 150, 0, clk_draw, 0, 0, 0, clk_tick };

const App *const apps[NAPPS] = { &app_system, &app_files, &app_reader, &app_abacus, &app_sketch, &app_sweeper, &app_clock };
