/* Drives Halcyon's WPA2 supplicant with frames from tools/test_wpa_ap.py.
 * usage: wpatest PASS SSID OWNMAC APMAC SNONCE MSG1 [MSG3]   (all hex except PASS/SSID) */
#include <stdio.h>
#include "../src/common/wpa.h"
extern int sscanf(const char *, const char *, ...); extern __SIZE_TYPE__ strlen(const char *);
static u32 hx(const char *h, u8 *o) { u32 n = (u32)strlen(h) / 2; for (u32 i = 0; i < n; i++) { unsigned v; sscanf(h + 2 * i, "%2x", &v); o[i] = (u8)v; } return n; }
static void out(const char *tag, const u8 *p, u32 n) { printf("%s=", tag); for (u32 i = 0; i < n; i++) printf("%02x", p[i]); printf("\n"); }
int main(int argc, char **argv) {
    u8 own[6], ap[6], sn[32], m1[300], m3[400], rep[300]; u32 rl;
    hx(argv[3], own); hx(argv[4], ap); hx(argv[5], sn);
    static Wpa w; wpa_setup(&w, argv[1], argv[2], own, ap, 4);
    u32 l1 = hx(argv[6], m1);
    printf("r1=%d\n", wpa_rx(&w, m1, l1, sn, rep, &rl)); out("msg2", rep, rl);
    if (argc > 7) {
        u32 l3 = hx(argv[7], m3);
        int r = wpa_rx(&w, m3, l3, sn, rep, &rl); printf("r3=%d\n", r);
        if (r == 2) { out("msg4", rep, rl); out("tk", w.tk, 16); out("gtk", w.gtk, w.gtk_len); printf("gtkidx=%d\n", w.gtk_idx); out("rsc", w.rsc, 8); }
    }
    return 0;
}
