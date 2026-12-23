#ifndef HALCYON_H264_H
#define HALCYON_H264_H
#include "gfx.h"
#include "spark.h"
/* H.264 (AVC) pictures: Baseline (without slice groups), Main and High, 8 bits, 4:2:0, progressive - what MP4 files and web
 * video use. I, P and B pictures, CAVLC and CABAC, the 8x8 transform, weighted prediction, deblocking.
 * Pictures come out of order (B pictures): each carries the time it was given with, and h264_show() finds the one for now. */
void h264_init(u8 *mem, u32 size);              /* working memory (8-byte aligned) */
int  h264_config(const u8 *avcc, u32 n);        /* an MP4's avcC box: 1 ok */
int  h264_size(int *w, int *h);                 /* the picture size, once known */
/* One picture as MP4 stores it (length-prefixed NAL units). skip: 1 leaves out pictures nothing else needs (when late), 2 only their smoothing.
 * 1 = a picture was decoded, 2 = left out, 0 = an error (h264_error). */
int  h264_decode(const u8 *data, u32 n, u32 pts, int skip);
int  h264_show(u32 now, SparkFrame *f, u32 *pts);   /* the newest waiting picture due at `now`: 1 = there is one (older ones are let go) */
int  h264_spare(void);                          /* how many pictures may wait (what the memory holds beside those needed) */
int  h264_due(u32 now);                         /* is a waiting picture due? */
u32  h264_waiting(void);                        /* pictures decoded but not shown yet */
void h264_reset(void);                          /* forget everything but the settings (a seek; go on at a key picture) */
const char *h264_error(void);
#endif
