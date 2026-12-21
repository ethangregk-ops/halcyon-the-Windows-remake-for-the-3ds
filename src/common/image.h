#ifndef HALCYON_IMAGE_H
#define HALCYON_IMAGE_H
#include "gfx.h"
/* Picture decoding: PNG (all colour types, depths, interlacing), JPEG (baseline and
 * progressive, any subsampling, restart markers, CMYK), GIF (first frame).
 * Pictures are scaled down (area average) to fit maxw x maxh and returned as RGB565.
 * Transparent pixels are blended onto white. Scratch memory comes from plat_heap(). */
typedef struct { int w, h, src_w, src_h; const char *format; } ImageInfo;
int image_decode(const u8 *data, u32 n, u16 *out, int maxw, int maxh, ImageInfo *info);   /* 1 ok */
#define IMAGE_HEAP_RESERVED (16u << 20)   /* plat_heap(): first 16 MB belong to Pictures (source + zoom) */
extern u32 image_heap_cap;                /* when not 0: the decoders use at most this much (Video is open) */
#define IMAGE_HEAP_TAIL (8u << 20)        /* plat_heap(): last 8 MB hold the pictures shown in web pages */
void image_set_background(u32 rgb);     /* transparent parts are blended onto this (default white) */
int image_sniff(const u8 *data, u32 n);              /* 1 if the bytes look like a picture we can decode */
const char *image_error(void);
/* animated GIFs: open (memory: the caller's work area), then one frame at a time (it loops) */
int gif_anim_open(const u8 *data, u32 n, u8 *work, u32 worksize, int maxw, int maxh, int *ow, int *oh);
int gif_anim_next(u16 *out, int *delay_ms);
#endif
