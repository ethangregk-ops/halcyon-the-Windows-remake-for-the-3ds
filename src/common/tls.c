/* Halcyon TLS client: TLS 1.3 (RFC 8446) and TLS 1.2 (RFC 5246, RFC 5289, RFC 7905, RFC 8422).
 * 1.3 suites: AES-128-GCM, AES-256-GCM, ChaCha20-Poly1305. 1.2: ECDHE (RSA or ECDSA) with the same three.
 * Key exchange X25519, P-256 or P-384.
 * The server's certificate chain is checked against the built-in root store
 * (x509.c, roots.c) and the ServerKeyExchange signature against the server's key. */
#include "tls.h"
#include "net.h"
#include "crypto.h"
#include "platform.h"
#include "x509.h"
#include "pk.h"

static char line[128];
#define LOG(ok, ...) do { line[0] = 0; __VA_ARGS__; if (log) log(ok, line); } while (0)
static void put(const char *s) { cat_(line, s); }
static void putn(u32 v) { char t[12]; itoa_((int)v, t); cat_(line, t); }
static void puth(u32 v, int d) { char t[12]; for (int i = 0; i < d; i++) t[i] = "0123456789ABCDEF"[(v >> ((d - 1 - i) * 4)) & 15]; t[d] = 0; cat_(line, t); }

static struct {
    int up, closed, hello_sent, ver;     /* ver: 12 or 13 */
    int aead, keylen, hl;                /* aead 1 AES-GCM, 2 ChaCha20-Poly1305; hl: hash length 32 / 48 */
    int renc, wenc;                      /* records are encrypted (each way) */
    Aes128 wkey, rkey; u8 wck[32], rck[32]; u8 wiv[12], riv[12];
    u64 wseq, rseq;
    u8 master[48], crand[32], srand[32];
    Sha256 h256; Sha512 h384;            /* running hashes of the handshake (the suite picks one) */
    u8 in[18 * 1024 + 8]; u32 in_len;        /* raw bytes from TCP */
    u8 app[16384 + 2048]; u32 app_off, app_len;   /* decrypted application data */
} S;
static const char *err = "";
const char *tls_error(void) { return err; }
static u32 r16(const u8 *p) { return (u32)(p[0] << 8 | p[1]); }
static int trusted, cert_failed; static char note[100];
int tls_trusted(void) { return trusted; }
int tls_cert_failed(void) { return cert_failed; }
const char *tls_cert_note(void) { return note; }
static struct { int type; u8 key[512]; u32 klen; u8 exp[8]; u32 elen; } leafkey;

static void tr_update(const u8 *p, u32 n) { sha256_update(&S.h256, p, n); sha512_update(&S.h384, p, n); }
static void tr_hash(u8 *out) { if (S.hl == 48) { Sha512 t = S.h384; sha512_final(&t, out); } else { Sha256 t = S.h256; sha256_final(&t, out); } }
static void hash_of(int hl, const u8 *p, u32 n, u8 *out) { if (hl == 48) sha384(p, n, out); else sha256(p, n, out); }

/* a signature over `data` with the certificate's key. scheme: TLS SignatureScheme (1.3 adds RSA-PSS) */
static int sig_ok(u32 scheme, const u8 *data, u32 dn, const u8 *sig, u32 sl) {
    u32 hs = scheme >> 8, sa = scheme & 255; int alg; u8 d[64];
    if (sa == 4 || sa == 5 || sa == 6) {                          /* 0804..0806: RSA-PSS (rsae) */
        if (hs != 8 || leafkey.type != KEY_RSA) return 0;
        alg = sa == 4 ? HASH_SHA256 : sa == 5 ? HASH_SHA384 : HASH_SHA512; hash_data(alg, data, dn, d);
        return rsa_pss_verify(leafkey.key, leafkey.klen, leafkey.exp, leafkey.elen, alg, d, sig, sl);
    }
    alg = hs == 4 ? HASH_SHA256 : hs == 5 ? HASH_SHA384 : hs == 6 ? HASH_SHA512 : 0;
    if (!alg) return 0; int dl = hash_data(alg, data, dn, d);
    if (sa == 1) { if (S.ver == 13 || leafkey.type != KEY_RSA) return 0; return rsa_verify(leafkey.key, leafkey.klen, leafkey.exp, leafkey.elen, alg, d, sig, sl); }
    if (sa == 3) { if (leafkey.type != KEY_P256 && leafkey.type != KEY_P384) return 0; return ecdsa_verify(leafkey.type == KEY_P256 ? 256 : 384, leafkey.key, leafkey.klen, d, (u32)dl, sig, sl); }
    return 0;
}
/* TLS 1.2 ServerKeyExchange: params (curve + point) then the signature over client_random + server_random + params */
static int ske_signature_ok(const u8 *b, u32 bl) {
    if (bl < 4) return 0;
    u32 pl = 4u + b[3]; if (pl > 4 + 97 || bl < pl + 4) return 0;
    u32 sl = r16(b + pl + 2); if (pl + 4 + sl > bl) return 0;
    static u8 data[64 + 4 + 97]; memcpy(data, S.crand, 32); memcpy(data + 32, S.srand, 32); memcpy(data + 64, b, pl);
    return sig_ok(r16(b + pl), data, 64 + pl, b + pl + 4, sl);
}

static int fill(u32 need, u32 timeout) {          /* make sure S.in holds `need` bytes */
    while (S.in_len < need) {
        int r = tcp_recv(S.in + S.in_len, sizeof S.in - S.in_len, timeout);
        if (r > 0) { S.in_len += (u32)r; continue; }
        err = r == 0 ? "server closed the connection" : tcp_error(); return 0;
    }
    return 1;
}
static void consume(u32 n) { memcpy(S.in, S.in + n, S.in_len - n); S.in_len -= n; }
static void w16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void w24(u8 *p, u32 v) { p[0] = (u8)(v >> 16); p[1] = (u8)(v >> 8); p[2] = (u8)v; }
static u32 r24(const u8 *p) { return (u32)p[0] << 16 | (u32)p[1] << 8 | p[2]; }

/* ---- records ---- */
static void seal(int dir_write, const u8 nonce[12], const u8 *aad, u32 alen, const u8 *in, u32 n, u8 *out, u8 tag[16]) {
    (void)dir_write;
    if (S.aead == 2) chacha_poly_encrypt(S.wck, nonce, aad, alen, in, n, out, tag); else aes_gcm_encrypt(&S.wkey, nonce, aad, alen, in, n, out, tag);
}
static int open_(const u8 nonce[12], const u8 *aad, u32 alen, const u8 *in, u32 n, u8 *out, const u8 *tag) {
    return S.aead == 2 ? chacha_poly_decrypt(S.rck, nonce, aad, alen, in, n, out, tag) : aes_gcm_decrypt(&S.rkey, nonce, aad, alen, in, n, out, tag);
}
static void seq_nonce(u8 nonce[12], const u8 iv[12], u64 seq) { memcpy(nonce, iv, 12); for (int i = 0; i < 8; i++) nonce[4 + i] ^= (u8)(seq >> (56 - 8 * i)); }
static int send_rec(u8 type, const u8 *d, u32 n) {
    static u8 rec[5 + 8 + 16384 + 1 + 16];
    if (!S.wenc) {
        rec[0] = type; rec[1] = 3; rec[2] = S.hello_sent ? 3 : 1; w16(rec + 3, n);   /* 3.1 only on the ClientHello record */
        S.hello_sent = 1; memcpy(rec + 5, d, n);
        return tcp_send(rec, 5 + n) < 0 ? -1 : 0;
    }
    u8 nonce[12], aad[13], tag[16];
    if (S.ver == 13) {                                        /* inner: data || type; outer: application_data */
        static u8 inner[16384 + 1]; memcpy(inner, d, n); inner[n] = type; u32 cl = n + 1 + 16;
        rec[0] = 23; rec[1] = 3; rec[2] = 3; w16(rec + 3, cl);
        seq_nonce(nonce, S.wiv, S.wseq); seal(1, nonce, rec, 5, inner, n + 1, rec + 5, tag); memcpy(rec + 5 + n + 1, tag, 16);
        S.wseq++; return tcp_send(rec, 5 + cl) < 0 ? -1 : 0;
    }
    for (int i = 0; i < 8; i++) aad[i] = (u8)(S.wseq >> (56 - 8 * i));
    aad[8] = type; aad[9] = 3; aad[10] = 3; w16(aad + 11, n);
    rec[0] = type; rec[1] = 3; rec[2] = 3;
    if (S.aead == 2) {                                        /* ChaCha20: the nonce is implicit */
        w16(rec + 3, n + 16); seq_nonce(nonce, S.wiv, S.wseq);
        seal(1, nonce, aad, 13, d, n, rec + 5, tag); memcpy(rec + 5 + n, tag, 16);
        S.wseq++; return tcp_send(rec, 5 + n + 16) < 0 ? -1 : 0;
    }
    memcpy(nonce, S.wiv, 4); memcpy(nonce + 4, aad, 8);      /* AES-GCM: 8 explicit nonce bytes (the sequence number) */
    w16(rec + 3, 8 + n + 16); memcpy(rec + 5, aad, 8);
    seal(1, nonce, aad, 13, d, n, rec + 13, tag); memcpy(rec + 13 + n, tag, 16);
    S.wseq++;
    return tcp_send(rec, 5 + 8 + n + 16) < 0 ? -1 : 0;
}
/* Read one record, decrypting once the keys are active. Returns its (inner) type, or -1. */
static int read_record(u8 *out, u32 *n, u32 timeout) {
    for (;;) {
        if (!fill(5, timeout)) return -1;
        u32 len = r16(S.in + 3); u8 type = S.in[0];
        if (len > 16384 + 2048) { err = "record too long"; return -1; }
        if (!fill(5 + len, timeout)) return -1;
        if (!S.renc || (S.ver == 13 && type == 20)) {          /* plain (1.3: ChangeCipherSpec is ignored) */
            if (S.renc) { consume(5 + len); continue; }
            memcpy(out, S.in + 5, len); *n = len; consume(5 + len); return type;
        }
        u8 nonce[12], aad[13];
        if (S.ver == 13) {
            if (type != 23 || len < 17) { err = "unexpected record"; return -1; }
            seq_nonce(nonce, S.riv, S.rseq);
            if (!open_(nonce, S.in, 5, S.in + 5, len - 16, out, S.in + 5 + len - 16)) { err = "bad record (decryption failed)"; return -1; }
            S.rseq++; u32 m = len - 16; consume(5 + len);
            while (m && !out[m - 1]) m--;                          /* padding */
            if (!m) { err = "empty record"; return -1; }
            *n = m - 1; return out[m - 1];
        }
        for (int i = 0; i < 8; i++) aad[i] = (u8)(S.rseq >> (56 - 8 * i));
        aad[8] = type; aad[9] = 3; aad[10] = 3;
        u32 pl; const u8 *ct;
        if (S.aead == 2) { if (len < 16) { err = "short encrypted record"; return -1; } pl = len - 16; ct = S.in + 5; seq_nonce(nonce, S.riv, S.rseq); }
        else { if (len < 24) { err = "short encrypted record"; return -1; } pl = len - 24; ct = S.in + 13; memcpy(nonce, S.riv, 4); memcpy(nonce + 4, S.in + 5, 8); }
        w16(aad + 11, pl);
        if (!open_(nonce, aad, 13, ct, pl, out, ct + pl)) { err = "bad record (decryption failed)"; return -1; }
        S.rseq++; *n = pl; consume(5 + len);
        return type;
    }
}
static int rec_is_close(u8 d) { return d == 0; }
static const char *alert_name(u8 d) {
    switch (d) { case 0: return "close notify"; case 10: return "unexpected message"; case 20: return "bad record MAC"; case 40: return "handshake failure";
                 case 42: return "bad certificate"; case 47: return "illegal parameter"; case 50: return "decode error"; case 51: return "decrypt error";
                 case 70: return "protocol version"; case 71: return "insufficient security"; case 80: return "internal error"; case 109: return "missing extension";
                 case 112: return "unrecognized name"; case 116: return "certificate required"; }
    return "alert";
}

/* ---- handshake message reader (messages can span records). The caller adds each to the transcript. ---- */
static u8 hsbuf[32 * 1024]; static u32 hs_len, hs_drop;   /* hs_drop: bytes of the last message to discard */
static int next_handshake(u8 *type, u8 **body, u32 *blen, u32 timeout) {
    if (hs_drop) { memcpy(hsbuf, hsbuf + hs_drop, hs_len - hs_drop); hs_len -= hs_drop; hs_drop = 0; }
    for (;;) {
        if (hs_len >= 4) {
            u32 l = r24(hsbuf + 1);
            if (l > sizeof hsbuf - 4) { err = "handshake message too large"; return 0; }
            if (hs_len >= 4 + l) { *type = hsbuf[0]; *body = hsbuf + 4; *blen = l; hs_drop = 4 + l; return 1; }
        }
        static u8 rec[16384 + 2048]; u32 n;
        int t = read_record(rec, &n, timeout);
        if (t < 0) return 0;
        if (t == 21 && S.ver != 13 && n >= 2 && rec[0] == 1 && rec[1] == 112) continue;      /* only a warning: the server didn't expect this name, and goes on */
        if (t == 21) { err = n >= 2 ? alert_name(rec[1]) : "alert"; return 0; }
        if (t == 20 && S.ver != 12) continue;                         /* TLS 1.3 compatibility ChangeCipherSpec */
        if (t != 22) { err = "unexpected record during handshake"; return 0; }
        if (hs_len + n > sizeof hsbuf) { err = "handshake too large"; return 0; }
        memcpy(hsbuf + hs_len, rec, n); hs_len += n;
    }
}
static void hs_add(void) { tr_update(hsbuf, hs_drop); }      /* the message just read, into the transcript */
static int send_hs(const u8 *m, u32 n) { tr_update(m, n); if (send_rec(22, m, n)) { err = tcp_error(); return -1; } return 0; }

/* the certificate chain (a TLS 1.2 style list) */
static int check_certs(const u8 *b, u32 bl, const char *host, int insecure_ok, void (*log)(int, const char *)) {
    RtcTime rt; plat_rtc(&rt);
    u32 now[2] = { (u32)(rt.year * 10000 + rt.month * 100 + rt.day), (u32)(rt.hour * 10000 + rt.min * 100 + rt.sec) };
    int clock_ok = rt.ok && rt.year >= 2025;
    static Cert leaf;
    trusted = x509_check_chain(b, bl, host, clock_ok ? now : 0, &leaf);
    leafkey.type = leaf.key_type;
    if (leaf.key_type != KEY_NONE) { leafkey.klen = leaf.key.n; memcpy(leafkey.key, leaf.key.p, leaf.key.n); leafkey.elen = leaf.exp.n; memcpy(leafkey.exp, leaf.exp.p, leaf.exp.n); }
    err = x509_error();
    if (trusted) { cat_(note, "Verified by "); cat_(note, x509_root()); if (!clock_ok) cat_(note, " (clock not set)"); }
    else { cat_(note, "NOT trusted: "); cat_(note, err); }
    LOG(trusted, put(note));
    if (!trusted && !insecure_ok) { cert_failed = 1; LOG(0, put("Stopped: the site could be an impostor")); return 0; }
    return 1;
}
/* key exchange: our share for `group` (x25519, P-256, P-384) and the shared secret */
static u8 kx_priv[48];
static int kx_share(int group, u8 *pub, u32 *pub_n) {
    plat_random(kx_priv, 48);
    if (group == 0x001D) { x25519_base(pub, kx_priv); *pub_n = 32; return 1; }
    int c = group == 0x0017 ? 256 : group == 0x0018 ? 384 : 0; if (!c) return 0;
    *pub_n = 1 + 2 * (u32)c / 8; return ecdh_public(c, kx_priv, pub);
}
static int kx_secret(int group, const u8 *peer, u32 pn, u8 *pre, u32 *pre_n) {
    if (group == 0x001D) { if (pn != 32) return 0; x25519(pre, kx_priv, peer); *pre_n = 32; u8 z = 0; for (int i = 0; i < 32; i++) z |= pre[i]; return z != 0; }
    int c = group == 0x0017 ? 256 : group == 0x0018 ? 384 : 0; if (!c) return 0;
    *pre_n = (u32)c / 8; return ecdh_shared(c, kx_priv, peer, pn, pre);
}
static void set_keys(int write, const u8 *key, const u8 *iv, u32 ivlen) {
    u8 *v = write ? S.wiv : S.riv; memset(v, 0, 12); memcpy(v, iv, ivlen);
    if (S.aead == 2) memcpy(write ? S.wck : S.rck, key, 32);
    else if (S.keylen == 32) aes256_init(write ? &S.wkey : &S.rkey, key); else aes128_init(write ? &S.wkey : &S.rkey, key);
    if (write) { S.wenc = 1; S.wseq = 0; } else { S.renc = 1; S.rseq = 0; }
}
static void set_13_keys(int write, const u8 *secret) {
    u8 k[32], iv[12]; hkdf_expand_label(S.hl, secret, "key", 0, 0, k, (u32)S.keylen); hkdf_expand_label(S.hl, secret, "iv", 0, 0, iv, 12);
    set_keys(write, k, iv, 12);
}
static const char *suite_name(int s) {
    switch (s) { case 0x1301: return "AES-128-GCM"; case 0x1302: return "AES-256-GCM"; case 0x1303: return "ChaCha20-Poly1305";
                 case 0xC02F: case 0xC02B: return "AES-128-GCM"; case 0xC030: case 0xC02C: return "AES-256-GCM"; case 0xCCA8: case 0xCCA9: return "ChaCha20-Poly1305"; }
    return "?";
}

static int connect_v(const char *host, const u8 ip[4], u16 port, int insecure_ok, int allow13, void (*log)(int, const char *)) {
    memset(&S, 0, sizeof S); hs_len = 0; hs_drop = 0; err = ""; trusted = 0; cert_failed = 0; note[0] = 0; leafkey.type = KEY_NONE;
    if (!tcp_connect(ip, port, 8000)) { err = tcp_error(); LOG(0, put("Connect failed: "); put(err)); return -1; }
    sha256_init(&S.h256); sha512_init(&S.h384, 1); S.hl = 32;
    plat_random(S.crand, 32);
    static u8 sid[32]; plat_random(sid, 32);
    static u8 x_pub[97]; u32 x_n = 0; int group = 0x001D;
    if (!kx_share(group, x_pub, &x_n)) { err = "key generation failed"; tcp_close(); return 0; }
    static u8 cookie[512]; u32 cookie_n = 0; int retried = 0;

hello:;
    /* ---- ClientHello ---- */
    static u8 ch[1400]; u32 k = 4;
    ch[k++] = 3; ch[k++] = 3;
    memcpy(ch + k, S.crand, 32); k += 32;
    if (allow13) { ch[k++] = 32; memcpy(ch + k, sid, 32); k += 32; } else ch[k++] = 0;   /* a session id keeps middleboxes calm (1.3) */
    static const u8 suites13[] = { 0x13, 0x01, 0x13, 0x02, 0x13, 0x03 };
    static const u8 suites12[] = { 0xC0, 0x2F, 0xC0, 0x2B, 0xC0, 0x30, 0xC0, 0x2C, 0xCC, 0xA8, 0xCC, 0xA9 };
    u32 sn = (allow13 ? sizeof suites13 : 0) + sizeof suites12; w16(ch + k, sn); k += 2;
    if (allow13) { memcpy(ch + k, suites13, sizeof suites13); k += sizeof suites13; }
    memcpy(ch + k, suites12, sizeof suites12); k += sizeof suites12;
    ch[k++] = 1; ch[k++] = 0;                                         /* null compression */
    u32 ext = k; k += 2;
    int hl = strlen_(host);
    w16(ch + k, 0x0000); w16(ch + k + 2, (u32)hl + 5); w16(ch + k + 4, (u32)hl + 3); ch[k + 6] = 0; w16(ch + k + 7, (u32)hl);   /* server_name */
    memcpy(ch + k + 9, host, (u32)hl); k += 9 + (u32)hl;
    static const u8 fixed_ext[] = {
        0x00, 0x0A, 0x00, 0x08, 0x00, 0x06, 0x00, 0x1D, 0x00, 0x17, 0x00, 0x18,         /* groups: x25519, P-256, P-384 */
        0x00, 0x0B, 0x00, 0x02, 0x01, 0x00,                                             /* ec_point_formats: uncompressed */
        0x00, 0x0D, 0x00, 0x14, 0x00, 0x12, 0x04, 0x03, 0x08, 0x04, 0x04, 0x01, 0x05, 0x03, 0x08, 0x05, 0x05, 0x01, 0x08, 0x06, 0x06, 0x01, 0x06, 0x03,  /* signature_algorithms */
        0xFF, 0x01, 0x00, 0x01, 0x00 };                                                 /* renegotiation_info (empty) */
    memcpy(ch + k, fixed_ext, sizeof fixed_ext); k += sizeof fixed_ext;
    if (allow13) {
        static const u8 sv[] = { 0x00, 0x2B, 0x00, 0x05, 0x04, 0x03, 0x04, 0x03, 0x03 };   /* supported_versions: 1.3, 1.2 */
        memcpy(ch + k, sv, sizeof sv); k += sizeof sv;
        w16(ch + k, 0x0033); w16(ch + k + 2, x_n + 6); w16(ch + k + 4, x_n + 4); w16(ch + k + 6, (u32)group); w16(ch + k + 8, x_n);   /* key_share */
        memcpy(ch + k + 10, x_pub, x_n); k += 10 + x_n;
        if (cookie_n) { w16(ch + k, 0x002C); w16(ch + k + 2, cookie_n); memcpy(ch + k + 4, cookie, cookie_n); k += 4 + cookie_n; }
    }
    w16(ch + ext, k - ext - 2);
    ch[0] = 1; w24(ch + 1, k - 4);
    if (send_hs(ch, k)) return 0;

    /* ---- ServerHello ---- */
    u8 type, *b; u32 bl; int suite = 0;
    if (!next_handshake(&type, &b, &bl, 10000)) { LOG(0, put("TLS handshake failed: "); put(err)); tcp_close(); return 0; }
    if (type != 2 || bl < 38) { err = "expected ServerHello"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
    memcpy(S.srand, b + 2, 32);
    u32 sl = b[34]; if (35 + sl + 3 > bl) { err = "bad ServerHello"; tcp_close(); return 0; }
    suite = (int)r16(b + 35 + sl);
    int sv13 = 0, sgroup = 0; const u8 *skey = 0; u32 skey_n = 0; const u8 *ck = 0; u32 ck_n = 0;
    { u32 e = 35 + sl + 3;                                            /* extensions */
      if (e + 2 <= bl) { u32 end = e + 2 + r16(b + e); if (end > bl) end = bl; e += 2;
        while (e + 4 <= end) { u32 et = r16(b + e), el = r16(b + e + 2); const u8 *ed = b + e + 4; if (e + 4 + el > end) break;
            if (et == 0x002B && el == 2 && r16(ed) == 0x0304) sv13 = 1;
            if (et == 0x0033 && el >= 2) { sgroup = (int)r16(ed); if (el >= 4) { skey_n = r16(ed + 2); skey = ed + 4; if (4 + skey_n > el) skey_n = 0; } }
            if (et == 0x002C && el >= 2) { ck_n = r16(ed); ck = ed + 2; if (2 + ck_n > el) ck_n = 0; }
            e += 4 + el; } } }
    static const u8 hrr_magic[32] = { 0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11, 0xBE, 0x1D, 0x8C, 0x02, 0x1E, 0x65, 0xB8, 0x91,
                                      0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB, 0x8C, 0x5E, 0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C };
    if (sv13 && !mem_cmp(S.srand, hrr_magic, 32)) {                    /* HelloRetryRequest: another group (or a cookie) */
        if (retried || !allow13) { err = "server asked to start again twice"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
        retried = 1;
        S.hl = suite == 0x1302 ? 48 : 32;
        u8 h1[48]; tr_hash(h1);                                       /* transcript = message_hash(ClientHello1) || HRR */
        sha256_init(&S.h256); sha512_init(&S.h384, 1);
        { u8 mh[4] = { 254, 0, 0, (u8)S.hl }; sha256_update(&S.h256, mh, 4); sha512_update(&S.h384, mh, 4);
          if (S.hl == 48) sha512_update(&S.h384, h1, 48); else sha256_update(&S.h256, h1, 32); }
        hs_add();
        if (sgroup && sgroup != group) { group = sgroup; if (!kx_share(group, x_pub, &x_n)) { err = "server wants a key exchange Halcyon doesn't know"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; } }
        cookie_n = 0; if (ck && ck_n <= sizeof cookie) { memcpy(cookie, ck, ck_n); cookie_n = ck_n; }
        LOG(1, put("TLS 1.3: the server asked again, for key exchange "); puth((u32)group, 4));
        goto hello;
    }
    hs_add();

    if (sv13) {
        /* =================== TLS 1.3 =================== */
        S.ver = 13;
        if (suite != 0x1301 && suite != 0x1302 && suite != 0x1303) { err = "no common cipher suite"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
        S.hl = suite == 0x1302 ? 48 : 32; S.aead = suite == 0x1303 ? 2 : 1; S.keylen = suite == 0x1301 ? 16 : 32;
        if (sgroup != group || !skey) { err = "server's key share doesn't match"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
        static u8 pre[48]; u32 pre_n = 0; u32 t0 = plat_ms();
        if (!kx_secret(group, skey, skey_n, pre, &pre_n)) { err = "the server's key share is bad"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
        if (group != 0x001D) LOG(1, put("Key exchange P-"); putn(group == 0x0017 ? 256 : 384); put(" in "); putn(plat_ms() - t0); put(" ms"));
        u8 zero[48] = { 0 }, early[48], empty_h[48], der[48], hsec[48], th[48], c_hs[48], s_hs[48];
        int H = S.hl;
        hkdf_extract(H, 0, 0, zero, (u32)H, early);
        hash_of(H, (const u8 *)"", 0, empty_h);
        hkdf_expand_label(H, early, "derived", empty_h, (u32)H, der, (u32)H);
        hkdf_extract(H, der, (u32)H, pre, pre_n, hsec);
        tr_hash(th);
        hkdf_expand_label(H, hsec, "c hs traffic", th, (u32)H, c_hs, (u32)H);
        hkdf_expand_label(H, hsec, "s hs traffic", th, (u32)H, s_hs, (u32)H);
        set_13_keys(0, s_hs);
        memset(pre, 0, sizeof pre); memset(kx_priv, 0, sizeof kx_priv);
        int have_cert = 0, cert_req = 0, have_cv = 0; u32 cert_bytes = 0; static u8 req_ctx[256]; u32 req_ctx_n = 0;
        for (;;) {
            if (!next_handshake(&type, &b, &bl, 10000)) { LOG(0, put("TLS handshake failed: "); put(err)); tcp_close(); return 0; }
            if (type == 8) { hs_add(); continue; }                     /* EncryptedExtensions */
            if (type == 13) {                                            /* CertificateRequest: we have none */
                hs_add(); cert_req = 1; req_ctx_n = bl ? b[0] : 0; if (req_ctx_n + 1 > bl || req_ctx_n > sizeof req_ctx) req_ctx_n = 0; memcpy(req_ctx, b + 1, req_ctx_n);
                LOG(1, put("TLS: the server asks for a client certificate: answering with none")); continue;
            }
            if (type == 11) {                                            /* Certificate: context, then entries with extensions */
                if (bl < 4) { err = "bad Certificate"; tcp_close(); return 0; }
                u32 c = 1 + b[0]; u32 end = c + 3 + r24(b + c); if (end > bl) { err = "bad Certificate"; tcp_close(); return 0; }
                static u8 list[32 * 1024]; u32 ln = 3; c += 3;
                while (c + 3 <= end) {
                    u32 cl = r24(b + c); if (c + 3 + cl + 2 > end || ln + 3 + cl > sizeof list) break;
                    memcpy(list + ln, b + c, 3 + cl); ln += 3 + cl; c += 3 + cl;
                    c += 2 + r16(b + c);                                 /* the entry's extensions */
                }
                w24(list, ln - 3); cert_bytes = bl; have_cert = 1;
                if (!check_certs(list, ln, host, insecure_ok, log)) { tcp_close(); return 0; }
                hs_add(); continue;
            }
            if (type == 15) {                                            /* CertificateVerify */
                if (!have_cert || bl < 4) { err = "CertificateVerify out of place"; tcp_close(); return 0; }
                static u8 content[64 + 34 + 48]; memset(content, 0x20, 64); memcpy(content + 64, "TLS 1.3, server CertificateVerify", 34);
                tr_hash(content + 98);
                u32 scheme = r16(b), sl2 = r16(b + 2);
                if (4 + sl2 > bl) { err = "bad CertificateVerify"; tcp_close(); return 0; }
                if (leafkey.type != KEY_NONE || !insecure_ok)
                    if (!sig_ok(scheme, content, 98 + (u32)H, b + 4, sl2)) { trusted = 0; cert_failed = 1; err = "the server's signature is wrong"; LOG(0, put("TLS: "); put(err); put(" ("); puth(scheme, 4); put(")")); tcp_close(); return 0; }
                hs_add(); have_cv = 1; continue;
            }
            if (type == 20) {                                            /* server Finished */
                if (!have_cv && !(insecure_ok && have_cert)) { err = "server didn't prove its certificate"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
                u8 fk[48], want[48]; hkdf_expand_label(H, s_hs, "finished", 0, 0, fk, (u32)H); tr_hash(th);
                { const u8 *p[1] = { th }; u32 l[1] = { (u32)H }; hmac_v(H, fk, (u32)H, p, l, 1, want); }
                if (bl != (u32)H || mem_cmp(want, b, H)) { err = "server Finished did not match"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
                hs_add(); break;
            }
            err = "unexpected handshake message"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0;
        }
        (void)cert_bytes;
        u8 der2[48], msec[48], c_ap[48], s_ap[48];
        hkdf_expand_label(H, hsec, "derived", empty_h, (u32)H, der2, (u32)H);
        hkdf_extract(H, der2, (u32)H, zero, (u32)H, msec);
        tr_hash(th);
        hkdf_expand_label(H, msec, "c ap traffic", th, (u32)H, c_ap, (u32)H);
        hkdf_expand_label(H, msec, "s ap traffic", th, (u32)H, s_ap, (u32)H);
        { u8 ccs = 1; S.wenc = 0; if (send_rec(20, &ccs, 1)) { err = tcp_error(); return 0; } }   /* compatibility ChangeCipherSpec */
        set_13_keys(1, c_hs);
        if (cert_req) { static u8 none[4 + 1 + 255 + 3]; none[0] = 11; w24(none + 1, 1 + req_ctx_n + 3); none[4] = (u8)req_ctx_n; memcpy(none + 5, req_ctx, req_ctx_n); w24(none + 5 + req_ctx_n, 0);
                        if (send_hs(none, 4 + 1 + req_ctx_n + 3)) return 0; }
        { u8 fk[48], fin[4 + 48]; hkdf_expand_label(H, c_hs, "finished", 0, 0, fk, (u32)H); tr_hash(th);
          fin[0] = 20; w24(fin + 1, (u32)H); { const u8 *p[1] = { th }; u32 l[1] = { (u32)H }; hmac_v(H, fk, (u32)H, p, l, 1, fin + 4); }
          if (send_hs(fin, 4 + (u32)H)) return 0; }
        set_13_keys(1, c_ap); set_13_keys(0, s_ap);
        memset(hsec, 0, sizeof hsec); memset(msec, 0, sizeof msec);
        S.up = 1;
        LOG(1, put("TLS 1.3, "); put(suite_name(suite)); put(group == 0x001D ? ", X25519" : group == 0x0017 ? ", P-256" : ", P-384"));
        LOG(trusted, put(trusted ? "Encrypted and verified" : "Encrypted, but NOT verified"));
        return 1;
    }

    /* =================== TLS 1.2 =================== */
    S.ver = 12;
    if (b[0] != 3 || b[1] != 3) { err = "server does not speak TLS 1.2"; LOG(0, put(err)); tcp_close(); return 0; }
    if (allow13 && !mem_cmp(S.srand + 24, "DOWNGRD\001", 8)) { err = "downgrade to TLS 1.2 detected"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
    int rsa_suite;
    switch (suite) { case 0xC02F: case 0xC030: case 0xCCA8: rsa_suite = 1; break; case 0xC02B: case 0xC02C: case 0xCCA9: rsa_suite = 0; break;
                     default: err = "no common cipher suite"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
    S.hl = suite == 0xC030 || suite == 0xC02C ? 48 : 32; S.aead = suite == 0xCCA8 || suite == 0xCCA9 ? 2 : 1; S.keylen = S.hl == 48 || S.aead == 2 ? 32 : 16;
    static u8 spub[97]; u32 spub_n = 0; int have_ske = 0, have_cert = 0, cert_req = 0; u32 cert_bytes = 0;
    for (;;) {
        if (!next_handshake(&type, &b, &bl, 10000)) { LOG(0, put("TLS handshake failed: "); put(err)); tcp_close(); return 0; }
        hs_add();
        if (type == 11) {                                             /* Certificate */
            cert_bytes = bl; have_cert = 1;
            if (!check_certs(b, bl, host, insecure_ok, log)) { tcp_close(); return 0; }
            if (leafkey.type != KEY_NONE && rsa_suite != (leafkey.type == KEY_RSA)) { trusted = 0; err = "key type does not match cipher suite"; if (!insecure_ok) { cert_failed = 1; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; } }
        } else if (type == 12) {                                      /* ServerKeyExchange */
            sgroup = bl >= 4 && b[0] == 3 ? (int)r16(b + 1) : 0; spub_n = bl >= 4 ? b[3] : 0;
            u32 want = sgroup == 0x001D ? 32 : sgroup == 0x0017 ? 65 : sgroup == 0x0018 ? 97 : 0;
            if (!want || spub_n != want || bl < 4 + want) { err = "server picked a key exchange Halcyon doesn't know"; LOG(0, put("TLS: "); put(err); put(" ("); puth((u32)sgroup, 4); put(")")); tcp_close(); return 0; }
            memcpy(spub, b + 4, want); have_ske = 1;
            if (!have_cert) { err = "no certificate from server"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
            if (leafkey.type != KEY_NONE || !insecure_ok) {
                if (!ske_signature_ok(b, bl)) { trusted = 0; cert_failed = 1; err = "key exchange signature is wrong"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
            }
        } else if (type == 13) {                                      /* CertificateRequest: we have none (answered below) */
            cert_req = 1; LOG(1, put("TLS: the server asks for a client certificate (optional): answering with none"));
        } else if (type == 14) break;                                 /* ServerHelloDone */
    }
    if (!have_ske) { err = "no key exchange from server"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
    LOG(1, put("TLS 1.2, suite "); puth((u32)suite, 4); put(rsa_suite ? " (RSA, " : " (ECDSA, "); put(suite_name(suite)); put("), cert "); putn(cert_bytes); put(" B"));

    /* ---- key exchange ---- */
    static u8 pub[97], pre[48]; u32 pub_n = 0, pre_n = 0;
    { u32 t0 = plat_ms();
      if (!kx_share(sgroup, pub, &pub_n) || !kx_secret(sgroup, spub, spub_n, pre, &pre_n)) { err = "the server's key exchange point is bad"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
      if (sgroup != 0x001D) LOG(1, put("Key exchange P-"); putn(sgroup == 0x0017 ? 256 : 384); put(" in "); putn(plat_ms() - t0); put(" ms")); }
    u8 seed[64]; memcpy(seed, S.crand, 32); memcpy(seed + 32, S.srand, 32);
    tls_prf(S.hl, pre, pre_n, "master secret", seed, 64, S.master, 48);
    u32 ivl = S.aead == 2 ? 12 : 4, kbl = 2 * (u32)S.keylen + 2 * ivl;
    static u8 kb[88]; memcpy(seed, S.srand, 32); memcpy(seed + 32, S.crand, 32);
    tls_prf(S.hl, S.master, 48, "key expansion", seed, 64, kb, kbl);
    memset(kx_priv, 0, sizeof kx_priv); memset(pre, 0, sizeof pre);

    if (cert_req) {                                                  /* RFC 5246 7.4.6: an empty Certificate, and no CertificateVerify */
        static const u8 none[7] = { 11, 0, 0, 3, 0, 0, 0 };
        if (send_hs(none, sizeof none)) return 0;
    }
    u8 cke[5 + 97]; cke[0] = 16; w24(cke + 1, 1 + pub_n); cke[4] = (u8)pub_n; memcpy(cke + 5, pub, pub_n);
    if (send_hs(cke, 5 + pub_n)) return 0;
    u8 one = 1; if (send_rec(20, &one, 1)) { err = tcp_error(); return 0; }
    set_keys(1, kb, kb + 2 * S.keylen, ivl);

    u8 hh[48]; tr_hash(hh);
    u8 fin[16]; fin[0] = 20; w24(fin + 1, 12);
    tls_prf(S.hl, S.master, 48, "client finished", hh, (u32)S.hl, fin + 4, 12);
    S.up = 1;
    if (send_hs(fin, 16)) return 0;

    /* ---- server ChangeCipherSpec + Finished ---- */
    static u8 rec[16384 + 2048]; u32 n;
    int t = read_record(rec, &n, 10000);
    if (t == 21) { err = n >= 2 ? alert_name(rec[1]) : "alert"; LOG(0, put("TLS: server said "); put(err)); tcp_close(); return 0; }
    if (t != 20) { if (t >= 0) err = "expected ChangeCipherSpec"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
    set_keys(0, kb + S.keylen, kb + 2 * S.keylen + ivl, ivl);
    memset(kb, 0, sizeof kb);
    t = read_record(rec, &n, 10000);
    if (t != 22 || n != 16 || rec[0] != 20) { if (t >= 0) err = "bad server Finished"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
    tr_hash(hh);
    u8 want[12]; tls_prf(S.hl, S.master, 48, "server finished", hh, (u32)S.hl, want, 12);
    u8 d = 0; for (int i = 0; i < 12; i++) d |= want[i] ^ rec[4 + i];
    if (d) { err = "server Finished did not match"; LOG(0, put("TLS: "); put(err)); tcp_close(); return 0; }
    LOG(trusted, put(trusted ? "Encrypted and verified" : "Encrypted, but NOT verified"));
    return 1;
}
/* hosts that only work over TLS 1.2 (they gave no reply over 1.3): remembered until Halcyon restarts */
static char only12[8][64]; static int n12;
static int is12(const char *h) { for (int i = 0; i < n12 && i < 8; i++) if (!mem_cmp(only12[i], h, strlen_(h) + 1)) return 1; return 0; }
void tls_prefer12(const char *host) { if (is12(host)) return; int k = 0, i = n12 % 8; for (; host[k] && k < 63; k++) only12[i][k] = host[k]; only12[i][k] = 0; n12++; }
int tls_version(void) { return S.ver; }
/* TLS 1.3 first; if that handshake fails for any reason but the certificate, TLS 1.2 */
int tls_connect(const char *host, const u8 ip[4], u16 port, int insecure_ok, void (*log)(int, const char *)) {
    if (is12(host)) return connect_v(host, ip, port, insecure_ok, 0, log) == 1;
    int r = connect_v(host, ip, port, insecure_ok, 1, log);
    if (r == 1) return 1;
    if (r < 0 || cert_failed) return 0;
    LOG(1, put("Trying again with TLS 1.2"));
    return connect_v(host, ip, port, insecure_ok, 0, log) == 1;
}

int tls_send(const u8 *d, u32 n) {
    u32 done = 0;
    while (done < n) { u32 k = n - done > 16384 ? 16384 : n - done; if (send_rec(23, d + done, k)) { err = tcp_error(); return -1; } done += k; }
    return (int)n;
}
int tls_recv(u8 *buf, u32 max, u32 timeout) {
    while (S.app_off >= S.app_len) {
        if (S.closed) return 0;
        u32 n; int t = read_record(S.app, &n, timeout);
        if (t < 0) { if (!mem_cmp(err, "server closed", 13)) return 0; return -1; }
        if (t == 21) { if (n >= 2 && rec_is_close(S.app[1])) { S.closed = 1; return 0; } err = n >= 2 ? alert_name(S.app[1]) : "alert"; return -1; }
        if (t != 23) continue;                                       /* e.g. post-handshake messages */
        S.app_off = 0; S.app_len = n;
    }
    u32 k = S.app_len - S.app_off; if (k > max) k = max;
    memcpy(buf, S.app + S.app_off, k); S.app_off += k;
    return (int)k;
}
/* like tls_recv, but never waits long: -2 when no whole record has come yet (what came is kept) */
int tls_recv_some(u8 *buf, u32 max, u32 budget_ms) {
    while (S.app_off >= S.app_len) {
        if (S.closed) return 0;
        u32 n; int t = read_record(S.app, &n, budget_ms ? budget_ms : 1);
        if (t < 0) { if (!mem_cmp(err, "server closed", 13)) return 0; if (!mem_cmp(err, "receive timed out", 17)) return -2; return -1; }
        if (t == 21) { if (n >= 2 && rec_is_close(S.app[1])) { S.closed = 1; return 0; } err = n >= 2 ? alert_name(S.app[1]) : "alert"; return -1; }
        if (t != 23) continue;
        S.app_off = 0; S.app_len = n;
    }
    u32 k = S.app_len - S.app_off; if (k > max) k = max;
    memcpy(buf, S.app + S.app_off, k); S.app_off += k;
    return (int)k;
}
void tls_close(void) {
    if (S.up && !S.closed) { u8 a[2] = { 1, 0 }; send_rec(21, a, 2); }       /* close_notify */
    S.up = 0; tcp_close();
}
