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
        const u8 *c = d + off + 8;
        if (id == 0x20746d66) {                         /* "fmt " */
            if (rd16(c) != 1 || rd16(c + 2) != 1 || rd16(c + 14) != 16) return 0;
            *rate = rd32(c + 4); fmt_ok = 1;
        } else if (id == 0x61746164 && fmt_ok) {         /* "data" */
            if (off + 8 + sz > n) sz = n - off - 8;
            *pcm = c; *bytes = sz & ~3u; return 1;
        }
        off += 8 + ((sz + 1) & ~1u);
    }
    return 0;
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
        snd[i].pcm = plat_sound_prepare(pcm, bytes); snd[i].bytes = bytes; snd[i].rate = rate;
    }
}
void sound_play(int id) {
    if (!enabled || id < 0 || id >= NSND || !snd[id].pcm) return;
    plat_sound_play(snd[id].pcm, snd[id].bytes, snd[id].rate, volume);
}
