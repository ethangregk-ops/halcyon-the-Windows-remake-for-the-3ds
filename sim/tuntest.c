/* Runs Halcyon's IP stack over a Linux TUN interface, against the kernel's
 * real TCP/IP stack. ARP is answered locally (TUN carries bare IP).
 * usage: tuntest dns NAME | tuntest get HOST PORT PATH [s|i [ROOT.der]]     env LOSS=N drops every Nth packet */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/if.h>
#include <linux/if_tun.h>
#include "../src/common/net.h"
#include "../src/common/platform.h"
#include "../src/common/crypto.h"
#include "../src/common/x509.h"
#include "../src/common/mail.h"
extern int strcmp(const char *, const char *); extern int strncmp(const char *, const char *, __SIZE_TYPE__); extern char *strncpy(char *, const char *, __SIZE_TYPE__);
static int fd, loss, pkt_no;
static const u8 GW_MAC[6] = { 0xA0, 0xB1, 0xC2, 0xD3, 0xE4, 0xF5 };
static u8 arp_q[64]; static int arp_pending;
void plat_rtc(RtcTime *r) { time_t t = time(0); struct tm *m = gmtime(&t); r->ok = 1; r->year = m->tm_year + 1900; r->month = m->tm_mon + 1; r->day = m->tm_mday; r->hour = m->tm_hour; r->min = m->tm_min; r->sec = m->tm_sec; }
void *plat_heap(u32 *size) { static unsigned char h[32u << 20]; *size = sizeof h; return h; }
u32 plat_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u32)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
void plat_net_mac(u8 m[6]) { static const u8 x[6] = { 0xCC, 0xFB, 0x65, 0x76, 0x0A, 0xF7 }; memcpy(m, x, 6); }
static int drop(void) { return loss && (++pkt_no % loss) == 0; }
static int trace; static u32 t_start;
static void tr(const char *dir, const u8 *p, int n, int dropped) {
    if (!trace || n < 40 || p[9] != 6) return;
    const u8 *t = p + (p[0] & 15) * 4; int hl = (t[12] >> 4) * 4, dl = n - (p[0] & 15) * 4 - hl;
    unsigned seq = (unsigned)(t[4] << 24 | t[5] << 16 | t[6] << 8 | t[7]), ack = (unsigned)(t[8] << 24 | t[9] << 16 | t[10] << 8 | t[11]);
    fprintf(stderr, "%6u %s %s%s%s%s seq=%u ack=%u win=%u len=%d%s\n", plat_ms() - t_start, dir,
            t[13] & 2 ? "S" : "", t[13] & 16 ? "A" : "", t[13] & 1 ? "F" : "", t[13] & 4 ? "R" : "",
            seq % 1000000, ack % 1000000, (unsigned)(t[14] << 8 | t[15]), dl, dropped ? "  (DROPPED)" : "");
}
int plat_net_send(const u8 d[6], u16 t, const u8 *p, u16 n) {
    (void)d;
    if (t == 0x0806) {                                   /* answer ARP for anything on the subnet with the fake MAC */
        if (p[7] == 1) { memcpy(arp_q, p, 28); arp_q[7] = 2; memcpy(arp_q + 8, GW_MAC, 6); memcpy(arp_q + 14, p + 24, 4); memcpy(arp_q + 18, p + 8, 10); arp_pending = 1; }
        return 0;
    }
    if (drop()) { tr("->", p, n, 1); return 0; }
    tr("->", p, n, 0);
    return write(fd, p, n) == n ? 0 : -1;
}
int plat_net_recv(u8 s[6], u16 *t, u8 *b, u16 max, u16 *n, u32 to) {
    memcpy(s, GW_MAC, 6);
    if (arp_pending) { arp_pending = 0; memcpy(b, arp_q, 28); *n = 28; *t = 0x0806; return 1; }
    struct pollfd pf = { fd, POLLIN, 0 };
    while (poll(&pf, 1, (int)to) > 0) {
        int r = (int)read(fd, b, max);
        if (r <= 0) return 0;
        if ((b[0] >> 4) != 4) continue;                  /* ignore IPv6 noise */
        if (drop()) { tr("<-", b, r, 1); continue; }
        tr("<-", b, r, 0);
        *n = (u16)r; *t = 0x0800; return 1;
    }
    return 0;
}
static void lg(int ok, const char *m) { printf("LOG %d %s\n", ok, m); }
int main(int argc, char **argv) {
    fd = open("/dev/net/tun", O_RDWR);
    struct ifreq ifr; memset(&ifr, 0, sizeof ifr); ifr.ifr_flags = IFF_TUN | IFF_NO_PI; strncpy(ifr.ifr_name, "htun0", IFNAMSIZ);
    if (fd < 0 || ioctl(fd, TUNSETIFF, &ifr) < 0) { printf("RESULT tun-error\n"); return 1; }
    if (getenv("LOSS")) loss = atoi(getenv("LOSS"));
    trace = getenv("TRACE") != 0; t_start = plat_ms();
    static const u8 me[4] = { 10, 9, 0, 2 }, gw[4] = { 10, 9, 0, 1 }, mask[4] = { 255, 255, 255, 0 };
    memcpy(net_cfg.ip, me, 4); memcpy(net_cfg.gw, gw, 4); memcpy(net_cfg.dns, gw, 4); memcpy(net_cfg.mask, mask, 4);
    memcpy(net_cfg.gw_mac, GW_MAC, 6); net_cfg.have_gw_mac = 1; net_cfg.up = 1;
    if (!strcmp(argv[1], "dns")) {
        u8 ip[4]; int ok = net_dns(argv[2], ip, lg); char s[16]; ip_str(ip, s);
        printf("RESULT %d %s\n", ok, ok ? s : "-");
    } else if (!strcmp(argv[1], "pop")) {              /* pop HOST PORT USER PASS ROOT.der [N]: list, then read message N */
        static u8 root[8192]; FILE *f = fopen(argv[6], "rb"); u32 n = f ? (u32)fread(root, 1, sizeof root, f) : 0; if (f) fclose(f); x509_trust_der(root, n);
        if (getenv("OAUTH_ID")) { strncpy(mail_cfg.client_id, getenv("OAUTH_ID"), 127); strncpy(mail_cfg.client_secret, getenv("OAUTH_SECRET"), 63); strncpy(mail_cfg.refresh, getenv("OAUTH_REFRESH"), 255); }
        strncpy(mail_cfg.server, argv[2], 63); mail_cfg.port = (u16)atoi(argv[3]); strncpy(mail_cfg.user, argv[4], 63); strncpy(mail_cfg.pass, argv[5], 63);
        int ok = mail_check(lg);
        printf("COUNT %d %d %d\n", ok, mail_total, mail_n);
        for (int i = 0; i < mail_n; i++) printf("ITEM %d|%s|%s|%s\n", mail_items[i].num, mail_items[i].from, mail_items[i].subject, mail_items[i].date);
        if (argc > 7) { static char t[1 << 18]; u32 len = 0; int r = mail_read(atoi(argv[7]), t, sizeof t, &len, lg); printf("READ %d %u\n%s\nEND\n", r, len, t);
            printf("MSG %s|%s|%s|%s\n", mail_msg.from_addr, mail_msg.from_name, mail_msg.subject, mail_msg.msgid);
            for (int pass = 0; pass < 2; pass++) {             /* pass 1: the message's memory reused first, so it must be fetched again */
                if (pass) { u32 hs; memset((u8 *)plat_heap(&hs) + (16u << 20), 0x55, 1 << 20); }
                for (int i = 0; i < mail_msg.natt; i++) { u32 n = 0; const u8 *d = mail_att_data(i, &n, lg); u8 h[20]; if (d) sha1(d, n, h);
                    printf("ATT%d %d %s %u ", pass, i, mail_msg.att[i].name, n); for (int k = 0; k < 20; k++) printf("%02x", d ? h[k] : 0); printf("\n"); } }
        }
        printf("RESULT %d\n", ok);
    } else if (!strcmp(argv[1], "peek")) {              /* peek HOST PORT USER PASS ROOT: the newest message's id and sender */
        static u8 root[8192]; FILE *f = fopen(argv[6], "rb"); u32 n = f ? (u32)fread(root, 1, sizeof root, f) : 0; if (f) fclose(f); x509_trust_der(root, n);
        strncpy(mail_cfg.server, argv[2], 63); mail_cfg.port = (u16)atoi(argv[3]); strncpy(mail_cfg.user, argv[4], 63); strncpy(mail_cfg.pass, argv[5], 63);
        char uid[80]; MailItem it; memset(&it, 0, sizeof it); int t = mail_peek(uid, sizeof uid, &it, lg); printf("PEEK %d %s|%s|%s\n", t, uid, it.from, it.subject); printf("RESULT %d\n", t >= 0);
    } else if (!strcmp(argv[1], "post")) {              /* post HOST PORT PATH ROOT BYTES: a streamed POST with a secret header; the answer as it comes */
        static u8 root[8192], body[1 << 18]; FILE *f = fopen(argv[5], "rb"); u32 n = f ? (u32)fread(root, 1, sizeof root, f) : 0; if (f) fclose(f); x509_trust_der(root, n);
        u32 bl = (u32)atoi(argv[6]); for (u32 i = 0; i < bl; i++) body[i] = (u8)('a' + i % 26); http_stream_body = body; http_stream_blen = bl; http_stream_head = "x-api-key: sk-secret\r\n";
        int st = http_stream_open2(argv[2], (u16)atoi(argv[3]), argv[4], 0, 1, lg); printf("STATUS %d kept %d left %d\n", st, strstr(http_last_request, "secret") != 0, http_stream_body != 0 || http_stream_head != 0);
        static u8 b[4096]; int parts = 0, idle = 0; for (;;) { int r = http_stream_read(b, sizeof b - 1, 50); if (r == -2 && idle++ < 200) continue; if (r <= 0) { printf("END %d parts %d\n", r, parts); break; } b[r] = 0; parts++; printf("GOT %s\n", b); }
    } else if (!strcmp(argv[1], "seq")) {
        if (getenv("PROXY1") || getenv("PROXY2")) http_proxy_set(1, getenv("PROXY1") ? getenv("PROXY1") : "", getenv("PROXY2") ? getenv("PROXY2") : "");           /* seq HOST PORT s|-|i PATH...  (several requests, one session; "POST:path" posts a=1&b=two) */
        static u8 buf[1 << 20]; u32 len;
        int sec = argv[4][0] == 's' ? 1 : argv[4][0] == 'i' ? 2 : 0;
        for (int i = 5; i < argc; i++) {
            const char *p = argv[i]; int post = !strncmp(p, "POST:", 5); if (post) p += 5;
            static const char form[] = "a=1&b=two+words";
            int st = http_request(post ? "POST" : "GET", argv[2], (u16)atoi(argv[3]), p, post ? (const u8 *)form : 0, post ? sizeof form - 1 : 0, 0, buf, sizeof buf, &len, sec, lg);
            u8 h[20]; sha1(buf, len, h); buf[len < 200 ? len : 200] = 0;
            printf("RESULT %d %u ", st, len); for (int k = 0; k < 20; k++) printf("%02x", h[k]); printf(" %s\n", len < 200 ? (char *)buf : "-");
            printf("VIA %d\n", http_proxy_used);
            fflush(stdout);
        }
    } else {
        static u8 buf[1 << 20], root[8192]; u32 len;
        if (argc > 6) { FILE *f = fopen(argv[6], "rb"); u32 n = f ? (u32)fread(root, 1, sizeof root, f) : 0; if (f) fclose(f); if (!x509_trust_der(root, n)) printf("LOG 0 bad test root\n"); }
        int sec = argc > 5 ? (argv[5][0] == 's' ? 1 : argv[5][0] == 'i' ? 2 : 0) : 0;   /* s: https, i: https allowing an untrusted certificate */
        int st = http_get(argv[2], (u16)atoi(argv[3]), argv[4], buf, sizeof buf, &len, sec, lg);
        u8 h[20]; sha1(buf, len, h);
        printf("RESULT %d %u ", st, len); for (int i = 0; i < 20; i++) printf("%02x", h[i]); printf("\n");
    }
    http_close();
    return 0;
}

void plat_random(u8 *out, u32 n) {                 /* host: /dev/urandom */
    FILE *f = fopen("/dev/urandom", "rb"); if (f) { if (fread(out, 1, n, f) != n) {} fclose(f); }
}
