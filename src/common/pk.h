#ifndef HALCYON_PK_H
#define HALCYON_PK_H
#include "gfx.h"
/* Public-key signature verification for certificates and TLS:
 * RSA PKCS#1 v1.5 (up to 4096-bit keys) and ECDSA on P-256 / P-384. */
enum { HASH_SHA1 = 1, HASH_SHA256, HASH_SHA384, HASH_SHA512 };
int hash_data(int alg, const u8 *d, u32 n, u8 *out);          /* returns digest length */
int rsa_verify(const u8 *mod, u32 mlen, const u8 *exp, u32 elen, int hash_alg, const u8 *digest, const u8 *sig, u32 slen);
int rsa_pss_verify(const u8 *mod, u32 mlen, const u8 *exp, u32 elen, int hash_alg, const u8 *digest, const u8 *sig, u32 slen);   /* salt = hash length */
/* curve: 256 or 384. point: 04||X||Y. sig: DER SEQUENCE{r,s}. digest: any length (truncated per FIPS 186). */
int ecdsa_verify(int curve, const u8 *point, u32 plen, const u8 *digest, u32 dlen, const u8 *sig, u32 slen);
/* ECDH (TLS key exchange), curve 256 or 384. priv: random bytes, adjusted in place to a valid key. */
int ecdh_public(int curve, u8 *priv, u8 *pub);                  /* pub: 04||X||Y */
int ecdh_shared(int curve, u8 *priv, const u8 *peer, u32 plen, u8 *x);   /* x: the shared secret */
#endif
