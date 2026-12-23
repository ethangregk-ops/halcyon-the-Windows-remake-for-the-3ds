#ifndef HALCYON_FLV_H
#define HALCYON_FLV_H
#include "gfx.h"
/* Flash Video (.flv) container: a 9-byte header, then tags (audio 8, video 9, script 18), each
 * followed by its 4-byte back-pointer. The reader works on a file that is still arriving. */
typedef struct { u32 off, size, ts; u8 type, first; u16 cts; } FlvTag;   /* off: the tag's data (after its 11-byte header); cts: ms from decoding to showing (MP4) */
int flv_header(const u8 *d, u32 n, u32 *first);       /* 1 = FLV (first tag at *first), 0 = need more bytes, -1 = not FLV */
int flv_next(const u8 *d, u32 n, u32 *pos, FlvTag *t);  /* 1 = a whole tag (pos moves past it), 0 = need more, -1 = damaged */
/* onMetaData of a script tag: duration (ms), width, height, sizes as numbers; 0 when absent */
typedef struct { u32 duration_ms, width, height, videodatarate, audiodatarate, filesize; } FlvMeta;
void flv_meta(const u8 *d, u32 n, FlvMeta *m);
/* Audio tag's first byte: format (bits 4-7: 2 MP3, 0/3 PCM, 1 ADPCM), rate (bits 2-3), 16-bit (bit 1), stereo (bit 0) */
#define FLV_AF_PCM_NE 0
#define FLV_AF_ADPCM 1
#define FLV_AF_MP3 2
#define FLV_AF_PCM_LE 3
#endif
