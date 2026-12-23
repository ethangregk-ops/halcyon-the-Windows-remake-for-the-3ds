/* Halcyon DEFLATE decoder: canonical Huffman codes, the short ones looked up in a table. */
#include "inflate.h"

#define TB 9                                       /* codes this short are looked up, the few longer ones are walked */
typedef struct { u16 count[16], sym[288], look[1 << TB]; } Huff;      /* look: the letter * 16 + its length; 0: a longer code (or none) */
typedef struct { const u8 *in; u32 n, pos; u32 bits, nb, past; int err; u8 *out; u32 max, len; } St;   /* past: bytes made up after the end */

static void fill(St *s) { while (s->nb <= 24) { if (s->pos < s->n) s->bits |= (u32)s->in[s->pos++] << s->nb; else s->past++; s->nb += 8; } }
static int ended(const St *s) { return s->past && s->nb < s->past * 8; }      /* bits were used that aren't there */
static u32 getbits(St *s, int k) {
    if (!k) return 0;
    if (s->nb < (u32)k) fill(s);
    u32 v = s->bits & ((1u << k) - 1); s->bits >>= k; s->nb -= (u32)k; if (ended(s)) s->err = 1; return v;
}
static int bit(St *s) { return (int)getbits(s, 1); }

static int build(Huff *h, const u8 *len, int n) {
    u16 off[16]; u32 next[16], code = 0; for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0; off[1] = 0; next[0] = 0;
    for (int i = 1; i < 15; i++) off[i + 1] = off[i] + h->count[i];
    for (int i = 1; i < 16; i++) { code = (code + h->count[i - 1]) << 1; next[i] = code; if (code + h->count[i] > 1u << i) return 0; }      /* more codes than there can be */
    for (int i = 0; i < 1 << TB; i++) h->look[i] = 0;
    for (int i = 0; i < n; i++) if (len[i]) {
        int l = len[i]; h->sym[off[l]++] = (u16)i; u32 c = next[l]++;
        if (l <= TB) { u32 r = 0; for (int k = 0; k < l; k++) r |= (c >> k & 1) << (l - 1 - k); for (; r < 1u << TB; r += 1u << l) h->look[r] = (u16)(i << 4 | l); }
    }
    return 1;
}
static int decode(St *s, const Huff *h) {
    if (s->nb < 15) fill(s);
    u32 e = h->look[s->bits & ((1u << TB) - 1)];
    if (e) { u32 l = e & 15; s->bits >>= l; s->nb -= l; if (ended(s)) { s->err = 1; return -1; } return (int)(e >> 4); }
    int code = 0, first = 0, index = 0; u32 b = s->bits;
    for (int l = 1; l < 16; l++) {
        code |= (int)(b & 1); b >>= 1; int c = h->count[l];
        if (code - c < first) { s->bits = b; s->nb -= (u32)l; if (ended(s)) break; return h->sym[index + (code - first)]; }
        index += c; first += c; first <<= 1; code <<= 1;
    }
    s->err = 1; return -1;
}
static const u16 LBASE[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const u8  LEXT[29]  = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const u16 DBASE[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const u8  DEXT[30]  = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};

static int codes(St *s, const Huff *lit, const Huff *dist) {
    for (;;) {
        int sym = decode(s, lit); if (sym < 0) return 0;
        if (sym < 256) { if (s->len < s->max) s->out[s->len] = (u8)sym; s->len++; }
        else if (sym == 256) return 1;
        else {
            sym -= 257; if (sym >= 29) { s->err = 1; return 0; }
            u32 l = LBASE[sym] + getbits(s, LEXT[sym]);
            int ds = decode(s, dist); if (ds < 0 || ds >= 30) { s->err = 1; return 0; }
            u32 d = DBASE[ds] + getbits(s, DEXT[ds]);
            if (d > s->len) { s->err = 1; return 0; }
            if (l <= s->max - s->len) { u8 *o = s->out + s->len; const u8 *f = o - d; s->len += l; while (l--) *o++ = *f++; }
            else for (u32 i = 0; i < l; i++, s->len++) if (s->len < s->max) s->out[s->len] = s->len - d < s->max ? s->out[s->len - d] : 0;
        }
        if (s->err) return 0;
        if (s->len >= s->max) return 2;                          /* output full: stop early */
    }
}
static Huff L, D;
int inflate_raw(const u8 *in, u32 n, u8 *out, u32 max, u32 *used) {
    St s; memset(&s, 0, sizeof s); s.in = in; s.n = n; s.out = out; s.max = max;
    int last;
    do {
        last = bit(&s); int type = (int)getbits(&s, 2);
        if (s.err) return -1;
        if (type == 0) {                                          /* stored */
            { u32 whole = s.nb / 8; if (whole < s.past) return -1; s.pos -= whole - s.past; s.nb = 0; s.bits = 0; s.past = 0; } if (s.pos + 4 > n) return -1;
            u32 len = in[s.pos] | in[s.pos + 1] << 8; s.pos += 4;
            if (s.pos + len > n) return -1;
            for (u32 i = 0; i < len; i++, s.len++) if (s.len < max) out[s.len] = in[s.pos + i];
            s.pos += len;
        } else if (type == 1 || type == 2) {
            u8 len[320];
            if (type == 1) {
                int i = 0; for (; i < 144; i++) len[i] = 8; for (; i < 256; i++) len[i] = 9; for (; i < 280; i++) len[i] = 7; for (; i < 288; i++) len[i] = 8;
                build(&L, len, 288); for (i = 0; i < 30; i++) len[i] = 5; build(&D, len, 30);
            } else {
                int nl = (int)getbits(&s, 5) + 257, nd = (int)getbits(&s, 5) + 1, nc = (int)getbits(&s, 4) + 4;
                static const u8 ord[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
                u8 cl[19]; memset(cl, 0, 19); for (int i = 0; i < nc; i++) cl[ord[i]] = (u8)getbits(&s, 3);
                static Huff C; if (!build(&C, cl, 19)) return -1;
                int i = 0;
                while (i < nl + nd) {
                    int sym = decode(&s, &C); if (sym < 0) return -1;
                    if (sym < 16) len[i++] = (u8)sym;
                    else {
                        int r, v = 0;
                        if (sym == 16) { if (!i) return -1; v = len[i - 1]; r = 3 + (int)getbits(&s, 2); }
                        else if (sym == 17) r = 3 + (int)getbits(&s, 3); else r = 11 + (int)getbits(&s, 7);
                        if (i + r > nl + nd) return -1;
                        while (r--) len[i++] = (u8)v;
                    }
                }
                if (!build(&L, len, nl) || !build(&D, len + nl, nd)) return -1;
            }
            int r = codes(&s, &L, &D); if (!r) return -1;
            if (r == 2) break;
        } else return -1;
        if (s.len >= max) break;
    } while (!last);
    if (used) { u32 whole = s.nb / 8; *used = s.pos - (whole > s.past ? whole - s.past : 0); }
    return (int)(s.len < max ? s.len : max);
}
int zlib_decode(const u8 *in, u32 n, u8 *out, u32 max) {
    if (n < 2 || (in[0] & 15) != 8 || ((in[0] << 8) | in[1]) % 31 || (in[1] & 0x20)) return -1;
    return inflate_raw(in + 2, n - 2, out, max, 0);
}
int gzip_decode(const u8 *in, u32 n, u8 *out, u32 max) {
    if (n < 18 || in[0] != 0x1F || in[1] != 0x8B || in[2] != 8) return -1;
    u8 f = in[3]; u32 p = 10;
    if (f & 4) { if (p + 2 > n) return -1; p += 2 + (in[p] | in[p + 1] << 8); }
    if (f & 8) { while (p < n && in[p]) p++; p++; }
    if (f & 16) { while (p < n && in[p]) p++; p++; }
    if (f & 2) p += 2;
    if (p >= n) return -1;
    return inflate_raw(in + p, n - p, out, max, 0);
}
