/* Halcyon, the app edition: Halcyon's desktop as a program of the 3DS's own system, with libctru.
 * Everything src/arm11 does with the hardware itself is asked of the system here. */
#include "ctr.h"
#include <malloc.h>
#include <setjmp.h>
#include <time.h>

h_u32 __stacksize__ = 256 * 1024;
unsigned long __ctru_linear_heap_size = 35u << 18;    /* 8.75 MB */           /* the rest is plat_heap */

int  ui_step(const Input *in, h_u32 now_ms); void ui_draw_now(void); int ui_render_top(void); void ui_init(void);
void apps_boot_screen(void); int hsys_mount(void); void ui_draw_boot(int pct); void ui_dirty(void);
h_u16 wallpaper_buf[VW * VH];
static h_u16 fb[VW * VH];
static int quitting, cpu_new;
static jmp_buf again; static int can_again;
volatile h_u32 plat_heartbeat;

/* ---------------- time ---------------- */
static u64 tick0;
h_u32 plat_ms(void) { return (h_u32)((svcGetSystemTick() - tick0) / 268112); }       /* 268,111,856 ticks a second */
void plat_sleep_ms(h_u32 ms) { svcSleepThread((s64)ms * 1000000); }
void plat_rtc(RtcTime *t) {
    time_t n = time(0); struct tm *m = gmtime(&n);                                    /* the system keeps local time */
    t->ok = m != 0; if (!m) return;
    t->hour = m->tm_hour; t->min = m->tm_min; t->sec = m->tm_sec; t->day = m->tm_mday; t->month = m->tm_mon + 1; t->year = m->tm_year + 1900;
}

/* ---------------- buttons, Circle Pad, stylus ---------------- */
static int dead(int v) { if (v > -18 && v < 18) return 0; v = (v - (v > 0 ? 17 : -17)) * 1024 / 135; return v > 1024 ? 1024 : v < -1024 ? -1024 : v; }
void plat_input(Input *in) {
    hidScanInput();
    u32 k = hidKeysHeld(); in->held = k & 0xFFF;                                     /* the same order as the hardware's */
    circlePosition c; hidCircleRead(&c); in->cx = dead(c.dx); in->cy = dead(c.dy);
    in->touch = (k & KEY_TOUCH) != 0; if (in->touch) { touchPosition t; hidTouchRead(&t); in->tx = t.px; in->ty = t.py; }
}
h_u32 plat_buttons(void) { hidScanInput(); return hidKeysHeld() & 0xFFF; }
static int cs_x0, cs_y0;
void plat_extra(PlatExtra *e) {
    memset(e, 0, sizeof *e); if (!cpu_new) return;
    u32 k = hidKeysHeld(); circlePosition c; hidCstickRead(&c);
    e->ok = 1; e->raw[0] = 0x80; e->raw[1] = (k & KEY_ZR ? EXTRA_ZR : 0) | (k & KEY_ZL ? EXTRA_ZL : 0);
    int x = c.dx - cs_x0, y = c.dy - cs_y0; e->cx = x > 127 ? 127 : x < -128 ? -128 : x; e->cy = y > 127 ? 127 : y < -128 ? -128 : y;
}
void plat_cstick_center(void) { circlePosition c; if (cpu_new) { hidCstickRead(&c); cs_x0 = c.dx; cs_y0 = c.dy; } }

/* ---------------- screens: the system's framebuffers stand on their side, 240 pixels a column, from the bottom ---------------- */
static void put(gfxScreen_t s, int x0, int y0, int w) {
    static u64 shown[2]; if (svcGetSystemTick() - shown[s] < 4500000) gspWaitForVBlank();   /* the last picture isn't up yet: the other buffer is still on screen */
    u16 *d = (u16 *)gfxGetFramebuffer(s, GFX_LEFT, 0, 0);
    for (int by = 0; by < 240; by += 8)                                              /* 8 lines at a time: far fewer cache misses */
        for (int x = 0; x < w; x++) {
            const h_u16 *p = fb + (y0 + by) * VW + x0 + x; u16 *q = d + x * 240 + 239 - by;
            q[0] = p[0]; q[-1] = p[VW]; q[-2] = p[2 * VW]; q[-3] = p[3 * VW]; q[-4] = p[4 * VW]; q[-5] = p[5 * VW]; q[-6] = p[6 * VW]; q[-7] = p[7 * VW];
        }
    GSPGPU_FlushDataCache(d, (u32)w * 240 * 2); gfxScreenSwapBuffers(s, false); shown[s] = svcGetSystemTick();
}
void plat_present(void) { put(GFX_TOP, 0, 0, 400); put(GFX_BOTTOM, BOT_X0, BOT_Y0, BOT_W); }
void plat_present_top(void) { put(GFX_TOP, 0, 0, 400); }
void plat_present_stereo(const h_u16 *right) { (void)right; plat_present(); }
void plat_brightness(int level) { (void)level; }                                     /* the HOME Menu's own setting */

/* ---------------- sound: the CSND unit reads linear memory ---------------- */
#define SND_POOL (640 * 1024)
#define SND_SCRATCH (256 * 1024)
#define RING_MAX (64 * 1024)
#define SND_AREA (2u << 20)
static int snd_ok; static u8 *pool, *scratch, *area; static s16 *ring; static u32 pool_used;
static void flush(const void *p, u32 n) { if (snd_ok && n) CSND_FlushDataCache(p, n); }
const void *plat_sound_prepare(const void *pcm, h_u32 n) {
    if (!pool || pool_used + n > SND_POOL) return 0;
    u8 *d = pool + pool_used; memcpy(d, pcm, n); pool_used += (n + 31) & ~31u; flush(d, n); return d;
}
const void *plat_sound_slot(int k, const void *pcm, h_u32 n) { (void)k; (void)pcm; (void)n; return 0; }
const void *plat_sound_scratch(const void *pcm, h_u32 n) { if (!scratch) return 0; if (n > SND_SCRATCH) n = SND_SCRATCH; memcpy(scratch, pcm, n); flush(scratch, n); return scratch; }
void plat_sound_play(const void *pcm, h_u32 n, h_u32 rate, int vol) {
    static int k; if (!snd_ok || !pcm || !n) return;
    csndPlaySound(8 + k, SOUND_FORMAT_16BIT | SOUND_ONE_SHOT, rate, vol / 100.0f, 0, (void *)pcm, 0, n); k = (k + 1) & 3;
}
void plat_sound_flush(void) { flush(area, area ? SND_AREA : 0); }
void *plat_sound_area(h_u32 *n) { *n = area ? SND_AREA : 0; return area; }
/* Streaming: two channels run round the ring. Where they are is worked out from the time: the console's one clock drives both. */
static struct { int on, stereo; u32 frames, rate, div, vol; u64 t0; u32 lap0; } st;
static void ring_go(void) {
    float v = st.vol / 100.0f; u32 n = st.frames * 2;
    if (snd_ok) for (int c = 0; c <= st.stereo; c++) {
        s16 *d = ring + (u32)c * st.frames; csndPlaySound(12 + c, SOUND_FORMAT_16BIT | SOUND_REPEAT, st.rate, v, st.stereo ? (c ? 1.0f : -1.0f) : 0, d, d, n);
    }
    st.t0 = svcGetSystemTick();
}
static void ring_halt(void) { if (snd_ok) { CSND_SetPlayState(12, 0); CSND_SetPlayState(13, 0); csndExecCmds(true); } }
h_s16 *plat_stream_start(h_u32 rate, int stereo, h_u32 frames, int vol) {
    static h_s16 none[2 * 64]; plat_stream_stop(); if (!ring) return none;
    if (frames > RING_MAX) frames = RING_MAX; if (rate < 4000) rate = 4000;
    st.frames = frames; st.rate = rate; st.stereo = stereo != 0; st.vol = vol; st.div = 0x3FEC3FC / rate; st.lap0 = 0;
    memset(ring, 0, RING_MAX * 4); flush(ring, RING_MAX * 4); ring_go(); st.on = 1; return ring;
}
h_u32 plat_stream_pos(void) { return st.on ? st.lap0 + (h_u32)((svcGetSystemTick() - st.t0) / 4 / st.div) : 0; }
void plat_stream_commit(void) { if (st.on) flush(ring, st.frames * (st.stereo ? 4 : 2)); }
void plat_stream_volume(int vol) {
    if (!st.on) return; st.vol = vol; if (!snd_ok) return; float v = vol / 100.0f;
    for (int c = 0; c <= st.stereo; c++) { u32 w = CSND_VOL(v, st.stereo ? (c ? 1.0f : -1.0f) : 0); CSND_SetVol(12 + c, w, w); }
    csndExecCmds(true);
}
void plat_stream_stop(void) { if (st.on) ring_halt(); st.on = 0; }
int plat_audio_out(int m) { (void)m; return plat_headphones_in() ? 2 : 1; }           /* the system switches it */
int plat_headphones_in(void) { bool in = false; return snd_ok && R_SUCCEEDED(DSP_GetHeadphoneStatus(&in)) && in; }

/* the HOME Menu, or the lid: the sound waits, and carries on from the start of the ring's next lap */
static aptHookCookie cookie; static int halted;
static void on_apt(APT_HookType h, void *p) {
    (void)p;
    if ((h == APTHOOK_ONSUSPEND || h == APTHOOK_ONSLEEP) && !halted) { halted = 1; if (st.on) { u32 at = plat_stream_pos(); st.lap0 = (at / st.frames + 1) * st.frames; ring_halt(); } }
    if ((h == APTHOOK_ONRESTORE || h == APTHOOK_ONWAKEUP) && halted) { halted = 0; if (st.on) ring_go(); ui_dirty(); }
}

/* ---------------- memory ---------------- */
#define HEAP_LEAST 68                                         /* MB: with less, Video and Web have no room */
u32 *soc; static u8 *heap, *big; static u32 heap_n;
extern unsigned long __ctru_heap_size;
/* Some consoles start a program with a limit of 64 MB although 124 MB are set aside for programs. Before libctru
 * shares the memory out, ask the kernel to raise this program's limit to what is free there. Luma's system module
 * sets the limit back when the program ends. The region's size comes from Luma; without it nothing is changed. */
static s64 region; static Result raise_rc = 1;
extern u32 __ctru_heap, __ctru_linear_heap; extern char *fake_heap_start, *fake_heap_end; void mappableInit(u32 a, u32 b);
static Result heap_rc = 1, lin_rc = 1;
void __wrap___system_allocateHeaps(void) {                       /* in place of libctru's, which stops the program when a size doesn't fit */
    Handle h = 0; ResourceLimitType ty = RESLIMIT_COMMIT; s64 max = 0, now = 0, used = 0;
    if (R_FAILED(svcGetSystemInfo(&region, 0x10000, 0x80))) region = 0;
    if (R_SUCCEEDED(svcGetResourceLimit(&h, CUR_PROCESS_HANDLE))) {
        if (R_SUCCEEDED(svcGetResourceLimitLimitValues(&max, h, &ty, 1)) && R_SUCCEEDED(svcGetResourceLimitCurrentValues(&now, h, &ty, 1)) &&
            region > max && region <= (256 << 20) && R_SUCCEEDED(svcGetSystemInfo(&used, 0, 1)) && used >= now) {
            u32 to = (u32)(region - (used - now)) & ~0xFFFu;            /* what others hold there stays theirs */
            if (to > (u32)max) { s64 v = (s64)(to | (u64)to << 32); raise_rc = svcSetResourceLimitValues(h, &ty, &v, 1); }  /* the high word: the size the system reports */
            svcGetResourceLimitLimitValues(&max, h, &ty, 1);
        }
        svcCloseHandle(h);
    }
    lin_rc = svcControlMemory(&__ctru_linear_heap, 0, 0, __ctru_linear_heap_size, MEMOP_ALLOC_LINEAR, MEMPERM_READ | MEMPERM_WRITE);   /* first: it must be in one piece */
    if (R_FAILED(lin_rc)) svcBreak(USERBREAK_PANIC);
    u32 room = max > now ? (u32)(max - now) & ~0xFFFu : 0, n = room > __ctru_linear_heap_size ? room - __ctru_linear_heap_size : 0;
    if (n > OS_HEAP_AREA_END - OS_HEAP_AREA_BEGIN) n = OS_HEAP_AREA_END - OS_HEAP_AREA_BEGIN;   /* 96 MB of addresses: the kernel refuses more */
    for (; n >= (4u << 20); n -= 1u << 20) if (R_SUCCEEDED(heap_rc = svcControlMemory(&__ctru_heap, OS_HEAP_AREA_BEGIN, 0, n, MEMOP_ALLOC, MEMPERM_READ | MEMPERM_WRITE))) break;
    if (R_FAILED(heap_rc)) svcBreak(USERBREAK_PANIC);
    __ctru_heap_size = n;
    mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);
    fake_heap_start = (char *)__ctru_heap; fake_heap_end = fake_heap_start + n;
}
void *plat_heap(h_u32 *n) { *n = heap_n; return heap; }
void *plat_big_area(h_u32 *n) { *n = 4u << 20; return big; }
u8 *plat_js_area(h_u32 *n) { *n = 0; return 0; }
void plat_js_call(void (*f)(void *), void *a) { f(a); }

/* ---------------- the console ---------------- */
extern void app_rng_bad(void);
static int ps_ok, sslc_ok, mcu_ok, ptm_ok;
void plat_random(h_u8 *o, h_u32 n) {
    static int told; int good = 0;
    for (u32 i = 0; i < n; i++) o[i] = (u8)(svcGetSystemTick() >> (i & 7));
    for (u32 at = 0; at < n;) {
        u8 a[64]; u32 k = n - at < sizeof a ? n - at : sizeof a; good = 0;
        if (ps_ok && R_SUCCEEDED(PS_GenerateRandomBytes(a, k))) { for (u32 i = 0; i < k; i++) o[at + i] ^= a[i]; good = 1; }
        if (sslc_ok && R_SUCCEEDED(sslcGenerateRandomData(a, k))) { for (u32 i = 0; i < k; i++) o[at + i] ^= a[i]; good = 1; }
        if (!good) break; at += k;
    }
    if (n && !good && !told) { told = 1; app_rng_bad(); }
}
int plat_battery(void) {
    u8 v = 0; if (mcu_ok && R_SUCCEEDED(MCUHWC_GetBatteryLevel(&v)) && v <= 100) return v;
    if (ptm_ok && R_SUCCEEDED(PTMU_GetBatteryLevel(&v))) return v >= 5 ? 100 : v * 20;
    return -1;
}
const char *plat_model(void) { return cpu_new ? "New Nintendo 3DS family" : "Nintendo 3DS family"; }
const char *plat_cpu(void) { return cpu_new ? "ARM11 MPCore 804 MHz + L2" : "ARM11 MPCore 268 MHz"; }
int plat_ram_mb(void) { return cpu_new ? 256 : 128; }
h_u32 plat_events(void) { return 0; }                                                 /* HOME, POWER and the lid are the system's */
void plat_sleep(void) {}
void plat_power(int reboot) { (void)reboot; quitting = 1; }
/* not in the demo: the cameras and the microphone */
int plat_cam_start(int w, char *m) { (void)w; strcpy(m, "not in the demo"); return 0; }
const h_u32 *plat_cam_frame(h_u32 *s) { (void)s; return 0; }
const h_u32 *plat_cam_big(char *m) { strcpy(m, "not in the demo"); return 0; }
void plat_cam_stop(void) {}
void plat_cam_info(char *o) { o[0] = 0; }
int plat_mic_start(void) { return 0; }
h_u32 plat_mic_stop(void) { return 0; }
const h_s16 *plat_mic_data(h_u32 *n, int *p) { static h_s16 z; *n = 0; *p = 0; return &z; }
int plat_mic_silent(void) { return 1; }
h_u32 plat_rec_max(void) { return 0; }
void plat_mic_diag(char *o) { o[0] = 0; }

/* the blue screen (Halcyon's own stops; a real crash is shown by Luma) */
int plat_crash_wait(int can_continue, int can_wait) {
    plat_present(); plat_present(); while (plat_buttons()) gspWaitForVBlank();
    while (aptMainLoop()) {
        gspWaitForVBlank(); h_u32 b = plat_buttons();
        if (can_continue && can_again && (b & BTN_A)) return 1; if (can_wait && (b & BTN_B)) return 2; if (b & BTN_START) return 0;
    }
    return 0;
}
static void leave(void) {
    aptUnhook(&cookie); plat_stream_stop(); app_net_exit(); if (snd_ok) csndExit(); dspExit();
    if (ps_ok) psExit(); if (sslc_ok) sslcExit(); if (mcu_ok) mcuHwcExit(); if (ptm_ok) ptmuExit(); gfxExit();
}
void plat_crash_resume(void) { if (can_again) longjmp(again, 1); leave(); exit(0); }
void app_fatal_exit(void) { leave(); exit(0); }

/* ---------------- start and main loop ---------------- */
static void stop_msg(const char *a, const char *b) {
    char m[96]; s64 max = 0, now = 0; Handle h = 0; ResourceLimitType ty = RESLIMIT_COMMIT;
    if (R_SUCCEEDED(svcGetResourceLimit(&h, CUR_PROCESS_HANDLE))) { svcGetResourceLimitLimitValues(&max, h, &ty, 1); svcGetResourceLimitCurrentValues(&now, h, &ty, 1); svcCloseHandle(h); }
    snprintf(m, sizeof m, "app %luK, used %luK, heap %luK, linear %luK", (u32)(max >> 10), (u32)(now >> 10), (u32)(__ctru_heap_size >> 10), (u32)(linearSpaceFree() >> 10));
    memset(fb, 0, sizeof fb); gfx_noclip(); gfx_textc(BOT_X0, BOT_Y0 + 200, BOT_W, m, RGB(160, 160, 180));
    s64 lv = 0; if (R_FAILED(svcGetSystemInfo(&lv, 0x10000, 0))) lv = 0;                 /* how the console was started: the kernel's layout, and Luma's version */
    snprintf(m, sizeof m, "mode %lu, areas %lu+%lu+%lu MB, Luma %lu.%lu", OS_KernelConfig->app_memtype, OS_KernelConfig->memregion_sz[0] >> 20, OS_KernelConfig->memregion_sz[1] >> 20, OS_KernelConfig->memregion_sz[2] >> 20, (u32)(lv >> 24) & 255, (u32)(lv >> 16) & 255);
    gfx_textc(BOT_X0, BOT_Y0 + 214, BOT_W, m, RGB(160, 160, 180));
    snprintf(m, sizeof m, "set aside %luK, raise %08lX, got %luM", (u32)(region >> 10), (u32)raise_rc, heap_n >> 20); gfx_textc(BOT_X0, BOT_Y0 + 186, BOT_W, m, RGB(160, 160, 180));
    gfx_textc(BOT_X0, BOT_Y0 + 90, BOT_W, "Halcyon can't start", RGB(255, 200, 90));
    gfx_textc(BOT_X0, BOT_Y0 + 112, BOT_W, a, 0xFFFF); gfx_textc(BOT_X0, BOT_Y0 + 126, BOT_W, b, 0xFFFF); gfx_textc(BOT_X0, BOT_Y0 + 170, BOT_W, "START: back to the HOME Menu", RGB(160, 160, 180));
    if (cpu_new) gfx_textc(BOT_X0, BOT_Y0 + 154, BOT_W, "A: start Halcyon again", RGB(160, 160, 180));
    while (aptMainLoop()) {
        plat_present(); h_u32 b = plat_buttons(); if (b & BTN_START) break;
        if (cpu_new && (b & BTN_A)) { aptSetChainloaderToSelf(); break; }        /* the HOME Menu may give a second start more */
    }
}
static void splash(int pct) { ui_draw_boot(pct); plat_present(); }
int main(void) {
    tick0 = svcGetSystemTick(); gfx_fb = fb;
    gfxInit(GSP_RGB565_OES, GSP_RGB565_OES, false);
    { bool n = false; APT_CheckNew3DS(&n); cpu_new = n; } osSetSpeedupEnable(true);
    soc = memalign(4096, 0x100000); free(malloc(300 << 10));                       /* the sockets' memory, and some for the C library, come first */
    for (u32 mb = 94; mb >= HEAP_LEAST && !heap; mb--) { heap = memalign(4096, mb << 20); heap_n = heap ? mb << 20 : 0; }
    big = linearAlloc(4u << 20);
#ifdef TEST_STOP
    big = 0;
#endif
    if (!heap || !big) { stop_msg(cpu_new ? "There isn't enough free memory." : "This demo needs a New 3DS (or New 2DS):", cpu_new ? "" : "an older one doesn't have the memory for it."); gfxExit(); return 0; }
    pool = linearAlloc(SND_POOL); scratch = linearAlloc(SND_SCRATCH); ring = linearAlloc(RING_MAX * 4); area = linearAlloc(SND_AREA);
    snd_ok = pool && scratch && ring && R_SUCCEEDED(csndInit());
    dspInit(); ps_ok = R_SUCCEEDED(psInit()); sslc_ok = R_SUCCEEDED(sslcInit(0)); mcu_ok = R_SUCCEEDED(mcuHwcInit()); ptm_ok = R_SUCCEEDED(ptmuInit()); acInit();
    aptHook(&cookie, on_apt, 0);
    hsys_mount(); splash(20); apps_boot_screen(); splash(60);
    ui_init(); splash(100); plat_sleep_ms(300);
    bsod_ui_ready();
    if (setjmp(again)) ui_recover();
    can_again = 1;
    static h_u32 last; static int need; last = plat_ms(); need = 1;
    while (aptMainLoop() && !quitting) {
        plat_heartbeat++; app_net_tick();
        Input in; memset(&in, 0, sizeof in); plat_input(&in);
        h_u32 now = plat_ms(); int steps = 0;
        while (now - last >= 16 && steps < 6 && !quitting) { last += 16; need |= ui_step(&in, last); steps++; }
        if (steps == 6) last = now;
        if (need & 1) ui_draw_now(); else if (need & 2) { if (ui_render_top()) plat_present_top(); else ui_draw_now(); } else gspWaitForVBlank();
        need = 0;
    }
    leave(); return 0;
}
