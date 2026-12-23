/* Screen savers: after some minutes with no input (System > Screens > Screen saver / Wait), a
 * starfield, a bouncing sun, or an animated GIF of your own from /halcyon/screensavers (or
 * /screensavers). Any button or a tap wakes Halcyon. Not during a video. */
#include "platform.h"
#include "ui.h"
#include "fat.h"
#include "image.h"

static int on, kind, gif_ok, gw, gh, delay_left;            /* kind: 0 stars, 1 sun, 2 a GIF */
static u32 last_ms;
static u16 *frame; static u8 *file, *work;
static struct { int x, y, z; } star[160];
static int sun_x = 100, sun_y = 60, sun_dx = 2, sun_dy = 1;
#define NSAVER 24
static char sv_names[NSAVER][128]; static int sv_n = -1;
static const char *const wait_name[6] = { "Off", "1 minute", "2 minutes", "5 minutes", "10 minutes", "30 minutes" };
static const u8 wait_min[6] = { 0, 1, 2, 5, 10, 30 };
static int sd_ok(void) { if (fat_mounted()) return 1; SdInfo info; char e[96]; return plat_sd_init(&info) && fat_mount(info.sectors, e, sizeof e); }
static int is_gif(const char *n) { int L = strlen_(n); return L > 4 && n[L - 4] == '.' && (n[L - 3] | 32) == 'g' && (n[L - 2] | 32) == 'i' && (n[L - 1] | 32) == 'f'; }
void saver_scan(void) {                                        /* the GIFs on the card: their full paths */
    sv_n = 0; if (!sd_ok()) return;
    static FatEnt e[120]; static const char *const dirs[2] = { "/halcyon/screensavers", "/screensavers" };
    for (int k = 0; k < 2; k++) { int n = fat_list(dirs[k], e, 120);
        for (int i = 0; i < n && sv_n < NSAVER; i++) if (!e[i].dir && is_gif(e[i].name) && strlen_(dirs[k]) + strlen_(e[i].name) < 126) {
            sv_names[sv_n][0] = 0; cat_(sv_names[sv_n], dirs[k]); cat_(sv_names[sv_n], "/"); cat_(sv_names[sv_n], e[i].name); sv_n++; } }
}
int saver_count(void) { if (sv_n < 0) saver_scan(); return 2 + sv_n; }       /* choices: stars, sun, the GIFs */
const char *saver_choice_name(int i) {
    if (i <= 0) return "Starfield"; if (i == 1) return "Bouncing sun";
    const char *p = sv_names[i - 2], *b = p; for (; *p; p++) if (*p == '/') b = p + 1; return b;
}
int saver_choice_of(const char *saved) {                       /* ui_look.saver -> a choice */
    if (!saved[0] || !mem_cmp(saved, "*stars", 7)) return 0; if (!mem_cmp(saved, "*sun", 5)) return 1;
    if (sv_n < 0) saver_scan(); for (int i = 0; i < sv_n; i++) if (!mem_cmp(sv_names[i], saved, strlen_(saved) + 1)) return 2 + i;
    return 0;
}
void saver_set_choice(int i) {
    ui_look.saver[0] = 0;
    if (i <= 0) cat_(ui_look.saver, "*stars"); else if (i == 1) cat_(ui_look.saver, "*sun"); else cat_(ui_look.saver, sv_names[i - 2]);
}
const char *saver_wait_name(void) { return wait_name[ui_look.saver_wait % 6]; }
u32 saver_wait_ms(void) { return (u32)wait_min[ui_look.saver_wait % 6] * 60000u; }
int saver_on(void) { return on; }
void saver_begin(void) {
    on = 1; last_ms = plat_ms(); gif_ok = 0;
    int c = saver_choice_of(ui_look.saver); kind = c >= 2 ? 2 : c;
    for (int i = 0; i < 160; i++) { star[i].x = (int)(plat_ms() * (i + 7) * 2654435761u % 800) - 400; star[i].y = (int)((i * 7919u + plat_ms()) % 480) - 240; star[i].z = 1 + (int)((i * 104729u) % 255); }
    if (kind == 2) {                                            /* the GIF: into memory well above everything else */
        u32 hs; u8 *h = plat_heap(&hs); file = h + hs - (30u << 20); frame = (u16 *)(h + hs - (22u << 20)); work = h + hs - (21u << 20);   /* 64, 72 and 73 MB of 94 */
        u32 got = 0;
        if (sd_ok() && fat_read(sv_names[c - 2], file, 8u << 20, &got) && gif_anim_open(file, got, work, 12u << 20, 400, 240, &gw, &gh)) { gif_ok = 1; delay_left = 0; }
        else kind = 0;
    }
}
void saver_end(void) { on = 0; }
static void draw_stars(void) {
    for (int y = 0; y < VH; y++) for (int x = 0; x < VW; x++) gfx_fb[y * VW + x] = 0;
    for (int i = 0; i < 160; i++) {
        star[i].z -= 3; if (star[i].z <= 1) { star[i].z = 255; star[i].x = (int)((plat_ms() * (i + 3) * 2654435761u) % 800) - 400; star[i].y = (int)(((u32)i * 7919u + plat_ms()) % 480) - 240; }
        int sx = 200 + star[i].x * 64 / star[i].z, sy = 240 + star[i].y * 64 / star[i].z, b = 255 - star[i].z;
        if (sx < 0 || sx >= VW || sy < 0 || sy >= VH) { star[i].z = 1; continue; }
        if (sy >= BOT_Y0 && (sx < BOT_X0 || sx >= BOT_X0 + BOT_W)) continue;
        u16 c = RGB(b, b, b > 30 ? b : 30); gfx_pixel(sx, sy, c); if (b > 160) { gfx_pixel(sx + 1, sy, c); gfx_pixel(sx, sy + 1, c); gfx_pixel(sx + 1, sy + 1, c); }
    }
}
static void draw_sun(void) {
    for (int y = 0; y < VH; y++) for (int x = 0; x < VW; x++) gfx_fb[y * VW + x] = RGB(6, 8, 24);
    sun_x += sun_dx; sun_y += sun_dy;
    if (sun_x < 30 || sun_x > 370) sun_dx = -sun_dx; if (sun_y < 30 || sun_y > 450) sun_dy = -sun_dy;
    if (sun_y > 210 && sun_y < 270) { if (sun_x < BOT_X0 + 30) sun_x = BOT_X0 + 30; if (sun_x > BOT_X0 + BOT_W - 30) sun_x = BOT_X0 + BOT_W - 30; }
    gfx_disc(sun_x, sun_y, 26, RGB(252, 214, 130)); gfx_disc(sun_x, sun_y, 20, RGB(255, 232, 170));
    for (int i = 0; i < 5; i++) gfx_hline(sun_x - 22 + i * 3, sun_y + 10 + i * 4, 44 - i * 6, RGB(240, 150, 110));
    gfx_textc(sun_x - 40, sun_y + 32, 80, "Halcyon", RGB(200, 200, 240));
}
void saver_draw(void) {
    gfx_noclip();
    if (kind == 2 && gif_ok) {
        u32 now = plat_ms(), dt = now - last_ms; last_ms = now;
        delay_left -= (int)dt;
        if (delay_left <= 0) { int d = 100; if (!gif_anim_next(frame, &d)) { kind = 0; return; } delay_left = d; }
        for (int y = 0; y < VH; y++) for (int x = 0; x < VW; x++) gfx_fb[y * VW + x] = 0;
        int k = 1; while (gw * (k + 1) <= 400 && gh * (k + 1) <= 240 && k < 4) k++;    /* small GIFs: bigger, in whole steps */
        int ox = (400 - gw * k) / 2, oy = (240 - gh * k) / 2;
        for (int y = 0; y < gh * k; y++) { u16 *o = gfx_fb + (oy + y) * VW + ox; const u16 *src = frame + (y / k) * gw; for (int x = 0; x < gw * k; x++) o[x] = src[x / k]; }
    } else if (kind == 1) draw_sun(); else draw_stars();
    RtcTime t; plat_rtc(&t);
    if (t.ok) { char s[8] = ""; char n[4]; if (t.hour < 10) cat_(s, "0"); itoa_(t.hour, n); cat_(s, n); cat_(s, ":"); if (t.min < 10) cat_(s, "0"); itoa_(t.min, n); cat_(s, n);
        gfx_text2x(BOT_X0 + BOT_W / 2 - 30, BOT_Y0 + 100, s, RGB(120, 120, 170)); }
    gfx_textc(BOT_X0, BOT_Y0 + 222, BOT_W, "Tap or press a button to wake", RGB(80, 80, 120));
}
