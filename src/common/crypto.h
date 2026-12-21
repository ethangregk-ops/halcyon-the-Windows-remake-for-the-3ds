#ifndef HALCYON_CRYPTO_H
#define HALCYON_CRYPTO_H
#include "gfx.h"
/* Small crypto library for WPA2-PSK (written from FIPS 180-4, RFC 2104,
 * RFC 8018, IEEE 802.11i, FIPS 197 and RFC 3394). */
void sha1(const u8 *msg, u32 len, u8 out[20]);
void hmac_sha1(const u8 *key, u32 klen, const u8 *msg, u32 len, u8 out[20]);
void hmac_sha1_v(const u8 *key, u32 klen, const u8 *const *parts, const u32 *lens, int n, u8 out[20]);
void pbkdf2_sha1(const u8 *pass, u32 plen, const u8 *salt, u32 slen, u32 iters, u8 *out, u32 outlen);
void prf_sha1(const u8 *key, u32 klen, const char *label, const u8 *data, u32 dlen, u8 *out, u32 outlen);
typedef struct { u32 rk[60]; int nr; } Aes128;          /* AES-128 or AES-256 (nr: rounds) */
void aes128_init(Aes128 *a, const u8 key[16]);
void aes256_init(Aes128 *a, const u8 key[32]);
void aes128_encrypt(const Aes128 *a, const u8 in[16], u8 out[16]);
void aes128_decrypt(const Aes128 *a, const u8 in[16], u8 out[16]);
int  aes_key_unwrap(const u8 kek[16], const u8 *in, u32 len, u8 *out);   /* out = len-8 bytes; 1 = ok */

/* For TLS 1.2 (FIPS 180-4, RFC 2104, RFC 5246, RFC 7748, NIST SP 800-38D) */
typedef struct { u32 h[8]; u8 buf[64]; u32 n; u32 total_lo, total_hi; } Sha256;
void sha256_init(Sha256 *s);
void sha256_update(Sha256 *s, const u8 *p, u32 len);
void sha256_final(Sha256 *s, u8 out[32]);
void sha256(const u8 *msg, u32 len, u8 out[32]);
void hmac_sha256_v(const u8 *key, u32 klen, const u8 *const *parts, const u32 *lens, int n, u8 out[32]);
void tls_prf_sha256(const u8 *secret, u32 slen, const char *label, const u8 *seed, u32 seedlen, u8 *out, u32 outlen);
void x25519(u8 out[32], const u8 scalar[32], const u8 point[32]);
void x25519_base(u8 out[32], const u8 scalar[32]);
/* SHA-512 / SHA-384 (FIPS 180-4) */
typedef unsigned long long u64;
typedef struct { u64 h[8]; u8 buf[128]; u32 n; u32 total; int outlen; } Sha512;
void sha512_init(Sha512 *s, int is384);
void sha512_update(Sha512 *s, const u8 *p, u32 len);
void sha512_final(Sha512 *s, u8 *out);            /* 64 or 48 bytes */
void sha384(const u8 *m, u32 len, u8 out[48]);
void sha512(const u8 *m, u32 len, u8 out[64]);
/* AES-128-GCM with a 96-bit IV. decrypt returns 1 if the tag matches. */
void aes_gcm_encrypt(const Aes128 *a, const u8 iv[12], const u8 *aad, u32 alen, const u8 *in, u32 n, u8 *out, u8 tag[16]);
int  aes_gcm_decrypt(const Aes128 *a, const u8 iv[12], const u8 *aad, u32 alen, const u8 *in, u32 n, u8 *out, const u8 tag[16]);
/* hash by output size: 32 = SHA-256, 48 = SHA-384 */
void hmac_v(int hl, const u8 *key, u32 klen, const u8 *const *parts, const u32 *lens, int n, u8 *out);
void tls_prf(int hl, const u8 *secret, u32 slen, const char *label, const u8 *seed, u32 seedlen, u8 *out, u32 outlen);
void hkdf_extract(int hl, const u8 *salt, u32 slen, const u8 *ikm, u32 ilen, u8 *out);
void hkdf_expand_label(int hl, const u8 *secret, const char *label, const u8 *ctx, u32 clen, u8 *out, u32 outlen);   /* TLS 1.3 */
/* ChaCha20-Poly1305 (RFC 8439). decrypt returns 1 if the tag matches. */
void chacha_poly_encrypt(const u8 key[32], const u8 nonce[12], const u8 *aad, u32 alen, const u8 *in, u32 n, u8 *out, u8 tag[16]);
int  chacha_poly_decrypt(const u8 key[32], const u8 nonce[12], const u8 *aad, u32 alen, const u8 *in, u32 n, u8 *out, const u8 tag[16]);
void chacha20_block(const u8 key[32], u32 counter, const u8 nonce[12], u8 out[64]);
void poly1305(const u8 key[32], const u8 *m, u32 n, u8 tag[16]);
#endif
