/* WPA2-PSK supplicant: four-way handshake per IEEE 802.11i (key descriptor
 * version 2: HMAC-SHA1 MIC, AES key wrap for the group key). */
#include "wpa.h"
#include "crypto.h"

#define KI_VER2    0x0002
#define KI_PAIR    0x0008
#define KI_INSTALL 0x0040
#define KI_ACK     0x0080
#define KI_MIC     0x0100
#define KI_SECURE  0x0200
#define KI_ENC     0x1000
/* EAPOL-Key field offsets from the 802.1X version byte */
#define O_KEYINFO 5
#define O_REPLAY  9
#define O_NONCE   17
#define O_RSC     65
#define O_MIC     81
#define O_KDLEN   97
#define O_KD      99

static u16 be16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
static void pbe16(u8 *p, u16 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static int cmp(const u8 *a, const u8 *b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1; return 0; }

void wpa_setup(Wpa *w, const char *pass, const char *ssid, const u8 own[6], const u8 ap[6], u8 group_suite) {
    memset(w, 0, sizeof *w);
    int n = strlen_(pass), hex = n == 64;                 /* 64 hex digits: the key itself (as saved by Halcyon) */
    for (int i = 0; hex && i < 64; i++) { char c = pass[i] | 32; hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }
    if (hex) for (int i = 0; i < 32; i++) { int v = 0; for (int k = 0; k < 2; k++) { char c = pass[2 * i + k] | 32; v = v * 16 + (c <= '9' ? c - '0' : c - 'a' + 10); } w->pmk[i] = (u8)v; }
    else pbkdf2_sha1((const u8 *)pass, (u32)n, (const u8 *)ssid, (u32)strlen_(ssid), 4096, w->pmk, 32);
    memcpy(w->own, own, 6); memcpy(w->ap, ap, 6);
    w->group_suite = group_suite ? group_suite : 4;
}

static void derive_ptk(Wpa *w) {
    u8 d[76], ptk[48];
    int mac = cmp(w->own, w->ap, 6) < 0;
    memcpy(d, mac ? w->own : w->ap, 6); memcpy(d + 6, mac ? w->ap : w->own, 6);
    int non = cmp(w->snonce, w->anonce, 32) < 0;
    memcpy(d + 12, non ? w->snonce : w->anonce, 32); memcpy(d + 44, non ? w->anonce : w->snonce, 32);
    prf_sha1(w->pmk, 32, "Pairwise key expansion", d, 76, ptk, 48);
    memcpy(w->kck, ptk, 16); memcpy(w->kek, ptk + 16, 16); memcpy(w->tk, ptk + 32, 16);
    w->have_ptk = 1;
}
static void mic(const Wpa *w, u8 *frame, u32 len) {           /* computes MIC into the frame */
    u8 h[20];
    memset(frame + O_MIC, 0, 16);
    hmac_sha1(w->kck, 16, frame, len, h);
    memcpy(frame + O_MIC, h, 16);
}
static int mic_ok(const Wpa *w, const u8 *frame, u32 len) {
    static u8 tmp[600]; if (len > sizeof tmp) return 0;
    memcpy(tmp, frame, len); mic(w, tmp, len);
    return cmp(tmp + O_MIC, frame + O_MIC, 16) == 0;
}
/* Build an EAPOL-Key reply with the given key info, replay counter, nonce and key data. */
static u32 build(const Wpa *w, u8 *f, u16 info, const u8 *replay, const u8 *nonce, const u8 *kd, u16 kdlen) {
    u32 len = O_KD + kdlen;
    memset(f, 0, len);
    f[0] = 1; f[1] = 3; pbe16(f + 2, (u16)(len - 4));      /* 802.1X v1, EAPOL-Key */
    f[4] = 2;                                                /* RSN key descriptor */
    pbe16(f + O_KEYINFO, info);
    memcpy(f + O_REPLAY, replay, 8);
    if (nonce) memcpy(f + O_NONCE, nonce, 32);
    pbe16(f + O_KDLEN, kdlen);
    if (kdlen) memcpy(f + O_KD, kd, kdlen);
    mic(w, f, len);
    return len;
}
static int parse_gtk(Wpa *w, const u8 *kd, u32 n) {
    for (u32 i = 0; i + 2 <= n;) {
        u8 id = kd[i], l = kd[i + 1];
        if (id == 0xDD && l == 0) break;                     /* padding */
        if (i + 2 + l > n) break;
        if (id == 0xDD && l >= 6 + 16 && kd[i + 2] == 0x00 && kd[i + 3] == 0x0F && kd[i + 4] == 0xAC && kd[i + 5] == 0x01) {
            w->gtk_idx = kd[i + 6] & 3;
            w->gtk_len = (u8)(l - 6 > 32 ? 32 : l - 6);
            memcpy(w->gtk, kd + i + 8, w->gtk_len);
            return 1;
        }
        i += 2 + l;
    }
    return 0;
}
static int unwrap_kd(Wpa *w, const u8 *f, u32 len, u8 *out, u32 *outlen) {
    u16 kdl = be16(f + O_KDLEN);
    if (O_KD + kdl > len || kdl < 24 || kdl % 8 || kdl > 256) return 0;
    if (!aes_key_unwrap(w->kek, f + O_KD, kdl, out)) return 0;
    *outlen = kdl - 8u;
    return 1;
}

int wpa_rx(Wpa *w, const u8 *f, u32 len, const u8 rnd[32], u8 *reply, u32 *reply_len) {
    if (len < O_KD || f[1] != 3 || (f[4] != 2 && f[4] != 254)) return 0;
    u16 info = be16(f + O_KEYINFO);
    if ((info & 7) != 2) return 0;                           /* only descriptor version 2 (CCMP) */
    u8 kd[256]; u32 kdl;
    if ((info & KI_PAIR) && (info & KI_ACK) && !(info & KI_MIC)) {          /* message 1 */
        w->msg1_count++;
        memcpy(w->anonce, f + O_NONCE, 32); memcpy(w->snonce, rnd, 32);
        derive_ptk(w);
        u8 rsn[22] = { 0x30, 20, 1, 0, 0x00, 0x0F, 0xAC, w->group_suite, 1, 0, 0x00, 0x0F, 0xAC, 4, 1, 0, 0x00, 0x0F, 0xAC, 2, 0, 0 };
        *reply_len = build(w, reply, KI_VER2 | KI_PAIR | KI_MIC, f + O_REPLAY, w->snonce, rsn, sizeof rsn);
        return 1;
    }
    if ((info & KI_PAIR) && (info & KI_ACK) && (info & KI_MIC) && (info & KI_INSTALL)) {   /* message 3 */
        if (!w->have_ptk || cmp(f + O_NONCE, w->anonce, 32)) return 0;
        if (!mic_ok(w, f, len)) return -1;
        if (!(info & KI_ENC) || !unwrap_kd(w, f, len, kd, &kdl) || !parse_gtk(w, kd, kdl)) return -2;
        memcpy(w->rsc, f + O_RSC, 8);
        *reply_len = build(w, reply, KI_VER2 | KI_PAIR | KI_MIC | KI_SECURE, f + O_REPLAY, 0, 0, 0);
        return 2;
    }
    if (!(info & KI_PAIR) && (info & KI_ACK) && (info & KI_MIC)) {          /* group key rekey */
        if (!w->have_ptk) return 0;
        if (!mic_ok(w, f, len)) return -1;
        if (!unwrap_kd(w, f, len, kd, &kdl) || !parse_gtk(w, kd, kdl)) return -2;
        memcpy(w->rsc, f + O_RSC, 8);
        *reply_len = build(w, reply, KI_VER2 | KI_MIC | KI_SECURE, f + O_REPLAY, 0, 0, 0);
        return 3;
    }
    return 0;
}
