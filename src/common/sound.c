/* Halcyon sound scheme: WAV files on the HSYS volume, played by event. */
#include "platform.h"
#include "hsys.h"
#include "sound.h"

static const char *const names[NSND] = { "STARTUP.WAV", "SHUTDOWN.WAV", "DING.WAV", "ERROR.WAV", "CLICK.WAV",
                                         "OPEN.WAV", "CLOSE.WAV", "MINIMIZE.WAV", "TADA.WAV" };
static const char *const keys[NSND] = { "snd_startup", "snd_shutdown", "snd_ding", "snd_error", "snd_click",
                                        "snd_open", "snd_close", "snd_minimize", "snd_tada" };
static struct { const void *pcm; u32 bytes, rate; } snd[NSND];
static int enabled = 1, volume = 80;

static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }

/* Minimal RIFF/WAVE parser: PCM, 16-bit, mono only */
static int parse_wav(const u8 *d, u32 n, const u8 **pcm, u32 *bytes, u32 *rate) {
    if (n < 44 || rd32(d) != 0x46464952 || rd32(d + 8) != 0x45564157) return 0;
    u32 off = 12; int fmt_ok = 0;
    while (off + 8 <= n) {
        u32 id = rd32(d + off), sz = rd32(d + off + 4);
        const u8 *c = d + off + 8; if (sz > n - off - 8) sz = n - off - 8;      /* cut short: use what is there */
        if (id == 0x20746d66) {
            if (sz < 16) return 0;                         /* "fmt " */
            if (rd16(c) != 1 || rd16(c + 2) != 1 || rd16(c + 14) != 16) return 0;
            *rate = rd32(c + 4); fmt_ok = 1;
        } else if (id == 0x61746164 && fmt_ok) {         /* "data" */
            *pcm = c; *bytes = sz & ~3u; return 1;
        }
        off += 8 + ((sz + 1) & ~1u);
    }
    return 0;
}

/* Any PCM WAV (8 or 16 bit, mono or stereo) -> 16-bit mono at dst. Returns bytes written. */
static u32 wav_to_mono16(const u8 *d, u32 n, s16 *dst, u32 room, u32 *rate) {
    if (n < 44 || rd32(d) != 0x46464952 || rd32(d + 8) != 0x45564157) return 0;
    u32 off = 12; int ch = 0, bits = 0, align = 0;
    while (off + 8 <= n) {
        u32 id = rd32(d + off), sz = rd32(d + off + 4); const u8 *c = d + off + 8; if (sz > n - off - 8) sz = n - off - 8;
        if (id == 0x20746d66 && sz >= 16) {
            u16 tag = rd16(c); ch = rd16(c + 2); *rate = rd32(c + 4); align = rd16(c + 12); bits = rd16(c + 14);
            if (tag == 0xFFFE && sz >= 26) tag = rd16(c + 24);           /* WAVE_FORMAT_EXTENSIBLE */
            if (*rate < 1000 || *rate > 200000 || tag != 1 || ch < 1 || ch > 8 || (bits != 8 && bits != 16 && bits != 24) || align < ch * bits / 8) return 0;
        } else if (id == 0x61746164 && ch) {
            u32 frames = sz / (u32)align, out = 0, B = (u32)bits / 8;
            if (frames > room / 2) frames = room / 2;
            for (u32 f = 0; f < frames; f++) {
                const u8 *q = c + f * (u32)align; int sum = 0;
                for (int k = 0; k < ch; k++, q += B)
                    sum += B == 1 ? ((int)q[0] - 128) << 8 : B == 2 ? (s16)rd16(q) : (s16)rd16(q + 1);
                dst[out++] = (s16)(sum / ch);
            }
            return out * 2;
        }
        off += 8 + ((sz + 1) & ~1u);
    }
    return 0;
}
static u8 *area; static u32 area_size, area_used;
/* the built-in sounds again (a theme changed) */
static __typeof__(snd[0]) base[NSND];
void sound_reset(void) { plat_sound_flush(); for (int i = 0; i < NSND; i++) snd[i] = base[i]; area_used = 0; }
/* A sound from the SD card replaces one of the scheme's. 1 = ok. */
int sound_set_custom(int id, const u8 *wav, u32 len) {
    if (id < 0 || id >= NSND) return 0;
    if (!area) area = plat_sound_area(&area_size);
    if (!area || area_used + 64 > area_size) return 0;
    u32 rate = 0, bytes = wav_to_mono16(wav, len, (s16 *)(area + area_used), area_size - area_used, &rate);
    if (!bytes || rate < 4000 || rate > 96000) return 0;
    plat_sound_flush();
    snd[id].pcm = area + area_used; snd[id].bytes = bytes & ~3u; snd[id].rate = rate;
    area_used += (bytes + 31) & ~31u;
    return 1;
}
const char *sound_file_name(int id) { return id >= 0 && id < NSND ? names[id] : ""; }
u32 sound_length_ms(int id) {
    if (!enabled || id < 0 || id >= NSND || !snd[id].pcm || !snd[id].rate) return 0;
    return (u32)((unsigned long long)snd[id].bytes * 500 / snd[id].rate);
}
void sound_init(void) {
    enabled = ini_int("sounds", 1);
    volume = ini_int("volume", 80); if (volume < 0) volume = 0; if (volume > 100) volume = 100;
    for (int i = 0; i < NSND; i++) {
        char b[24]; const char *f = ini_get(keys[i], names[i], b, sizeof b);
        if (!f[0] || f[0] == '-') continue;              /* "snd_x=-" disables one sound */
        int k = hsys_find(f); if (k < 0) continue;
        u32 n; const u8 *d = (const u8 *)hsys_data(k, &n), *pcm = 0; u32 bytes = 0, rate = 0;
        if (!parse_wav(d, n, &pcm, &bytes, &rate)) continue;
        snd[i].pcm = plat_sound_prepare(pcm, bytes); snd[i].bytes = bytes; snd[i].rate = rate; base[i] = snd[i];
    }
}
int sound_play_wav(const u8 *wav, u32 len) {
    const u8 *pcm = 0; u32 bytes = 0, rate = 0;
    if (!parse_wav(wav, len, &pcm, &bytes, &rate) || !bytes) return 0;
    const void *p = plat_sound_scratch(pcm, bytes);
    if (!p) return 0;
    plat_sound_play(p, bytes, rate, volume);
    return 1;
}
int sound_level(void) { return enabled ? volume : 0; }
/* a short sound made up by a program (up to 32768 samples; four can play at once) */
void sound_play_pcm(int slot, const s16 *pcm, u32 n, u32 rate, int vol) {
    if (!enabled || !volume) return; const void *p = plat_sound_slot(slot & 3, pcm, n * 2 & ~3u); if (p) plat_sound_play(p, n * 2 & ~3u, rate, volume * vol / 100);
}
void sound_play(int id) {
    if (!enabled || id < 0 || id >= NSND || !snd[id].pcm) return;
    plat_sound_play(snd[id].pcm, snd[id].bytes, snd[id].rate, volume);
}
