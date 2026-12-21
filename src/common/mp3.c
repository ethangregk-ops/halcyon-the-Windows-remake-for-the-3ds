/* MP3 decoding for Video: a thin wrapper around minimp3 (https://github.com/lieff/minimp3, CC0) */
#include "mp3.h"
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#define MINIMP3_ONLY_MP3
#include "minimp3.h"

static mp3dec_t dec;
static int ready;
void mp3_reset(void) { mp3dec_init(&dec); ready = 1; }
int mp3_decode(const u8 *data, u32 n, s16 *pcm, int max, int *ch, int *hz) {
    if (!ready) mp3_reset();
    int total = 0, c = 0; u32 pos = 0;
    while (pos < n && total + MINIMP3_MAX_SAMPLES_PER_FRAME / 2 <= max) {
        mp3dec_frame_info_t info;
        int s = mp3dec_decode_frame(&dec, data + pos, (int)(n - pos), pcm + total * (c > 1 ? 2 : 1), &info);
        if (!info.frame_bytes) break;
        pos += (u32)info.frame_bytes;
        if (s > 0) {
            if (c && info.channels != c) break;            /* a channel change mid-tag: keep the first part */
            c = *ch = info.channels; *hz = info.hz; total += s;
        }
    }
    return total;
}
/* one frame: samples per channel (0 if the bytes held no frame), bytes used, and its bitrate */
int mp3_decode_one(const u8 *data, u32 n, s16 *pcm, int *ch, int *hz, int *used, int *kbps) {
    if (!ready) mp3_reset();
    mp3dec_frame_info_t info;
    int s = mp3dec_decode_frame(&dec, data, (int)n, pcm, &info);
    *used = info.frame_bytes; *ch = info.channels; *hz = info.hz; *kbps = info.bitrate_kbps;
    return s;
}
