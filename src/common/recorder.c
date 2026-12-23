/* Sound Recorder: records from the microphone (16-bit mono, about 12 kHz, up to 5 minutes),
 * plays it back and saves it as a WAV file in /Recordings. */
#include "platform.h"
#include "ui.h"
#include "fat.h"
#include "sound.h"

#define RW 240
#define RH 150
static int recording, have, hot = -1, rate = 11901, level, saved;
static u32 nsamp, play_t0, play_len;
static char msg[64];
/* the real sample rate: timed while recording (the hardware's rate isn't certain) */
static u32 t_first, n_first, t_last, n_last;
/* Decode: the microphone's words read different ways, to hear which one is the voice */
static int mode;
static s16 *dec; static u32 dec_n; static int dec_rate, dec_mode = -1, dec_from;
void recorder_forget(void) { dec_mode = -1; }      /* something else used the memory (Pinball) */
static void decode(void) {
    u32 n; int pk; const s16 *d = plat_mic_data(&n, &pk); n = nsamp;
    if (dec_mode == mode && dec_from == (int)n) return;
    u32 hs; u8 *h = plat_heap(&hs); dec = (s16 *)(h + (32u << 20));
    u32 k = 0;
    for (u32 i = 0; i + 1 < n; i += 2) {
        u16 a = (u16)d[i], b = (u16)d[i + 1];
        switch (mode) {
        case 0: dec[k++] = (s16)a; dec[k++] = (s16)b; break;
        case 1: dec[k++] = (s16)a; break;
        case 2: dec[k++] = (s16)b; break;
        case 3: dec[k++] = (s16)(u16)(a << 8 | a >> 8); dec[k++] = (s16)(u16)(b << 8 | b >> 8); break;
        case 4: dec[k++] = (s16)(a ^ 0x8000); dec[k++] = (s16)(b ^ 0x8000); break;
        default: dec[k++] = (s16)(u16)(a << 8 | a >> 8); break;
        }
    }
    long long sum = 0; for (u32 i = 0; i < k; i++) sum += dec[i];               /* take away any offset */
    int mean = k ? (int)(sum / (long long)k) : 0;
    /* the 3DS microphone is quiet: bring the loudest part up to near full volume (at most 48 times) */
    int peak = 1; for (u32 i = 0; i < k; i++) { int v = dec[i] - mean; if (v < 0) v = -v; if (v > peak) peak = v; }
    int g = 29000 * 256 / peak; if (g > 48 * 256) g = 48 * 256; if (g < 256) g = 256;
    for (u32 i = 0; i < k; i++) { int v = (dec[i] - mean) * g / 256; dec[i] = (s16)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
    dec_n = k; dec_rate = rate; dec_mode = mode; dec_from = (int)n;
}
static void fat_now_(u16 *fd, u16 *ft) { void fat_now(u16 *, u16 *); fat_now(fd, ft); }
static int sd_ok(void) {
    if (fat_mounted()) return 1;
    SdInfo info; char e[96];
    return plat_sd_init(&info) && fat_mount(info.sectors, e, sizeof e);
}
static void tstr(char *o, u32 ms) { char t[8]; u32 s = ms / 1000; itoa_((int)(s / 60), t); cat_(o, t); cat_(o, ":"); if (s % 60 < 10) cat_(o, "0"); itoa_((int)(s % 60), t); cat_(o, t); cat_(o, "."); itoa_((int)(ms % 1000 / 100), t); cat_(o, t); }
static void rec_tick(void) {                              /* while recording or playing: keep the window moving */
    if (recording) { u32 n; int pk; plat_mic_data(&n, &pk); nsamp = n; level = pk;
        u32 t = plat_ms(); if (!n_first && n) { n_first = n; t_first = t; } if (n) { n_last = n; t_last = t; } if (n >= plat_rec_max()) { nsamp = plat_mic_stop(); recording = 0; have = 1; msg[0] = 0; cat_(msg, "Full: recording stopped"); } ui_dirty(); }
    else if (play_len && plat_ms() - play_t0 < play_len + 200) ui_dirty();
    else play_len = 0;
}
static void start_rec(void) {
    play_len = 0; msg[0] = 0; saved = 0;
    rate = plat_mic_start(); recording = 1; have = 0; nsamp = 0; n_first = 0; n_last = 0;
    ui_media_extra = rec_tick;
}
static void stop_rec(void) {
    if (recording) {
        nsamp = plat_mic_stop(); recording = 0; have = nsamp > 0;
        if (n_first && t_last - t_first >= 500) {          /* timed: snap to the hardware's rates when it's close */
            u32 r = (u32)((unsigned long long)(n_last - n_first) * 1000 / (t_last - t_first));
            static const u32 known[8] = { 8182, 10910, 11901, 15870, 16364, 23805, 32730, 47610 };
            u32 best = r; for (int i = 0; i < 8; i++) { u32 d = known[i] > r ? known[i] - r : r - known[i]; if (d * 100 < known[i] * 6) best = known[i]; }
            rate = (int)best; dec_mode = -1;
        }
        if (plat_mic_silent()) { msg[0] = 0; cat_(msg, "The microphone gave no sound (not supported yet?)"); }
    }
    play_len = 0;
}
static void play(void) {
    if (!have || recording) return;
    recorder_forget(); decode();                             /* (that memory may have been used meanwhile) */
    plat_sound_flush();
    plat_sound_play(dec, dec_n * 2 & ~3u, (u32)dec_rate, 100);
    play_t0 = plat_ms(); play_len = dec_n * 1000 / (u32)dec_rate;
}
static void save(void) {
    msg[0] = 0;
    if (!have) { cat_(msg, "Record something first"); return; }
    if (!sd_ok()) { cat_(msg, "No SD card"); return; }
    FatEnt e; u16 fd, ft; fat_now_(&fd, &ft);
    if (!fat_stat("/Recordings", &e) && !fat_mkdir("/", "Recordings", fd, ft)) { cat_(msg, "Can't make /Recordings"); return; }
    char name[16], path[40]; int k = 1;
    for (; k < 10000; k++) { name[0] = 0; cat_(name, "REC"); char t[8]; itoa_(k, t); for (int z = strlen_(t); z < 4; z++) cat_(name, "0"); cat_(name, t); cat_(name, ".WAV");
                             path[0] = 0; cat_(path, "/Recordings/"); cat_(path, name); if (!fat_stat(path, &e)) break; }
    recorder_forget(); decode(); const s16 *d = dec;
    u32 hs; u8 *h = plat_heap(&hs), *w = h + (24u << 20); u32 bytes = dec_n * 2;
    static const u8 hdr[44] = { 'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,0,0,0,0,0,0,0,0,2,0,16,0,'d','a','t','a',0,0,0,0 };
    memcpy(w, hdr, 44);
    u32 v[3] = { bytes + 36, (u32)dec_rate, (u32)dec_rate * 2 };
    for (int i = 0; i < 4; i++) { w[4 + i] = (u8)(v[0] >> (8 * i)); w[24 + i] = (u8)(v[1] >> (8 * i)); w[28 + i] = (u8)(v[2] >> (8 * i)); w[40 + i] = (u8)(bytes >> (8 * i)); }
    memcpy(w + 44, d, bytes);
    cat_(msg, "Saving..."); ui_draw_now(); msg[0] = 0;
    if (fat_save("/Recordings", name, w, bytes + 44, fd, ft)) {
        cat_(msg, "Saved as /Recordings/"); cat_(msg, name); saved = 1; sound_play(SND_DING); }
    else { cat_(msg, "Not saved: "); cat_(msg, fat_write_error()); sound_play(SND_ERROR); }
}
static void rec_draw(int cx, int cy) {
    gfx_fill(cx, cy, RW, RH, C_FACE);
    /* the wave: green on black, like the old ones */
    int wx = cx + 4, wy = cy + 4, ww = RW - 8, wh = 62;
    gfx_fill(wx, wy, ww, wh, C_BLACK); gfx_bevel(wx - 1, wy - 1, ww + 2, wh + 2, 1);
    gfx_hline(wx, wy + wh / 2, ww, RGB(0, 90, 0));
    u32 n; int pk; const s16 *d = plat_mic_data(&n, &pk);
    if (!recording && have) { decode(); d = dec; n = dec_n; } else if (!recording) n = nsamp;
    if (n) {
        u32 span = recording ? (u32)rate * 2 : n;
        if (!have && !recording) span = n;              /* recording: the last 2 seconds; else all of it */
        u32 from = n > span ? n - span : 0, len = n - from;
        for (int x = 0; x < ww; x++) {
            u32 a = from + (u32)x * len / (u32)ww, b = from + (u32)(x + 1) * len / (u32)ww; if (b > n) b = n; if (b <= a) b = a + 1;
            int lo = 0, hi = 0; for (u32 i = a; i < b && i < n; i += (b - a) / 32 + 1) { int s = d[i]; if (s < lo) lo = s; if (s > hi) hi = s; }
            int y0 = wy + wh / 2 - hi * (wh / 2) / 32768, y1 = wy + wh / 2 - lo * (wh / 2) / 32768;
            gfx_vline(wx + x, y0, y1 - y0 + 1, RGB(60, 255, 60));
        }
        if (play_len) { u32 t = plat_ms() - play_t0; if (t < play_len) gfx_vline(wx + (int)(t * (u32)ww / play_len), wy, wh, RGB(255, 255, 80)); }
    }
    /* times */
    char t[48] = "Position: "; tstr(t, play_len ? (plat_ms() - play_t0 < play_len ? plat_ms() - play_t0 : play_len) : nsamp * 1000 / (u32)rate);
    gfx_text(cx + 6, cy + 72, t, C_TEXT);
    char L[32] = "Length: "; tstr(L, nsamp * 1000 / (u32)rate); gfx_text(cx + 130, cy + 72, L, C_TEXT);
    /* level */
    int lv = recording ? level * (RW - 60) / 32768 : 0; if (lv > RW - 60) lv = RW - 60;
    gfx_text(cx + 6, cy + 86, "Level", C_SHADOW); gfx_fill(cx + 44, cy + 86, RW - 52, 7, C_LIGHT);
    gfx_fill(cx + 44, cy + 86, lv, 7, lv > (RW - 60) * 8 / 10 ? RGB(220, 60, 40) : RGB(70, 170, 80));
    /* buttons: record (red dot), stop (square), play (triangle), save */
    int by = cy + 100;
    gfx_button(cx + 6, by, 40, 22, hot == 0 || recording, 0); gfx_disc(cx + 26, by + 11, 6, RGB(200, 30, 30));
    gfx_button(cx + 50, by, 40, 22, hot == 1, 0); gfx_fill(cx + 64, by + 5, 12, 12, C_TEXT);
    gfx_button(cx + 94, by, 40, 22, hot == 2 || play_len, 0); for (int i = 0; i < 12; i++) gfx_vline(cx + 109 + i / 2 * 1 + (i & 1), by + 5 + i / 2, 12 - i, C_TEXT);
    gfx_button(cx + 150, by, 40, 22, hot == 3, "Save");
    gfx_button(cx + 194, by, 40, 22, hot == 4, "New");
    gfx_clip(cx + 4, cy + 126, RW - 8, 12);
    gfx_text(cx + 6, cy + 128, msg[0] ? msg : recording ? "Recording... (Stop when done)" : have ? (saved ? "Saved." : "Play it, or Save it to the SD card.") : "Tap the red button to record.", msg[0] ? C_TEXT : C_SHADOW);
    gfx_text(cx + 6, cy + 139, "Up to 5 minutes. Files: /Recordings", C_SHADOW);
    gfx_noclip();
}
static void rec_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    if (y < 100 || y >= 122) return;
    int i = x < 46 ? 0 : x < 90 ? 1 : x < 134 ? 2 : x < 190 ? 3 : 4;
    hot = i;
    if (i == 0 && !recording) start_rec();
    else if (i == 1) stop_rec();
    else if (i == 2) { stop_rec(); play(); ui_media_extra = rec_tick; }
    else if (i == 3) { stop_rec(); save(); }
    else if (i == 4) { stop_rec(); have = 0; nsamp = 0; msg[0] = 0; saved = 0; }
}
static void rec_release(void) { hot = -1; }
static void rec_open(int arg) { (void)arg; ui_media_extra = rec_tick; }
static void rec_close(void) { stop_rec(); if (ui_media_extra == rec_tick) ui_media_extra = 0; }
const App app_recorder = { "Sound Recorder", icon_recorder, RW, RH, rec_open, rec_draw, rec_press, 0, rec_release, 0, 0, rec_close, 0 };
