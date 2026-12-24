/* Halcyon X.509 certificate checks: a small DER reader, certificate parsing, hostname matching
 * and chain building up to a root in the built-in store (roots.c, from Mozilla's CA list). */
#include "x509.h"
#include "pk.h"
#include "crypto.h"

static const char *xerr = ""; static const char *xroot = "";
static char xmsg[64];
const char *x509_error(void) { return xerr; }
const char *x509_root(void) { return xroot; }

/* ---- DER ---- */
static int tlv(const u8 **p, const u8 *end, u8 tag, Der *v, Der *whole) {
    const u8 *s = *p;
    if (end - s < 2 || s[0] != tag) return 0;
    u32 l = s[1], h = 2;
    if (l & 0x80) {
        u32 k = l & 0x7F; if (k < 1 || k > 3 || (u32)(end - s) < 2 + k) return 0;
        l = 0; for (u32 i = 0; i < k; i++) l = (l << 8) | s[2 + i]; h = 2 + k;
    }
    if ((u32)(end - s) - h < l) return 0;
    if (v) { v->p = s + h; v->n = l; }
    if (whole) { whole->p = s; whole->n = h + l; }
    *p = s + h + l; return 1;
}
static int peek(const u8 *p, const u8 *end, u8 tag) { return p < end && *p == tag; }
static int oid_is(Der o, const u8 *want, u32 n) { return o.n == n && !mem_cmp(o.p, want, (int)n); }

static const u8 OID_RSA[] = {0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x01};
static const u8 OID_RSA_SHA[] = {0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01};          /* + 0B/0C/0D */
static const u8 OID_ECDSA_SHA[] = {0x2A,0x86,0x48,0xCE,0x3D,0x04,0x03};             /* + 02/03/04 */
static const u8 OID_EC[] = {0x2A,0x86,0x48,0xCE,0x3D,0x02,0x01};
static const u8 OID_P256[] = {0x2A,0x86,0x48,0xCE,0x3D,0x03,0x01,0x07};
static const u8 OID_P384[] = {0x2B,0x81,0x04,0x00,0x22};
static const u8 OID_SAN[] = {0x55,0x1D,0x11}, OID_BC[] = {0x55,0x1D,0x13}, OID_CN[] = {0x55,0x04,0x03};

static int parse_time(const u8 **p, const u8 *end, u32 *t) {
    Der v; int y;
    if (peek(*p, end, 0x17)) { if (!tlv(p, end, 0x17, &v, 0) || v.n < 12) return 0; y = 0; }
    else if (peek(*p, end, 0x18)) { if (!tlv(p, end, 0x18, &v, 0) || v.n < 14) return 0; y = 2; }
    else return 0;
    u32 d[7]; int nd = y ? 7 : 6;
    for (int i = 0; i < nd; i++) {
        u8 a = v.p[2 * i], b = v.p[2 * i + 1]; if (a < '0' || a > '9' || b < '0' || b > '9') return 0;
        d[i] = (u32)(a - '0') * 10 + (b - '0');
    }
    u32 year = y ? d[0] * 100 + d[1] : (d[0] < 50 ? 2000 + d[0] : 1900 + d[0]);
    const u32 *r = d + (y ? 2 : 1);
    t[0] = year * 10000 + r[0] * 100 + r[1]; t[1] = r[2] * 10000 + r[3] * 100 + r[4];
    return 1;
}

static int parse_sigalg(Der a, int *key, int *hash) {
    const u8 *p = a.p, *e = a.p + a.n; Der o;
    *key = 0; *hash = 0;
    if (!tlv(&p, e, 0x06, &o, 0)) return 0;
    if (o.n == 9 && !mem_cmp(o.p, OID_RSA_SHA, 8)) {
        *key = KEY_RSA; u8 x = o.p[8];
        *hash = x == 0x0B ? HASH_SHA256 : x == 0x0C ? HASH_SHA384 : x == 0x0D ? HASH_SHA512 : 0;   /* SHA-1, PSS: unsupported */
    } else if (o.n == 8 && !mem_cmp(o.p, OID_ECDSA_SHA, 7)) {
        *key = KEY_P256; u8 x = o.p[7];
        *hash = x == 2 ? HASH_SHA256 : x == 3 ? HASH_SHA384 : x == 4 ? HASH_SHA512 : 0;
    }
    return 1;
}

static void strip(Der *d) { while (d->n > 1 && d->p[0] == 0) { d->p++; d->n--; } }

int x509_parse(const u8 *der, u32 n, Cert *c) {
    memset(c, 0, sizeof *c);
    const u8 *p = der, *e = der + n; Der cert, tbsv, v, a;
    if (!tlv(&p, e, 0x30, &cert, &c->whole)) return 0;
    p = cert.p; e = cert.p + cert.n;
    if (!tlv(&p, e, 0x30, &tbsv, &c->tbs)) return 0;
    if (!tlv(&p, e, 0x30, &a, 0) || !parse_sigalg(a, &c->sig_key, &c->sig_hash)) return 0;
    if (!tlv(&p, e, 0x03, &v, 0) || v.n < 2 || v.p[0] != 0) return 0;
    c->sig.p = v.p + 1; c->sig.n = v.n - 1;
    /* TBSCertificate */
    p = tbsv.p; e = tbsv.p + tbsv.n;
    if (peek(p, e, 0xA0) && !tlv(&p, e, 0xA0, 0, 0)) return 0;          /* version */
    if (!tlv(&p, e, 0x02, 0, 0) || !tlv(&p, e, 0x30, 0, 0)) return 0;     /* serial, inner signature algorithm */
    if (!tlv(&p, e, 0x30, 0, &c->issuer)) return 0;
    if (!tlv(&p, e, 0x30, &v, 0)) return 0;
    { const u8 *q = v.p, *qe = v.p + v.n; if (!parse_time(&q, qe, c->not_before) || !parse_time(&q, qe, c->not_after)) return 0; }
    if (!tlv(&p, e, 0x30, 0, &c->subject)) return 0;
    Der spki, alg, bits, o;
    if (!tlv(&p, e, 0x30, &spki, 0)) return 0;
    { const u8 *q = spki.p, *qe = spki.p + spki.n;
      if (!tlv(&q, qe, 0x30, &alg, 0) || !tlv(&q, qe, 0x03, &bits, 0) || bits.n < 2 || bits.p[0] != 0) return 0;
      const u8 *r = alg.p, *re = alg.p + alg.n;
      if (!tlv(&r, re, 0x06, &o, 0)) return 0;
      if (oid_is(o, OID_RSA, sizeof OID_RSA)) {
          const u8 *k = bits.p + 1, *ke = bits.p + bits.n; Der seq;
          if (!tlv(&k, ke, 0x30, &seq, 0)) return 0;
          k = seq.p; ke = seq.p + seq.n;
          if (!tlv(&k, ke, 0x02, &c->key, 0) || !tlv(&k, ke, 0x02, &c->exp, 0)) return 0;
          strip(&c->key); strip(&c->exp);
          if (c->key.n > 512 || c->key.n < 128 || c->exp.n > 8) c->key_type = KEY_NONE; else c->key_type = KEY_RSA;
      } else if (oid_is(o, OID_EC, sizeof OID_EC)) {
          Der cv; if (!tlv(&r, re, 0x06, &cv, 0)) return 0;
          c->key.p = bits.p + 1; c->key.n = bits.n - 1;
          if (oid_is(cv, OID_P256, sizeof OID_P256) && c->key.n == 65) c->key_type = KEY_P256;
          else if (oid_is(cv, OID_P384, sizeof OID_P384) && c->key.n == 97) c->key_type = KEY_P384;
      } }
    while (p < e && (*p == 0x81 || *p == 0x82)) if (!tlv(&p, e, *p, 0, 0)) return 0;   /* unique IDs */
    if (peek(p, e, 0xA3)) {                                                             /* extensions */
        Der x, list; if (!tlv(&p, e, 0xA3, &x, 0)) return 0;
        const u8 *q = x.p, *qe = x.p + x.n;
        if (!tlv(&q, qe, 0x30, &list, 0)) return 0;
        q = list.p; qe = list.p + list.n;
        while (q < qe) {
            Der ext, id, val; if (!tlv(&q, qe, 0x30, &ext, 0)) return 0;
            const u8 *r2 = ext.p, *re2 = ext.p + ext.n;
            if (!tlv(&r2, re2, 0x06, &id, 0)) return 0;
            if (peek(r2, re2, 0x01) && !tlv(&r2, re2, 0x01, 0, 0)) return 0;          /* critical */
            if (!tlv(&r2, re2, 0x04, &val, 0)) return 0;
            const u8 *s = val.p, *se = val.p + val.n; Der in;
            if (oid_is(id, OID_SAN, 3)) { if (!tlv(&s, se, 0x30, &in, 0)) return 0; c->san = in; }
            else if (oid_is(id, OID_BC, 3)) {
                if (!tlv(&s, se, 0x30, &in, 0)) return 0;
                if (in.n >= 3 && in.p[0] == 0x01 && in.p[1] == 1 && in.p[2]) c->is_ca = 1;
            }
        }
    }
    return 1;
}

/* ---- hostnames ---- */
static u8 lower(u8 ch) { return ch >= 'A' && ch <= 'Z' ? ch + 32 : ch; }
static int eq_ci(const u8 *a, u32 an, const char *b, u32 bn) {
    if (an != bn) return 0;
    for (u32 i = 0; i < an; i++) if (lower(a[i]) != lower((u8)b[i])) return 0;
    return 1;
}
static int host_ip(const char *h, u8 ip[4]) {
    int part = 0; u32 v = 0, digits = 0;
    for (;; h++) {
        if (*h >= '0' && *h <= '9') { v = v * 10 + (u32)(*h - '0'); if (v > 255 || ++digits > 3) return 0; }
        else if ((*h == '.' || !*h) && digits && part < 4) { ip[part++] = (u8)v; v = 0; digits = 0; if (!*h) return part == 4; }
        else return 0;
    }
}
int x509_host_ok(const Cert *c, const char *host) {
    u32 hl = (u32)strlen_(host); if (hl && host[hl - 1] == '.') hl--;
    u8 ip[4]; int is_ip = host_ip(host, ip);
    const u8 *p = c->san.p, *e = c->san.p + c->san.n;
    while (p < e) {
        u8 tag = *p; Der v; if (!tlv(&p, e, tag, &v, 0)) return 0;
        if (is_ip) { if (tag == 0x87 && v.n == 4 && !mem_cmp(v.p, ip, 4)) return 1; continue; }
        if (tag != 0x82 || !v.n) continue;
        if (eq_ci(v.p, v.n, host, hl)) return 1;
        if (v.n > 2 && v.p[0] == '*' && v.p[1] == '.') {                     /* "*.example.com": exactly one label */
            u32 dot = 0; while (dot < hl && host[dot] != '.') dot++;
            if (dot > 0 && dot < hl && eq_ci(v.p + 1, v.n - 1, host + dot, hl - dot)) return 1;
        }
    }
    return 0;
}

static void name_cn(Der name, char *out, int max) {                       /* common name, for messages */
    out[0] = 0;
    const u8 *p = name.p, *e = name.p + name.n; Der seq;
    if (!tlv(&p, e, 0x30, &seq, 0)) return;
    p = seq.p; e = seq.p + seq.n;
    while (p < e) {
        Der set, atv, o, v; if (!tlv(&p, e, 0x31, &set, 0)) return;
        const u8 *q = set.p, *qe = set.p + set.n;
        if (!tlv(&q, qe, 0x30, &atv, 0)) return;
        q = atv.p; qe = atv.p + atv.n;
        if (!tlv(&q, qe, 0x06, &o, 0) || q >= qe) return;
        if (!oid_is(o, OID_CN, 3) || !tlv(&q, qe, *q, &v, 0)) continue;
        int k = 0; for (u32 i = 0; i < v.n && k < max - 1; i++) out[k++] = v.p[i] >= 32 && v.p[i] < 127 ? (char)v.p[i] : '?';
        out[k] = 0; return;
    }
}

/* ---- signatures and chains ---- */
static int sig_ok(const Cert *c, int ktype, const u8 *key, u32 klen, const u8 *exp, u32 elen) {
    if (!c->sig_hash || ktype == KEY_NONE) return 0;
    if ((c->sig_key == KEY_RSA) != (ktype == KEY_RSA)) return 0;
    u8 d[64]; int dl = hash_data(c->sig_hash, c->tbs.p, c->tbs.n, d);
    if (ktype == KEY_RSA) return rsa_verify(key, klen, exp, elen, c->sig_hash, d, c->sig.p, c->sig.n);
    return ecdsa_verify(ktype == KEY_P256 ? 256 : 384, key, klen, d, (u32)dl, c->sig.p, c->sig.n);
}

#define MAX_EXTRA 4
static RootCA extra[MAX_EXTRA]; static int nextra;
int x509_trust_der(const u8 *der, u32 n) {
    Cert c; if (nextra >= MAX_EXTRA || !x509_parse(der, n, &c) || c.key_type == KEY_NONE) return 0;
    RootCA *r = &extra[nextra++]; u8 h[32];
    hash_data(HASH_SHA256, c.subject.p, c.subject.n, h); memcpy(r->hash, h, 16);
    r->type = (u8)c.key_type; r->key = c.key.p; r->klen = (u16)c.key.n; r->exp = c.exp.p; r->elen = (u8)c.exp.n; r->label = "added root";
    return 1;
}

static int date_ok(const Cert *c, const u32 *now) {
    if (!now) return 1;
    return now[0] >= c->not_before[0] && now[0] <= c->not_after[0];       /* by day: the 3DS clock is local time */
}

static Cert chain[8];
static int check_chain(const u8 *msg, u32 n, const char *host, const u32 *now, Cert *leaf) {
    xerr = ""; xroot = ""; memset(leaf, 0, sizeof *leaf);
    if (n < 3) { xerr = "no certificate"; return 0; }
    u32 total = ((u32)msg[0] << 16) | (msg[1] << 8) | msg[2], off = 3; int cnt = 0;
    if (total + 3 > n) total = n - 3;
    while (off + 3 <= 3 + total && cnt < 8) {
        u32 l = ((u32)msg[off] << 16) | (msg[off + 1] << 8) | msg[off + 2]; off += 3;
        if (off + l > 3 + total) break;
        if (!x509_parse(msg + off, l, &chain[cnt])) { if (!cnt) { xerr = "can't read the certificate"; return 0; } }
        else cnt++;
        off += l;
    }
    if (!cnt) { xerr = "no certificate"; return 0; }
    *leaf = chain[0];
    if (leaf->key_type == KEY_NONE) { xerr = "unsupported key type"; return 0; }
    u32 used = 1; int cur = 0;
    for (int depth = 0; depth < 8; depth++) {
        const Cert *c = &chain[cur];
        if (!date_ok(c, now)) { xerr = depth ? "an issuer's certificate has expired" : (now[0] < c->not_before[0] ? "certificate not valid yet" : "certificate has expired"); return 0; }
        if (depth && !c->is_ca) { xerr = "issuer is not a certificate authority"; return 0; }
        if (!c->sig_hash) { xerr = "unsupported signature (SHA-1 or PSS)"; return 0; }
        u8 h[32]; hash_data(HASH_SHA256, c->issuer.p, c->issuer.n, h);
        int known = 0;
        for (int i = 0; i < root_count + nextra; i++) {
            const RootCA *r = i < root_count ? &roots[i] : &extra[i - root_count];
            if (mem_cmp(r->hash, h, 16)) continue;
            known = 1;
            if (sig_ok(c, r->type, r->key, r->klen, r->exp, r->elen)) {
                xroot = r->label;
                if (!x509_host_ok(leaf, host)) { xerr = "certificate is for a different site"; return 0; }
                return 1;
            }
        }
        int next = -1;
        for (int j = 0; j < cnt; j++) {
            if (used & (1u << j)) continue;
            const Cert *s = &chain[j];
            if (s->subject.n == c->issuer.n && !mem_cmp(s->subject.p, c->issuer.p, (int)s->subject.n) &&
                sig_ok(c, s->key_type, s->key.p, s->key.n, s->exp.p, s->exp.n)) { next = j; break; }
        }
        if (next < 0) {
            if (known) { xerr = "bad signature from root"; return 0; }
            char cn[32]; name_cn(c->issuer, cn, sizeof cn);
            int self = c->issuer.n == c->subject.n && !mem_cmp(c->issuer.p, c->subject.p, (int)c->issuer.n);
            xmsg[0] = 0; cat_(xmsg, self ? "self-signed: " : "unknown issuer: "); cat_(xmsg, cn[0] ? cn : "(no name)");
            xerr = xmsg; return 0;
        }
        used |= 1u << next; cur = next;
    }
    xerr = "certificate chain too long"; return 0;
}
/* The same chain (every byte of it), for the same site, on the same day, was found good before: the signatures needn't be worked
 * out again (a page's pictures often come over many connections to one site). Kept as sums (SHA-256), until the console is turned off. */
int x509_check_chain(const u8 *msg, u32 n, const char *host, const u32 *now, Cert *leaf) {
    static struct { u8 h[32]; const char *root; } good[16]; static int ngood; u8 h[32];
    if (now && n >= 3) {
        Sha256 c; sha256_init(&c); sha256_update(&c, (const u8 *)&n, 4); sha256_update(&c, msg, n); sha256_update(&c, (const u8 *)host, (u32)strlen_(host) + 1); sha256_update(&c, (const u8 *)now, 4); sha256_final(&c, h);
        u32 l = ((u32)msg[3] << 16) | (msg[4] << 8) | msg[5];
        if (n >= 6 && l <= n - 6) for (int i = 0; i < 16; i++) if (good[i].root && !mem_cmp(good[i].h, h, 32) && x509_parse(msg + 6, l, leaf)) { xerr = ""; xroot = good[i].root; return 1; }
    }
    int ok = check_chain(msg, n, host, now, leaf);
    if (ok && now) { memcpy(good[ngood].h, h, 32); good[ngood].root = xroot; ngood = (ngood + 1) & 15; }
    return ok;
}
