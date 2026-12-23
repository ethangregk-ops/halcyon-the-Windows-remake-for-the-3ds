/* Flash Video container reader */
#include "flv.h"

static u32 be24(const u8 *p) { return ((u32)p[0] << 16) | ((u32)p[1] << 8) | p[2]; }
static u32 be32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

int flv_header(const u8 *d, u32 n, u32 *first) {
    if (n >= 1 && d[0] != 'F') return -1;
    if (n >= 2 && d[1] != 'L') return -1;
    if (n >= 3 && d[2] != 'V') return -1;
    if (n < 13) return 0;
    u32 hl = be32(d + 5);
    if (hl < 9 || hl > 1024) return -1;
    *first = hl + 4;                                   /* the header, then PreviousTagSize0 */
    return 1;
}
int flv_next(const u8 *d, u32 n, u32 *pos, FlvTag *t) {
    for (int guard = 0; guard < 64; guard++) {
        u32 p = *pos;
        if (p + 11 > n) return 0;
        u8 type = d[p] & 0x1F;
        u32 size = be24(d + p + 1);
        u32 ts = be24(d + p + 4) | ((u32)d[p + 7] << 24);
        if (type != 8 && type != 9 && type != 18) {
            if (size > (16u << 20)) return -1;
        }
        if (p + 11 + size + 4 > n) return 0;
        *pos = p + 11 + size + 4;
        if (type != 8 && type != 9 && type != 18) continue;   /* unknown tags are skipped */
        t->type = type; t->size = size; t->ts = ts; t->off = p + 11; t->first = size ? d[p + 11] : 0;
        return 1;
    }
    return -1;
}

/* AMF0: a double as an integer (no floating point needed) */
static u32 amf_num(const u8 *p, int scale) {      /* value * scale, rounded down; negative or huge -> 0 */
    u32 hi = be32(p), lo = be32(p + 4);
    if (hi >> 31) return 0;
    int e = (int)((hi >> 20) & 0x7FF);
    if (!e) return 0;
    e -= 1023;
    /* mantissa with the hidden bit: 53 bits as hi21:lo32 */
    u32 mh = (hi & 0xFFFFF) | 0x100000, ml = lo;
    /* value = m * 2^(e-52); multiply m by scale first (scale <= 1000 fits: 53 + 10 bits, keep in 3 words) */
    unsigned long long m = ((unsigned long long)mh << 32) | ml;    /* 53 bits */
    unsigned long long r;
    if (e > 40) return 0xFFFFFFFF;
    int sh = 52 - e;
    if (sh >= 64) return 0;
    /* (m * scale) >> sh, with m*scale up to 63 bits */
    unsigned long long a = (m >> 10) * (unsigned long long)scale;            /* m >> 10: 43 bits; * 1000 < 2^53 */
    if (sh >= 10) r = a >> (sh - 10);
    else r = a << (10 - sh);
    return r > 0xFFFFFFFFull ? 0xFFFFFFFF : (u32)r;
}
static int amf_skip(const u8 *d, u32 n, u32 *i, int depth) {
    if (depth > 8 || *i >= n) return 0;
    u8 ty = d[(*i)++];
    switch (ty) {
    case 0: *i += 8; return *i <= n;                                   /* number */
    case 1: *i += 1; return *i <= n;                                   /* boolean */
    case 2: if (*i + 2 > n) return 0; *i += 2 + ((d[*i] << 8) | d[*i + 1]); return *i <= n;   /* string */
    case 3: case 8:                                                    /* object, ECMA array */
        if (ty == 8) *i += 4;
        for (int k = 0; k < 4096; k++) {
            if (*i + 3 > n) return 0;
            u32 kl = (d[*i] << 8) | d[*i + 1];
            if (!kl && d[*i + 2] == 9) { *i += 3; return 1; }
            *i += 2 + kl;
            if (!amf_skip(d, n, i, depth + 1)) return 0;
        }
        return 0;
    case 10: {                                                         /* strict array */
        if (*i + 4 > n) return 0;
        u32 cnt = be32(d + *i); *i += 4;
        for (u32 k = 0; k < cnt && k < 100000; k++) if (!amf_skip(d, n, i, depth + 1)) return 0;
        return 1; }
    case 5: case 6: return 1;                                           /* null, undefined */
    case 11: *i += 10; return *i <= n;                                 /* date */
    case 12: if (*i + 4 > n) return 0; if (be32(d + *i) > n) return 0; *i += 4 + be32(d + *i); return *i <= n;   /* long string */
    default: return 0;
    }
}
void flv_meta(const u8 *d, u32 n, FlvMeta *m) {
    u32 i = 0;
    if (n < 3 || d[0] != 2) return;
    u32 sl = (d[1] << 8) | d[2]; i = 3 + sl;                          /* "onMetaData" */
    if (i >= n) return;
    u8 ty = d[i++];
    if (ty == 8) i += 4; else if (ty != 3) return;
    for (int k = 0; k < 256; k++) {
        if (i + 3 > n) return;
        u32 kl = (d[i] << 8) | d[i + 1];
        if (!kl && d[i + 2] == 9) return;
        const u8 *key = d + i + 2; i += 2 + kl;
        if (i >= n) return;
        if (d[i] == 0 && i + 9 <= n) {
            static const char *const names[6] = { "duration", "width", "height", "videodatarate", "audiodatarate", "filesize" };
            for (int z = 0; z < 6; z++) {
                const char *s = names[z]; u32 L = 0; while (s[L]) L++;
                if (L != kl) continue;
                u32 a = 0; while (a < L && key[a] == (u8)s[a]) a++;
                if (a != L) continue;
                u32 v = amf_num(d + i + 1, z == 0 ? 1000 : 1);
                if (z == 0) m->duration_ms = v; else if (z == 1) m->width = v; else if (z == 2) m->height = v;
                else if (z == 3) m->videodatarate = v; else if (z == 4) m->audiodatarate = v; else m->filesize = v;
            }
        }
        if (!amf_skip(d, n, &i, 0)) return;
    }
}
