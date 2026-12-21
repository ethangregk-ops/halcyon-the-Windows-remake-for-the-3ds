#ifndef HALCYON_SPARK_H
#define HALCYON_SPARK_H
#include "gfx.h"
/* Sorenson Spark (FLV1): the H.263 flavour that Flash Player 6/7 video uses, as in 2005-2007
 * YouTube .flv files. I and P pictures (P may be "disposable"), 4MV, half-pel motion. */
typedef struct { const u8 *y, *u, *v; int w, h, ystride, cstride; } SparkFrame;
/* mem: working memory for three frames (spark_mem_need(w, h) bytes for the largest size wanted) */
u32  spark_mem_need(int w, int h);
void spark_init(u8 *mem, u32 size);
/* One picture (the FLV video tag's data after its first byte). 1 = decoded (*out is the picture
 * to show), 0 = error (spark_error() says why). A P picture before any I picture is an error. */
int  spark_decode(const u8 *data, u32 len, SparkFrame *out);
int  spark_is_key(const u8 *data, u32 len);   /* an I picture? (reads the header only) */
const char *spark_error(void);
void spark_reset(void);                       /* forget the reference picture (after a seek) */
/* YUV 4:2:0 to RGB565: the picture's part (cx, cy, cw x ch), scaled (nearest) into a w x h area
 * of a buffer with `stride` pixels per row */
void yuv_to_rgb565(const SparkFrame *f, u16 *dst, int stride, int w, int h, int cx, int cy, int cw, int ch);
#endif
