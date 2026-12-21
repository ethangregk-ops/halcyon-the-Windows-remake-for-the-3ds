/* Camera: the picture live on the top screen, the controls on the bottom one. Photos are saved
 * as /Pictures/PHOTO0001.PNG, ... at 320 x 240 or 640 x 480 (Size). Effects (black and white,
 * sepia, negative, pixels, comic) show live and are saved; the self-timer counts down 3 or 10
 * seconds. A takes a photo, X switches cameras, L / R change the effect, B leaves. */
#include "ui.h"
#include "fat.h"
#include "sound.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
u32 png_write(const u16 *px, int W, int H, int stride, u8 *raw, u8 *out);
int pictures_load_file(const char *title, const char *path);
int apps_sd(void); void fat_now(u16 *fd, u16 *ft);

static int which, mirror, order, running, hot = -1, flash, effect, timer_s, big; static u32 shown_seq;
static u32 count_end; static int counting;           /* the self-timer: when it fires */
static char msg[96], last_photo[48], fail[96];
static u16 pic[320 * 240];                          /* the live picture (and the 320 x 240 photo) */
static u16 bigpic[640 * 480];                       /* a 640 x 480 photo */
#define NFX 6
static const char *const fx_name[NFX] = { "Normal", "Black & white", "Sepia", "Negative", "Pixels", "Comic" };
static const char *const timer_name[3] = { "Timer: off", "Timer: 3 s", "Timer: 10 s" };
static void say(const char *m) { msg[0] = 0; int k = 0; for (; m[k] && k < 95; k++) msg[k] = m[k]; msg[k] = 0; }
static int clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static void convert(const u32 *f, u16 *out, int W, int H) {   /* YUV422 -> RGB565 (mirrored if asked) */
    int half = W / 2;
    for (int y = 0; y < H; y++) for (int x2 = 0; x2 < half; x2++) {
        u32 w = f[y * half + x2];
        int y0, u, y1, v;
        if (!order) { y0 = w & 255; u = w >> 8 & 255; y1 = w >> 16 & 255; v = w >> 24 & 255; }       /* Y0 U Y1 V (GBATEK) */
        else { u = w & 255; y0 = w >> 8 & 255; v = w >> 16 & 255; y1 = w >> 24 & 255; }             /* U Y0 V Y1 */
        int d = u - 128, e = v - 128, rr = (359 * e) >> 8, gg = (88 * d + 183 * e) >> 8, bb = (454 * d) >> 8;
        for (int k = 0; k < 2; k++) {
            int Y = k ? y1 : y0, x = x2 * 2 + k; if (mirror) x = W - 1 - x;
            out[y * W + x] = RGB(clamp(Y + rr), clamp(Y - gg), clamp(Y + bb));
        }
    }
}
/* ---- effects, on RGB565 ---- */
#define R5(c) (((c) >> 11) & 31)
#define G6(c) (((c) >> 5) & 63)
#define B5(c) ((c) & 31)
static int luma(u16 c) { return (R5(c) * 8 * 77 + G6(c) * 4 * 150 + B5(c) * 8 * 29) >> 8; }   /* 0..255 */
static void apply_effect(u16 *p, int W, int H) {
    if (effect == 0) return;
    if (effect == 4) {                                   /* pixels: blocks of one colour (8 at 320 wide) */
        int b = W / 40;
        for (int y = 0; y < H; y += b) for (int x = 0; x < W; x += b) {
            u16 c = p[(y + b / 2 < H ? y + b / 2 : y) * W + (x + b / 2 < W ? x + b / 2 : x)];
            for (int j = 0; j < b && y + j < H; j++) for (int i = 0; i < b && x + i < W; i++) p[(y + j) * W + x + i] = c;
        }
        return;
    }
    if (effect == 5) {                                   /* comic: few colours, dark outlines */
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            u16 c = p[y * W + x]; int l = luma(c);
            int lr = x + 1 < W ? luma(p[y * W + x + 1]) : l, ld = y + 1 < H ? luma(p[(y + 1) * W + x]) : l;
            int edge = (lr - l) * (lr - l) + (ld - l) * (ld - l) > 900;
            int r = R5(c) * 8, g = G6(c) * 4, b = B5(c) * 8;
            r = r > 170 ? 255 : r > 85 ? 160 : 40; g = g > 170 ? 255 : g > 85 ? 160 : 40; b = b > 170 ? 255 : b > 85 ? 160 : 40;
            p[y * W + x] = edge ? RGB(20, 20, 30) : RGB(r, g, b);
        }
        return;
    }
    for (int i = 0; i < W * H; i++) {
        u16 c = p[i]; int l = luma(c);
        if (effect == 1) p[i] = RGB(l, l, l);
        else if (effect == 2) p[i] = RGB(clamp(l + 40), clamp(l + 15), clamp(l - 25));
        else p[i] = RGB(255 - R5(c) * 8, 255 - G6(c) * 4, 255 - B5(c) * 8);
    }
}
static void start(void) {
    char m[96]; running = plat_cam_start(which, m);
    fail[0] = 0; if (!running) { int k = 0; for (; m[k] && k < 95; k++) fail[k] = m[k]; fail[k] = 0; sound_play(SND_ERROR); }
    shown_seq = 0; counting = 0; say(running ? (which ? "Inner camera" : "Outer camera") : "The camera didn't start");
}
static int next_name(char *name) {
    FatEnt e; if (!fat_stat("/Pictures", &e)) { u16 fd, ft; fat_now(&fd, &ft); fat_mkdir("/", "Pictures", fd, ft); }
    for (int n = 1; n < 10000; n++) { char p[40] = "/Pictures/"; name[0] = 0; cat_(name, "PHOTO"); char t[8]; itoa_(n, t); for (int z = strlen_(t); z < 4; z++) cat_(name, "0"); cat_(name, t); cat_(name, ".PNG"); cat_(p, name); if (!fat_stat(p, &e)) return 1; }
    return 0;
}
static void snap(void) {                              /* the photo, now */
    if (!running || !shown_seq) { say("No picture yet"); sound_play(SND_ERROR); return; }
    if (!apps_sd()) { say("No SD card"); sound_play(SND_ERROR); return; }
    char name[20]; if (!next_name(name)) { say("Too many photos in /Pictures"); return; }
    const u16 *px = pic; int W = 320, H = 240; char note[72] = "";
    if (big) {
        char why[64]; say("Taking a big photo..."); ui_draw_now();
        const u32 *f = plat_cam_big(why);
        if (f) { convert(f, bigpic, 640, 480); apply_effect(bigpic, 640, 480); px = bigpic; W = 640; H = 480; }
        else { cat_(note, " - big photo failed: "); int k = strlen_(note); for (int i = 0; why[i] && k < 70; i++) note[k++] = why[i]; note[k] = 0; }
    }
    u32 hs; u8 *h = plat_heap(&hs);
    u32 len = png_write(px, W, H, W, h + (13u << 20), h + (14u << 20));
    u16 fd, ft; fat_now(&fd, &ft);
    if (!fat_save("/Pictures", name, h + (14u << 20), len, fd, ft)) { say("Not saved (SD card full?)"); sound_play(SND_ERROR); return; }
    last_photo[0] = 0; cat_(last_photo, "/Pictures/"); cat_(last_photo, name);
    char m[96] = "Saved "; cat_(m, name); cat_(m, W == 640 ? " (640x480)" : " (320x240)"); { int k = strlen_(m); for (int i = 0; note[i] && k < 94; i++) m[k++] = note[i]; m[k] = 0; } say(m);
    flash = 6; sound_play(note[0] ? SND_ERROR : SND_CLICK);
}
static void take(void) {
    if (counting) { counting = 0; say("Timer stopped"); return; }    /* pressing again cancels */
    if (!timer_s || !running) { snap(); return; }
    counting = 1; count_end = plat_ms() + (u32)(timer_s == 1 ? 3 : 10) * 1000; say("Smile!");
}
static void leave(void);
/* ---- drawing: the top screen (the picture), the bottom one (the controls) ---- */
static void button(int x, int y, int w, int h, int id, const char *l) { gfx_button(x, y, w, h, hot == id, l); }
static void draw(void) {
    gfx_fill(0, 0, VW, BOT_Y0, RGB(0, 0, 0));
    if (running && shown_seq) {
        for (int y = 0; y < 240; y++) memcpy(gfx_fb + y * VW + 40, pic + y * 320, 640);
        if (flash) { for (int y = 0; y < 240; y++) for (int x = 40; x < 360; x++) gfx_fb[y * VW + x] = C_WHITE; }
        if (counting) {                                   /* the countdown, big */
            s32 left = (s32)(count_end - plat_ms()); char t[4]; itoa_(left / 1000 + 1, t);
            gfx_disc(200, 120, 30, RGB(0, 0, 0)); gfx_disc(200, 120, 27, RGB(240, 200, 60));
            gfx_text2x(200 - gfx_textw(t), 112, t, RGB(20, 20, 30));
        }
        if (effect) { gfx_fill(42, 2, gfx_textw(fx_name[effect]) + 8, 12, RGB(0, 0, 0)); gfx_text(46, 4, fx_name[effect], RGB(240, 240, 240)); }
    } else if (running) gfx_textc(0, 112, VW, "Waiting for the camera...", RGB(200, 200, 200));
    else {
        gfx_textc(0, 100, VW, "The camera didn't start:", RGB(230, 120, 110));
        gfx_textc(0, 114, VW, fail, RGB(230, 230, 230));
    }
    /* the bottom screen */
    int bx = BOT_X0, by = BOT_Y0;
    gfx_vgrad(bx, by, BOT_W, 240, RGB(40, 44, 56), RGB(20, 22, 30));
    gfx_text(bx + 8, by + 6, "Camera", C_WHITE); gfx_text(bx + 9, by + 6, "Camera", C_WHITE);
    gfx_clip(bx + 4, by + 18, BOT_W - 8, 10); gfx_textc(bx, by + 19, BOT_W, msg, RGB(200, 210, 230)); gfx_noclip();
    int cx = bx + BOT_W / 2, cy = by + 62;                     /* the shutter */
    gfx_disc(cx, cy, 30, hot == 0 ? RGB(150, 150, 160) : RGB(220, 222, 230)); gfx_disc(cx, cy, 25, RGB(40, 44, 56));
    gfx_disc(cx, cy, 21, counting ? RGB(240, 200, 60) : hot == 0 ? RGB(200, 60, 50) : RGB(230, 80, 70));
    gfx_textc(bx, cy + 34, BOT_W, counting ? "Counting down (A: stop)" : "Take photo (A)", RGB(200, 210, 230));
    button(bx + 10, by + 114, 96, 20, 1, which ? "Use outer (X)" : "Use inner (X)");
    button(bx + 112, by + 114, 96, 20, 2, mirror ? "Mirror: on" : "Mirror: off");
    button(bx + 214, by + 114, 96, 20, 3, order ? "Colours: B" : "Colours: A");
    button(bx + 10, by + 138, 96, 20, 6, fx_name[effect]);
    button(bx + 112, by + 138, 96, 20, 7, timer_name[timer_s]);
    button(bx + 214, by + 138, 96, 20, 8, big ? "Size: 640x480" : "Size: 320x240");
    button(bx + 10, by + 162, 146, 20, 4, last_photo[0] ? "Show last photo" : "No photo yet");
    button(bx + 164, by + 162, 146, 20, 5, "Close (B)");
    gfx_text(bx + 10, by + 188, "L / R: effect    X: other camera", RGB(120, 128, 150));
    char info[80]; plat_cam_info(info);
    gfx_clip(bx + 4, by + 204, BOT_W - 8, 30); gfx_text(bx + 6, by + 214, info, RGB(120, 128, 150)); gfx_noclip();
}
static void press(int x, int y) {
    if (!ui_full_touch) return;                          /* the A button takes a photo (in keys), wherever the pointer is */
    int bx = BOT_X0, by = BOT_Y0, cx = bx + BOT_W / 2, cy = by + 62;
    int dx = x - cx, dy = y - cy;
    if (dx * dx + dy * dy <= 30 * 30) { hot = 0; take(); }
    else if (in(x, y, bx + 10, by + 114, 96, 20)) { hot = 1; which = !which; start(); }
    else if (in(x, y, bx + 112, by + 114, 96, 20)) { hot = 2; mirror = !mirror; shown_seq = 0; }
    else if (in(x, y, bx + 214, by + 114, 96, 20)) { hot = 3; order = !order; shown_seq = 0; }
    else if (in(x, y, bx + 10, by + 138, 96, 20)) { hot = 6; effect = (effect + 1) % NFX; shown_seq = 0; }
    else if (in(x, y, bx + 112, by + 138, 96, 20)) { hot = 7; timer_s = (timer_s + 1) % 3; counting = 0; }
    else if (in(x, y, bx + 214, by + 138, 96, 20)) { hot = 8; big = !big; say(big ? "Big photos: 640 x 480 (new: may not work yet)" : "Photos: 320 x 240"); }
    else if (in(x, y, bx + 10, by + 162, 146, 20)) { hot = 4; if (last_photo[0]) { const char *n = last_photo + 10; leave(); pictures_load_file(n, last_photo); } }
    else if (in(x, y, bx + 164, by + 162, 146, 20)) { hot = 5; leave(); return; }
    ui_dirty();
}
static void release(int x, int y) { (void)x; (void)y; hot = -1; ui_dirty(); }
static void keys(u32 down, u32 held, int cx, int cy) {
    (void)held; (void)cx; (void)cy;
    if (down & BTN_B || down & BTN_START) { leave(); return; }
    if ((down & BTN_A) && !ui_full_touch) take();     /* the A button (a stylus tap is handled in press) */
    if (down & BTN_X) { which = !which; start(); ui_dirty(); }
    if (down & BTN_R) { effect = (effect + 1) % NFX; shown_seq = 0; ui_dirty(); }
    if (down & BTN_L) { effect = (effect + NFX - 1) % NFX; shown_seq = 0; ui_dirty(); }
    if (counting) {
        static u32 last_beep; s32 left = (s32)(count_end - plat_ms());
        if (left <= 0) { counting = 0; snap(); }
        else if ((u32)left / 1000 != last_beep) { last_beep = (u32)left / 1000; sound_play(SND_CLICK); }
        ui_dirty();
    }
    if (running) {
        u32 s; const u32 *f = plat_cam_frame(&s);
        if (f && (s != shown_seq || !shown_seq)) { convert(f, pic, 320, 240); apply_effect(pic, 320, 240); shown_seq = s ? s : 1; ui_dirty(); }
    }
    if (flash) { flash--; ui_dirty(); }
    static u32 t; if (++t % 30 == 0) ui_dirty();            /* the counters line */
}
static const UiFull full = { draw, press, 0, release, keys };
static void leave(void) { counting = 0; plat_cam_stop(); running = 0; ui_fullscreen(0); ui_close(APP_CAMERA); }
static void cam_open(int arg) { (void)arg; msg[0] = 0; ui_fullscreen(&full); start(); }
static void cam_draw(int cx, int cy) { gfx_fill(cx, cy, 160, 40, C_FACE); gfx_text(cx + 8, cy + 16, "Camera is open", C_TEXT); }
const char *const icon_camera[] = {
"................","................","....kkkk........","...kssssk.......",".kkkkkkkkkkkkkk.",".kssssssssssrsk.",".ksssskkkkssssk.",".ksssk.bbk.sssk.",
".kssk.bccbk.ssk.",".kssk.bbbbk.ssk.",".ksssk.bbk.sssk.",".ksssskkkkssssk.",".kssssssssssssk.",".kkkkkkkkkkkkkk.","................","................"};
const App app_camera = { "Camera", icon_camera, 160, 40, cam_open, cam_draw, 0, 0, 0, 0 };
