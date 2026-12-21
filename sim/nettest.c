/* Runs Halcyon's IP stack against tools/test_net_router.py (scapy).
 * Frames cross stdin/stdout as hex lines. */
#include <stdio.h>
#include "../src/common/net.h"
#include "../src/common/platform.h"
extern __SIZE_TYPE__ strlen(const char *); extern int sscanf(const char *, const char *, ...);
extern char *fgets(char *, int, FILE *); extern int strncmp(const char *, const char *, __SIZE_TYPE__);
static u32 clk;
void *plat_heap(u32 *size) { static unsigned char h[24u << 20]; *size = sizeof h; return h; }
u32 plat_ms(void) { return clk; }
void plat_rtc(RtcTime *t) { t->ok = 0; }
void plat_net_mac(u8 m[6]) { static const u8 x[6] = { 0xCC, 0xFB, 0x65, 0x76, 0x0A, 0xF7 }; memcpy(m, x, 6); }
static void hexout(const u8 *p, u32 n) { for (u32 i = 0; i < n; i++) printf("%02x", p[i]); }
int plat_net_send(const u8 d[6], u16 t, const u8 *p, u16 n) { printf("TX "); hexout(d, 6); printf(" %04x ", t); hexout(p, n); printf("\n"); fflush(stdout); clk++; return 0; }
int plat_net_recv(u8 s[6], u16 *t, u8 *b, u16 max, u16 *n, u32 to) {
    static char ln[8192];
    printf("WAIT\n"); fflush(stdout);
    if (!fgets(ln, sizeof ln, stdin)) return -1;
    if (!strncmp(ln, "NONE", 4)) { clk += to; return 0; }
    unsigned v; for (int i = 0; i < 6; i++) { sscanf(ln + 3 + 2 * i, "%2x", &v); s[i] = (u8)v; }
    sscanf(ln + 16, "%4x", &v); *t = (u16)v;
    const char *h = ln + 21; u16 k = 0;
    while (h[0] && h[0] != '\n' && k < max) { sscanf(h, "%2x", &v); b[k++] = (u8)v; h += 2; }
    *n = k; clk += 2; return 1;
}
static void lg(int ok, const char *m) { printf("LOG %d %s\n", ok, m); fflush(stdout); }
int main(void) {
    int ok = net_dhcp(lg);
    char ip[16]; ip_str(net_cfg.ip, ip);
    int r = ok ? net_ping(net_cfg.gw, 4, lg) : 0;
    printf("RESULT %d %s %d\n", ok, ip, r); fflush(stdout);
    return 0;
}

void plat_random(u8 *out, u32 n) {                 /* host: /dev/urandom */
    FILE *f = fopen("/dev/urandom", "rb"); if (f) { if (fread(out, 1, n, f) != n) {} fclose(f); }
}
