#ifndef HALCYON_TLS_H
#define HALCYON_TLS_H
#include "gfx.h"
/* TLS 1.3 / 1.2 client: X25519, P-256 or P-384; AES-128/256-GCM or ChaCha20-Poly1305 (RSA or ECDSA certificates).
 * The certificate chain and the key-exchange signature are verified. If the certificate is not
 * trusted the handshake stops (tls_cert_failed() = 1) unless insecure_ok is set. */
int  tls_connect(const char *host, const u8 ip[4], u16 port, int insecure_ok, void (*log)(int ok, const char *msg));
int  tls_trusted(void);                  /* 1: last connection's certificate verified */
int  tls_cert_failed(void);              /* 1: last connect stopped because of the certificate */
const char *tls_cert_note(void);         /* "Verified by <root>" or "NOT trusted: <reason>" */
int  tls_send(const u8 *data, u32 n);
int  tls_recv(u8 *buf, u32 max, u32 timeout_ms);     /* >0 bytes, 0 closed, -1 error */
void tls_close(void);
int  tls_recv_some(u8 *buf, u32 max, u32 budget_ms);   /* >0 bytes, 0 closed, -1 error, -2 nothing yet (partial data kept) */
const char *tls_error(void);
int  tls_version(void);                  /* the last connection: 13 or 12 */
void tls_prefer12(const char *host);     /* this host: TLS 1.2 from now on */
#endif
