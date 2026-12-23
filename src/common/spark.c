/* Sorenson Spark (FLV1) video decoder: H.263 baseline as Flash Player 6/7 uses it.
 *  - picture header: 17-bit start code, 5-bit version (0 or 1), size, type (I, P, disposable P)
 *  - no GOB headers; macroblocks: COD, MCBPC, CBPY, DQUANT, MVD (1 or 4 vectors), 6 blocks
 *  - version 1 codes escaped coefficients with 7 or 11-bit levels
 * The VLC tables are those of ITU-T H.263 (Tables 7, 8, 12, 14, 16). */
#include "spark.h"

void *memset(void *d, int v, __SIZE_TYPE__ n);
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n);

/* ---------------- VLC tables (code, length) ---------------- */
static const u8 mcbpc_i[9][2] = { {1,1},{1,3},{2,3},{3,3},{1,4},{1,6},{2,6},{3,6},{1,9} };
/* index: bit 2 intra, bit 3 dquant, bit 4 four vectors; 20 = stuffing */
static const u8 mcbpc_p[21][2] = {
    {1,1},{3,4},{2,4},{5,6},  {3,5},{4,8},{3,8},{3,7},  {3,3},{7,7},{6,7},{5,9},
    {4,6},{4,9},{3,9},{2,9},  {2,3},{5,7},{4,7},{5,8},  {1,9} };
static const u8 cbpy_t[16][2] = { {3,4},{5,5},{4,5},{9,4},{3,5},{7,4},{2,6},{11,4},{2,5},{3,6},{5,4},{10,4},{4,4},{8,4},{6,4},{3,2} };
static const u8 mvd_t[33][2] = {
    {1,1},{1,2},{1,3},{1,4},{3,6},{5,7},{4,7},{3,7},{11,9},{10,9},{9,9},{17,10},{16,10},{15,10},{14,10},{13,10},{12,10},
    {11,10},{10,10},{9,10},{8,10},{7,10},{6,10},{5,10},{4,10},{7,11},{6,11},{5,11},{4,11},{3,11},{2,11},{3,12},{2,12} };
/* transform coefficients: 0..57 not last, 58..101 last, 102 escape */
static const u16 tcoef_t[103][2] = {
    {0x2,2},{0xf,4},{0x15,6},{0x17,7},{0x1f,8},{0x25,9},{0x24,9},{0x21,10},{0x20,10},{0x7,11},{0x6,11},{0x20,11},
    {0x6,3},{0x14,6},{0x1e,8},{0xf,10},{0x21,11},{0x50,12},{0xe,4},{0x1d,8},{0xe,10},{0x51,12},{0xd,5},{0x23,9},
    {0xd,10},{0xc,5},{0x22,9},{0x52,12},{0xb,5},{0xc,10},{0x53,12},{0x13,6},{0xb,10},{0x54,12},{0x12,6},{0xa,10},
    {0x11,6},{0x9,10},{0x10,6},{0x8,10},{0x16,7},{0x55,12},{0x15,7},{0x14,7},{0x1c,8},{0x1b,8},{0x21,9},{0x20,9},
    {0x1f,9},{0x1e,9},{0x1d,9},{0x1c,9},{0x1b,9},{0x1a,9},{0x22,11},{0x23,11},{0x56,12},{0x57,12},{0x7,4},{0x19,9},
    {0x5,11},{0xf,6},{0x4,11},{0xe,6},{0xd,6},{0xc,6},{0x13,7},{0x12,7},{0x11,7},{0x10,7},{0x1a,8},{0x19,8},
    {0x18,8},{0x17,8},{0x16,8},{0x15,8},{0x14,8},{0x13,8},{0x18,9},{0x17,9},{0x16,9},{0x15,9},{0x14,9},{0x13,9},
    {0x12,9},{0x11,9},{0x7,10},{0x6,10},{0x5,10},{0x4,10},{0x24,11},{0x25,11},{0x26,11},{0x27,11},{0x58,12},{0x59,12},
    {0x5a,12},{0x5b,12},{0x5c,12},{0x5d,12},{0x5e,12},{0x5f,12},{0x3,7} };
static const u8 tc_level[102] = {
    1,2,3,4,5,6,7,8,9,10,11,12,1,2,3,4,5,6,1,2,3,4,1,2,3,1,2,3,1,2,3,1,2,3,1,2,1,2,1,2,1,2,1,1,1,1,1,1,
    1,1,1,1,1,1,1,1,1,1,1,2,3,1,2,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1 };
static const u8 tc_run[102] = {
    0,0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,1,1,2,2,2,2,3,3,3,4,4,4,5,5,5,6,6,6,7,7,8,8,9,9,10,10,11,12,13,14,15,16,
    17,18,19,20,21,22,23,24,25,26,0,0,0,1,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,
    27,28,29,30,31,32,33,34,35,36,37,38,39,40 };
static const u8 zigzag[64] = {
    0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,
    35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63 };

/* lookup tables: entry = (symbol + 1) << 4 | length; 0 = invalid code */
static u16 vl_mi[1 << 9], vl_mp[1 << 9], vl_cbpy[1 << 6], vl_mvd[1 << 12], vl_tc[1 << 12];
static void vlc_build(u16 *t, int bits, const u8 (*c8)[2], const u16 (*c16)[2], int n) {
    memset(t, 0, sizeof(u16) << bits);
    for (int s = 0; s < n; s++) {
        int code = c8 ? c8[s][0] : c16[s][0], len = c8 ? c8[s][1] : c16[s][1];
        if (!len || len > bits) continue;
        int sh = bits - len;
        for (int k = 0; k < (1 << sh); k++) t[(code << sh) | k] = (u16)(((s + 1) << 4) | len);
    }
}

/* ---------------- bit reader (the data is copied into a padded buffer) ---------------- */
static u8 *bs; static u32 bpos, bend;
static inline u32 show(int n) {                 /* n <= 25 */
    const u8 *p = bs + (bpos >> 3);
    u32 v = ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
    return (v << (bpos & 7)) >> (32 - n);
}
static inline void skip(int n) { bpos += (u32)n; }
static inline u32 getb(int n) { u32 v = show(n); bpos += (u32)n; return v; }
static inline int getsb(int n) { int v = (int)getb(n); return v >= (1 << (n - 1)) ? v - (1 << n) : v; }
static inline int vlc(const u16 *t, int bits) {  /* symbol, or -1 */
    u16 e = t[show(bits)];
    if (!e) return -1;
    skip(e & 15); return (e >> 4) - 1;
}

/* ---------------- state ---------------- */
static const char *err = "";
const char *spark_error(void) { return err; }
static u8 *mem; static u32 memsz;
static int W, H, MBW, MBH, have_ref, inited;
static u8 *fr[3][3];                 /* [frame][plane] */
static int cur_ref = 0;              /* index of the reference frame */
static s16 *mvg; static int mvg_w;   /* motion vectors per 8x8 block, with a zero border */
static u8 *pad; static u32 padsz;    /* padded copy of the picture's data */

u32 spark_mem_need(int w, int h) {
    u32 mw = (u32)(w + 15) / 16, mh = (u32)(h + 15) / 16;
    u32 frame = mw * mh * 384;
    return 3 * frame + (mw * 2 + 2) * (mh * 2 + 1) * 4 + 64 + 256 * 1024 + 64;
}
void spark_init(u8 *m, u32 size) {
    mem = m; memsz = size; W = H = 0; have_ref = 0; inited = 0;
    pad = (u8 *)(((unsigned long)m + 31) & ~(unsigned long)31); padsz = 256 * 1024;
}
void spark_reset(void) { have_ref = 0; }

static int setup(int w, int h) {
    if (w == W && h == H && inited) return 1;
    if (!mem || spark_mem_need(w, h) > memsz) { err = "video too large"; return 0; }
    W = w; H = h; MBW = (w + 15) / 16; MBH = (h + 15) / 16;
    u32 ys = (u32)MBW * 16 * MBH * 16, cs = ys / 4;
    u8 *p = pad + padsz;
    for (int f = 0; f < 3; f++) { fr[f][0] = p; p += ys; fr[f][1] = p; p += cs; fr[f][2] = p; p += cs; }
    mvg_w = MBW * 2 + 2; mvg = (s16 *)p; p += (u32)mvg_w * (MBH * 2 + 1) * 4;
    have_ref = 0; cur_ref = 0; inited = 1;
    return 1;
}

/* ---------------- IDCT (integer, separable; after jidctint) ---------------- */
#define FIX_0_298631336 2446
#define FIX_0_390180644 3196
#define FIX_0_541196100 4433
#define FIX_0_765366865 6270
#define FIX_0_899976223 7373
#define FIX_1_175875602 9633
#define FIX_1_501321110 12299
#define FIX_1_847759065 15137
#define FIX_1_961570560 16069
#define FIX_2_053119869 16819
#define FIX_2_562915447 20995
#define FIX_3_072711026 25172
#define IDCT_1D(s0, s1, s2, s3, s4, s5, s6, s7) \
    int z2 = s2, z3 = s6; int z1 = (z2 + z3) * FIX_0_541196100; \
    int t2 = z1 + z3 * -FIX_1_847759065, t3 = z1 + z2 * FIX_0_765366865; \
    z2 = s0; z3 = s4; int t0 = (z2 + z3) * 8192, t1 = (z2 - z3) * 8192; \
    int x0 = t0 + t3, x3 = t0 - t3, x1 = t1 + t2, x2 = t1 - t2; \
    t0 = s7; t1 = s5; t2 = s3; t3 = s1; \
    z1 = t0 + t3; z2 = t1 + t2; z3 = t0 + t2; int z4 = t1 + t3; int z5 = (z3 + z4) * FIX_1_175875602; \
    t0 *= FIX_0_298631336; t1 *= FIX_2_053119869; t2 *= FIX_3_072711026; t3 *= FIX_1_501321110; \
    z1 *= -FIX_0_899976223; z2 *= -FIX_2_562915447; z3 *= -FIX_1_961570560; z4 *= -FIX_0_390180644; \
    z3 += z5; z4 += z5; t0 += z1 + z3; t1 += z2 + z4; t2 += z2 + z3; t3 += z1 + z4;
static void idct(s16 *b) {                       /* in place; output is the residual (or the pixels for intra) */
    int tmp[64];
    for (int c = 0; c < 8; c++) {
        s16 *s = b + c;
        if (!s[8] && !s[16] && !s[24] && !s[32] && !s[40] && !s[48] && !s[56]) {
            int d = s[0] * 4; for (int r = 0; r < 8; r++) tmp[r * 8 + c] = d; continue;
        }
        IDCT_1D(s[0], s[8], s[16], s[24], s[32], s[40], s[48], s[56])
        const int R = 1 << 10;                   /* CONST_BITS 13 - PASS1_BITS 2 */
        tmp[0 * 8 + c] = (x0 + t3 + R) >> 11; tmp[7 * 8 + c] = (x0 - t3 + R) >> 11;
        tmp[1 * 8 + c] = (x1 + t2 + R) >> 11; tmp[6 * 8 + c] = (x1 - t2 + R) >> 11;
        tmp[2 * 8 + c] = (x2 + t1 + R) >> 11; tmp[5 * 8 + c] = (x2 - t1 + R) >> 11;
        tmp[3 * 8 + c] = (x3 + t0 + R) >> 11; tmp[4 * 8 + c] = (x3 - t0 + R) >> 11;
    }
    for (int r = 0; r < 8; r++) {
        int *s = tmp + r * 8; s16 *o = b + r * 8;
        if (!s[1] && !s[2] && !s[3] && !s[4] && !s[5] && !s[6] && !s[7]) {   /* flat row (common): one value */
            s16 v = (s16)((s[0] * 8192 + (1 << 17)) >> 18);
            o[0] = o[1] = o[2] = o[3] = o[4] = o[5] = o[6] = o[7] = v; continue;
        }
        IDCT_1D(s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7])
        const int R = 1 << 17;                   /* CONST_BITS 13 + PASS1_BITS 2 + 3 */
        o[0] = (s16)((x0 + t3 + R) >> 18); o[7] = (s16)((x0 - t3 + R) >> 18);
        o[1] = (s16)((x1 + t2 + R) >> 18); o[6] = (s16)((x1 - t2 + R) >> 18);
        o[2] = (s16)((x2 + t1 + R) >> 18); o[5] = (s16)((x2 - t1 + R) >> 18);
        o[3] = (s16)((x3 + t0 + R) >> 18); o[4] = (s16)((x3 - t0 + R) >> 18);
    }
}
static inline u8 clip8(int v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : v); }

/* ---------------- motion compensation ---------------- */
/* Predict an n x n block (n = 16 or 8) at (x, y) of a plane w x h from ref, vector (mx, my) in half pixels */
static void mc(u8 *dst, int dstride, const u8 *ref, int w, int h, int x, int y, int mx, int my, int n) {
    int sx = x + (mx >> 1), sy = y + (my >> 1), hx = mx & 1, hy = my & 1;
    u8 tmpb[17 * 17]; const u8 *src; int ss;
    if (sx >= 0 && sy >= 0 && sx + n + hx <= w && sy + n + hy <= h) { src = ref + sy * w + sx; ss = w; }
    else {                                       /* reaching past the edge: repeat the border pixels */
        for (int j = 0; j <= n; j++) {
            int yy = sy + j; yy = yy < 0 ? 0 : yy >= h ? h - 1 : yy;
            for (int i = 0; i <= n; i++) { int xx = sx + i; xx = xx < 0 ? 0 : xx >= w ? w - 1 : xx; tmpb[j * 17 + i] = ref[yy * w + xx]; }
        }
        src = tmpb; ss = 17;
    }
    if (!hx && !hy) {
        for (int j = 0; j < n; j++) {
            const u8 *s = src + j * ss; u8 *d = dst + j * dstride;
            if ((((unsigned long)s | (unsigned long)d) & 3) == 0) { for (int i = 0; i < n; i += 4) *(u32 *)(d + i) = *(const u32 *)(s + i); }
            else for (int i = 0; i < n; i++) d[i] = s[i];
        }
    } else if (hx && !hy) {
        for (int j = 0; j < n; j++) { const u8 *s = src + j * ss; u8 *d = dst + j * dstride; for (int i = 0; i < n; i++) d[i] = (u8)((s[i] + s[i + 1] + 1) >> 1); }
    } else if (!hx) {
        for (int j = 0; j < n; j++) { const u8 *s = src + j * ss; u8 *d = dst + j * dstride; for (int i = 0; i < n; i++) d[i] = (u8)((s[i] + s[i + ss] + 1) >> 1); }
    } else {
        for (int j = 0; j < n; j++) { const u8 *s = src + j * ss; u8 *d = dst + j * dstride; for (int i = 0; i < n; i++) d[i] = (u8)((s[i] + s[i + 1] + s[i + ss] + s[i + ss + 1] + 2) >> 2); }
    }
}

/* ---------------- motion vector prediction ---------------- */
static inline s16 *mvat(int bx, int by) { return mvg + ((by + 1) * mvg_w + bx + 1) * 2; }   /* 8x8 block coordinates */
static inline int mid3(int a, int b, int c) { int mx = a > b ? a : b, mn = a < b ? a : b; return c > mx ? mx : c < mn ? mn : c; }
static void pred_mv(int mbx, int mby, int blk, int *px, int *py) {
    int bx = mbx * 2 + (blk & 1), by = mby * 2 + (blk >> 1);
    static const int off[4] = { 2, 1, 1, -1 };
    s16 *A = mvat(bx - 1, by);
    if (mby == 0 && blk < 2) { *px = A[0]; *py = A[1]; return; }
    s16 *B = mvat(bx, by - 1), *C = mvat(bx + off[blk], by - 1);
    if (mby == 0 && mbx == 0) A[0] = A[1] = 0;      /* as ffmpeg (which made most .flv files) does: this also clears block 2's vector */
    *px = mid3(A[0], B[0], C[0]); *py = mid3(A[1], B[1], C[1]);
}
static int read_mv(int pred) {
    int code = vlc(vl_mvd, 12);
    if (code < 0) return 0x7FFF;
    int v = code;
    if (code && getb(1)) v = -v;
    v += pred;
    v = ((v + 32) & 63) - 32;                     /* wraps into -32..31 (half pixels) */
    return v;
}

/* ---------------- blocks ---------------- */
static int ver;    /* 0: H.263 escapes, 1: Sorenson escapes */
static int read_block(s16 *blk, int intra, int coded, int q) {
    memset(blk, 0, 128);
    int i = 0;
    if (intra) { int dc = (int)getb(8); if (dc == 255) dc = 128; blk[0] = (s16)(dc * 8); i = 1; }
    if (!coded) return 1;
    int qmul = q * 2, qadd = (q - 1) | 1;
    for (;;) {
        int s = vlc(vl_tc, 12), last, run, level;
        if (s < 0) { err = "bad coefficient code"; return 0; }
        if (s == 102) {
            if (ver) {
                int is11 = (int)getb(1); last = (int)getb(1); run = (int)getb(6);
                level = getsb(is11 ? 11 : 7);
            } else {
                last = (int)getb(1); run = (int)getb(6); level = (s8)getb(8);
                if (level == -128) { err = "bad escape"; return 0; }
            }
        } else {
            last = s >= 58; run = tc_run[s]; level = tc_level[s];
            if (getb(1)) level = -level;
        }
        i += run;
        if (i > 63) { err = "too many coefficients"; return 0; }
        int v = level > 0 ? level * qmul + qadd : level * qmul - qadd;
        if (v > 2047) v = 2047; if (v < -2048) v = -2048;
        blk[zigzag[i]] = (s16)v;
        i++;
        if (last) break;
    }
    return 1;
}
static void put_block(u8 *d, int stride, s16 *b) {   /* intra: pixels */
    idct(b);
    for (int j = 0; j < 8; j++) for (int i = 0; i < 8; i++) d[j * stride + i] = clip8(b[j * 8 + i]);
}
static void add_block(u8 *d, int stride, s16 *b) {   /* inter: prediction + residual */
    idct(b);
    for (int j = 0; j < 8; j++) for (int i = 0; i < 8; i++) d[j * stride + i] = clip8(d[j * stride + i] + b[j * 8 + i]);
}

static int round_chroma(int x) {                     /* sum of four luma vectors -> chroma vector (half pixels) */
    static const u8 tab[16] = { 0,0,0,1,1,1,1,1,0,0,0,0,0,0,1,1 };
    return tab[x & 15] + (x >> 3);
}

/* ---------------- picture ---------------- */
static int header(int *w, int *h, int *type, int *q) {
    if (getb(17) != 1) { err = "not a Sorenson picture"; return 0; }
    ver = (int)getb(5);
    if (ver > 1) { err = "unknown Sorenson version"; return 0; }
    skip(8);
    int f = (int)getb(3);
    static const short fw[] = { 0, 0, 352, 176, 128, 320, 160 }, fh[] = { 0, 0, 288, 144, 96, 240, 120 };
    if (f == 0) { *w = (int)getb(8); *h = (int)getb(8); }
    else if (f == 1) { *w = (int)getb(16); *h = (int)getb(16); }
    else if (f < 7) { *w = fw[f]; *h = fh[f]; }
    else { err = "bad picture size"; return 0; }
    if (*w < 16 || *h < 16 || *w > 1024 || *h > 1024) { err = "bad picture size"; return 0; }
    *type = (int)getb(2);
    if (*type == 3) { err = "bad picture type"; return 0; }
    skip(1);
    *q = (int)getb(5);
    if (!*q) { err = "bad quantizer"; return 0; }
    for (int k = 0; k < 64 && getb(1); k++) skip(8);   /* PEI / PSPARE */
    return 1;
}
static int peek(const u8 *d, u32 n, int *w, int *h, int *type, int *q) {   /* header only, from a padded copy */
    static u8 hb[128]; u32 k = n < 96 ? n : 96;
    memset(hb, 0, sizeof hb); memcpy(hb, d, k); bs = hb; bpos = 0; bend = k * 8;
    return header(w, h, type, q);
}
int spark_is_key(const u8 *d, u32 n) { int w, h, t, q; return peek(d, n, &w, &h, &t, &q) && t == 0; }

int spark_decode(const u8 *data, u32 len, SparkFrame *out) {
    static int tables;
    if (!tables) {
        vlc_build(vl_mi, 9, mcbpc_i, 0, 9); vlc_build(vl_mp, 9, mcbpc_p, 0, 21); vlc_build(vl_cbpy, 6, cbpy_t, 0, 16);
        vlc_build(vl_mvd, 12, mvd_t, 0, 33); vlc_build(vl_tc, 12, 0, tcoef_t, 103); tables = 1;
    }
    err = "";
    if (len < 4) { err = "empty picture"; return 0; }
    /* read the header from the original data first (setup() places the padded buffer) */
    int w, h, type, q;
    if (!peek(data, len, &w, &h, &type, &q)) return 0;
    if (!setup(w, h)) return 0;
    if (len + 64 > padsz) { err = "picture too large"; return 0; }
    memcpy(pad, data, len); memset(pad + len, 0, 64);
    bs = pad; bpos = 0; bend = len * 8;
    header(&w, &h, &type, &q);
    if (type != 0 && !have_ref) { err = "waiting for a key frame"; return 0; }
    int target = (cur_ref + (type == 2 ? 2 : 1)) % 3;     /* disposable pictures don't replace the reference */
    u8 *Y = fr[target][0], *U = fr[target][1], *V = fr[target][2];
    const u8 *RY = fr[cur_ref][0], *RU = fr[cur_ref][1], *RV = fr[cur_ref][2];
    int yw = MBW * 16, yh = MBH * 16, cw = MBW * 8, ch = MBH * 8;
    memset(mvg, 0, (u32)mvg_w * (MBH * 2 + 1) * 4);
    static s16 blk[6][64];
    for (int my = 0; my < MBH; my++) for (int mx = 0; mx < MBW; mx++) {
        if (bpos > bend + 64) { err = "picture data ended early"; goto fail; }
        int intra, cbpc, dq, four = 0;
        u8 *dy = Y + my * 16 * yw + mx * 16, *du = U + my * 8 * cw + mx * 8, *dv = V + my * 8 * cw + mx * 8;
        if (type) {
            if (getb(1)) {                           /* not coded: copy */
                mc(dy, yw, RY, yw, yh, mx * 16, my * 16, 0, 0, 16);
                mc(du, cw, RU, cw, ch, mx * 8, my * 8, 0, 0, 8);
                mc(dv, cw, RV, cw, ch, mx * 8, my * 8, 0, 0, 8);
                for (int k = 0; k < 4; k++) { s16 *m = mvat(mx * 2 + (k & 1), my * 2 + (k >> 1)); m[0] = m[1] = 0; }
                continue;
            }
            int c;
            do { c = vlc(vl_mp, 9); } while (c == 20);
            if (c < 0) { err = "bad macroblock type"; goto fail; }
            intra = (c & 4) != 0; dq = (c & 8) != 0; four = (c & 16) != 0; cbpc = c & 3;
        } else {
            int c;
            do { c = vlc(vl_mi, 9); } while (c == 8);
            if (c < 0) { err = "bad macroblock type"; goto fail; }
            intra = 1; dq = (c & 4) != 0; cbpc = c & 3;
        }
        int cbpy = vlc(vl_cbpy, 6);
        if (cbpy < 0) { err = "bad block pattern"; goto fail; }
        if (!intra) cbpy ^= 15;
        if (dq) { static const s8 dqt[4] = { -1, -2, 1, 2 }; q += dqt[getb(2)]; if (q < 1) q = 1; if (q > 31) q = 31; }
        int cbp = (cbpy << 2) | cbpc;
        if (intra) {
            for (int k = 0; k < 4; k++) { s16 *m = mvat(mx * 2 + (k & 1), my * 2 + (k >> 1)); m[0] = m[1] = 0; }
            for (int b = 0; b < 6; b++) if (!read_block(blk[b], 1, cbp & (32 >> b), q)) goto fail;
            for (int b = 0; b < 4; b++) put_block(dy + (b >> 1) * 8 * yw + (b & 1) * 8, yw, blk[b]);
            put_block(du, cw, blk[4]); put_block(dv, cw, blk[5]);
            continue;
        }
        int vx[4], vy[4];
        if (!four) {
            int px, py; pred_mv(mx, my, 0, &px, &py);
            int a = read_mv(px), b = read_mv(py);
            if (a == 0x7FFF || b == 0x7FFF) { err = "bad motion vector"; goto fail; }
            for (int k = 0; k < 4; k++) { vx[k] = a; vy[k] = b; s16 *m = mvat(mx * 2 + (k & 1), my * 2 + (k >> 1)); m[0] = (s16)a; m[1] = (s16)b; }
        } else {
            for (int k = 0; k < 4; k++) {
                int px, py; pred_mv(mx, my, k, &px, &py);
                int a = read_mv(px), b = read_mv(py);
                if (a == 0x7FFF || b == 0x7FFF) { err = "bad motion vector"; goto fail; }
                vx[k] = a; vy[k] = b; s16 *m = mvat(mx * 2 + (k & 1), my * 2 + (k >> 1)); m[0] = (s16)a; m[1] = (s16)b;
            }
        }
        for (int b = 0; b < 6; b++) if (!read_block(blk[b], 0, cbp & (32 >> b), q)) goto fail;
        /* prediction */
        int cx, cy;
        if (!four) {
            mc(dy, yw, RY, yw, yh, mx * 16, my * 16, vx[0], vy[0], 16);
            cx = (vx[0] >> 1) | (vx[0] & 1); cy = (vy[0] >> 1) | (vy[0] & 1);
        } else {
            for (int k = 0; k < 4; k++) mc(dy + (k >> 1) * 8 * yw + (k & 1) * 8, yw, RY, yw, yh, mx * 16 + (k & 1) * 8, my * 16 + (k >> 1) * 8, vx[k], vy[k], 8);
            cx = round_chroma(vx[0] + vx[1] + vx[2] + vx[3]); cy = round_chroma(vy[0] + vy[1] + vy[2] + vy[3]);
        }
        mc(du, cw, RU, cw, ch, mx * 8, my * 8, cx, cy, 8);
        mc(dv, cw, RV, cw, ch, mx * 8, my * 8, cx, cy, 8);
        for (int b = 0; b < 4; b++) if (cbp & (32 >> b)) add_block(dy + (b >> 1) * 8 * yw + (b & 1) * 8, yw, blk[b]);
        if (cbp & 2) add_block(du, cw, blk[4]);
        if (cbp & 1) add_block(dv, cw, blk[5]);
    }
    if (type != 2) { cur_ref = target; have_ref = 1; }
    out->y = Y; out->u = U; out->v = V; out->w = W; out->h = H; out->ystride = yw; out->cstride = cw;
    return 1;
fail:
    /* show what decoded (the rest is the previous picture's content); a broken reference waits for a key frame */
    if (type == 0) { cur_ref = target; have_ref = 1; }
    out->y = Y; out->u = U; out->v = V; out->w = W; out->h = H; out->ystride = yw; out->cstride = cw;
    return 0;
}

/* ---------------- colour conversion ---------------- */
static int conv_ready;
/* the three colours in one number, 10 bits each: blue from bit 0, red from 11, green from 21, all 256 too high - so a colour
 * below 0 has neither of its top two bits, one above 255 has the upper one */
static u32 cy_[256], cu_[256], cv_[256];
void yuv_to_rgb565(const SparkFrame *f, u16 *dst, int stride, int w, int h, int cx, int cy, int cw, int ch) {
    if (!conv_ready) {
        for (int i = 0; i < 256; i++) {
            int y = (298 * (i - 16)) >> 8, rv = (409 * (i - 128)) >> 8, gu = (100 * (i - 128)) >> 8, gv = (208 * (i - 128)) >> 8, bu = (516 * (i - 128)) >> 8; if (y < 0) y = 0; if (bu < -256) bu = -256;
            cy_[i] = (u32)y * 0x200801u + 0x20080100u; cu_[i] = (u32)bu - ((u32)gu << 21); cv_[i] = ((u32)rv << 11) - ((u32)gv << 21);
        }
        conv_ready = 1;
    }
    if (w <= 0 || h <= 0 || cw <= 0 || ch <= 0) return;
    if (cx < 0) cx = 0; if (cy < 0) cy = 0; if (cx + cw > f->w) cw = f->w - cx; if (cy + ch > f->h) ch = f->h - cy;
    if (cw <= 0 || ch <= 0) return;
    u32 sx = ((u32)cw << 16) / (u32)w, sy = ((u32)ch << 16) / (u32)h;
    static u16 xs[1024]; if (w > 1024) w = 1024;
    for (int i = 0; i < w; i++) xs[i] = (u16)(cx + (int)((i * sx + sx / 2) >> 16));
    for (int j = 0; j < h; j++) {
        int yy = cy + (int)((j * sy + sy / 2) >> 16); if (yy >= f->h) yy = f->h - 1;
        const u8 *Y = f->y + yy * f->ystride, *U = f->u + (yy >> 1) * f->cstride, *V = f->v + (yy >> 1) * f->cstride;
        u16 *d = dst + j * stride, *e = d + w; const u16 *xp = xs; int had = -1; u32 col = 0;
        do {
            int x = *xp++, c = x >> 1; if (c != had) { had = c; col = cu_[U[c]] + cv_[V[c]]; }
            u32 v = col + cy_[Y[x]];
            if ((v & 0x60180300u) != 0x20080100u) {              /* a colour is too low or too high */
                u32 b = v & 1023, r = v >> 11 & 1023, g = v >> 21 & 1023; b = b < 256 ? 256 : b > 511 ? 511 : b; r = r < 256 ? 256 : r > 511 ? 511 : r; g = g < 256 ? 256 : g > 511 ? 511 : g; v = b | r << 11 | g << 21; }
            *d++ = (u16)((v >> 3 & 0xF81F) | (v >> 18 & 0x7E0));
        } while (d != e);
    }
}
