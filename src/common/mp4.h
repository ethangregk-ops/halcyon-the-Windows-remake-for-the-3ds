#ifndef HALCYON_MP4_H
#define HALCYON_MP4_H
#include "gfx.h"
/* MP4 files: H.264 pictures and AAC sound. Ordinary ones (one index, "moov") and ones cut into parts, each with
 * an index of its own ("moof"), the way web video is sent. Works on data in memory; times in milliseconds. */
#define MP4_FCC(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))
typedef struct { u32 off, size, dts, pts; int key; } Mp4Sample;
typedef struct {
    int kind;                                   /* 0 none, 1 H.264, 2 AAC, -1 something Halcyon can't play */
    u32 id, scale; int w, h; u8 cfg[512]; u32 cfgn; int sfi, chn;       /* cfg: avcC */
    const u8 *stts, *ctts, *stss, *stsz, *stco, *stsc; u32 nstts, nctts, nstss, fixed, n, nchunk, nstsc; int co64;
    u32 i, left, chunk, off, si, sleft, ci, cleft, ki, ri; unsigned long long t; s32 shift;       /* the next sample */
    u32 d_dur, d_size, d_flags;                 /* what parts leave out */
} Mp4Track;
typedef struct { Mp4Track t[2]; u32 dur_ms; int parts; } Mp4;            /* [0] pictures, [1] sound */
int  mp4_box(const u8 *d, u32 n, u32 *type, u32 *head, u32 *size);      /* 1 = a box header (size 0: to the end), 0 more bytes needed, -1 damaged or 4 GB and more */
int  mp4_moov(Mp4 *m, const u8 *d, u32 n);                               /* the moov box's contents, which must stay where they are: 1 ok */
int  mp4_next(Mp4 *m, int t, Mp4Sample *s);                             /* the track's next sample (off: in the file): 1, 0 at the end */
int  mp4_part(Mp4 *m, const u8 *d, u32 n, u32 at, int only, void (*out)(int t, const Mp4Sample *s));   /* a moof box's contents; at: the box's place in the file */
typedef struct { u32 off, size, ms; } Mp4Part;                          /* where a part is, and when it starts */
int  mp4_sidx(const u8 *d, u32 n, u32 end, Mp4Part *p, int max, u32 *dur_ms);  /* the list of parts (sidx contents; end: the byte after that box): how many */
int  mp4_adts(const Mp4Track *t, u32 n, u8 h[7]);                       /* the header that turns an AAC sample of n bytes into an ADTS frame */
#endif
