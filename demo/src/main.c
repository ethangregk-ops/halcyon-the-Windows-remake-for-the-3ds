/* Halcyon's first version (1.1) as a program of the 3DS's own system, with libctru: the demo.
 * platform.h's side of things. It needs little memory, no card and no internet. */
#include <3ds.h>
#include <string.h>
#include <time.h>
#define u8 h_u8
#define u16 h_u16
#define u32 h_u32
#define s8 h_s8
#define s16 h_s16
#define s32 h_s32
#define vu8 h_vu8
#define vu16 h_vu16
#define vu32 h_vu32
#define memset hal_memset
#define memcpy hal_memcpy
#include "ui.h"
#include "hsys.h"
#undef memset
#undef memcpy
#undef u8
#undef u16
#undef u32
#undef s8
#undef s16
#undef s32
#undef vu8
#undef vu16
#undef vu32
/* set here, so that libctru doesn't share out whatever a console gives */
unsigned long __ctru_heap_size = 2 << 20, __ctru_linear_heap_size = 6 << 20;
h_u16 wallpaper_buf[VW * VH]; static h_u16 fb[VW * VH];
static u64 tick0; static int quitting, cpu_new, snd_ok, mcu_ok, ptm_ok;

h_u32 plat_ms(void) { return (h_u32)((svcGetSystemTick() - tick0) / 268112); }
void plat_sleep_ms(h_u32 ms) { svcSleepThread((s64)ms * 1000000); }
h_u32 plat_buttons(void) { return hidKeysHeld() & 0xFFF; }                 /* the same order as the hardware's */
static int dead(int v) { if (v > -18 && v < 18) return 0; v = (v - (v > 0 ? 17 : -17)) * 1024 / 135; return v > 1024 ? 1024 : v < -1024 ? -1024 : v; }
void plat_input(Input *in) {
    hidScanInput(); u32 k = hidKeysHeld(); circlePosition c; hidCircleRead(&c);
    in->held = k & 0xFFF; in->cx = dead(c.dx); in->cy = dead(c.dy); in->touch = (k & KEY_TOUCH) != 0;
    if (in->touch) { touchPosition t; hidTouchRead(&t); in->tx = t.px; in->ty = t.py; }
}
void plat_rtc(RtcTime *t) {
    time_t n = time(0); struct tm *m = gmtime(&n); t->ok = m != 0; if (!m) return;      /* the system keeps local time */
    t->hour = m->tm_hour; t->min = m->tm_min; t->sec = m->tm_sec; t->day = m->tm_mday; t->month = m->tm_mon + 1; t->year = m->tm_year + 1900;
}
int plat_battery(void) {
    static int pct = -1; static h_u32 at; static int asked; h_u32 now = plat_ms(); u8 v = 0; if (asked && now - at < 5000) return pct;
    asked = 1; at = now; pct = -1;
    if (mcu_ok && R_SUCCEEDED(MCUHWC_GetBatteryLevel(&v)) && v <= 100) pct = v; else if (ptm_ok && R_SUCCEEDED(PTMU_GetBatteryLevel(&v))) pct = v >= 5 ? 100 : v * 20;
    return pct;
}
const char *plat_model(void) { return cpu_new ? "New Nintendo 3DS family" : "Nintendo 3DS family"; }
const char *plat_cpu(void) { return cpu_new ? "ARM11 MPCore x4" : "ARM11 MPCore x2"; }
int plat_ram_mb(void) { return cpu_new ? 256 : 128; }
void plat_power(int reboot) { (void)reboot; quitting = 1; }

/* sound: CSND plays from linear memory */
#define POOL (640 * 1024)
static u8 *pool; static u32 used;
const void *plat_sound_prepare(const void *pcm, h_u32 n) {
    if (!snd_ok || used + n > POOL) return 0;
    u8 *d = pool + used; memcpy(d, pcm, n); used += (n + 31) & ~31u; CSND_FlushDataCache(d, n); return d;
}
void plat_sound_play(const void *pcm, h_u32 n, h_u32 rate, int vol) {
    static int k; if (!snd_ok || !pcm || !n) return;
    csndPlaySound(8 + k, SOUND_FORMAT_16BIT | SOUND_ONE_SHOT, rate, vol / 100.0f, 0, (void *)pcm, 0, n); k = (k + 1) & 3;
}

/* the system's framebuffers stand on their side: 240 pixels a column, from the bottom */
static void put(gfxScreen_t s, int x0, int y0, int w) {
    u16 *d = (u16 *)gfxGetFramebuffer(s, GFX_LEFT, 0, 0);
    for (int by = 0; by < 240; by += 8) for (int x = 0; x < w; x++) {
        const h_u16 *p = fb + (y0 + by) * VW + x0 + x; u16 *q = d + x * 240 + 239 - by;
        for (int i = 0; i < 8; i++) q[-i] = p[i * VW];
    }
}
void plat_present(void) { put(GFX_TOP, 0, 0, 400); put(GFX_BOTTOM, BOT_X0, BOT_Y0, BOT_W); gfxFlushBuffers(); gfxSwapBuffers(); gspWaitForVBlank(); }

static void splash(int pct) {                                               /* 1.1's own */
    gfx_noclip();
    gfx_vgrad(0, 0, VW, VH, RGB(24, 30, 64), RGB(150, 84, 110));
    gfx_disc(200, 104, 30, RGB(252, 214, 130));
    gfx_disc(200, 104, 24, RGB(255, 232, 170));
    gfx_fill(0, 110, VW, 130, RGB(36, 48, 88));
    for (int i = 0; i < 6; i++) gfx_hline(200 - 28 + i * 3, 116 + i * 5, 56 - i * 6, RGB(250, 200, 130));
    gfx_text2x(200 - 42, 170, "Halcyon", C_WHITE);
    gfx_textc(0, 196, VW, "a calm little operating environment", RGB(200, 200, 230));
    gfx_fill(BOT_X0, BOT_Y0, BOT_W, 240, RGB(20, 26, 48));
    gfx_rect(BOT_X0 + 60, BOT_Y0 + 110, 200, 12, RGB(200, 200, 230));
    gfx_fill(BOT_X0 + 62, BOT_Y0 + 112, 196 * pct / 100, 8, C_TITLE2);
    gfx_textc(BOT_X0, BOT_Y0 + 130, BOT_W, pct < 100 ? "Starting..." : "Ready", RGB(200, 200, 230));
    plat_present();
}
static aptHookCookie cookie;
static void on_apt(APT_HookType h, void *p) { (void)p; if (h == APTHOOK_ONRESTORE || h == APTHOOK_ONWAKEUP) ui_dirty(); }
int main(void) {
    tick0 = svcGetSystemTick(); gfx_fb = fb;
    gfxInit(GSP_RGB565_OES, GSP_RGB565_OES, false); { bool n = false; APT_CheckNew3DS(&n); cpu_new = n; }
    pool = linearAlloc(POOL); snd_ok = pool && R_SUCCEEDED(csndInit()); mcu_ok = R_SUCCEEDED(mcuHwcInit()); ptm_ok = R_SUCCEEDED(ptmuInit());
    aptHook(&cookie, on_apt, 0);
    splash(10); hsys_mount(); splash(60); ui_init(); splash(100); plat_sleep_ms(500);
    h_u32 last = plat_ms(); int need = 1;
    while (aptMainLoop() && !quitting) {
        Input in; memset(&in, 0, sizeof in); plat_input(&in); h_u32 now = plat_ms(); int steps = 0;
        while (now - last >= 16 && steps < 6 && !quitting) { last += 16; need |= ui_step(&in, last); steps++; }
        if (steps == 6) last = now;
        if (need) { ui_render(); plat_present(); need = 0; } else gspWaitForVBlank();
    }
    aptUnhook(&cookie); if (snd_ok) csndExit(); if (mcu_ok) mcuHwcExit(); if (ptm_ok) ptmuExit(); gfxExit(); return 0;
}
