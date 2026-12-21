#ifndef HALCYON_WPA_H
#define HALCYON_WPA_H
#include "gfx.h"
/* WPA2-PSK four-way handshake (supplicant side), IEEE 802.11i, CCMP pairwise. */
typedef struct {
    u8 pmk[32], own[6], ap[6], snonce[32], anonce[32];
    u8 kck[16], kek[16], tk[16];
    u8 gtk[32], gtk_len, gtk_idx, rsc[8];
    u8 group_suite;          /* 4 = CCMP (AES), 2 = TKIP */
    int msg1_count, have_ptk;
} Wpa;
/* pass: an 8-63 character passphrase, or the 64-hex-digit key itself. */
void wpa_setup(Wpa *w, const char *pass, const char *ssid, const u8 own[6], const u8 ap[6], u8 group_suite);
/* Feed one EAPOL frame (starting at the 802.1X version byte). Returns
 *  1: message 1 handled, reply = message 2     2: message 3 handled, reply = message 4, keys ready
 *  3: group rekey handled, reply = group msg 2 0: ignored   -1: MIC mismatch   -2: key data error */
int wpa_rx(Wpa *w, const u8 *eapol, u32 len, const u8 rnd[32], u8 *reply, u32 *reply_len);
#endif
