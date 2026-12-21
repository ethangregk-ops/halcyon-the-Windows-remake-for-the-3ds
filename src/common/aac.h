#ifndef HALCYON_AAC_H
#define HALCYON_AAC_H
#include "gfx.h"
/* AAC-LC in ADTS frames (internet radio). */
void aac_reset(void);                                   /* a new stream */
int  aac_frame_length(const u8 *p, u32 n);              /* an ADTS header at p: the frame's length, else 0 */
/* one frame -> 1024 samples a channel (interleaved if stereo); 0 if it can't be decoded */
int  aac_decode(const u8 *p, u32 n, s16 *pcm, int *channels, int *hz);
#endif
