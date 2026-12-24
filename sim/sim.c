/* Host simulator: runs the same Halcyon code and dumps screenshots.
 * Usage: sim SCRIPT OUTPREFIX
 * Script lines:  <frames> <buttons...>   |  shot   |  # comment
 * Buttons: A B X Y L R START SELECT UP DOWN LEFT RIGHT */
#include <stdio.h>

#include <stdlib.h>
extern int fseek(FILE *, long, int); extern long ftell(FILE *);
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_END 2
#endif
extern char *strstr(const char *, const char *);
extern int memcmp(const void *, const void *, __SIZE_TYPE__);
extern int sscanf(const char *, const char *, ...); extern char *strtok(char *, const char *); extern char *strchr(const char *, int); extern int strcmp(const char *, const char *); extern int strncmp(const char *, const char *, __SIZE_TYPE__); extern __SIZE_TYPE__ strlen(const char *);
#include "../src/common/ui.h"
#include "../src/common/hsys.h"
#include "../src/common/net.h"

u16 wallpaper_buf[VW * VH];
static u16 fb[VW * VH];
static u32 ms;
static int shots;
static const char *prefix;

u32 plat_buttons(void) { return 0; }
void plat_input(Input *in) { (void)in; }
void plat_sleep_ms(u32 ms) { (void)ms; }
const void *plat_sound_prepare(const void *pcm, u32 bytes) { (void)bytes; return pcm; }
static const void *snd_base[16]; static int nsnd_seen;
void plat_sound_play(const void *pcm, u32 bytes, u32 rate, int vol) {
    printf("[sound %u bytes @%u Hz vol %d]\n", bytes, rate, vol); (void)snd_base; (void)nsnd_seen; }
#include "../src/common/bsod.h"
int plat_crash_wait(int c, int w) { (void)c; (void)w; exit(0); }
volatile u32 plat_heartbeat;
static int sim_aout;
static s16 sim_rec[16364 * 30]; static u32 sim_rec_t0; static int sim_mic;
int plat_mic_start(void) { sim_mic = 1; sim_rec_t0 = ms; return 11901; }
static u32 sim_rec_n(void) { u32 n = sim_mic ? (ms - sim_rec_t0) * 11901 / 1000 : 0; if (n > sizeof sim_rec / 2) n = sizeof sim_rec / 2;
    for (u32 i = 0; i < n; i++) { int v = (int)((i * 37) % 200) - 100; sim_rec[i] = (s16)(v * 80 * (1 + (i / 3000) % 4)); } return n; }
static u32 sim_last_n;
u32 plat_mic_stop(void) { sim_last_n = sim_rec_n(); sim_mic = 0; return sim_last_n; }
const s16 *plat_mic_data(u32 *n, int *peak) { *n = sim_mic ? sim_rec_n() : sim_last_n; *peak = 12000; return sim_rec; }
int plat_mic_silent(void) { return 0; }
u32 plat_rec_max(void) { return sizeof sim_rec / 2; }
void plat_mic_diag(char *o) { snprintf(o, 256, "%s", "words 16000 0/FFFF 0 range -8000..8000 cnt 8106 ov 0 i2s E000D820 tsc 80 00 0B 37 80 | A -900..870 avg 120 jump 40 | B -16384..16383 avg 8100 jump 9000 bits FFFFFFFF"); }
int plat_headphones_in(void) { return getenv("SIM_HP") != 0; }
int plat_audio_out(int m) { if (m >= 0) sim_aout = m; return sim_aout ? sim_aout : plat_headphones_in() ? 2 : 1; }
void plat_crash_resume(void) { exit(0); }
static int sim_tick;
u32 plat_ms(void) { if (sim_tick) ms++; return ms; }
/* streaming sound: the position follows the simulated clock; SIM_PCM=file records what plays */
static s16 sim_ring[2 * 65536]; static u32 sim_st_frames, sim_st_rate, sim_st_t0, sim_st_on, sim_st_stereo, sim_st_dumped;
s16 *plat_stream_start(u32 rate, int stereo, u32 frames, int volume) {
    (void)volume; if (frames > 65536) frames = 65536;
    memset(sim_ring, 0, sizeof sim_ring); sim_st_frames = frames; sim_st_rate = rate; sim_st_t0 = ms; sim_st_on = 1; sim_st_stereo = stereo; sim_st_dumped = 0;
    printf("[stream %u Hz %s, ring %u]\n", rate, stereo ? "stereo" : "mono", frames);
    return sim_ring;
}
u32 plat_stream_pos(void) { return sim_st_on ? (u32)((unsigned long long)(ms - sim_st_t0) * sim_st_rate / 1000) : 0; }
void plat_stream_commit(void) {
    static FILE *f; const char *e = getenv("SIM_PCM"); if (!e || !sim_st_on) return;
    if (!f) f = fopen(e, "wb");
    u32 p = plat_stream_pos();                       /* record what has played since the last commit */
    while (sim_st_dumped < p) { u32 i = sim_st_dumped % sim_st_frames; fwrite(&sim_ring[i], 2, 1, f); sim_st_dumped++; }
}
void plat_stream_volume(int v) { (void)v; }
void plat_stream_stop(void) { if (sim_st_on) printf("[stream stop]\n"); sim_st_on = 0; }
void plat_rtc(RtcTime *t) { u32 s = 10 * 3600 + 9 * 60 + ms / 1000; t->ok = 1; t->hour = s / 3600 % 24; t->min = s / 60 % 60; t->sec = s % 60; t->day = getenv("SIM_DAY") ? atoi(getenv("SIM_DAY")) : 17; t->month = 12; t->year = 2026; }
int plat_battery(void) { return 82; }
/* cameras: a moving test pattern (colour bars, a bouncing square, the camera's number) */
static int sim_cam = -1; static u32 sim_cam_buf[38400], sim_cam_seq;
int plat_cam_start(int which, char *msg) { msg[0] = 0; sim_cam = which; sim_cam_seq = 0; return 1; }
void plat_cam_stop(void) { sim_cam = -1; }
void plat_cam_info(char *o) { o[0] = 0; cat_(o, "simulated camera"); }
static u32 sim_bigcam[640 * 480 / 2];
const u32 *plat_cam_big(char *msg) {                 /* a sharper test pattern: fine stripes at the double size */
    msg[0] = 0; if (sim_cam < 0) { cat_(msg, "the camera isn't on"); return 0; }
    for (int y = 0; y < 480; y++) for (int x = 0; x < 640; x += 2) { u8 Y = (u8)(((x / 4 + y / 4) & 1) ? 220 : 40); if (y > 320) Y = (u8)(16 + x * 219 / 640); sim_bigcam[y * 320 + x / 2] = (u32)Y | 128u << 8 | (u32)Y << 16 | 128u << 24; }
    return sim_bigcam;
}
const u32 *plat_cam_frame(u32 *s) {
    if (sim_cam < 0) return 0;
    u32 f = ms / 66; if (f == sim_cam_seq && sim_cam_seq) { *s = f; return sim_cam_buf; }
    sim_cam_seq = f;
    static const u8 bars[8][3] = { {235,128,128}, {210,16,146}, {170,166,16}, {145,54,34}, {106,202,222}, {81,90,240}, {41,240,110}, {16,128,128} };
    int bx = (int)(f * 5 % 280), by = (int)(f * 3 % 200);
    for (int y = 0; y < 240; y++) for (int x = 0; x < 320; x += 2) {
        int b = ((x + (int)f * 2) / 40) % 8; u8 Y = bars[b][0], U = bars[b][1], V = bars[b][2];
        if (y > 160) { Y = (u8)(16 + (x * 219 / 320)); U = V = 128; }
        if (x >= bx && x < bx + 40 && y >= by && y < by + 40) { Y = sim_cam ? 60 : 200; U = 90; V = 200; }
        sim_cam_buf[y * 160 + x / 2] = (u32)Y | (u32)U << 8 | (u32)Y << 16 | (u32)V << 24;
    }
    *s = f; return sim_cam_buf;
}
int sim_brightness = 2; void plat_brightness(int level) { sim_brightness = level; }
const char *plat_model(void) { return "New 3DS (simulated)"; }
const char *plat_cpu(void) { return "ARM11 MPCore x4 804MHz"; }
int plat_ram_mb(void) { return 256; }
u8 *plat_js_area(u32 *size) { static u8 *a; if (getenv("SIM_OLD")) return 0; if (!a) a = malloc(112u << 20); *size = 112u << 20; return a; }
void plat_js_call(void (*f)(void *), void *arg) { f(arg); }
void *plat_heap(u32 *size) { static u8 *h; if (!h) h = malloc(110u << 20); *size = 110u << 20; return h; }
int plat_wifi_probe(WifiInfo *in, void (*log)(int, const char *)) {
    static const char *const l[] = { "Module powered, reset released, LED on", "SDIO host ready at 262 kHz",
        "CMD5    OCR 90FFFF00  functions 1", "CMD3/7  RCA 0001, selected, 16.8 MHz", "CCCR    rev 32  caps 13",
        "Bus width 4-bit (CCCR 07 = 82)", "CIS pointer 001000", "CIS     vendor 0271  product 020B",
        "Atheros wireless chip identified", "F1 FBR  interface 0  CIS 001100", "Function 1 enabled and ready, block 128",
        "CMD53 block read matches CMD52", "(simulated values - no hardware here)" };
    for (unsigned i = 0; i < sizeof l / sizeof *l; i++) log(1, l[i]);
    in->stage = 7; in->functions = 1; in->vendor = 0x0271; in->product = 0x020B; return 1; }
void plat_wifi_off(void) {}
static int sim_dropped;                       /* SIM_DROP=1: the router drops us while asleep */
int plat_wifi_connected(void) { return !sim_dropped; }
int plat_wifi_ready(void) { return 1; }
/* --- optional: real networking through a Linux TUN interface (SIM_TUN=1) --- */
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <linux/if.h>
#include <linux/if_tun.h>
extern char *getenv(const char *); extern char *strncpy(char *, const char *, __SIZE_TYPE__);
static int tunfd = -1; static u8 tun_arp[64]; static int tun_arp_pending;
static void tun_setup(void) {
    if (!getenv("SIM_TUN")) return;
    tunfd = open("/dev/net/tun", O_RDWR);
    struct ifreq ifr; memset(&ifr, 0, sizeof ifr); ifr.ifr_flags = IFF_TUN | IFF_NO_PI; strncpy(ifr.ifr_name, "htun0", IFNAMSIZ);
    if (tunfd < 0 || ioctl(tunfd, TUNSETIFF, &ifr) < 0) { printf("[tun unavailable]\n"); tunfd = -1; return; }
    static const u8 me[4] = { 10, 9, 0, 2 }, gw[4] = { 10, 9, 0, 1 }, mask[4] = { 255, 255, 255, 0 };
    memcpy(net_cfg.ip, me, 4); memcpy(net_cfg.gw, gw, 4); memcpy(net_cfg.dns, gw, 4); memcpy(net_cfg.mask, mask, 4);
    memcpy(net_cfg.gw_mac, "\xA0\xB1\xC2\xD3\xE4\xF5", 6); net_cfg.have_gw_mac = 1; net_cfg.up = 1;
}
static int tun_send(u16 t, const u8 *p, u16 n) {
    if (t == 0x0806) { if (p[7] == 1) { memcpy(tun_arp, p, 28); tun_arp[7] = 2; memcpy(tun_arp + 8, "\xA0\xB1\xC2\xD3\xE4\xF5", 6); memcpy(tun_arp + 14, p + 24, 4); memcpy(tun_arp + 18, p + 8, 10); tun_arp_pending = 1; } return 0; }
    return write(tunfd, p, n) == n ? 0 : -1;
}
static int tun_recv(u8 s[6], u16 *t, u8 *b, u16 max, u16 *n, u32 to) {
    memcpy(s, "\xA0\xB1\xC2\xD3\xE4\xF5", 6);
    if (tun_arp_pending) { tun_arp_pending = 0; memcpy(b, tun_arp, 28); *n = 28; *t = 0x0806; return 1; }
    struct pollfd pf = { tunfd, POLLIN, 0 };
    while (poll(&pf, 1, (int)to) > 0) { int r = (int)read(tunfd, b, max); if (r <= 0) break; if ((b[0] >> 4) != 4) continue; *n = (u16)r; *t = 0x0800; ms += 2; return 1; }
    ms += to; return 0;
}
/* --- tiny in-simulator router: DHCP offer/ack, ARP and ping replies --- */
static u8 q[4][1600]; static u16 qn[4], qt[4]; static int qh, qc;
void plat_net_mac(u8 m[6]) { static const u8 x[6] = { 0xCC, 0xFB, 0x65, 0x76, 0x0A, 0xF7 }; memcpy(m, x, 6); }
static u16 cs(const u8 *p, int n, unsigned s) { for (int i = 0; i + 1 < n; i += 2) s += (unsigned)(p[i] << 8 | p[i + 1]); if (n & 1) s += (unsigned)p[n - 1] << 8; while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return (u16)~s; }
static void enq(u16 t, const u8 *p, u16 n) { int i = (qh + qc) % 4; memcpy(q[i], p, n); qn[i] = n; qt[i] = t; qc++; }
int plat_net_send(const u8 d[6], u16 t, const u8 *p, u16 n) {
    if (tunfd >= 0) return tun_send(t, p, n);
    static const u8 gw[4] = { 192, 168, 1, 1 }, me[4] = { 192, 168, 1, 57 };
    (void)d; u8 r[600];
    if (t == 0x0806 && p[7] == 1 && !memcmp(p + 24, gw, 4)) { memcpy(r, p, 28); r[7] = 2; memcpy(r + 8, "\xA0\xB1\xC2\xD3\xE4\xF5", 6); memcpy(r + 14, gw, 4); memcpy(r + 18, p + 8, 10); enq(0x0806, r, 28); }
    if (t == 0x0800 && p[9] == 17 && p[22] == 0 && p[23] == 67) {                       /* DHCP */
        const u8 *b = p + 28; int type = b[242];
        memset(r, 0, 600); r[0] = 0x45; r[9] = 17; r[8] = 64; memcpy(r + 12, gw, 4); memset(r + 16, 255, 4);
        u8 *u = r + 20, *bo = u + 8; u[1] = 67; u[3] = 68;
        bo[0] = 2; bo[1] = 1; bo[2] = 6; memcpy(bo + 4, b + 4, 4); memcpy(bo + 16, me, 4); memcpy(bo + 28, b + 28, 6);
        bo[236] = 99; bo[237] = 130; bo[238] = 83; bo[239] = 99;
        u8 *o = bo + 240; *o++ = 53; *o++ = 1; *o++ = type == 1 ? 2 : 5;
        *o++ = 54; *o++ = 4; memcpy(o, gw, 4); o += 4; *o++ = 1; *o++ = 4; memcpy(o, "\xFF\xFF\xFF\x00", 4); o += 4;
        *o++ = 3; *o++ = 4; memcpy(o, gw, 4); o += 4; *o++ = 6; *o++ = 4; memcpy(o, gw, 4); o += 4;
        *o++ = 51; *o++ = 4; memcpy(o, "\x00\x01\x51\x80", 4); o += 4; *o++ = 255;
        int ul = 8 + (int)(o - bo); u[4] = (u8)(ul >> 8); u[5] = (u8)ul; int tl = 20 + ul; r[2] = (u8)(tl >> 8); r[3] = (u8)tl;
        u16 c = cs(r, 20, 0); r[10] = (u8)(c >> 8); r[11] = (u8)c; enq(0x0800, r, (u16)tl);
    }
    if (t == 0x0800 && p[9] == 1 && p[20] == 8) {                                       /* ping */
        memcpy(r, p, n); memcpy(r + 12, p + 16, 4); memcpy(r + 16, p + 12, 4); r[10] = r[11] = 0;
        u16 c = cs(r, 20, 0); r[10] = (u8)(c >> 8); r[11] = (u8)c;
        r[20] = 0; r[22] = r[23] = 0; c = cs(r + 20, n - 20, 0); r[22] = (u8)(c >> 8); r[23] = (u8)c; enq(0x0800, r, n);
    }
    return 0;
}
int plat_net_recv(u8 s[6], u16 *t, u8 *b, u16 max, u16 *n, u32 to) {
    if (tunfd >= 0) return tun_recv(s, t, b, max, n, to);
    if (!qc) { ms += to; return 0; }
    memcpy(s, "\xA0\xB1\xC2\xD3\xE4\xF5", 6); *t = qt[qh]; *n = qn[qh] < max ? qn[qh] : max; memcpy(b, q[qh], *n); qh = (qh + 1) % 4; qc--; ms += 3; return 1;
}
static u8 sim_key[32];
void plat_wifi_key(u8 out[32]) { memcpy(out, sim_key, 32); }
int plat_wifi_connect(WifiNet *n, const char *p, void (*log)(int, const char *)) {
    sim_dropped = 0;
    if (strlen(p) == 64) for (int i = 0; i < 32; i++) { unsigned v; sscanf(p + 2 * i, "%2x", &v); sim_key[i] = (u8)v; }
    else for (int i = 0; i < 32; i++) sim_key[i] = (u8)(p[i % (strlen(p) ? strlen(p) : 1)] + i);
    printf("[connect ssid='%s' pass-len=%d]\n", n->ssid, (int)strlen(p));
    log(1, "Network key derived (sim)"); log(1, "Associated with the access point (sim)");
    if (n->sec == SEC_WPA2 && strlen(p) < 8) { log(0, "Router rejected the key: check the password"); return 0; }
    log(1, "Key exchange 1/4 -> sent 2/4 (sim)"); log(1, "Key exchange 3/4 -> sent 4/4 (sim)"); log(1, "CONNECTED (simulated)"); return 1; }
int plat_wifi_scan(WifiNet *o, int max, void (*log)(int, const char *));
int plat_wifi_scan_quick(WifiNet *o, int max, void (*log)(int, const char *)) { return plat_wifi_scan(o, max, log); }
int plat_wifi_scan(WifiNet *o, int max, void (*log)(int, const char *)) {
    static const struct { const char *n; u8 ch, snr, sec; } f[] = { {"Lakeside-5", 6, 52, SEC_WPA2}, {"Cafe Guest", 1, 38, SEC_OPEN},
        {"Halcyon Test", 11, 31, SEC_WPA2}, {"", 6, 22, SEC_WPA2}, {"old-router", 3, 14, SEC_WEP} };
    log(1, "Channel list: 0B channels (simulated)"); int n = 0;
    for (unsigned i = 0; i < sizeof f / sizeof *f && n < max; i++, n++) {
        memset(&o[n], 0, sizeof o[n]); int k = 0; while (f[i].n[k]) { o[n].ssid[k] = f[i].n[k]; k++; }
        o[n].channel = f[i].ch; o[n].snr = f[i].snr; o[n].sec = f[i].sec; o[n].mhz = (u16)(2407 + 5 * f[i].ch); o[n].grp = 4; o[n].ccmp = 1; o[n].rssi = (s8)(f[i].snr - 95); o[n].bssid[5] = (u8)i; }
    return n; }
#include "../src/common/wififw.h"
static unsigned sum(const FwBlock *b) { unsigned s = 0; for (u32 i = 0; i < b->n; i++) s = s * 31 + b->p[i]; return s; }
int plat_wifi_upload(const void *f, void (*log)(int, const char *)) {
    const WifiFw *fw = f;
    printf("[fw stub_data n=%x sum=%08x dst=%x]\n", fw->stub_data.n, sum(&fw->stub_data), fw->stub_data.dst);
    printf("[fw stub_code n=%x sum=%08x dst=%x]\n", fw->stub_code.n, sum(&fw->stub_code), fw->stub_code.dst);
    printf("[fw database  n=%x sum=%08x dst=%x]\n", fw->database.n, sum(&fw->database), fw->database.dst);
    printf("[fw main      n=%x sum=%08x dst=%x]\n", fw->main.n, sum(&fw->main), fw->main.dst);
    log(1, "Chip ID 0D000001 (AR6014)  (simulated)"); log(1, "Bootloader version 31C80997 (simulated)");
    log(1, "FIRMWARE RUNNING (simulated)"); log(1, "HTC ready, credits 0003 size 0640 (sim)");
    log(1, "Services connected: 5/5 (simulated)"); log(1, "WMI READY  MAC 00:11:22:33:44:55 (sim)"); return 2; }
static FILE *sd_img;
int plat_sd_init(SdInfo *in) {
    in->ok = 0; in->sdhc = 1; in->err[0] = 0;
    if (!sd_img) { const char *m = "No card in slot"; int i = 0; while ((in->err[i] = m[i])) i++; return 0; }
    fseek(sd_img, 0, SEEK_END); in->sectors = (u32)(ftell(sd_img) / 512); in->ok = 1; return 1; }
int plat_sd_read(u32 lba, u32 count, void *buf) {
    if (!sd_img || fseek(sd_img, (long)lba * 512, SEEK_SET)) return -1;
    return fread(buf, 512, count, sd_img) == count ? 0 : -1; }
int plat_sd_write(u32 lba, u32 count, const void *buf) {
    if (!sd_img || fseek(sd_img, (long)lba * 512, SEEK_SET)) return -1;
    int ok = fwrite(buf, 512, count, sd_img) == count; fflush(sd_img); return ok ? 0 : -1; }
const char *plat_sd_error(void) { return "LBA ? (simulated)"; }
const void *plat_sound_slot(int k, const void *pcm, u32 bytes) { (void)k; (void)bytes; return pcm; }
const void *plat_sound_scratch(const void *pcm, u32 bytes) { (void)bytes; return pcm; }
static u8 sim_snd_area[8u << 20];
void *plat_sound_area(u32 *size) { *size = sizeof sim_snd_area; return sim_snd_area; }
void plat_sound_flush(void) {}
static u8 sim_big[4u << 20];
void *plat_big_area(u32 *size) { *size = sizeof sim_big; return sim_big; }
void plat_power(int r) { printf("[power %s]\n", r ? "restart" : "off"); }
static Input cur;
static u32 sim_events;
u32 plat_events(void) { u32 e = sim_events; sim_events = 0; return e; }
void plat_sleep(void) { printf("[sleep: screens off until lid opens / POWER]\n"); if (getenv("SIM_DROP")) sim_dropped = 1; }
void plat_present_top(void) {}
static const u16 *sim_right;
void plat_present_stereo(const u16 *right) { sim_right = right; plat_present(); }
void plat_cstick_center(void) {}
void plat_extra(PlatExtra *e) { memset(e, 0, sizeof *e); const char *v = getenv("SIM_3D"); if (v) e->slider3d = atoi(v);
    if (getenv("SIM_CSTICK")) { static int n; e->ok = 1; e->raw[0] = 0x80; e->raw[1] = 4; e->raw[4] = 0xFF; e->raw[5] = (u8)(n++ * 37); } }
void plat_present(void) {
    /* compose like a real 3DS: top screen above, bottom centred below */
    char name[256]; snprintf(name, sizeof name, "%s%02d.ppm", prefix, shots++);
    FILE *f = fopen(name, "wb"); fprintf(f, "P6\n400 488\n255\n");
    for (int y = 0; y < 488; y++) for (int x = 0; x < 400; x++) {
        u16 c; int vy = y < 240 ? y : y - 8;
        if (y >= 240 && y < 248) c = RGB(30, 30, 34);
        else if (vy >= 240 && (x < BOT_X0 || x >= BOT_X0 + BOT_W)) c = RGB(30, 30, 34);
        else c = fb[vy * VW + x];
        unsigned char p[3] = { (c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3 };
        fwrite(p, 1, 3, f);
    }
    fclose(f); printf("wrote %s\n", name);
    if (sim_right) {                                   /* 3D: the right eye's top screen too */
        snprintf(name, sizeof name, "%s%02dR.ppm", prefix, shots - 1);
        f = fopen(name, "wb"); fprintf(f, "P6\n400 240\n255\n");
        for (int i = 0; i < 400 * 240; i++) { u16 c = sim_right[i]; unsigned char p[3] = { (c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3 }; fwrite(p, 1, 3, f); }
        fclose(f);
    }
}

int main(int argc, char **argv) {
    if (argc < 3) return 1;
    prefix = argv[2]; gfx_fb = fb;
    if (argc > 3) { sd_img = fopen(argv[3], "r+b"); if (!sd_img) sd_img = fopen(argv[3], "rb"); }
    tun_setup();
    if (getenv("SIM_ROOT")) { int x509_trust_der(const u8 *, u32); static u8 r[8192]; FILE *f = fopen(getenv("SIM_ROOT"), "rb"); u32 n = f ? (u32)fread(r, 1, sizeof r, f) : 0; if (f) fclose(f); x509_trust_der(r, n); }   /* a test root for TLS */
    if (getenv("SIM_POST")) { hsys_mount(); apps_boot_screen(); sim_tick = 1; post_run(); sim_tick = 0; }
    ui_init();
    bsod_ui_ready();
    if (getenv("SIM_HANG")) bsod_hang("Web", (u32)strtoul(getenv("SIM_HANG"), 0, 16), 10);
    if (getenv("SIM_DABT")) {                       /* the blue screen as a real fault shows it */
        CrashRegs r; for (int i = 0; i < 13; i++) r.r[i] = 0x1000u * (u32)i + (u32)i;
        r.r[0] = 4; r.pc = (u32)strtoul(getenv("SIM_DABT"), 0, 16); r.sp = 0x1FFF7E40; r.lr = r.pc - 0x40; r.cpsr = 0x600001D3; r.far = 4; r.fsr = 0x80F;
        bsod_show(BSOD_DABT, "The program tried to write to address 00000004 (an empty pointer).", &r);
    }
    FILE *s = fopen(argv[1], "r"); char line[256];
    while (fgets(line, sizeof line, s)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        if (!strncmp(line, "shot", 4)) { ui_draw_now(); continue; }
        if (!strncmp(line, "goto", 4)) { int x, y; sscanf(line + 4, "%d %d", &x, &y); ui_warp(x, y); continue; }
        Input a = { 0 }, z = { 0 };
        a.held = BTN_A;
        if (!strncmp(line, "click", 5)) { int x, y; sscanf(line + 5, "%d %d", &x, &y); ui_warp(x, y);
            ms += 16; ui_step(&a, ms); ms += 16; ui_step(&z, ms); continue; }
        if (!strncmp(line, "dclick", 6)) { int x, y; sscanf(line + 6, "%d %d", &x, &y); ui_warp(x, y);
            for (int k = 0; k < 2; k++) { ms += 16; ui_step(&a, ms); ms += 16; ui_step(&z, ms); } continue; }
        /* touch N X Y : stylus held at bottom-screen (X,Y) for N frames; untouch releases */
        if (!strncmp(line, "touch", 5)) { int n, x, y; sscanf(line + 5, "%d %d %d", &n, &x, &y);
            cur.touch = 1; cur.tx = x; cur.ty = y; for (int k = 0; k < n; k++) { ms += 16; ui_step(&cur, ms); } continue; }
        if (!strncmp(line, "aim", 3)) { float x, y, vx, vy; sscanf(line + 3, "%f %f %f %f", &x, &y, &vx, &vy); void pin_debug_aim(float, float, float, float); pin_debug_aim(x, y, vx, vy); continue; }
        if (!strncmp(line, "webopen", 7)) { char u[256]; sscanf(line + 7, "%255s", u); void web_test_open(const char *, int); web_test_open(u, 0); continue; }
        if (!strncmp(line, "kbtype ", 7)) { void ui_kb_type(const char *); { char *e = strchr(line, 10); if (e) *e = 0; } ui_kb_type(line + 7); continue; }
        if (!strncmp(line, "vfile ", 6)) { char u[256]; sscanf(line + 6, "%255s", u); int video_open_file(const char *, const char *); char *b = u; for (char *q = u; *q; q++) if (*q == 47) b = q + 1; video_open_file(b, u); continue; }
        if (!strncmp(line, "webback", 7)) { void web_test_open(const char *, int); web_test_open("", 1); continue; }
        if (!strncmp(line, "open ", 5)) { const char *n = line + 5; for (int k = 0; k < NAPPS; k++) if (!strncmp(apps[k]->name, n, strlen(apps[k]->name))) { ui_open(k, 0); break; } continue; }
        if (!strncmp(line, "home", 4)) { sim_events |= EVT_HOME; ms += 16; ui_step(&cur, ms); continue; }
        if (!strncmp(line, "power", 5)) { sim_events |= strstr(line, "hold") ? EVT_POWER_HELD : EVT_POWER_PRESS; ms += 16; ui_step(&cur, ms); continue; }
        if (!strncmp(line, "lid", 3)) { sim_events |= strstr(line, "open") ? EVT_LID_OPEN : EVT_LID_CLOSE; ms += 16; ui_step(&cur, ms); continue; }
        if (!strncmp(line, "untouch", 7)) { cur.touch = 0; ms += 16; ui_step(&cur, ms); continue; }
        /* cpad N CX CY : Circle Pad deflection (-1024..1024) for N frames */
        if (!strncmp(line, "cpad", 4)) { int n, x, y; sscanf(line + 4, "%d %d %d", &n, &x, &y);
            cur.cx = x; cur.cy = y; for (int k = 0; k < n; k++) { ms += 16; ui_step(&cur, ms); } cur.cx = cur.cy = 0; continue; }
        int frames = atoi(line); u32 b = 0;
        for (char *t = strtok(strchr(line, ' ') ? strchr(line, ' ') : line + strlen(line), " \n"); t; t = strtok(0, " \n")) {
            if (!strcmp(t, "A")) b |= BTN_A; else if (!strcmp(t, "B")) b |= BTN_B; else if (!strcmp(t, "X")) b |= BTN_X;
            else if (!strcmp(t, "Y")) b |= BTN_Y; else if (!strcmp(t, "L")) b |= BTN_L; else if (!strcmp(t, "R")) b |= BTN_R;
            else if (!strcmp(t, "START")) b |= BTN_START; else if (!strcmp(t, "SELECT")) b |= BTN_SELECT;
            else if (!strcmp(t, "UP")) b |= BTN_UP; else if (!strcmp(t, "DOWN")) b |= BTN_DOWN;
            else if (!strcmp(t, "LEFT")) b |= BTN_LEFT; else if (!strcmp(t, "RIGHT")) b |= BTN_RIGHT;
        }
        cur.held = b;
        for (int i = 0; i < frames; i++) { ms += 16; { static int need; need |= ui_step(&cur, ms); if (getenv("SIM_LIVE") && (i & 1)) { if (!(need & 1) && (need & 2) && ui_render_top()) ; else if (need) ui_render(); need = 0; } }
            if (getenv("SIM_PINLOG") && i % 60 == 0) { void pin_debug(int *, int *, int *, int *); int x, y, sc, bl; pin_debug(&x, &y, &sc, &bl); printf("ball %d,%d score %d balls %d\n", x, y, sc, bl); } }
        cur.held = 0;
    }
    return 0;
}

void plat_random(u8 *out, u32 n) {                 /* host: /dev/urandom (SIM_FIXED_RANDOM: zeros, the same every run) */
    if (getenv("SIM_FIXED_RANDOM")) { memset(out, 0, n); return; }
    FILE *f = fopen("/dev/urandom", "rb"); if (f) { if (fread(out, 1, n, f) != n) {} fclose(f); }
}
