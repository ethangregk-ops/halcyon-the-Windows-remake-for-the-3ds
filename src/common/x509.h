#ifndef HALCYON_X509_H
#define HALCYON_X509_H
#include "gfx.h"
/* X.509 certificate parsing and chain checking for TLS (RFC 5280, the parts the web uses). */
typedef struct { const u8 *p; u32 n; } Der;
enum { KEY_NONE = 0, KEY_RSA = 1, KEY_P256 = 2, KEY_P384 = 3 };
typedef struct {
    Der whole, tbs, sig;                 /* sig: signature BIT STRING contents (unused-bits byte removed) */
    int sig_key, sig_hash;               /* signature algorithm: KEY_RSA or KEY_P256 (any ECDSA), HASH_* (0 = unsupported) */
    Der issuer, subject;                 /* full Name SEQUENCEs, tag and length included */
    u32 not_before[2], not_after[2];     /* {yyyymmdd, hhmmss} */
    int key_type; Der key, exp;          /* RSA modulus/exponent (leading zeros removed) or EC point 04||X||Y */
    Der san;                             /* subjectAltName GeneralNames contents (n = 0 if absent) */
    int is_ca;                           /* basicConstraints cA = TRUE */
} Cert;
typedef struct { u8 hash[16]; u8 type; u16 klen; u8 elen; const u8 *key, *exp; const char *label; } RootCA;
extern const int root_count;
extern const RootCA roots[];

int  x509_parse(const u8 *der, u32 n, Cert *c);                  /* 1 ok */
int  x509_host_ok(const Cert *c, const char *host);              /* SAN dNSName / iPAddress match */
/* Checks a TLS Certificate message body (3-byte list length, then 3-byte length + DER per certificate):
 * chain to a trusted root, signatures, dates (if `now` is set: {yyyymmdd, hhmmss}), CA flags, hostname.
 * Fills *leaf with the server's certificate (when it parses) whatever the result.
 * Returns 1 if trusted; otherwise 0 and x509_error() says why. x509_root() names the root on success. */
int  x509_check_chain(const u8 *msg, u32 n, const char *host, const u32 *now, Cert *leaf);
const char *x509_error(void);
const char *x509_root(void);
int  x509_trust_der(const u8 *der, u32 n);                       /* add one extra trusted root (testing), 1 ok */
#endif
