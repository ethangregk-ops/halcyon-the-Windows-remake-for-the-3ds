/* Halcyon public-key verification: Montgomery big-number arithmetic, RSA
 * PKCS#1 v1.5 (RFC 8017) and ECDSA (FIPS 186-4) on NIST P-256 and P-384.
 * Verification only: every input is public, so constant time is not needed. */
#include "pk.h"
#include "crypto.h"
#include "ecc_params.h"
typedef unsigned long long u64;

#define MAXL 130                                    /* 32-bit limbs: 4096-bit RSA + margin */
typedef struct { u32 m[MAXL], r2[MAXL], one[MAXL]; int n; u32 minv; } Mont;

static void bn_from_bytes(u32 *r, int n, const u8 *b, u32 len) {          /* big-endian bytes -> limbs */
    for (int i = 0; i < n; i++) r[i] = 0;
    for (u32 i = 0; i < len; i++) { u32 bit = (len - 1 - i) * 8; if (bit / 32 < (u32)n) r[bit / 32] |= (u32)b[i] << (bit % 32); }
}
static void bn_to_bytes(u8 *b, u32 len, const u32 *r, int n) {
    for (u32 i = 0; i < len; i++) { u32 bit = (len - 1 - i) * 8; b[i] = bit / 32 < (u32)n ? (u8)(r[bit / 32] >> (bit % 32)) : 0; }
}
static int bn_cmp(const u32 *a, const u32 *b, int n) { for (int i = n - 1; i >= 0; i--) if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1; return 0; }
static int bn_is_zero(const u32 *a, int n) { for (int i = 0; i < n; i++) if (a[i]) return 0; return 1; }
static u32 bn_sub(u32 *r, const u32 *a, const u32 *b, int n) { u64 br = 0; for (int i = 0; i < n; i++) { u64 t = (u64)a[i] - b[i] - br; r[i] = (u32)t; br = (t >> 32) & 1; } return (u32)br; }
static u32 bn_add(u32 *r, const u32 *a, const u32 *b, int n) { u64 c = 0; for (int i = 0; i < n; i++) { u64 t = (u64)a[i] + b[i] + c; r[i] = (u32)t; c = t >> 32; } return (u32)c; }

/* r = a*b*R^-1 mod m (CIOS). r may alias a or b. */
static void mont_mul(u32 *r, const u32 *a, const u32 *b, const Mont *M) {
    int n = M->n; u32 t[MAXL + 2];
    for (int i = 0; i < n + 2; i++) t[i] = 0;
    for (int i = 0; i < n; i++) {
        u64 c = 0;
        for (int j = 0; j < n; j++) { u64 s = (u64)t[j] + (u64)a[j] * b[i] + c; t[j] = (u32)s; c = s >> 32; }
        u64 s = (u64)t[n] + c; t[n] = (u32)s; t[n + 1] = (u32)(s >> 32);
        u32 q = t[0] * M->minv;
        c = ((u64)t[0] + (u64)q * M->m[0]) >> 32;
        for (int j = 1; j < n; j++) { u64 s2 = (u64)t[j] + (u64)q * M->m[j] + c; t[j - 1] = (u32)s2; c = s2 >> 32; }
        s = (u64)t[n] + c; t[n - 1] = (u32)s; t[n] = t[n + 1] + (u32)(s >> 32);
    }
    if (t[n] || bn_cmp(t, M->m, n) >= 0) bn_sub(t, t, M->m, n);
    for (int i = 0; i < n; i++) r[i] = t[i];
}
static void mont_init(Mont *M, const u32 *m, int n) {
    M->n = n; for (int i = 0; i < n; i++) M->m[i] = m[i];
    u32 x = 1; for (int i = 0; i < 5; i++) x *= 2 - m[0] * x;          /* m^-1 mod 2^32 (Newton) */
    M->minv = (u32)0 - x;
    /* R mod m, then R^2 mod m by doubling (2 * 32n steps) */
    u32 t[MAXL]; for (int i = 0; i < n; i++) t[i] = 0; t[0] = 1;
    for (int k = 0; k < 64 * n; k++) {
        u32 hi = bn_add(t, t, t, n);
        if (hi || bn_cmp(t, m, n) >= 0) bn_sub(t, t, m, n);
        if (k == 32 * n - 1) for (int i = 0; i < n; i++) M->one[i] = t[i];   /* R mod m */
    }
    for (int i = 0; i < n; i++) M->r2[i] = t[i];
}
static void to_mont(u32 *r, const u32 *a, const Mont *M) { mont_mul(r, a, M->r2, M); }
static void from_mont(u32 *r, const u32 *a, const Mont *M) { u32 one[MAXL]; for (int i = 0; i < M->n; i++) one[i] = 0; one[0] = 1; mont_mul(r, a, one, M); }
/* r = a^e mod m, a and r in Montgomery form, e big-endian bytes */
static void mont_pow(u32 *r, const u32 *a, const u8 *e, u32 elen, const Mont *M) {
    u32 acc[MAXL]; for (int i = 0; i < M->n; i++) acc[i] = M->one[i];
    for (u32 i = 0; i < elen; i++) for (int b = 7; b >= 0; b--) { mont_mul(acc, acc, acc, M); if ((e[i] >> b) & 1) mont_mul(acc, acc, a, M); }
    for (int i = 0; i < M->n; i++) r[i] = acc[i];
}

int hash_data(int alg, const u8 *d, u32 n, u8 *out) {
    if (alg == HASH_SHA1) { sha1(d, n, out); return 20; }
    if (alg == HASH_SHA256) { sha256(d, n, out); return 32; }
    if (alg == HASH_SHA384) { sha384(d, n, out); return 48; }
    if (alg == HASH_SHA512) { sha512(d, n, out); return 64; }
    return 0;
}

/* ---------------- RSA PKCS#1 v1.5 ---------------- */
static Mont RM;
int rsa_verify(const u8 *mod, u32 mlen, const u8 *exp, u32 elen, int alg, const u8 *digest, const u8 *sig, u32 slen) {
    while (mlen && !mod[0]) { mod++; mlen--; }
    while (elen && !exp[0]) { exp++; elen--; }
    if (mlen < 128 || mlen > 512 || elen == 0 || elen > 8) return 0;
    while (slen > mlen && !sig[0]) { sig++; slen--; }
    if (slen > mlen) return 0;
    int n = (int)((mlen + 3) / 4);
    u32 m[MAXL], s[MAXL], v[MAXL];
    bn_from_bytes(m, n, mod, mlen); bn_from_bytes(s, n, sig, slen);
    if (!(m[0] & 1) || bn_cmp(s, m, n) >= 0) return 0;
    mont_init(&RM, m, n);
    to_mont(s, s, &RM); mont_pow(v, s, exp, elen, &RM); from_mont(v, v, &RM);
    static u8 em[512]; bn_to_bytes(em, mlen, v, n);
    static const u8 p256[] = { 0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20 };
    static const u8 p384[] = { 0x30, 0x41, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x02, 0x05, 0x00, 0x04, 0x30 };
    static const u8 p512[] = { 0x30, 0x51, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x03, 0x05, 0x00, 0x04, 0x40 };
    static const u8 p1[] = { 0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a, 0x05, 0x00, 0x04, 0x14 };
    const u8 *pre; u32 pl, hl;
    switch (alg) { case HASH_SHA256: pre = p256; pl = sizeof p256; hl = 32; break; case HASH_SHA384: pre = p384; pl = sizeof p384; hl = 48; break;
                   case HASH_SHA512: pre = p512; pl = sizeof p512; hl = 64; break; case HASH_SHA1: pre = p1; pl = sizeof p1; hl = 20; break; default: return 0; }
    u32 tl = pl + hl;                                          /* EM = 00 01 FF..FF 00 || DigestInfo || hash */
    if (mlen < tl + 11 || em[0] != 0 || em[1] != 1) return 0;
    u32 ps = mlen - tl - 3;
    for (u32 i = 0; i < ps; i++) if (em[2 + i] != 0xFF) return 0;
    if (em[2 + ps] != 0) return 0;
    if (mem_cmp(em + 3 + ps, pre, (int)pl) || mem_cmp(em + 3 + ps + pl, digest, (int)hl)) return 0;
    return 1;
}

/* RSASSA-PSS (RFC 8017 9.1.2) with MGF1 on the same hash and a salt as long as the hash (TLS 1.3) */
int rsa_pss_verify(const u8 *mod, u32 mlen, const u8 *exp, u32 elen, int alg, const u8 *digest, const u8 *sig, u32 slen) {
    while (mlen && !mod[0]) { mod++; mlen--; }
    while (elen && !exp[0]) { exp++; elen--; }
    if (mlen < 128 || mlen > 512 || elen == 0 || elen > 8) return 0;
    while (slen > mlen && !sig[0]) { sig++; slen--; }
    if (slen > mlen) return 0;
    int n = (int)((mlen + 3) / 4);
    u32 m[MAXL], sv[MAXL], v[MAXL];
    bn_from_bytes(m, n, mod, mlen); bn_from_bytes(sv, n, sig, slen);
    if (!(m[0] & 1) || bn_cmp(sv, m, n) >= 0) return 0;
    mont_init(&RM, m, n);
    to_mont(sv, sv, &RM); mont_pow(v, sv, exp, elen, &RM); from_mont(v, v, &RM);
    static u8 em_[512]; bn_to_bytes(em_, mlen, v, n);
    u32 hl = alg == HASH_SHA256 ? 32 : alg == HASH_SHA384 ? 48 : alg == HASH_SHA512 ? 64 : 0; if (!hl) return 0;
    u32 bits = mlen * 8; { u8 t = mod[0]; while (!(t & 0x80)) { bits--; t = (u8)(t << 1); } }
    u32 embits = bits - 1, emlen = (embits + 7) / 8;
    const u8 *em = em_ + (mlen - emlen); if (emlen < mlen && em_[0]) return 0;
    if (emlen < 2 * hl + 2 || em[emlen - 1] != 0xBC) return 0;
    u32 dl = emlen - hl - 1; const u8 *H = em + dl;
    u8 topmask = (u8)(0xFF >> (8 * emlen - embits));
    if (em[0] & ~topmask) return 0;
    static u8 db[512]; u8 blk[64 + 4], hv[64];
    for (u32 off = 0, c = 0; off < dl; c++) {                       /* DB = maskedDB xor MGF1(H) */
        memcpy(blk, H, hl); blk[hl] = (u8)(c >> 24); blk[hl + 1] = (u8)(c >> 16); blk[hl + 2] = (u8)(c >> 8); blk[hl + 3] = (u8)c;
        hash_data(alg, blk, hl + 4, hv);
        for (u32 i = 0; i < hl && off < dl; i++, off++) db[off] = em[off] ^ hv[i];
    }
    db[0] &= topmask;
    u32 ps = dl - hl - 1;                                           /* zeros, 01, salt */
    for (u32 i = 0; i < ps; i++) if (db[i]) return 0;
    if (db[ps] != 1) return 0;
    static u8 mp[8 + 64 + 64]; memset(mp, 0, 8); memcpy(mp + 8, digest, hl); memcpy(mp + 8 + hl, db + ps + 1, hl);
    hash_data(alg, mp, 8 + 2 * hl, hv);
    return !mem_cmp(hv, H, (int)hl);
}

/* ---------------- ECDSA on P-256 / P-384 ---------------- */
typedef struct { u32 x[12], y[12], z[12]; int inf; } Pt;       /* Jacobian, Montgomery form */
static Mont FP, FN;                                              /* field (p) and group order (n) */
static int L;                                                    /* limbs: 8 or 12 */
static u32 B3[12], ONEm[12];
static void hexin(u32 *r, const char *h, int n) {
    u8 b[48]; int len = strlen_(h) / 2;
    for (int i = 0; i < len; i++) { int v = 0; for (int k = 0; k < 2; k++) { char c = h[2 * i + k]; v = v * 16 + (c <= '9' ? c - '0' : (c | 32) - 'a' + 10); } b[i] = (u8)v; }
    bn_from_bytes(r, n, b, (u32)len);
}
static void f_add(u32 *r, const u32 *a, const u32 *b) { u32 c = bn_add(r, a, b, L); if (c || bn_cmp(r, FP.m, L) >= 0) bn_sub(r, r, FP.m, L); }
static void f_sub(u32 *r, const u32 *a, const u32 *b) { if (bn_sub(r, a, b, L)) bn_add(r, r, FP.m, L); }
static void f_mul(u32 *r, const u32 *a, const u32 *b) { mont_mul(r, a, b, &FP); }
static void pt_double(Pt *r, const Pt *p) {
    if (p->inf || bn_is_zero(p->y, L)) { r->inf = 1; return; }
    u32 delta[12], gamma[12], beta[12], alpha[12], t1[12], t2[12];
    f_mul(delta, p->z, p->z); f_mul(gamma, p->y, p->y); f_mul(beta, p->x, gamma);
    f_sub(t1, p->x, delta); f_add(t2, p->x, delta); f_mul(alpha, t1, t2); f_add(t1, alpha, alpha); f_add(alpha, alpha, t1);   /* 3(x-d)(x+d) */
    u32 x3[12], y3[12], z3[12];
    f_add(t1, beta, beta); f_add(t1, t1, t1); f_add(t2, t1, t1);                 /* t1 = 4b, t2 = 8b */
    f_mul(x3, alpha, alpha); f_sub(x3, x3, t2);
    f_add(z3, p->y, p->z); f_mul(z3, z3, z3); f_sub(z3, z3, gamma); f_sub(z3, z3, delta);
    f_sub(t1, t1, x3); f_mul(y3, alpha, t1); f_mul(t2, gamma, gamma); f_add(t2, t2, t2); f_add(t2, t2, t2); f_add(t2, t2, t2); f_sub(y3, y3, t2);
    for (int i = 0; i < L; i++) { r->x[i] = x3[i]; r->y[i] = y3[i]; r->z[i] = z3[i]; }
    r->inf = 0;
}
static void pt_add(Pt *r, const Pt *p, const Pt *q) {
    if (p->inf) { *r = *q; return; }
    if (q->inf) { *r = *p; return; }
    u32 z1z1[12], z2z2[12], u1[12], u2[12], s1[12], s2[12], h[12], i_[12], j[12], rr[12], v[12], t[12];
    f_mul(z1z1, p->z, p->z); f_mul(z2z2, q->z, q->z);
    f_mul(u1, p->x, z2z2); f_mul(u2, q->x, z1z1);
    f_mul(s1, p->y, q->z); f_mul(s1, s1, z2z2); f_mul(s2, q->y, p->z); f_mul(s2, s2, z1z1);
    f_sub(h, u2, u1); f_sub(rr, s2, s1);
    if (bn_is_zero(h, L)) { if (bn_is_zero(rr, L)) { pt_double(r, p); return; } r->inf = 1; return; }
    f_add(i_, h, h); f_mul(i_, i_, i_); f_mul(j, h, i_); f_add(rr, rr, rr); f_mul(v, u1, i_);
    u32 x3[12], y3[12], z3[12];
    f_mul(x3, rr, rr); f_sub(x3, x3, j); f_sub(x3, x3, v); f_sub(x3, x3, v);
    f_sub(t, v, x3); f_mul(y3, rr, t); f_mul(t, s1, j); f_add(t, t, t); f_sub(y3, y3, t);
    f_add(z3, p->z, q->z); f_mul(z3, z3, z3); f_sub(z3, z3, z1z1); f_sub(z3, z3, z2z2); f_mul(z3, z3, h);
    for (int k = 0; k < L; k++) { r->x[k] = x3[k]; r->y[k] = y3[k]; r->z[k] = z3[k]; }
    r->inf = 0;
}
static void pt_mul(Pt *r, const Pt *p, const u32 *k) {        /* double-and-add, k normal form */
    Pt acc; acc.inf = 1;
    for (int i = L * 32 - 1; i >= 0; i--) { pt_double(&acc, &acc); if ((k[i / 32] >> (i % 32)) & 1) pt_add(&acc, &acc, p); }
    *r = acc;
}
static int der_int(const u8 **p, const u8 *end, const u8 **v, u32 *vl) {
    if (*p + 2 > end || (*p)[0] != 0x02) return 0;
    u32 l = (*p)[1], h = 2;
    if (l & 0x80) { if ((l & 0x7F) != 1 || *p + 3 > end) return 0; l = (*p)[2]; h = 3; }
    if (*p + h + l > end) return 0;
    *v = *p + h; *vl = l; *p += h + l;
    while (*vl > 1 && **v == 0) { (*v)++; (*vl)--; }
    return 1;
}
int ecdsa_verify(int curve, const u8 *point, u32 plen, const u8 *digest, u32 dlen, const u8 *sig, u32 slen) {
    const char *P, *N, *B, *GX, *GY; u32 cb;
    if (curve == 256) { P = P256_p; N = P256_n; B = P256_b; GX = P256_gx; GY = P256_gy; cb = 32; L = 8; }
    else if (curve == 384) { P = P384_p; N = P384_n; B = P384_b; GX = P384_gx; GY = P384_gy; cb = 48; L = 12; }
    else return 0;
    if (plen != 1 + 2 * cb || point[0] != 4) return 0;
    /* signature */
    if (slen < 8 || sig[0] != 0x30) return 0;
    const u8 *p = sig + 2, *end = sig + slen, *rv, *sv; u32 rl, sl;
    if (sig[1] & 0x80) p = sig + 3;
    if (!der_int(&p, end, &rv, &rl) || !der_int(&p, end, &sv, &sl) || rl > cb || sl > cb) return 0;
    u32 m[12], r[12], s[12], e[12], w[12], u1[12], u2[12];
    hexin(m, P, L); mont_init(&FP, m, L);
    hexin(m, N, L); mont_init(&FN, m, L);
    bn_from_bytes(r, L, rv, rl); bn_from_bytes(s, L, sv, sl);
    if (bn_is_zero(r, L) || bn_is_zero(s, L) || bn_cmp(r, FN.m, L) >= 0 || bn_cmp(s, FN.m, L) >= 0) return 0;
    bn_from_bytes(e, L, digest, dlen > cb ? cb : dlen);          /* leftmost bits of the hash */
    if (bn_cmp(e, FN.m, L) >= 0) bn_sub(e, e, FN.m, L);
    /* w = s^-1 mod n (Fermat), u1 = e*w, u2 = r*w */
    u32 nm2[12]; u8 nb[48]; u32 two[12] = { 2 }; bn_sub(nm2, FN.m, two, L); bn_to_bytes(nb, cb, nm2, L);
    to_mont(w, s, &FN); mont_pow(w, w, nb, cb, &FN);              /* w in Montgomery form */
    to_mont(u1, e, &FN); mont_mul(u1, u1, w, &FN); from_mont(u1, u1, &FN);
    to_mont(u2, r, &FN); mont_mul(u2, u2, w, &FN); from_mont(u2, u2, &FN);
    /* points in Montgomery form */
    Pt G, Q, R1, R2, R;
    hexin(G.x, GX, L); hexin(G.y, GY, L); to_mont(G.x, G.x, &FP); to_mont(G.y, G.y, &FP);
    for (int i = 0; i < L; i++) G.z[i] = FP.one[i]; G.inf = 0;
    bn_from_bytes(Q.x, L, point + 1, cb); bn_from_bytes(Q.y, L, point + 1 + cb, cb);
    if (bn_cmp(Q.x, FP.m, L) >= 0 || bn_cmp(Q.y, FP.m, L) >= 0) return 0;
    /* the public key must be on the curve: y^2 = x^3 - 3x + b */
    hexin(B3, B, L); to_mont(B3, B3, &FP);
    to_mont(Q.x, Q.x, &FP); to_mont(Q.y, Q.y, &FP);
    { u32 l[12], rgt[12], t[12]; f_mul(l, Q.y, Q.y); f_mul(t, Q.x, Q.x); f_mul(rgt, t, Q.x); f_add(t, Q.x, Q.x); f_add(t, t, Q.x); f_sub(rgt, rgt, t); f_add(rgt, rgt, B3);
      if (bn_cmp(l, rgt, L)) return 0; }
    for (int i = 0; i < L; i++) Q.z[i] = FP.one[i]; Q.inf = 0;
    pt_mul(&R1, &G, u1); pt_mul(&R2, &Q, u2); pt_add(&R, &R1, &R2);
    if (R.inf) return 0;
    /* affine x = X / Z^2 */
    u32 pm2[12]; u8 pb[48]; bn_sub(pm2, FP.m, two, L); bn_to_bytes(pb, cb, pm2, L);
    u32 zi[12], x[12]; f_mul(zi, R.z, R.z); mont_pow(zi, zi, pb, cb, &FP); f_mul(x, R.x, zi); from_mont(x, x, &FP);
    if (bn_cmp(x, FN.m, L) >= 0) bn_sub(x, x, FN.m, L);
    (void)ONEm;
    return bn_cmp(x, r, L) == 0;
}

/* ---------------- ECDH on P-256 / P-384 (TLS key exchange) ---------------- */
static int ec_setup(int curve, u32 *cb, Pt *G) {
    const char *P, *N, *B, *GX, *GY;
    if (curve == 256) { P = P256_p; N = P256_n; B = P256_b; GX = P256_gx; GY = P256_gy; *cb = 32; L = 8; }
    else if (curve == 384) { P = P384_p; N = P384_n; B = P384_b; GX = P384_gx; GY = P384_gy; *cb = 48; L = 12; }
    else return 0;
    u32 m[12]; hexin(m, P, L); mont_init(&FP, m, L); hexin(m, N, L); mont_init(&FN, m, L);
    hexin(B3, B, L); to_mont(B3, B3, &FP);
    hexin(G->x, GX, L); hexin(G->y, GY, L); to_mont(G->x, G->x, &FP); to_mont(G->y, G->y, &FP);
    for (int i = 0; i < L; i++) G->z[i] = FP.one[i]; G->inf = 0;
    return 1;
}
static int ec_scalar(u32 *k, u8 *priv, u32 cb) {          /* private key into 1..n-1 (bytes rewritten to match) */
    bn_from_bytes(k, L, priv, cb);
    while (bn_cmp(k, FN.m, L) >= 0) bn_sub(k, k, FN.m, L);
    if (bn_is_zero(k, L)) return 0;
    bn_to_bytes(priv, cb, k, L); return 1;
}
static int ec_out(const Pt *R, u8 *x, u8 *y, u32 cb) {      /* affine coordinates, big-endian */
    if (R->inf) return 0;
    u32 two[12] = { 2 }, pm2[12], zi[12], z2[12], t[12]; u8 pb[48] = { 0 };
    bn_sub(pm2, FP.m, two, L); bn_to_bytes(pb, cb, pm2, L);
    mont_pow(zi, R->z, pb, cb, &FP);                           /* 1/Z */
    f_mul(z2, zi, zi); f_mul(t, R->x, z2); from_mont(t, t, &FP); bn_to_bytes(x, cb, t, L);
    if (y) { f_mul(z2, z2, zi); f_mul(t, R->y, z2); from_mont(t, t, &FP); bn_to_bytes(y, cb, t, L); }
    return 1;
}
/* priv: cb random bytes (adjusted in place); pub: 04||X||Y (1 + 2cb bytes). */
int ecdh_public(int curve, u8 *priv, u8 *pub) {
    Pt G, R; u32 cb, k[12];
    if (!ec_setup(curve, &cb, &G) || !ec_scalar(k, priv, cb)) return 0;
    pt_mul(&R, &G, k); pub[0] = 4;
    return ec_out(&R, pub + 1, pub + 1 + cb, cb);
}
/* the shared secret: the x coordinate of priv * peer (cb bytes). 0 if the peer's point is bad. */
int ecdh_shared(int curve, u8 *priv, const u8 *peer, u32 plen, u8 *x) {
    Pt G, Q, R; u32 cb, k[12];
    if (!ec_setup(curve, &cb, &G) || plen != 1 + 2 * cb || peer[0] != 4 || !ec_scalar(k, priv, cb)) return 0;
    bn_from_bytes(Q.x, L, peer + 1, cb); bn_from_bytes(Q.y, L, peer + 1 + cb, cb);
    if (bn_cmp(Q.x, FP.m, L) >= 0 || bn_cmp(Q.y, FP.m, L) >= 0) return 0;
    to_mont(Q.x, Q.x, &FP); to_mont(Q.y, Q.y, &FP);
    { u32 l[12], rgt[12], t[12]; f_mul(l, Q.y, Q.y); f_mul(t, Q.x, Q.x); f_mul(rgt, t, Q.x); f_add(t, Q.x, Q.x); f_add(t, t, Q.x); f_sub(rgt, rgt, t); f_add(rgt, rgt, B3);
      if (bn_cmp(l, rgt, L)) return 0; }                       /* not on the curve */
    for (int i = 0; i < L; i++) Q.z[i] = FP.one[i]; Q.inf = 0;
    pt_mul(&R, &Q, k);
    return ec_out(&R, x, 0, cb);
}
