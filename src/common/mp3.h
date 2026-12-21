#ifndef HALCYON_MP3_H
#define HALCYON_MP3_H
#include "gfx.h"
/* MPEG audio layer III (MPEG-1/2/2.5) to 16-bit PCM, through minimp3 (public domain, CC0).
 * On the 3DS this file is built for the ARM11's VFP floating-point unit. */
void mp3_reset(void);
/* Decodes the frames in data (whole frames, as FLV audio tags hold them). pcm receives up to
 * `max` samples per channel (interleaved when stereo). Returns samples per channel, and the
 * stream's channels and rate in *ch and *hz. */
int  mp3_decode(const u8 *data, u32 n, s16 *pcm, int max, int *ch, int *hz);
int  mp3_decode_one(const u8 *data, u32 n, s16 *pcm, int *ch, int *hz, int *used, int *kbps);
#endif
