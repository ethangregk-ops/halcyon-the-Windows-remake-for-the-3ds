#ifndef HALCYON_SVG_H
#define HALCYON_SVG_H
#include "image.h"
/* SVG drawings (svg.c). image_decode() and image_sniff() know them too. */
extern int svg_want_w, svg_want_h;      /* the size to draw at (0: its own): a drawing can also be made bigger */
extern u32 svg_color;                   /* what "currentColor" is: the colour of the text around it */
int svg_sniff(const u8 *d, u32 n);
int svg_decode(const u8 *d, u32 n, u16 *out, int maxw, int maxh, u32 bg, void *(*alloc)(u32), ImageInfo *info);
#endif
