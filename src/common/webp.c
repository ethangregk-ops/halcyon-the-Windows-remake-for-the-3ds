/* Halcyon WebP decoder: lossy (VP8 key frame, RFC 6386), lossless (VP8L, RFC 9649) and
 * alpha (ALPH). Own code; the VP8 probability and quantizer tables come from libwebp
 * (vp8_tables.h, BSD licence). Output: RGB rows, alpha blended onto white. */
#include "webp.h"
#include "vp8_tables.h"
typedef unsigned long long u64;
extern u32 image_blend_bg;                                 /* image.c: what transparent parts are blended onto */
#define BGC(k) ((image_blend_bg >> (16 - 8 * (k))) & 255)

static const char *werr;
#define WFAIL(m) do { werr = (m); return 0; } while (0)
static WebpOut *O;
static void *walloc(u32 n) { return O->alloc(n); }
static u32 le24(const u8 *p) { return p[0] | p[1] << 8 | (u32)p[2] << 16; }
static u32 le32w(const u8 *p) { return p[0] | p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u8 clip8(int v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : v); }

/* =============================== VP8L =============================== */
static struct { const u8 *d; u32 n, pos; u64 bits; int nb; int eos; } L;
static void lfill(void) { while (L.nb <= 56) { u64 b = 0; if (L.pos < L.n) b = L.d[L.pos++]; else L.eos++; L.bits |= b << L.nb; L.nb += 8; } }
static u32 lbits(int k) { if (!k) return 0; if (L.nb < k) lfill(); u32 v = (u32)(L.bits & ((1ull << k) - 1)); L.bits >>= k; L.nb -= k; return v; }
/* canonical prefix code, decoded bit by bit (first bit read = most significant), as in DEFLATE */
typedef struct { u16 count[16]; u16 *sym; int single; } LHuff;
static int lhuff_build(LHuff *h, const u8 *len, int n) {
    u16 off[16]; int used = 0, last = 0;
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) if (len[i]) { h->count[len[i]]++; used++; last = i; }
    h->sym = walloc((u32)(used ? used : 1) * 2); if (!h->sym) return 0;
    h->single = used <= 1 ? last : -1;               /* one (or no) symbol: takes no bits */
    off[1] = 0; for (int i = 1; i < 15; i++) off[i + 1] = off[i] + h->count[i];
    for (int i = 0; i < n; i++) if (len[i]) h->sym[off[len[i]]++] = (u16)i;
    return 1;
}
static int lhuff_read(const LHuff *h) {
    if (h->single >= 0) return h->single;
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= (int)lbits(1); int c = h->count[l];
        if (code - c < first) return h->sym[index + (code - first)];
        index += c; first += c; first <<= 1; code <<= 1;
    }
    L.eos++; return 0;
}
static int lread_code(LHuff *h, int alphabet, u8 *lens) {
    memset(lens, 0, (u32)alphabet);
    if (lbits(1)) {                                       /* simple code: 1 or 2 symbols */
        int ns = (int)lbits(1) + 1, first8 = (int)lbits(1);
        int s0 = (int)lbits(first8 ? 8 : 1); if (s0 >= alphabet) WFAIL("bad WebP code");
        lens[s0] = 1;
        if (ns == 2) { int s1 = (int)lbits(8); if (s1 >= alphabet) WFAIL("bad WebP code"); lens[s1] = 1; }
    } else {
        static const u8 order[19] = {17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
        u8 cl[19]; memset(cl, 0, 19);
        int nc = (int)lbits(4) + 4; for (int i = 0; i < nc; i++) cl[order[i]] = (u8)lbits(3);
        LHuff c; if (!lhuff_build(&c, cl, 19)) WFAIL("out of memory");
        int max_sym = alphabet;
        if (lbits(1)) { int nbits = 2 + 2 * (int)lbits(3); max_sym = 2 + (int)lbits(nbits); if (max_sym > alphabet) WFAIL("bad WebP code"); }
        int prev = 8, s = 0;
        while (s < alphabet) {
            if (max_sym-- == 0) break;
            int v = lhuff_read(&c);
            if (v < 16) { lens[s++] = (u8)v; if (v) prev = v; }
            else {
                static const u8 xb[3] = {2, 3, 7}, xo[3] = {3, 3, 11};
                int rep = (int)lbits(xb[v - 16]) + xo[v - 16];
                if (s + rep > alphabet) WFAIL("bad WebP code");
                while (rep--) lens[s++] = (u8)(v == 16 ? prev : 0);
            }
            if (L.eos > 8) WFAIL("WebP data ends early");
        }
    }
    return lhuff_build(h, lens, alphabet) ? 1 : (werr = "out of memory", 0);
}
static u32 lprefix(int p) { if (p < 4) return (u32)p + 1; int eb = (p - 2) >> 1; u32 off = (u32)(2 + (p & 1)) << eb; return off + lbits(eb) + 1; }
static const u8 kCodeToPlane[120] = {
  0x18, 0x07, 0x17, 0x19, 0x28, 0x06, 0x27, 0x29, 0x16, 0x1a, 0x26, 0x2a, 0x38, 0x05, 0x37, 0x39, 0x15, 0x1b, 0x36, 0x3a,
  0x25, 0x2b, 0x48, 0x04, 0x47, 0x49, 0x14, 0x1c, 0x35, 0x3b, 0x46, 0x4a, 0x24, 0x2c, 0x58, 0x45, 0x4b, 0x34, 0x3c, 0x03,
  0x57, 0x59, 0x13, 0x1d, 0x56, 0x5a, 0x23, 0x2d, 0x44, 0x4c, 0x55, 0x5b, 0x33, 0x3d, 0x68, 0x02, 0x67, 0x69, 0x12, 0x1e,
  0x66, 0x6a, 0x22, 0x2e, 0x54, 0x5c, 0x43, 0x4d, 0x65, 0x6b, 0x32, 0x3e, 0x78, 0x01, 0x77, 0x79, 0x53, 0x5d, 0x11, 0x1f,
  0x64, 0x6c, 0x42, 0x4e, 0x76, 0x7a, 0x21, 0x2f, 0x75, 0x7b, 0x31, 0x3f, 0x63, 0x6d, 0x52, 0x5e, 0x00, 0x74, 0x7c, 0x41,
  0x4f, 0x10, 0x20, 0x62, 0x6e, 0x30, 0x73, 0x7d, 0x51, 0x5f, 0x40, 0x72, 0x7e, 0x61, 0x6f, 0x50, 0x71, 0x7f, 0x60, 0x70 };

/* one entropy-coded image (the main image when level0) */
static u32 *ldecode_image(int w, int h, int level0);
typedef struct { int type, bits, xsize; u32 *data; } LTrans;
static LTrans trans[4]; static int ntrans;
static u32 *ldecode_image(int w, int h, int level0) {
    int xs = w;
    if (level0) {
        ntrans = 0; int seen = 0;
        while (lbits(1)) {
            int t = (int)lbits(2); if (seen & (1 << t) || ntrans >= 4) { werr = "bad WebP transform"; return 0; }
            seen |= 1 << t; LTrans *T = &trans[ntrans++]; T->type = t; T->xsize = xs; T->data = 0; T->bits = 0;
            if (t == 0 || t == 1) {
                T->bits = (int)lbits(3) + 2;
                T->data = ldecode_image((xs + (1 << T->bits) - 1) >> T->bits, (h + (1 << T->bits) - 1) >> T->bits, 0); if (!T->data) return 0;
            } else if (t == 3) {
                int nc = (int)lbits(8) + 1;
                T->bits = nc > 16 ? 0 : nc > 4 ? 1 : nc > 2 ? 2 : 3;
                u32 *pal = ldecode_image(nc, 1, 0); if (!pal) return 0;
                T->data = walloc(256 * 4); if (!T->data) { werr = "out of memory"; return 0; }
                for (int i = 0; i < 256; i++) T->data[i] = 0;
                T->data[0] = pal[0];
                for (int i = 1; i < nc; i++) {                 /* palette is delta-coded per channel */
                    u32 a = pal[i], b = T->data[i - 1], r = 0;
                    for (int k = 0; k < 32; k += 8) r |= ((((a >> k) & 255) + ((b >> k) & 255)) & 255) << k;
                    T->data[i] = r;
                }
                xs = (xs + (1 << T->bits) - 1) >> T->bits;
            }
        }
    }
    int cache_bits = 0;
    if (lbits(1)) { cache_bits = (int)lbits(4); if (cache_bits < 1 || cache_bits > 11) { werr = "bad WebP cache"; return 0; } }
    int hbits = 0, ngroups = 1; u32 *himg = 0; int hw = 0;
    if (level0 && lbits(1)) {
        hbits = (int)lbits(3) + 2; hw = (xs + (1 << hbits) - 1) >> hbits;
        himg = ldecode_image(hw, (h + (1 << hbits) - 1) >> hbits, 0); if (!himg) return 0;
        int hn = hw * ((h + (1 << hbits) - 1) >> hbits);
        for (int i = 0; i < hn; i++) { int g = (int)((himg[i] >> 8) & 0xffff); if (g + 1 > ngroups) ngroups = g + 1; }
        if (ngroups > 4096) { werr = "WebP too complex"; return 0; }
    }
    int csize = cache_bits ? 1 << cache_bits : 0;
    LHuff *H = walloc((u32)ngroups * 5 * sizeof(LHuff)); u8 *lens = walloc(256 + 24 + 2048 + 16);
    if (!H || !lens) { werr = "out of memory"; return 0; }
    for (int g = 0; g < ngroups; g++) {
        const int alpha[5] = {256 + 24 + csize, 256, 256, 256, 40};
        for (int k = 0; k < 5; k++) if (!lread_code(&H[g * 5 + k], alpha[k], lens)) return 0;
    }
    u32 *cache = csize ? walloc((u32)csize * 4) : 0;
    u32 *px = walloc((u32)xs * (u32)h * 4 + 4);
    if (!px || (csize && !cache)) { werr = "picture too large"; return 0; }
    if (cache) for (int i = 0; i < csize; i++) cache[i] = 0;
    u32 total = (u32)xs * (u32)h, i = 0, cached = 0;
    while (i < total) {
        if (L.eos > 8) { werr = "WebP data ends early"; return 0; }
        int x = (int)(i % (u32)xs), y = (int)(i / (u32)xs);
        const LHuff *G = H + (himg ? (int)((himg[(y >> hbits) * hw + (x >> hbits)] >> 8) & 0xffff) : 0) * 5;
        int code = lhuff_read(&G[0]);
        if (code < 256) {
            u32 r = (u32)lhuff_read(&G[1]), b = (u32)lhuff_read(&G[2]), a = (u32)lhuff_read(&G[3]);
            px[i++] = a << 24 | r << 16 | (u32)code << 8 | b;
        } else if (code < 256 + 24) {
            u32 len = lprefix(code - 256);
            int dsym = lhuff_read(&G[4]); u32 dcode = lprefix(dsym), dist;
            if (dcode > 120) dist = dcode - 120;
            else { int pc = kCodeToPlane[dcode - 1]; int dd = (pc >> 4) * xs + (8 - (pc & 15)); dist = dd >= 1 ? (u32)dd : 1; }
            if (dist > i || len > total - i) { werr = "bad WebP copy"; return 0; }
            for (u32 k = 0; k < len; k++, i++) px[i] = px[i - dist];
        } else {
            int key = code - 280; if (!cache || key >= csize) { werr = "bad WebP cache"; return 0; }
            while (cached < i) { u32 c = px[cached++]; cache[(0x1e35a7bdu * c) >> (32 - cache_bits)] = c; }
            px[i++] = cache[key];
        }
        if (cache) while (cached < i) { u32 c = px[cached++]; cache[(0x1e35a7bdu * c) >> (32 - cache_bits)] = c; }
    }
    return px;
}
static u32 avg2(u32 a, u32 b) { return (((a ^ b) & 0xfefefefeu) >> 1) + (a & b); }
static u32 clip255(u32 a) { return a < 256 ? a : ~a >> 24; }
static u32 sel(u32 a, u32 b, u32 c) {                      /* VP8L "Select" */
    int s = 0;
    for (int k = 0; k < 32; k += 8) { int A = (a >> k) & 255, B = (b >> k) & 255, C = (c >> k) & 255; int pb = B - C, pa = A - C; s += (pb < 0 ? -pb : pb) - (pa < 0 ? -pa : pa); }
    return s <= 0 ? a : b;
}
static u32 addsub_full(u32 a, u32 b, u32 c) { u32 r = 0; for (int k = 0; k < 32; k += 8) r |= clip255(((a >> k) & 255) + ((b >> k) & 255) - ((c >> k) & 255)) << k; return r; }
static u32 addsub_half(u32 a, u32 b, u32 c) {
    u32 ave = avg2(a, b), r = 0;
    for (int k = 0; k < 32; k += 8) { int x = (int)((ave >> k) & 255), y = (int)((c >> k) & 255); r |= clip255((u32)(x + (x - y) / 2)) << k; }
    return r;
}
static u32 add_px(u32 a, u32 b) { return (((a & 0xff00ff00u) + (b & 0xff00ff00u)) & 0xff00ff00u) | (((a & 0x00ff00ffu) + (b & 0x00ff00ffu)) & 0x00ff00ffu); }
static u32 *lossless(const u8 *d, u32 n, int w, int h, int with_header) {
    memset(&L, 0, sizeof L); L.d = d; L.n = n;
    if (with_header) { lbits(8); w = (int)lbits(14) + 1; h = (int)lbits(14) + 1; lbits(1); if (lbits(3)) { werr = "unknown WebP version"; return 0; } }
    u32 *px = ldecode_image(w, h, 1); if (!px) return 0;
    for (int t = ntrans - 1; t >= 0; t--) {                 /* undo the transforms, last first */
        LTrans *T = &trans[t]; int xs = T->xsize;
        if (T->type == 2) { for (u32 i = 0; i < (u32)xs * (u32)h; i++) { u32 g = (px[i] >> 8) & 255, p = px[i]; px[i] = (p & 0xff00ff00u) | ((((p >> 16) + g) & 255) << 16) | ((p + g) & 255); } }
        else if (T->type == 0) {
            int bw = (xs + (1 << T->bits) - 1) >> T->bits;
            for (int y = 0; y < h; y++) for (int x = 0; x < xs; x++) {
                u32 *p = px + y * xs + x, pred;
                if (!y && !x) pred = 0xff000000u;
                else if (!y) pred = p[-1];
                else if (!x) pred = p[-xs];
                else {
                    const u32 *top = p - xs; u32 l = p[-1];
                    switch ((T->data[(y >> T->bits) * bw + (x >> T->bits)] >> 8) & 15) {
                    case 0: pred = 0xff000000u; break;               case 1: pred = l; break;
                    case 2: pred = top[0]; break;                    case 3: pred = top[1]; break;
                    case 4: pred = top[-1]; break;                   case 5: pred = avg2(avg2(l, top[1]), top[0]); break;
                    case 6: pred = avg2(l, top[-1]); break;          case 7: pred = avg2(l, top[0]); break;
                    case 8: pred = avg2(top[-1], top[0]); break;     case 9: pred = avg2(top[0], top[1]); break;
                    case 10: pred = avg2(avg2(l, top[-1]), avg2(top[0], top[1])); break;
                    case 11: pred = sel(top[0], l, top[-1]); break;  case 12: pred = addsub_full(l, top[0], top[-1]); break;
                    default: pred = addsub_half(l, top[0], top[-1]); break;
                    }
                }
                *p = add_px(*p, pred);
            }
        } else if (T->type == 1) {
            int bw = (xs + (1 << T->bits) - 1) >> T->bits;
            for (int y = 0; y < h; y++) for (int x = 0; x < xs; x++) {
                u32 m = T->data[(y >> T->bits) * bw + (x >> T->bits)], p = px[y * xs + x];
                s8 g2r = (s8)(m & 255), g2b = (s8)((m >> 8) & 255), r2b = (s8)((m >> 16) & 255), g = (s8)((p >> 8) & 255);
                int r = (int)((p >> 16) & 255), b = (int)(p & 255);
                r = (r + ((g2r * g) >> 5)) & 255;
                b = (b + ((g2b * g) >> 5) + ((r2b * (s8)r) >> 5)) & 255;
                px[y * xs + x] = (p & 0xff00ff00u) | (u32)r << 16 | (u32)b;
            }
        } else {                                              /* colour indexing: unpack, look up */
            int bits = T->bits, bpp = 8 >> bits, per = 1 << bits, wfull = xs;   /* xs here is the unpacked width */
            int packed_w = (wfull + per - 1) >> bits;
            u32 *out = walloc((u32)wfull * (u32)h * 4 + 4); if (!out) { werr = "picture too large"; return 0; }
            for (int y = 0; y < h; y++) for (int x = 0; x < wfull; x++) {
                u32 g = (px[y * packed_w + (x >> bits)] >> 8) & 255;
                u32 idx = bits ? (g >> (bpp * (x & (per - 1)))) & ((1u << bpp) - 1) : g;
                out[y * wfull + x] = T->data[idx];
            }
            px = out;
        }
    }
    return px;
}

/* =============================== VP8 (lossy) =============================== */
static struct { const u8 *p, *end; u32 value; int range, count; } B;          /* boolean decoder */
static void binit(const u8 *p, u32 n) { B.p = p; B.end = p + n; B.value = 0; B.count = -8; B.range = 255;
    for (int i = 0; i < 2; i++) { B.value = (B.value << 8) | (B.p < B.end ? *B.p++ : 0); } B.count = 0; }
static int bget(int prob) {
    u32 split = 1 + ((((u32)B.range - 1) * (u32)prob) >> 8), big = split << 8; int bit;
    if (B.value >= big) { B.range -= (int)split; B.value -= big; bit = 1; } else { B.range = (int)split; bit = 0; }
    while (B.range < 128) { B.value <<= 1; B.range <<= 1; if (++B.count == 8) { B.count = 0; B.value |= B.p < B.end ? *B.p++ : 0; } }
    return bit;
}
static int blit(int n) { int v = 0; while (n--) v = (v << 1) | bget(128); return v; }
static int bsigned(int n) { int v = blit(n); return bget(128) ? -v : v; }
static int bopt(int n) { return bget(128) ? bsigned(n) : 0; }

typedef struct { const u8 *p, *end; u32 value; int range, count; } BState;
static void bsave(BState *s) { s->p = B.p; s->end = B.end; s->value = B.value; s->range = B.range; s->count = B.count; }
static void bload(const BState *s) { B.p = s->p; B.end = s->end; B.value = s->value; B.range = s->range; B.count = s->count; }

static const u8 ZZ4[16] = {0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15};
static const u8 BANDS[17] = {0, 1, 2, 3, 6, 4, 5, 6, 6, 6, 6, 6, 6, 6, 6, 7, 0};
static const u8 CAT3[] = {173, 148, 140, 0}, CAT4[] = {176, 155, 140, 135, 0}, CAT5[] = {180, 157, 141, 134, 130, 0},
                CAT6[] = {254, 254, 243, 230, 196, 177, 153, 140, 133, 130, 129, 0};
static const u8 *const CATS[4] = {CAT3, CAT4, CAT5, CAT6};
static u8 coef[4][8][3][11];
static int large(const u8 *p) {
    int v;
    if (!bget(p[3])) { if (!bget(p[4])) v = 2; else v = 3 + bget(p[5]); }
    else if (!bget(p[6])) { if (!bget(p[7])) v = 5 + bget(159); else { v = 7 + 2 * bget(165); v += bget(145); } }
    else { int b1 = bget(p[8]), b0 = bget(p[9 + b1]), cat = 2 * b1 + b0; v = 0; for (const u8 *t = CATS[cat]; *t; t++) v += v + bget(*t); v += 3 + (8 << cat); }
    return v;
}
/* one block's tokens; returns the index after the last token read (as libwebp's GetCoeffs) */
static int tokens(int type, int ctx, const u16 dq[2], int n, s16 *out) {
    const u8 *p = coef[type][BANDS[n]][ctx];
    for (; n < 16; n++) {
        if (!bget(p[0])) return n;
        while (!bget(p[1])) { p = coef[type][BANDS[++n]][0]; if (n == 16) return 16; }
        int v; const u8 (*nx)[11] = coef[type][BANDS[n + 1]];
        if (!bget(p[2])) { v = 1; p = nx[1]; } else { v = large(p); p = nx[2]; }
        out[ZZ4[n]] = (s16)((bget(128) ? -v : v) * dq[n > 0]);
    }
    return 16;
}
#define MUL1(a) (((int)((u32)(a) * 20091u) >> 16) + (a))
#define MUL2(a) ((int)((u32)(a) * 35468u) >> 16)
static void idct_add(const s16 *in, u8 *dst, int stride) {
    int C[16], *t = C;
    for (int i = 0; i < 4; i++, t += 4) {
        int a = in[i] + in[8 + i], b = in[i] - in[8 + i], c = MUL2(in[4 + i]) - MUL1(in[12 + i]), d = MUL1(in[4 + i]) + MUL2(in[12 + i]);
        t[0] = a + d; t[1] = b + c; t[2] = b - c; t[3] = a - d;
    }
    t = C;
    for (int i = 0; i < 4; i++, t++, dst += stride) {
        int dc = t[0] + 4, a = dc + t[8], b = dc - t[8], c = MUL2(t[4]) - MUL1(t[12]), d = MUL1(t[4]) + MUL2(t[12]);
        dst[0] = clip8(dst[0] + ((a + d) >> 3)); dst[1] = clip8(dst[1] + ((b + c) >> 3));
        dst[2] = clip8(dst[2] + ((b - c) >> 3)); dst[3] = clip8(dst[3] + ((a - d) >> 3));
    }
}
static void iwht(const s16 *in, s16 *out) {                /* Y2 -> the DC of the 16 luma blocks */
    int t[16];
    for (int i = 0; i < 4; i++) {
        int a0 = in[i] + in[12 + i], a1 = in[4 + i] + in[8 + i], a2 = in[4 + i] - in[8 + i], a3 = in[i] - in[12 + i];
        t[i] = a0 + a1; t[8 + i] = a0 - a1; t[4 + i] = a3 + a2; t[12 + i] = a3 - a2;
    }
    for (int i = 0; i < 4; i++) {
        int dc = t[i * 4] + 3, a0 = dc + t[3 + i * 4], a1 = t[1 + i * 4] + t[2 + i * 4], a2 = t[1 + i * 4] - t[2 + i * 4], a3 = dc - t[3 + i * 4];
        out[(i * 4 + 0) * 16] = (s16)((a0 + a1) >> 3); out[(i * 4 + 1) * 16] = (s16)((a3 + a2) >> 3);
        out[(i * 4 + 2) * 16] = (s16)((a0 - a1) >> 3); out[(i * 4 + 3) * 16] = (s16)((a3 - a2) >> 3);
    }
}
/* ---- prediction, on a work area with a border: row -1 above, column -1 left ---- */
#define AVG3(a, b, c) ((u8)(((a) + 2 * (b) + (c) + 2) >> 2))
#define AVG2(a, b) ((u8)(((a) + (b) + 1) >> 1))
#define D(x, y) d[(x) + (y) * S]
static void pred4(int mode, u8 *d, int S, const u8 *top) {   /* top: 8 pixels above (incl. above-right) */
    int I = d[-1], J = d[-1 + S], K = d[-1 + 2 * S], Lf = d[-1 + 3 * S], X = top[-1];
    int A = top[0], Bv = top[1], Cv = top[2], Dv = top[3], E = top[4], F = top[5], G = top[6], Hh = top[7];
    switch (mode) {
    case 0: { int dc = 4; for (int i = 0; i < 4; i++) dc += top[i] + d[-1 + i * S]; dc >>= 3; for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) D(x, y) = (u8)dc; } break;
    case 1: for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) D(x, y) = clip8(d[-1 + y * S] + top[x] - X); break;
    case 2: { u8 v[4] = { AVG3(X, A, Bv), AVG3(A, Bv, Cv), AVG3(Bv, Cv, Dv), AVG3(Cv, Dv, E) }; for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) D(x, y) = v[x]; } break;
    case 3: { u8 v[4] = { AVG3(X, I, J), AVG3(I, J, K), AVG3(J, K, Lf), AVG3(K, Lf, Lf) }; for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) D(x, y) = v[y]; } break;
    case 4:                                                                       /* RD */
        D(0, 3) = AVG3(J, K, Lf); D(1, 3) = D(0, 2) = AVG3(I, J, K); D(2, 3) = D(1, 2) = D(0, 1) = AVG3(X, I, J);
        D(3, 3) = D(2, 2) = D(1, 1) = D(0, 0) = AVG3(A, X, I); D(3, 2) = D(2, 1) = D(1, 0) = AVG3(Bv, A, X);
        D(3, 1) = D(2, 0) = AVG3(Cv, Bv, A); D(3, 0) = AVG3(Dv, Cv, Bv); break;
    case 5:                                                                       /* VR */
        D(0, 0) = D(1, 2) = AVG2(X, A); D(1, 0) = D(2, 2) = AVG2(A, Bv); D(2, 0) = D(3, 2) = AVG2(Bv, Cv); D(3, 0) = AVG2(Cv, Dv);
        D(0, 3) = AVG3(K, J, I); D(0, 2) = AVG3(J, I, X); D(0, 1) = D(1, 3) = AVG3(I, X, A); D(1, 1) = D(2, 3) = AVG3(X, A, Bv);
        D(2, 1) = D(3, 3) = AVG3(A, Bv, Cv); D(3, 1) = AVG3(Bv, Cv, Dv); break;
    case 6:                                                                       /* LD */
        D(0, 0) = AVG3(A, Bv, Cv); D(1, 0) = D(0, 1) = AVG3(Bv, Cv, Dv); D(2, 0) = D(1, 1) = D(0, 2) = AVG3(Cv, Dv, E);
        D(3, 0) = D(2, 1) = D(1, 2) = D(0, 3) = AVG3(Dv, E, F); D(3, 1) = D(2, 2) = D(1, 3) = AVG3(E, F, G);
        D(3, 2) = D(2, 3) = AVG3(F, G, Hh); D(3, 3) = AVG3(G, Hh, Hh); break;
    case 7:                                                                       /* VL */
        D(0, 0) = AVG2(A, Bv); D(1, 0) = D(0, 2) = AVG2(Bv, Cv); D(2, 0) = D(1, 2) = AVG2(Cv, Dv); D(3, 0) = D(2, 2) = AVG2(Dv, E);
        D(0, 1) = AVG3(A, Bv, Cv); D(1, 1) = D(0, 3) = AVG3(Bv, Cv, Dv); D(2, 1) = D(1, 3) = AVG3(Cv, Dv, E);
        D(3, 1) = D(2, 3) = AVG3(Dv, E, F); D(3, 2) = AVG3(E, F, G); D(3, 3) = AVG3(F, G, Hh); break;
    case 8:                                                                       /* HD */
        D(0, 0) = D(2, 1) = AVG2(I, X); D(0, 1) = D(2, 2) = AVG2(J, I); D(0, 2) = D(2, 3) = AVG2(K, J); D(0, 3) = AVG2(Lf, K);
        D(3, 0) = AVG3(A, Bv, Cv); D(2, 0) = AVG3(X, A, Bv); D(1, 0) = D(3, 1) = AVG3(I, X, A); D(1, 1) = D(3, 2) = AVG3(J, I, X);
        D(1, 2) = D(3, 3) = AVG3(K, J, I); D(1, 3) = AVG3(Lf, K, J); break;
    default:                                                                      /* HU */
        D(0, 0) = AVG2(I, J); D(2, 0) = D(0, 1) = AVG2(J, K); D(2, 1) = D(0, 2) = AVG2(K, Lf); D(1, 0) = AVG3(I, J, K);
        D(3, 0) = D(1, 1) = AVG3(J, K, Lf); D(3, 1) = D(1, 2) = AVG3(K, Lf, Lf);
        D(3, 2) = D(2, 2) = D(0, 3) = D(1, 3) = D(2, 3) = D(3, 3) = (u8)Lf; break;
    }
}
/* 16x16 / 8x8 whole-block modes: 0 DC, 1 TM, 2 V, 3 H */
static void predn(int mode, u8 *d, int S, int n, int have_top, int have_left) {
    if (mode == 0) {
        int dc = 0, sh = n == 16 ? 4 : 3;
        if (have_top && have_left) { for (int i = 0; i < n; i++) dc += d[i - S] + d[-1 + i * S]; dc = (dc + n) >> (sh + 1); }
        else if (have_top) { for (int i = 0; i < n; i++) dc += d[i - S]; dc = (dc + n / 2) >> sh; }
        else if (have_left) { for (int i = 0; i < n; i++) dc += d[-1 + i * S]; dc = (dc + n / 2) >> sh; }
        else dc = 128;
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) D(x, y) = (u8)dc;
    } else if (mode == 1) { int X = d[-1 - S]; for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) D(x, y) = clip8(d[-1 + y * S] + d[x - S] - X); }
    else if (mode == 2) { for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) D(x, y) = d[x - S]; }
    else { for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) D(x, y) = d[-1 + y * S]; }
}
/* ---- loop filter ---- */
static int sclip1(int v) { return v < -128 ? -128 : v > 127 ? 127 : v; }
static int sclip2(int v) { return v < -16 ? -16 : v > 15 ? 15 : v; }
static int ab(int v) { return v < 0 ? -v : v; }
static void f2(u8 *p, int s) { int p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s]; int a = 3 * (q0 - p0) + sclip1(p1 - q1);
    int a1 = sclip2((a + 4) >> 3), a2 = sclip2((a + 3) >> 3); p[-s] = clip8(p0 + a2); p[0] = clip8(q0 - a1); }
static void f4(u8 *p, int s) { int p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s]; int a = 3 * (q0 - p0);
    int a1 = sclip2((a + 4) >> 3), a2 = sclip2((a + 3) >> 3), a3 = (a1 + 1) >> 1;
    p[-2 * s] = clip8(p1 + a3); p[-s] = clip8(p0 + a2); p[0] = clip8(q0 - a1); p[s] = clip8(q1 - a3); }
static void f6(u8 *p, int s) { int p2 = p[-3 * s], p1 = p[-2 * s], p0 = p[-s], q0 = p[0], q1 = p[s], q2 = p[2 * s];
    int a = sclip1(3 * (q0 - p0) + sclip1(p1 - q1)), a1 = (27 * a + 63) >> 7, a2 = (18 * a + 63) >> 7, a3 = (9 * a + 63) >> 7;
    p[-3 * s] = clip8(p2 + a3); p[-2 * s] = clip8(p1 + a2); p[-s] = clip8(p0 + a1); p[0] = clip8(q0 - a1); p[s] = clip8(q1 - a2); p[2 * s] = clip8(q2 - a3); }
static int hev(const u8 *p, int s, int t) { return ab(p[-2 * s] - p[-s]) > t || ab(p[s] - p[0]) > t; }
static int need1(const u8 *p, int s, int t) { return 4 * ab(p[-s] - p[0]) + ab(p[-2 * s] - p[s]) <= t; }
static int need2(const u8 *p, int s, int t, int it) {
    if (4 * ab(p[-s] - p[0]) + ab(p[-2 * s] - p[s]) > t) return 0;
    return ab(p[-4 * s] - p[-3 * s]) <= it && ab(p[-3 * s] - p[-2 * s]) <= it && ab(p[-2 * s] - p[-s]) <= it &&
           ab(p[3 * s] - p[2 * s]) <= it && ab(p[2 * s] - p[s]) <= it && ab(p[s] - p[0]) <= it;
}
static void loop(u8 *p, int hs, int vs, int n, int thresh, int it, int hevt, int six) {
    int t2 = 2 * thresh + 1;
    while (n-- > 0) { if (need2(p, hs, t2, it)) { if (hev(p, hs, hevt)) f2(p, hs); else if (six) f6(p, hs); else f4(p, hs); } p += vs; }
}
static void simple(u8 *p, int hs, int vs, int thresh) { int t2 = 2 * thresh + 1; for (int i = 0; i < 16; i++, p += vs) if (need1(p, hs, t2)) f2(p, hs); }

typedef struct { u8 seg, skip, i4, ymode, uvmode, modes[16], inner; } MbInfo;
static int vp8_frame(const u8 *d, u32 n, u8 **Yo, u8 **Uo, u8 **Vo, int *W, int *Hh, int *ystride, int *uvstride) {
    if (n < 10) WFAIL("bad WebP");
    u32 tag = le24(d); if (tag & 1) WFAIL("not a key frame");
    u32 first = tag >> 5;
    if (d[3] != 0x9d || d[4] != 0x01 || d[5] != 0x2a) WFAIL("bad VP8 start code");
    int w = (d[6] | d[7] << 8) & 0x3fff, h = (d[8] | d[9] << 8) & 0x3fff;
    if (!w || !h) WFAIL("bad VP8 size");
    if (10 + first > n) WFAIL("WebP data ends early");
    binit(d + 10, first);
    blit(1); blit(1);                                       /* colour space, clamping */
    int seg_on = blit(1), seg_map = 0, seg_abs = 0; int seg_q[4] = {0}, seg_lf[4] = {0}; int seg_prob[3] = {255, 255, 255};
    if (seg_on) {
        seg_map = blit(1); int upd = blit(1);
        if (upd) { seg_abs = blit(1); for (int i = 0; i < 4; i++) seg_q[i] = bopt(7); for (int i = 0; i < 4; i++) seg_lf[i] = bopt(6); }
        if (seg_map) for (int i = 0; i < 3; i++) seg_prob[i] = blit(1) ? blit(8) : 255;
    }
    int simple_f = blit(1), level = blit(6), sharp = blit(3);
    int lf_delta = blit(1), ref_d0 = 0, mode_d0 = 0;
    if (lf_delta && blit(1)) {
        int r[4], m[4]; for (int i = 0; i < 4; i++) r[i] = bopt(6); for (int i = 0; i < 4; i++) m[i] = bopt(6);
        ref_d0 = r[0]; mode_d0 = m[0];
    }
    int nparts = 1 << blit(2);
    int qi = blit(7), dy1 = bopt(4), dy2dc = bopt(4), dy2ac = bopt(4), duvdc = bopt(4), duvac = bopt(4);
    blit(1);                                                /* refresh entropy probs (no effect on one frame) */
    for (int t = 0; t < 4; t++) for (int b = 0; b < 8; b++) for (int c = 0; c < 3; c++) for (int p = 0; p < 11; p++)
        coef[t][b][c][p] = (u8)(bget(VP8_COEF_UPD[t][b][c][p]) ? blit(8) : VP8_COEF0[t][b][c][p]);
    int use_skip = blit(1), skip_p = use_skip ? blit(8) : 0;
    /* partitions */
    const u8 *pp = d + 10 + first; u32 left = n - 10 - first;
    if (left < (u32)(3 * (nparts - 1))) WFAIL("WebP data ends early");
    const u8 *pdata = pp + 3 * (nparts - 1); u32 avail = left - 3 * (nparts - 1);
    static BState part[8]; BState hdr; bsave(&hdr);
    for (int i = 0; i < nparts; i++) {
        u32 sz = i < nparts - 1 ? le24(pp + 3 * i) : avail; if (sz > avail) sz = avail;
        binit(pdata, sz); bsave(&part[i]); pdata += sz; avail -= sz;
    }
    bload(&hdr);
    /* dequantization per segment */
    u16 qy1[4][2], qy2[4][2], quv[4][2];
    for (int s = 0; s < 4; s++) {
        int q = seg_on ? (seg_abs ? seg_q[s] : qi + seg_q[s]) : qi;
        #define CQ(v, m) ((v) < 0 ? 0 : (v) > (m) ? (m) : (v))
        qy1[s][0] = VP8_DC[CQ(q + dy1, 127)]; qy1[s][1] = VP8_AC[CQ(q, 127)];
        qy2[s][0] = (u16)(VP8_DC[CQ(q + dy2dc, 127)] * 2); qy2[s][1] = (u16)(VP8_AC[CQ(q + dy2ac, 127)] * 101581 >> 16); if (qy2[s][1] < 8) qy2[s][1] = 8;
        quv[s][0] = VP8_DC[CQ(q + duvdc, 117)]; quv[s][1] = VP8_AC[CQ(q + duvac, 127)];
    }
    int mbw = (w + 15) >> 4, mbh = (h + 15) >> 4;
    int YS = mbw * 16 + 1, US = mbw * 8 + 1;                /* one extra column on the left for the border */
    u8 *Ybuf = walloc((u32)YS * (u32)(mbh * 16 + 1) + 32), *Ubuf = walloc((u32)US * (u32)(mbh * 8 + 1) + 32), *Vbuf = walloc((u32)US * (u32)(mbh * 8 + 1) + 32);
    MbInfo *mbi = walloc((u32)mbw * (u32)mbh * sizeof(MbInfo));
    if (!Ybuf || !Ubuf || !Vbuf || !mbi) WFAIL("picture too large");
    u8 *Y = Ybuf + YS + 1, *U = Ubuf + US + 1, *V = Vbuf + US + 1;      /* (0,0) of the picture */
    for (int x = -1; x < mbw * 16; x++) Y[x - YS] = 127;              /* above the picture: 127, left: 129 */
    for (int x = -1; x < mbw * 8; x++) { U[x - US] = 127; V[x - US] = 127; }
    for (int y = 0; y < mbh * 16; y++) Y[y * YS - 1] = 129;
    for (int y = 0; y < mbh * 8; y++) { U[y * US - 1] = 129; V[y * US - 1] = 129; }
    u8 *intra_t = walloc((u32)mbw * 4); u8 *nz_top = walloc((u32)mbw * 9);  /* per MB: 4 luma, 2 u, 2 v, 1 y2 */
    if (!intra_t || !nz_top) WFAIL("out of memory");
    for (int my = 0; my < mbh; my++) {
        u8 intra_l[4] = {0, 0, 0, 0}, nz_l[9] = {0};
        BState *tp = &part[my & (nparts - 1)];
        for (int mx = 0; mx < mbw; mx++) {
            MbInfo *mb = &mbi[my * mbw + mx];
            /* ---- modes (first partition) ---- */
            mb->seg = 0;
            if (seg_map) mb->seg = (u8)(!bget(seg_prob[0]) ? bget(seg_prob[1]) : 2 + bget(seg_prob[2]));
            mb->skip = (u8)(use_skip ? bget(skip_p) : 0);
            mb->i4 = (u8)!bget(145);
            u8 *top = intra_t + 4 * mx;
            if (!mb->i4) {
                int ym = bget(156) ? (bget(128) ? 1 : 3) : (bget(163) ? 2 : 0);
                mb->ymode = (u8)ym; for (int i = 0; i < 4; i++) top[i] = intra_l[i] = (u8)ym;
            } else {
                for (int y = 0; y < 4; y++) {
                    int ym = intra_l[y];
                    for (int x = 0; x < 4; x++) {
                        const u8 *pr = VP8_BMODE[top[x]][ym];
                        ym = !bget(pr[0]) ? 0 : !bget(pr[1]) ? 1 : !bget(pr[2]) ? 2 :
                             !bget(pr[3]) ? (!bget(pr[4]) ? 3 : (!bget(pr[5]) ? 4 : 5)) :
                             (!bget(pr[6]) ? 6 : (!bget(pr[7]) ? 7 : (!bget(pr[8]) ? 8 : 9)));
                        top[x] = (u8)ym; mb->modes[y * 4 + x] = (u8)ym;
                    }
                    intra_l[y] = (u8)ym;
                }
            }
            mb->uvmode = (u8)(!bget(142) ? 0 : !bget(114) ? 2 : bget(183) ? 1 : 3);
            bsave(&hdr);
            /* ---- residuals (token partition) ---- */
            static s16 blk[25][16];
            memset(blk, 0, sizeof blk);
            u8 *nt = nz_top + 9 * mx; int nonzero = 0;
            bload(tp);
            const int s = mb->seg;
            if (!mb->skip) {
                int first_coef = 0;
                if (!mb->i4) {                                   /* Y2 block */
                    int ctx = nt[8] + nz_l[8];
                    int nz = tokens(1, ctx, qy2[s], 0, blk[24]);
                    nt[8] = nz_l[8] = (u8)(nz > 0);
                    if (nz > 1) iwht(blk[24], &blk[0][0]);
                    else { int dc0 = (blk[24][0] + 3) >> 3; for (int i = 0; i < 16; i++) blk[i][0] = (s16)dc0; }
                    first_coef = 1; nonzero |= nz > 0;
                }
                for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
                    int ctx = nt[x] + nz_l[y];
                    int nz = tokens(first_coef ? 0 : 3, ctx, qy1[s], first_coef, blk[y * 4 + x]);
                    nt[x] = nz_l[y] = (u8)(nz > first_coef); nonzero |= nz > first_coef;
                }
                for (int c = 0; c < 2; c++) for (int y = 0; y < 2; y++) for (int x = 0; x < 2; x++) {
                    int ctx = nt[4 + c * 2 + x] + nz_l[4 + c * 2 + y];
                    int nz = tokens(2, ctx, quv[s], 0, blk[16 + c * 4 + y * 2 + x]);
                    nt[4 + c * 2 + x] = nz_l[4 + c * 2 + y] = (u8)(nz > 0); nonzero |= nz > 0;
                }
                nonzero = 0;                                     /* as libwebp: any coefficient left in the 24 blocks */
                for (int i = 0; i < 24 && !nonzero; i++) for (int k = 0; k < 16; k++) if (blk[i][k]) { nonzero = 1; break; }
            } else {
                for (int i = 0; i < 8; i++) { nt[i] = 0; nz_l[i] = 0; }
                if (!mb->i4) { nt[8] = 0; nz_l[8] = 0; }
            }
            bsave(tp); bload(&hdr);
            mb->inner = (u8)(mb->i4 || nonzero);
            /* ---- reconstruct ---- */
            u8 *yd = Y + my * 16 * YS + mx * 16, *ud = U + my * 8 * US + mx * 8, *vd = V + my * 8 * US + mx * 8;
            if (mx == 0) { yd[-1 - YS] = (u8)(my ? 129 : 127); ud[-1 - US] = vd[-1 - US] = (u8)(my ? 129 : 127); }
            if (!mb->i4) {
                predn(mb->ymode, yd, YS, 16, my > 0, mx > 0);
                for (int i = 0; i < 16; i++) idct_add(blk[i], yd + (i >> 2) * 4 * YS + (i & 3) * 4, YS);
            } else {
                u8 tr[4];                                         /* above-right of the macroblock, for the right column */
                if (my == 0) { tr[0] = tr[1] = tr[2] = tr[3] = 127; }
                else if (mx == mbw - 1) { u8 v = yd[15 - YS]; tr[0] = tr[1] = tr[2] = tr[3] = v; }
                else for (int i = 0; i < 4; i++) tr[i] = yd[16 + i - YS];
                for (int i = 0; i < 16; i++) {
                    int bx = i & 3, by = i >> 2; u8 *bd = yd + by * 4 * YS + bx * 4;
                    u8 top8[9]; top8[0] = bd[-1 - YS];
                    for (int k = 0; k < 4; k++) top8[1 + k] = bd[k - YS];
                    for (int k = 0; k < 4; k++) top8[5 + k] = bx < 3 ? (by == 0 ? bd[4 + k - YS] : bd[4 + k - YS]) : tr[k];
                    if (bx < 3 && by > 0) for (int k = 0; k < 4; k++) top8[5 + k] = bd[4 + k - YS];
                    pred4(mb->modes[i], bd, YS, top8 + 1);
                    idct_add(blk[i], bd, YS);
                }
            }
            predn(mb->uvmode, ud, US, 8, my > 0, mx > 0); predn(mb->uvmode, vd, US, 8, my > 0, mx > 0);
            for (int i = 0; i < 4; i++) { idct_add(blk[16 + i], ud + (i >> 1) * 4 * US + (i & 1) * 4, US); idct_add(blk[20 + i], vd + (i >> 1) * 4 * US + (i & 1) * 4, US); }
        }
    }
    /* ---- loop filter, over the whole frame in macroblock order ---- */
    if (level) {
        for (int my = 0; my < mbh; my++) for (int mx = 0; mx < mbw; mx++) {
            const MbInfo *mb = &mbi[my * mbw + mx];
            int base = seg_on ? (seg_abs ? seg_lf[mb->seg] : level + seg_lf[mb->seg]) : level;
            int lv = base; if (lf_delta) { lv += ref_d0; if (mb->i4) lv += mode_d0; }
            lv = lv < 0 ? 0 : lv > 63 ? 63 : lv;
            if (!lv) continue;
            int il = lv; if (sharp > 0) { il >>= sharp > 4 ? 2 : 1; if (il > 9 - sharp) il = 9 - sharp; } if (il < 1) il = 1;
            int lim = 2 * lv + il, hevt = lv >= 40 ? 2 : lv >= 15 ? 1 : 0;
            u8 *yd = Y + my * 16 * YS + mx * 16, *ud = U + my * 8 * US + mx * 8, *vd = V + my * 8 * US + mx * 8;
            if (simple_f) {
                if (mx > 0) simple(yd, 1, YS, lim + 4);
                if (mb->inner) for (int k = 4; k < 16; k += 4) simple(yd + k, 1, YS, lim);
                if (my > 0) simple(yd, YS, 1, lim + 4);
                if (mb->inner) for (int k = 4; k < 16; k += 4) simple(yd + k * YS, YS, 1, lim);
            } else {
                if (mx > 0) { loop(yd, 1, YS, 16, lim + 4, il, hevt, 1); loop(ud, 1, US, 8, lim + 4, il, hevt, 1); loop(vd, 1, US, 8, lim + 4, il, hevt, 1); }
                if (mb->inner) { for (int k = 4; k < 16; k += 4) loop(yd + k, 1, YS, 16, lim, il, hevt, 0); loop(ud + 4, 1, US, 8, lim, il, hevt, 0); loop(vd + 4, 1, US, 8, lim, il, hevt, 0); }
                if (my > 0) { loop(yd, YS, 1, 16, lim + 4, il, hevt, 1); loop(ud, US, 1, 8, lim + 4, il, hevt, 1); loop(vd, US, 1, 8, lim + 4, il, hevt, 1); }
                if (mb->inner) { for (int k = 4; k < 16; k += 4) loop(yd + k * YS, YS, 1, 16, lim, il, hevt, 0); loop(ud + 4 * US, US, 1, 8, lim, il, hevt, 0); loop(vd + 4 * US, US, 1, 8, lim, il, hevt, 0); }
            }
        }
    }
    *Yo = Y; *Uo = U; *Vo = V; *W = w; *Hh = h; *ystride = YS; *uvstride = US;
    return 1;
}

/* =============================== container =============================== */
static void unfilter_alpha(u8 *a, int w, int h, int filter) {
    for (int y = 0; y < h; y++) {
        u8 *row = a + y * w; const u8 *prev = y ? row - w : 0;
        if (!filter) return;
        if (!prev || filter == 1) { u8 pred = prev ? prev[0] : 0; for (int x = 0; x < w; x++) { row[x] = (u8)(pred + row[x]); pred = row[x]; } }
        else if (filter == 2) for (int x = 0; x < w; x++) row[x] = (u8)(prev[x] + row[x]);
        else { u8 top = prev[0], tl = top, l = top; for (int x = 0; x < w; x++) { top = prev[x]; int g = l + top - tl; l = (u8)(row[x] + clip8(g)); tl = top; row[x] = l; } }
    }
}
int webp_decode(const u8 *d, u32 n, WebpOut *o, const char **err) {
    O = o; werr = ""; *err = "";
    if (n < 20 || mem_cmp(d, "RIFF", 4) || mem_cmp(d + 8, "WEBP", 4)) { *err = "not a WebP picture"; return 0; }
    u32 riff = le32w(d + 4) + 8; if (riff < n) n = riff;
    const u8 *vp8 = 0, *vp8l = 0, *alph = 0; u32 vn = 0, ln = 0, an = 0; int anim = 0;
    for (u32 p = 12; p + 8 <= n;) {
        u32 sz = le32w(d + p + 4); const u8 *c = d + p + 8; if (sz > n - p - 8) sz = n - p - 8;
        if (!mem_cmp(d + p, "VP8 ", 4) && !vp8) { vp8 = c; vn = sz; }
        else if (!mem_cmp(d + p, "VP8L", 4) && !vp8l) { vp8l = c; ln = sz; }
        else if (!mem_cmp(d + p, "ALPH", 4) && !alph) { alph = c; an = sz; }
        else if (!mem_cmp(d + p, "ANMF", 4) && !vp8 && !vp8l && sz > 16) {      /* animation: first frame */
            anim = 1; for (u32 q = 16; q + 8 <= sz;) { u32 s2 = le32w(c + q + 4); if (s2 > sz - q - 8) s2 = sz - q - 8;
                if (!mem_cmp(c + q, "VP8 ", 4)) { vp8 = c + q + 8; vn = s2; } else if (!mem_cmp(c + q, "VP8L", 4)) { vp8l = c + q + 8; ln = s2; } else if (!mem_cmp(c + q, "ALPH", 4)) { alph = c + q + 8; an = s2; }
                q += 8 + s2 + (s2 & 1); }
        }
        p += 8 + sz + (sz & 1);
    }
    (void)anim;
    u8 *rgb;
    if (vp8l) {
        if (ln < 5 || vp8l[0] != 0x2f) { *err = "bad lossless WebP"; return 0; }
        int w = (int)(((vp8l[1] | vp8l[2] << 8) & 0x3fff) + 1), h = (int)(((vp8l[2] >> 6 | vp8l[3] << 2 | vp8l[4] << 10) & 0x3fff) + 1);
        u32 *px = lossless(vp8l, ln, w, h, 1); if (!px) { *err = werr; return 0; }
        if (!o->begin(w, h) || !(rgb = walloc((u32)w * 3 + 4))) { *err = "picture too large"; return 0; }
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) { u32 p = px[y * w + x], a = p >> 24; u8 *q = rgb + x * 3;
                q[0] = (u8)((((p >> 16) & 255) * a + BGC(0) * (255 - a) + 127) / 255); q[1] = (u8)((((p >> 8) & 255) * a + BGC(1) * (255 - a) + 127) / 255); q[2] = (u8)(((p & 255) * a + BGC(2) * (255 - a) + 127) / 255); }
            o->row(y, rgb);
        }
        o->format = "WebP (lossless)";
        return 1;
    }
    if (!vp8) { *err = "no picture in this WebP"; return 0; }
    u8 *Y, *U, *V; int w, h, ys, us;
    if (!vp8_frame(vp8, vn, &Y, &U, &V, &w, &h, &ys, &us)) { *err = werr; return 0; }
    u8 *alpha = 0;
    if (alph && an > 1) {
        int method = alph[0] & 3, filter = (alph[0] >> 2) & 3;
        alpha = walloc((u32)w * (u32)h);
        if (alpha) {
            if (method == 0) { for (u32 i = 0; i < (u32)w * (u32)h; i++) alpha[i] = i + 1 < an ? alph[1 + i] : 255; }
            else { u32 *px = lossless(alph + 1, an - 1, w, h, 0); if (px) for (u32 i = 0; i < (u32)w * (u32)h; i++) alpha[i] = (u8)(px[i] >> 8); else alpha = 0; }
            if (alpha) unfilter_alpha(alpha, w, h, filter);
        }
    }
    if (!o->begin(w, h) || !(rgb = walloc((u32)w * 3 + 4))) { *err = "picture too large"; return 0; }
    for (int y = 0; y < h; y++) {
        const u8 *yr = Y + y * ys, *ur = U + (y >> 1) * us, *vr = V + (y >> 1) * us;
        for (int x = 0; x < w; x++) {                          /* BT.601 limited range, as libwebp */
            int yy = (yr[x] * 19077) >> 8, uu = ur[x >> 1], vv = vr[x >> 1];
            int r = yy + ((vv * 26149) >> 8) - 14234, g = yy - ((uu * 6419) >> 8) - ((vv * 13320) >> 8) + 8708, b = yy + ((uu * 33050) >> 8) - 17685;
            u8 *q = rgb + x * 3; q[0] = clip8(r >> 6); q[1] = clip8(g >> 6); q[2] = clip8(b >> 6);
            if (alpha) { u32 a = alpha[y * w + x]; for (int k = 0; k < 3; k++) q[k] = (u8)((q[k] * a + BGC(k) * (255 - a) + 127) / 255); }
        }
        o->row(y, rgb);
    }
    o->format = alpha ? "WebP (with transparency)" : "WebP";
    return 1;
}
