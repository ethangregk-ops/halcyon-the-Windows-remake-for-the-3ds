/* Halcyon crypto: SHA-1, HMAC-SHA1, PBKDF2, the 802.11i PRF, AES-128 and AES key unwrap. */
#include "crypto.h"

/* ---------------- SHA-1 (FIPS 180-4) ---------------- */
typedef struct { u32 h[5]; u8 buf[64]; u32 n; u32 total_lo, total_hi; } Sha1;
static u32 rol(u32 x, int n) { return (x << n) | (x >> (32 - n)); }
static void sha1_block(Sha1 *s, const u8 *p) {
    u32 w[80];
    for (int i = 0; i < 16; i++) w[i] = (u32)p[4 * i] << 24 | (u32)p[4 * i + 1] << 16 | (u32)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    u32 a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (int i = 0; i < 80; i++) {
        u32 f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6; }
        u32 t = rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}
static void sha1_init(Sha1 *s) {
    s->h[0] = 0x67452301; s->h[1] = 0xEFCDAB89; s->h[2] = 0x98BADCFE; s->h[3] = 0x10325476; s->h[4] = 0xC3D2E1F0;
    s->n = 0; s->total_lo = s->total_hi = 0;
}
static void sha1_update(Sha1 *s, const u8 *p, u32 len) {
    u32 old = s->total_lo; s->total_lo += len; if (s->total_lo < old) s->total_hi++;
    while (len) {
        u32 k = 64 - s->n; if (k > len) k = len;
        memcpy(s->buf + s->n, p, k); s->n += k; p += k; len -= k;
        if (s->n == 64) { sha1_block(s, s->buf); s->n = 0; }
    }
}
static void sha1_final(Sha1 *s, u8 out[20]) {
    u32 hi = s->total_hi << 3 | s->total_lo >> 29, lo = s->total_lo << 3;
    u8 pad = 0x80; sha1_update(s, &pad, 1);
    u8 z = 0; while (s->n != 56) sha1_update(s, &z, 1);
    u8 l[8] = { (u8)(hi >> 24), (u8)(hi >> 16), (u8)(hi >> 8), (u8)hi, (u8)(lo >> 24), (u8)(lo >> 16), (u8)(lo >> 8), (u8)lo };
    sha1_update(s, l, 8);
    for (int i = 0; i < 5; i++) { out[4 * i] = (u8)(s->h[i] >> 24); out[4 * i + 1] = (u8)(s->h[i] >> 16); out[4 * i + 2] = (u8)(s->h[i] >> 8); out[4 * i + 3] = (u8)s->h[i]; }
}
void sha1(const u8 *m, u32 len, u8 out[20]) { Sha1 s; sha1_init(&s); sha1_update(&s, m, len); sha1_final(&s, out); }

/* ---------------- HMAC-SHA1 (RFC 2104) ---------------- */
void hmac_sha1_v(const u8 *key, u32 klen, const u8 *const *parts, const u32 *lens, int n, u8 out[20]) {
    u8 k[64], kh[20], pad[64], inner[20];
    memset(k, 0, 64);
    if (klen > 64) { sha1(key, klen, kh); memcpy(k, kh, 20); } else memcpy(k, key, klen);
    Sha1 s; sha1_init(&s);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    sha1_update(&s, pad, 64);
    for (int i = 0; i < n; i++) sha1_update(&s, parts[i], lens[i]);
    sha1_final(&s, inner);
    sha1_init(&s);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5C;
    sha1_update(&s, pad, 64); sha1_update(&s, inner, 20); sha1_final(&s, out);
}
void hmac_sha1(const u8 *key, u32 klen, const u8 *msg, u32 len, u8 out[20]) {
    const u8 *p[1] = { msg }; u32 l[1] = { len }; hmac_sha1_v(key, klen, p, l, 1, out);
}

/* ---------------- PBKDF2-HMAC-SHA1 (RFC 8018) ----------------
 * The inner/outer pad states are computed once per call, which halves the work. */
void pbkdf2_sha1(const u8 *pass, u32 plen, const u8 *salt, u32 slen, u32 iters, u8 *out, u32 outlen) {
    u8 k[64], kh[20]; memset(k, 0, 64);
    if (plen > 64) { sha1(pass, plen, kh); memcpy(k, kh, 20); } else memcpy(k, pass, plen);
    Sha1 ist, ost; u8 pad[64];
    sha1_init(&ist); for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36; sha1_update(&ist, pad, 64);
    sha1_init(&ost); for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5C; sha1_update(&ost, pad, 64);
    for (u32 blk = 1; outlen; blk++) {
        u8 cnt[4] = { (u8)(blk >> 24), (u8)(blk >> 16), (u8)(blk >> 8), (u8)blk }, u[20], t[20], in[20];
        Sha1 s = ist; sha1_update(&s, salt, slen); sha1_update(&s, cnt, 4); sha1_final(&s, in);
        s = ost; sha1_update(&s, in, 20); sha1_final(&s, u);
        memcpy(t, u, 20);
        for (u32 it = 1; it < iters; it++) {
            s = ist; sha1_update(&s, u, 20); sha1_final(&s, in);
            s = ost; sha1_update(&s, in, 20); sha1_final(&s, u);
            for (int i = 0; i < 20; i++) t[i] ^= u[i];
        }
        u32 k2 = outlen < 20 ? outlen : 20;
        memcpy(out, t, k2); out += k2; outlen -= k2;
    }
}

/* ---------------- 802.11i PRF: HMAC-SHA1(K, label || 0 || data || i) ---------------- */
void prf_sha1(const u8 *key, u32 klen, const char *label, const u8 *data, u32 dlen, u8 *out, u32 outlen) {
    u8 zero = 0, h[20];
    for (u8 i = 0; outlen; i++) {
        const u8 *p[4] = { (const u8 *)label, &zero, data, &i };
        u32 l[4] = { (u32)strlen_(label), 1, dlen, 1 };
        hmac_sha1_v(key, klen, p, l, 4, h);
        u32 k = outlen < 20 ? outlen : 20;
        memcpy(out, h, k); out += k; outlen -= k;
    }
}

/* ---------------- AES-128 (FIPS 197) ----------------
 * S-boxes are generated at start-up from the GF(2^8) definition. */
static u8 sbox[256], isbox[256]; static int sbox_ready;
static u8 xt(u8 x) { return (u8)((x << 1) ^ ((x & 0x80) ? 0x1B : 0)); }
static u8 gmul(u8 a, u8 b) { u8 r = 0; while (b) { if (b & 1) r ^= a; a = xt(a); b >>= 1; } return r; }
static void make_sbox(void) {
    for (int i = 0; i < 256; i++) {
        u8 inv = 0;
        if (i) for (int j = 1; j < 256; j++) if (gmul((u8)i, (u8)j) == 1) { inv = (u8)j; break; }
        u8 s = inv, x = inv;
        for (int r = 0; r < 4; r++) { x = (u8)((x << 1) | (x >> 7)); s ^= x; }
        s ^= 0x63;
        sbox[i] = s; isbox[s] = (u8)i;
    }
    sbox_ready = 1;
}
void aes256_init(Aes128 *a, const u8 key[32]) {
    if (!sbox_ready) make_sbox();
    a->nr = 14;
    for (int i = 0; i < 8; i++) a->rk[i] = (u32)key[4 * i] << 24 | (u32)key[4 * i + 1] << 16 | (u32)key[4 * i + 2] << 8 | key[4 * i + 3];
    u8 rcon = 1;
    for (int i = 8; i < 60; i++) {
        u32 t = a->rk[i - 1];
        if (i % 8 == 0) { t = (t << 8) | (t >> 24); t = (u32)sbox[t >> 24] << 24 | (u32)sbox[(t >> 16) & 255] << 16 | (u32)sbox[(t >> 8) & 255] << 8 | sbox[t & 255]; t ^= (u32)rcon << 24; rcon = xt(rcon); }
        else if (i % 8 == 4) t = (u32)sbox[t >> 24] << 24 | (u32)sbox[(t >> 16) & 255] << 16 | (u32)sbox[(t >> 8) & 255] << 8 | sbox[t & 255];
        a->rk[i] = a->rk[i - 8] ^ t;
    }
}
void aes128_init(Aes128 *a, const u8 key[16]) {
    if (!sbox_ready) make_sbox();
    a->nr = 10;
    for (int i = 0; i < 4; i++) a->rk[i] = (u32)key[4 * i] << 24 | (u32)key[4 * i + 1] << 16 | (u32)key[4 * i + 2] << 8 | key[4 * i + 3];
    u8 rcon = 1;
    for (int i = 4; i < 44; i++) {
        u32 t = a->rk[i - 1];
        if (i % 4 == 0) {
            t = (t << 8) | (t >> 24);
            t = (u32)sbox[t >> 24] << 24 | (u32)sbox[(t >> 16) & 255] << 16 | (u32)sbox[(t >> 8) & 255] << 8 | sbox[t & 255];
            t ^= (u32)rcon << 24; rcon = xt(rcon);
        }
        a->rk[i] = a->rk[i - 4] ^ t;
    }
}
static void add_rk(u8 s[16], const u32 *rk) { for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) s[4 * c + r] ^= (u8)(rk[c] >> (24 - 8 * r)); }
void aes128_encrypt(const Aes128 *a, const u8 in[16], u8 out[16]) {
    u8 s[16]; memcpy(s, in, 16); add_rk(s, a->rk);
    for (int round = 1; round <= a->nr; round++) {
        u8 t[16];
        for (int i = 0; i < 16; i++) t[i] = sbox[s[i]];
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) s[4 * c + r] = t[4 * ((c + r) & 3) + r];   /* ShiftRows */
        if (round != a->nr) for (int c = 0; c < 4; c++) {                                                    /* MixColumns */
            u8 *p = s + 4 * c, a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
            p[0] = (u8)(xt(a0) ^ xt(a1) ^ a1 ^ a2 ^ a3); p[1] = (u8)(a0 ^ xt(a1) ^ xt(a2) ^ a2 ^ a3);
            p[2] = (u8)(a0 ^ a1 ^ xt(a2) ^ xt(a3) ^ a3); p[3] = (u8)(xt(a0) ^ a0 ^ a1 ^ a2 ^ xt(a3));
        }
        add_rk(s, a->rk + 4 * round);
    }
    memcpy(out, s, 16);
}
void aes128_decrypt(const Aes128 *a, const u8 in[16], u8 out[16]) {
    u8 s[16]; memcpy(s, in, 16); add_rk(s, a->rk + 4 * a->nr);
    for (int round = a->nr - 1; round >= 0; round--) {
        u8 t[16];
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) t[4 * ((c + r) & 3) + r] = s[4 * c + r];   /* InvShiftRows */
        for (int i = 0; i < 16; i++) s[i] = isbox[t[i]];
        add_rk(s, a->rk + 4 * round);
        if (round) for (int c = 0; c < 4; c++) {                                                             /* InvMixColumns */
            u8 *p = s + 4 * c, a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
            p[0] = (u8)(gmul(a0, 14) ^ gmul(a1, 11) ^ gmul(a2, 13) ^ gmul(a3, 9));
            p[1] = (u8)(gmul(a0, 9) ^ gmul(a1, 14) ^ gmul(a2, 11) ^ gmul(a3, 13));
            p[2] = (u8)(gmul(a0, 13) ^ gmul(a1, 9) ^ gmul(a2, 14) ^ gmul(a3, 11));
            p[3] = (u8)(gmul(a0, 11) ^ gmul(a1, 13) ^ gmul(a2, 9) ^ gmul(a3, 14));
        }
    }
    memcpy(out, s, 16);
}

/* ---------------- AES key unwrap (RFC 3394) ---------------- */
int aes_key_unwrap(const u8 kek[16], const u8 *in, u32 len, u8 *out) {
    if (len < 24 || len % 8) return 0;
    u32 n = len / 8 - 1;
    Aes128 a; aes128_init(&a, kek);
    u8 A[8], B[16]; memcpy(A, in, 8); memcpy(out, in + 8, len - 8);
    for (int j = 5; j >= 0; j--)
        for (u32 i = n; i >= 1; i--) {
            u32 t = n * (u32)j + i;
            memcpy(B, A, 8);
            B[7] ^= (u8)t; B[6] ^= (u8)(t >> 8); B[5] ^= (u8)(t >> 16); B[4] ^= (u8)(t >> 24);
            memcpy(B + 8, out + 8 * (i - 1), 8);
            aes128_decrypt(&a, B, B);
            memcpy(A, B, 8); memcpy(out + 8 * (i - 1), B + 8, 8);
        }
    for (int i = 0; i < 8; i++) if (A[i] != 0xA6) return 0;
    return 1;
}

/* ---------------- SHA-256 (FIPS 180-4) ---------------- */
static const u32 K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
static u32 ror(u32 x, int n) { return (x >> n) | (x << (32 - n)); }
static void sha256_block(Sha256 *s, const u8 *p) {
    u32 w[64];
    for (int i = 0; i < 16; i++) w[i] = (u32)p[4 * i] << 24 | (u32)p[4 * i + 1] << 16 | (u32)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        u32 s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u32 a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; i++) {
        u32 t1 = h + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        u32 t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
void sha256_init(Sha256 *s) {
    static const u32 iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(s->h, iv, sizeof iv); s->n = 0; s->total_lo = s->total_hi = 0;
}
void sha256_update(Sha256 *s, const u8 *p, u32 len) {
    u32 old = s->total_lo; s->total_lo += len; if (s->total_lo < old) s->total_hi++;
    while (len) {
        u32 k = 64 - s->n; if (k > len) k = len;
        memcpy(s->buf + s->n, p, k); s->n += k; p += k; len -= k;
        if (s->n == 64) { sha256_block(s, s->buf); s->n = 0; }
    }
}
void sha256_final(Sha256 *s, u8 out[32]) {
    u32 hi = s->total_hi << 3 | s->total_lo >> 29, lo = s->total_lo << 3;
    u8 pad = 0x80; sha256_update(s, &pad, 1);
    u8 z = 0; while (s->n != 56) sha256_update(s, &z, 1);
    u8 l[8] = { (u8)(hi >> 24), (u8)(hi >> 16), (u8)(hi >> 8), (u8)hi, (u8)(lo >> 24), (u8)(lo >> 16), (u8)(lo >> 8), (u8)lo };
    sha256_update(s, l, 8);
    for (int i = 0; i < 8; i++) { out[4 * i] = (u8)(s->h[i] >> 24); out[4 * i + 1] = (u8)(s->h[i] >> 16); out[4 * i + 2] = (u8)(s->h[i] >> 8); out[4 * i + 3] = (u8)s->h[i]; }
}
void sha256(const u8 *m, u32 len, u8 out[32]) { Sha256 s; sha256_init(&s); sha256_update(&s, m, len); sha256_final(&s, out); }
void hmac_sha256_v(const u8 *key, u32 klen, const u8 *const *parts, const u32 *lens, int n, u8 out[32]) {
    u8 k[64], pad[64], inner[32]; memset(k, 0, 64);
    if (klen > 64) sha256(key, klen, k); else memcpy(k, key, klen);
    Sha256 s; sha256_init(&s);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    sha256_update(&s, pad, 64); for (int i = 0; i < n; i++) sha256_update(&s, parts[i], lens[i]); sha256_final(&s, inner);
    sha256_init(&s); for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5C;
    sha256_update(&s, pad, 64); sha256_update(&s, inner, 32); sha256_final(&s, out);
}
/* TLS 1.2 PRF (RFC 5246 section 5): P_SHA256(secret, label || seed) */
void tls_prf_sha256(const u8 *secret, u32 slen, const char *label, const u8 *seed, u32 seedlen, u8 *out, u32 outlen) {
    u8 A[32], h[32]; u32 ll = (u32)strlen_(label);
    { const u8 *p[2] = { (const u8 *)label, seed }; u32 l[2] = { ll, seedlen }; hmac_sha256_v(secret, slen, p, l, 2, A); }   /* A(1) */
    while (outlen) {
        const u8 *p[3] = { A, (const u8 *)label, seed }; u32 l[3] = { 32, ll, seedlen };
        hmac_sha256_v(secret, slen, p, l, 3, h);
        u32 k = outlen < 32 ? outlen : 32; memcpy(out, h, k); out += k; outlen -= k;
        const u8 *q[1] = { A }; u32 m[1] = { 32 }; hmac_sha256_v(secret, slen, q, m, 1, A);   /* A(i+1) */
    }
}

/* ---------------- X25519 (RFC 7748), 16 limbs of 16 bits ---------------- */
typedef long long fe[16];
static void fe_car(fe o) {
    for (int i = 0; i < 16; i++) {
        o[i] += (long long)1 << 16;
        long long c = o[i] >> 16;
        if (i < 15) o[i + 1] += c - 1; else o[0] += 38 * (c - 1);
        o[i] -= c << 16;
    }
}
static void fe_sel(fe p, fe q, int b) {
    long long c = ~(long long)(b - 1);
    for (int i = 0; i < 16; i++) { long long t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; }
}
static void fe_pack(u8 *o, const fe n) {
    fe m, t; memcpy(t, n, sizeof t);
    fe_car(t); fe_car(t); fe_car(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        fe_sel(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) { o[2 * i] = (u8)(t[i] & 0xff); o[2 * i + 1] = (u8)(t[i] >> 8); }
}
static void fe_unpack(fe o, const u8 *n) { for (int i = 0; i < 16; i++) o[i] = n[2 * i] + ((long long)n[2 * i + 1] << 8); o[15] &= 0x7fff; }
static void fe_add(fe o, const fe a, const fe b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void fe_sub(fe o, const fe a, const fe b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
static void fe_mul(fe o, const fe a, const fe b) {
    long long t[31]; for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    fe_car(o); fe_car(o);
}
static void fe_sq(fe o, const fe a) { fe_mul(o, a, a); }
static void fe_inv(fe o, const fe i) {                     /* i^(p-2) */
    fe c; memcpy(c, i, sizeof c);
    for (int a = 253; a >= 0; a--) { fe_sq(c, c); if (a != 2 && a != 4) fe_mul(c, c, i); }
    memcpy(o, c, sizeof c);
}
void x25519(u8 out[32], const u8 scalar[32], const u8 point[32]) {
    u8 z[32]; fe x, a, b, c, d, e, f;
    static const fe k121665 = { 0xDB41, 1 };
    memcpy(z, scalar, 32); z[31] = (u8)((z[31] & 127) | 64); z[0] &= 248;
    fe_unpack(x, point);
    for (int i = 0; i < 16; i++) { b[i] = x[i]; a[i] = c[i] = d[i] = 0; }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; i--) {
        int r = (z[i >> 3] >> (i & 7)) & 1;
        fe_sel(a, b, r); fe_sel(c, d, r);
        fe_add(e, a, c); fe_sub(a, a, c); fe_add(c, b, d); fe_sub(b, b, d);
        fe_sq(d, e); fe_sq(f, a); fe_mul(a, c, a); fe_mul(c, b, e);
        fe_add(e, a, c); fe_sub(a, a, c); fe_sq(b, a); fe_sub(c, d, f);
        fe_mul(a, c, k121665); fe_add(a, a, d); fe_mul(c, c, a); fe_mul(a, d, f);
        fe_mul(d, b, x); fe_sq(b, e);
        fe_sel(a, b, r); fe_sel(c, d, r);
    }
    fe_inv(c, c); fe_mul(a, a, c); fe_pack(out, a);
}
void x25519_base(u8 out[32], const u8 scalar[32]) { static const u8 nine[32] = { 9 }; x25519(out, scalar, nine); }

/* ---------------- AES-GCM (NIST SP 800-38D) ---------------- */
static void gf_mul(u8 x[16], const u8 h[16]) {              /* x = x * h in GF(2^128), GCM bit order */
    u8 z[16] = { 0 }, v[16]; memcpy(v, h, 16);
    for (int i = 0; i < 128; i++) {
        if (x[i >> 3] & (0x80 >> (i & 7))) for (int k = 0; k < 16; k++) z[k] ^= v[k];
        int lsb = v[15] & 1;
        for (int k = 15; k > 0; k--) v[k] = (u8)((v[k] >> 1) | (v[k - 1] << 7));
        v[0] >>= 1;
        if (lsb) v[0] ^= 0xE1;
    }
    memcpy(x, z, 16);
}
/* GHASH four bits at a time: a table of the 16 multiples of H (Shoup's method) */
typedef struct { u64 hi[16], lo[16]; } GTab;
static const u16 gf_r4[16] = { 0x0000, 0x1C20, 0x3840, 0x2460, 0x7080, 0x6CA0, 0x48C0, 0x54E0, 0xE100, 0xFD20, 0xD940, 0xC560, 0x9180, 0x8DA0, 0xA9C0, 0xB5E0 };
static void gtab_init(GTab *t, const u8 h[16]) {
    u64 vh = 0, vl = 0; for (int i = 0; i < 8; i++) { vh = vh << 8 | h[i]; vl = vl << 8 | h[8 + i]; }
    t->hi[0] = t->lo[0] = 0; t->hi[8] = vh; t->lo[8] = vl;
    for (int i = 4; i > 0; i >>= 1) { u64 r = (vl & 1) ? 0xE100000000000000ull : 0; vl = (vh << 63) | (vl >> 1); vh = (vh >> 1) ^ r; t->hi[i] = vh; t->lo[i] = vl; }
    for (int i = 2; i <= 8; i <<= 1) for (int j = 1; j < i; j++) { t->hi[i + j] = t->hi[i] ^ t->hi[j]; t->lo[i + j] = t->lo[i] ^ t->lo[j]; }
}
static void gtab_mul(u8 x[16], const GTab *t) {
    u64 zh = 0, zl = 0;
    for (int i = 15; i >= 0; i--) for (int half = 0; half < 2; half++) {
        int nib = half ? x[i] >> 4 : x[i] & 15;
        if (i != 15 || half) { int rem = (int)(zl & 15); zl = (zh << 60) | (zl >> 4); zh = (zh >> 4) ^ ((u64)gf_r4[rem] << 48); }
        zh ^= t->hi[nib]; zl ^= t->lo[nib];
    }
    for (int i = 0; i < 8; i++) { x[i] = (u8)(zh >> (56 - 8 * i)); x[8 + i] = (u8)(zl >> (56 - 8 * i)); }
}
static GTab gt;
static void ghash_blocks(u8 y[16], const u8 h[16], const u8 *d, u32 n) {
    (void)h;
    while (n) { u32 k = n < 16 ? n : 16; for (u32 i = 0; i < k; i++) y[i] ^= d[i]; gtab_mul(y, &gt); d += k; n -= k; }
}
static void gcm_core(const Aes128 *a, const u8 iv[12], const u8 *aad, u32 alen, const u8 *in, u32 n, u8 *out, u8 tag[16], int enc) {
    u8 h[16] = { 0 }, j0[16], ctr[16], ks[16], y[16] = { 0 };
    aes128_encrypt(a, h, h); gtab_init(&gt, h);
    memcpy(j0, iv, 12); j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;
    memcpy(ctr, j0, 16);
    ghash_blocks(y, h, aad, alen);
    if (!enc) ghash_blocks(y, h, in, n);                    /* tag covers the ciphertext */
    for (u32 off = 0; off < n; off += 16) {
        for (int k = 15; k >= 12; k--) if (++ctr[k]) break;   /* inc32 */
        aes128_encrypt(a, ctr, ks);
        u32 m = n - off < 16 ? n - off : 16;
        for (u32 i = 0; i < m; i++) out[off + i] = in[off + i] ^ ks[i];
    }
    if (enc) ghash_blocks(y, h, out, n);
    u8 lens[16] = { 0 };
    u32 ab = alen * 8, cb = n * 8;
    lens[4] = (u8)(alen >> 29); lens[5] = (u8)(ab >> 24); lens[6] = (u8)(ab >> 16); lens[7] = (u8)(ab >> 8); (void)lens[3];
    lens[7] = (u8)ab; lens[4] = (u8)(ab >> 24); lens[5] = (u8)(ab >> 16); lens[6] = (u8)(ab >> 8); lens[3] = (u8)(alen >> 29);
    lens[12] = (u8)(cb >> 24); lens[13] = (u8)(cb >> 16); lens[14] = (u8)(cb >> 8); lens[15] = (u8)cb; lens[11] = (u8)(n >> 29);
    for (int i = 0; i < 16; i++) y[i] ^= lens[i];
    gtab_mul(y, &gt); (void)gf_mul;
    aes128_encrypt(a, j0, ks);
    for (int i = 0; i < 16; i++) tag[i] = y[i] ^ ks[i];
}
void aes_gcm_encrypt(const Aes128 *a, const u8 iv[12], const u8 *aad, u32 alen, const u8 *in, u32 n, u8 *out, u8 tag[16]) {
    gcm_core(a, iv, aad, alen, in, n, out, tag, 1);
}
int aes_gcm_decrypt(const Aes128 *a, const u8 iv[12], const u8 *aad, u32 alen, const u8 *in, u32 n, u8 *out, const u8 tag[16]) {
    u8 t[16]; gcm_core(a, iv, aad, alen, in, n, out, t, 0);
    u8 d = 0; for (int i = 0; i < 16; i++) d |= t[i] ^ tag[i];
    return d == 0;
}

/* ---------------- SHA-512 / SHA-384 (FIPS 180-4) ---------------- */
#include "sha512_k.h"
static u64 ror64(u64 x, int n) { return (x >> n) | (x << (64 - n)); }
static void sha512_block(Sha512 *s, const u8 *p) {
    u64 w[80];
    for (int i = 0; i < 16; i++) { u64 v = 0; for (int k = 0; k < 8; k++) v = v << 8 | p[8 * i + k]; w[i] = v; }
    for (int i = 16; i < 80; i++) {
        u64 s0 = ror64(w[i - 15], 1) ^ ror64(w[i - 15], 8) ^ (w[i - 15] >> 7), s1 = ror64(w[i - 2], 19) ^ ror64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u64 a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 80; i++) {
        u64 t1 = h + (ror64(e, 14) ^ ror64(e, 18) ^ ror64(e, 41)) + ((e & f) ^ (~e & g)) + K512[i] + w[i];
        u64 t2 = (ror64(a, 28) ^ ror64(a, 34) ^ ror64(a, 39)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
void sha512_init(Sha512 *s, int is384) { memcpy(s->h, is384 ? H384_IV : H512_IV, 64); s->n = 0; s->total = 0; s->outlen = is384 ? 48 : 64; }
void sha512_update(Sha512 *s, const u8 *p, u32 len) {
    s->total += len;
    while (len) {
        u32 k = 128 - s->n; if (k > len) k = len;
        memcpy(s->buf + s->n, p, k); s->n += k; p += k; len -= k;
        if (s->n == 128) { sha512_block(s, s->buf); s->n = 0; }
    }
}
void sha512_final(Sha512 *s, u8 *out) {
    u32 bits_hi = s->total >> 29, bits_lo = s->total << 3;
    u8 pad = 0x80; u32 t = s->total; sha512_update(s, &pad, 1);
    u8 z = 0; while (s->n != 112) sha512_update(s, &z, 1);
    u8 l[16] = { 0 };
    l[8] = (u8)(bits_hi >> 24); l[9] = (u8)(bits_hi >> 16); l[10] = (u8)(bits_hi >> 8); l[11] = (u8)bits_hi;
    l[12] = (u8)(bits_lo >> 24); l[13] = (u8)(bits_lo >> 16); l[14] = (u8)(bits_lo >> 8); l[15] = (u8)bits_lo;
    sha512_update(s, l, 16); s->total = t;
    for (int i = 0; i < s->outlen / 8; i++) for (int k = 0; k < 8; k++) out[8 * i + k] = (u8)(s->h[i] >> (56 - 8 * k));
}
void sha384(const u8 *m, u32 len, u8 out[48]) { Sha512 s; sha512_init(&s, 1); sha512_update(&s, m, len); sha512_final(&s, out); }
void sha512(const u8 *m, u32 len, u8 out[64]) { Sha512 s; sha512_init(&s, 0); sha512_update(&s, m, len); sha512_final(&s, out); }

/* ---------------- HMAC, TLS PRF and HKDF over SHA-256 / SHA-384 ---------------- */
typedef struct { int hl; Sha256 a; Sha512 b; } Hx;
static void hx_init(Hx *h, int hl) { h->hl = hl; if (hl == 32) sha256_init(&h->a); else sha512_init(&h->b, 1); }
static void hx_up(Hx *h, const u8 *p, u32 n) { if (h->hl == 32) sha256_update(&h->a, p, n); else sha512_update(&h->b, p, n); }
static void hx_fin(Hx *h, u8 *o) { if (h->hl == 32) sha256_final(&h->a, o); else sha512_final(&h->b, o); }
void hmac_v(int hl, const u8 *key, u32 klen, const u8 *const *parts, const u32 *lens, int n, u8 *out) {
    u32 bs = hl == 32 ? 64 : 128; u8 k[128], pad[128], inner[48]; memset(k, 0, sizeof k);
    if (klen > bs) { Hx h; hx_init(&h, hl); hx_up(&h, key, klen); hx_fin(&h, k); } else memcpy(k, key, klen);
    Hx h; hx_init(&h, hl);
    for (u32 i = 0; i < bs; i++) pad[i] = k[i] ^ 0x36;
    hx_up(&h, pad, bs); for (int i = 0; i < n; i++) hx_up(&h, parts[i], lens[i]); hx_fin(&h, inner);
    hx_init(&h, hl); for (u32 i = 0; i < bs; i++) pad[i] = k[i] ^ 0x5C;
    hx_up(&h, pad, bs); hx_up(&h, inner, (u32)hl); hx_fin(&h, out);
}
void tls_prf(int hl, const u8 *secret, u32 slen, const char *label, const u8 *seed, u32 seedlen, u8 *out, u32 outlen) {
    u8 A[48], h[48]; u32 ll = (u32)strlen_(label);
    { const u8 *p[2] = { (const u8 *)label, seed }; u32 l[2] = { ll, seedlen }; hmac_v(hl, secret, slen, p, l, 2, A); }
    while (outlen) {
        const u8 *p[3] = { A, (const u8 *)label, seed }; u32 l[3] = { (u32)hl, ll, seedlen };
        hmac_v(hl, secret, slen, p, l, 3, h);
        u32 k = outlen < (u32)hl ? outlen : (u32)hl; memcpy(out, h, k); out += k; outlen -= k;
        const u8 *q[1] = { A }; u32 m[1] = { (u32)hl }; hmac_v(hl, secret, slen, q, m, 1, A);
    }
}
void hkdf_extract(int hl, const u8 *salt, u32 slen, const u8 *ikm, u32 ilen, u8 *out) {
    u8 zero[48] = { 0 }; if (!slen) { salt = zero; slen = (u32)hl; }
    const u8 *p[1] = { ikm }; u32 l[1] = { ilen }; hmac_v(hl, salt, slen, p, l, 1, out);
}
void hkdf_expand_label(int hl, const u8 *secret, const char *label, const u8 *ctx, u32 clen, u8 *out, u32 outlen) {
    u8 info[2 + 1 + 6 + 64 + 1 + 64]; u32 n = 0, ll = (u32)strlen_(label);
    info[n++] = (u8)(outlen >> 8); info[n++] = (u8)outlen; info[n++] = (u8)(6 + ll);
    memcpy(info + n, "tls13 ", 6); n += 6; memcpy(info + n, label, ll); n += ll;
    info[n++] = (u8)clen; memcpy(info + n, ctx, clen); n += clen;
    u8 t[48]; u32 tl = 0; u8 c = 1;
    while (outlen) {
        const u8 *p[3] = { t, info, &c }; u32 l[3] = { tl, n, 1 };
        hmac_v(hl, secret, (u32)hl, p, l, 3, t); tl = (u32)hl;
        u32 k = outlen < (u32)hl ? outlen : (u32)hl; memcpy(out, t, k); out += k; outlen -= k; c++;
    }
}

/* ---------------- ChaCha20 and Poly1305 (RFC 8439) ---------------- */
static u32 le32_(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static void st32_(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
#define QR(a, b, c, d) a += b; d ^= a; d = d << 16 | d >> 16; c += d; b ^= c; b = b << 12 | b >> 20; a += b; d ^= a; d = d << 8 | d >> 24; c += d; b ^= c; b = b << 7 | b >> 25;
void chacha20_block(const u8 key[32], u32 counter, const u8 nonce[12], u8 out[64]) {
    u32 s[16], x[16];
    s[0] = 0x61707865; s[1] = 0x3320646e; s[2] = 0x79622d32; s[3] = 0x6b206574;
    for (int i = 0; i < 8; i++) s[4 + i] = le32_(key + 4 * i);
    s[12] = counter; s[13] = le32_(nonce); s[14] = le32_(nonce + 4); s[15] = le32_(nonce + 8);
    for (int i = 0; i < 16; i++) x[i] = s[i];
    for (int r = 0; r < 10; r++) {
        QR(x[0], x[4], x[8], x[12]) QR(x[1], x[5], x[9], x[13]) QR(x[2], x[6], x[10], x[14]) QR(x[3], x[7], x[11], x[15])
        QR(x[0], x[5], x[10], x[15]) QR(x[1], x[6], x[11], x[12]) QR(x[2], x[7], x[8], x[13]) QR(x[3], x[4], x[9], x[14])
    }
    for (int i = 0; i < 16; i++) st32_(out + 4 * i, x[i] + s[i]);
}
static void chacha20_xor(const u8 key[32], u32 counter, const u8 nonce[12], const u8 *in, u32 n, u8 *out) {
    u8 ks[64];
    for (u32 off = 0; off < n; off += 64, counter++) {
        chacha20_block(key, counter, nonce, ks); u32 m = n - off < 64 ? n - off : 64;
        for (u32 i = 0; i < m; i++) out[off + i] = in[off + i] ^ ks[i];
    }
}
/* Poly1305 with five 26-bit limbs */
typedef struct { u32 r[5], h[5], pad[4]; u8 buf[16]; u32 n; } Poly;
static void poly_init(Poly *p, const u8 key[32]) {
    u32 t0 = le32_(key), t1 = le32_(key + 4), t2 = le32_(key + 8), t3 = le32_(key + 12);
    p->r[0] = t0 & 0x3ffffff; p->r[1] = ((t0 >> 26) | (t1 << 6)) & 0x3ffff03; p->r[2] = ((t1 >> 20) | (t2 << 12)) & 0x3ffc0ff;
    p->r[3] = ((t2 >> 14) | (t3 << 18)) & 0x3f03fff; p->r[4] = (t3 >> 8) & 0x00fffff;
    for (int i = 0; i < 5; i++) p->h[i] = 0;
    for (int i = 0; i < 4; i++) p->pad[i] = le32_(key + 16 + 4 * i);
    p->n = 0;
}
static void poly_block(Poly *p, const u8 *m, u32 hibit) {
    u32 r0 = p->r[0], r1 = p->r[1], r2 = p->r[2], r3 = p->r[3], r4 = p->r[4];
    u32 s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    u32 h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4];
    h0 += le32_(m) & 0x3ffffff; h1 += (le32_(m + 3) >> 2) & 0x3ffffff; h2 += (le32_(m + 6) >> 4) & 0x3ffffff;
    h3 += (le32_(m + 9) >> 6) & 0x3ffffff; h4 += (le32_(m + 12) >> 8) | hibit;
    u64 d0 = (u64)h0 * r0 + (u64)h1 * s4 + (u64)h2 * s3 + (u64)h3 * s2 + (u64)h4 * s1;
    u64 d1 = (u64)h0 * r1 + (u64)h1 * r0 + (u64)h2 * s4 + (u64)h3 * s3 + (u64)h4 * s2;
    u64 d2 = (u64)h0 * r2 + (u64)h1 * r1 + (u64)h2 * r0 + (u64)h3 * s4 + (u64)h4 * s3;
    u64 d3 = (u64)h0 * r3 + (u64)h1 * r2 + (u64)h2 * r1 + (u64)h3 * r0 + (u64)h4 * s4;
    u64 d4 = (u64)h0 * r4 + (u64)h1 * r3 + (u64)h2 * r2 + (u64)h3 * r1 + (u64)h4 * r0;
    u32 c;
    c = (u32)(d0 >> 26); h0 = (u32)d0 & 0x3ffffff; d1 += c;
    c = (u32)(d1 >> 26); h1 = (u32)d1 & 0x3ffffff; d2 += c;
    c = (u32)(d2 >> 26); h2 = (u32)d2 & 0x3ffffff; d3 += c;
    c = (u32)(d3 >> 26); h3 = (u32)d3 & 0x3ffffff; d4 += c;
    c = (u32)(d4 >> 26); h4 = (u32)d4 & 0x3ffffff; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;
    p->h[0] = h0; p->h[1] = h1; p->h[2] = h2; p->h[3] = h3; p->h[4] = h4;
}
static void poly_up(Poly *p, const u8 *m, u32 n) {
    while (n) {
        u32 k = 16 - p->n; if (k > n) k = n;
        memcpy(p->buf + p->n, m, k); p->n += k; m += k; n -= k;
        if (p->n == 16) { poly_block(p, p->buf, 1u << 24); p->n = 0; }
    }
}
static void poly_pad16(Poly *p) { if (p->n) { u8 z[16] = { 0 }; poly_up(p, z, 16 - p->n); } }
static void poly_fin(Poly *p, u8 tag[16]) {
    if (p->n) { p->buf[p->n] = 1; for (u32 i = p->n + 1; i < 16; i++) p->buf[i] = 0; poly_block(p, p->buf, 0); }
    u32 h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4], c;
    c = h1 >> 26; h1 &= 0x3ffffff; h2 += c; c = h2 >> 26; h2 &= 0x3ffffff; h3 += c;
    c = h3 >> 26; h3 &= 0x3ffffff; h4 += c; c = h4 >> 26; h4 &= 0x3ffffff; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;
    u32 g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;                 /* h - p */
    u32 g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
    u32 g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
    u32 g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
    u32 g4 = h4 + c - (1u << 26);
    u32 mask = (g4 >> 31) - 1;                                   /* all ones if h >= p */
    h0 = (h0 & ~mask) | (g0 & mask); h1 = (h1 & ~mask) | (g1 & mask); h2 = (h2 & ~mask) | (g2 & mask);
    h3 = (h3 & ~mask) | (g3 & mask); h4 = (h4 & ~mask) | (g4 & mask);
    u32 w0 = h0 | h1 << 26, w1 = h1 >> 6 | h2 << 20, w2 = h2 >> 12 | h3 << 14, w3 = h3 >> 18 | h4 << 8;
    u64 f = (u64)w0 + p->pad[0]; st32_(tag, (u32)f);
    f = (u64)w1 + p->pad[1] + (f >> 32); st32_(tag + 4, (u32)f);
    f = (u64)w2 + p->pad[2] + (f >> 32); st32_(tag + 8, (u32)f);
    f = (u64)w3 + p->pad[3] + (f >> 32); st32_(tag + 12, (u32)f);
}
void poly1305(const u8 key[32], const u8 *m, u32 n, u8 tag[16]) { Poly p; poly_init(&p, key); poly_up(&p, m, n); poly_fin(&p, tag); }
static void aead_tag(const u8 key[32], const u8 nonce[12], const u8 *aad, u32 alen, const u8 *ct, u32 n, u8 tag[16]) {
    u8 blk[64]; chacha20_block(key, 0, nonce, blk);
    Poly p; poly_init(&p, blk);
    poly_up(&p, aad, alen); poly_pad16(&p); poly_up(&p, ct, n); poly_pad16(&p);
    u8 l[16] = { 0 }; st32_(l, alen); st32_(l + 8, n); poly_up(&p, l, 16);
    poly_fin(&p, tag);
}
void chacha_poly_encrypt(const u8 key[32], const u8 nonce[12], const u8 *aad, u32 alen, const u8 *in, u32 n, u8 *out, u8 tag[16]) {
    chacha20_xor(key, 1, nonce, in, n, out); aead_tag(key, nonce, aad, alen, out, n, tag);
}
int chacha_poly_decrypt(const u8 key[32], const u8 nonce[12], const u8 *aad, u32 alen, const u8 *in, u32 n, u8 *out, const u8 tag[16]) {
    u8 t[16]; aead_tag(key, nonce, aad, alen, in, n, t);
    u8 d = 0; for (int i = 0; i < 16; i++) d |= t[i] ^ tag[i];
    if (d) return 0;
    chacha20_xor(key, 1, nonce, in, n, out); return 1;
}

