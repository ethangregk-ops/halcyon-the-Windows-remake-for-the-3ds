#ifndef HALCYON_WEBP_H
#define HALCYON_WEBP_H
#include "gfx.h"
/* WebP decoding (lossy, lossless, transparency; first frame of animations).
 * The caller supplies memory and receives the picture row by row (RGB, alpha over white). */
typedef struct {
    void *(*alloc)(u32 n);                    /* zeroed scratch memory, freed all at once by the caller */
    int  (*begin)(int w, int h);              /* 0 to refuse */
    void (*row)(int y, const u8 *rgb);
    const char *format;                       /* set on success */
} WebpOut;
int webp_decode(const u8 *data, u32 n, WebpOut *out, const char **err);   /* 1 ok */
#endif
