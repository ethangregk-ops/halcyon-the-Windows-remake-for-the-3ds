/* The app edition's network: the system joins Wi-Fi and speaks TCP/IP; this is net.h's lower half on its sockets. */
#include "ctr.h"
#include <malloc.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <errno.h>
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
void ui_notify(const char *m, int ok, h_u32 ms); void ui_dirty(void);
static int soc_up, fd = -1; static const char *terr = "";
void (*net_line_hook)(void);
void app_rng_bad(void) { ui_notify("No good random numbers: secure sites may be less safe", 0, 8000); }
void app_net_tick(void) {
    static h_u32 at; static int first = 1; h_u32 t = plat_ms(); if (!first && t - at < 2000) return; first = 0; at = t;
    static int seen, wait; u32 w = 0; int on = R_SUCCEEDED(ACU_GetWifiStatus(&w)) && w != 0;
    if (on) seen = 1; else if (!seen && (soc_up || wait-- <= 0)) { on = 1; wait = 5; }   /* never said yes yet: the address decides */
    if (on && !soc_up) { soc_up = soc && R_SUCCEEDED(socInit(soc, 0x100000)); }
    if (on && soc_up) { u32 ip = (u32)gethostid(); on = ip != 0 && ip != 0xFFFFFFFF; if (on) memcpy(net_cfg.ip, &ip, 4); } else on = 0;
    if (on != net_cfg.up) {
        net_cfg.up = on; char m[44] = "Online: "; if (on) ip_str(net_cfg.ip, m + 8);
        ui_notify(on ? m : "Wi-Fi is off or out of reach", on, 4000); ui_dirty();
    }
}
void app_net_exit(void) { tcp_close(); if (soc_up) socExit(); soc_up = 0; net_cfg.up = 0; acExit(); }
void net_poll(h_u32 ms) { plat_sleep_ms(ms); }
int net_dhcp(void (*log)(int, const char *)) { (void)log; return net_cfg.up; }
int net_ping(const h_u8 ip[4], int n, void (*log)(int, const char *)) { (void)ip; (void)n; if (log) log(0, "The app edition can't ping"); return 0; }
int net_dns(const char *name, h_u8 ip[4], void (*log)(int, const char *)) {
    if (!net_cfg.up) { if (log) log(0, "Not online"); return 0; }
    struct in_addr a; if (inet_aton(name, &a)) { memcpy(ip, &a.s_addr, 4); return 1; }
    struct hostent *h = gethostbyname(name);
    if (h && h->h_addrtype == AF_INET && h->h_addr_list[0]) { memcpy(ip, h->h_addr_list[0], 4); return 1; }
    if (log) { char m[64]; snprintf(m, sizeof m, "No address for %.40s", name); log(0, m); }
    return 0;
}
static int ready(short what, h_u32 ms) {
    h_u32 t0 = plat_ms();
    for (;;) {
        struct pollfd p = { fd, what, 0 }; int r = poll(&p, 1, 0); if (r > 0) return p.revents; if (r < 0) return -1;
        if (plat_ms() - t0 >= ms) return 0; svcSleepThread(1000000);
    }
}
const char *tcp_error(void) { return terr; }
int tcp_connect(const h_u8 ip[4], h_u16 port, h_u32 ms) {
    if (net_line_hook) { void (*f)(void) = net_line_hook; net_line_hook = 0; f(); }
    tcp_close(); if (!net_cfg.up) { terr = "not online"; return 0; }
    fd = socket(AF_INET, SOCK_STREAM, 0); if (fd < 0) { terr = "no socket"; return 0; }
    { int big = 0x10000; setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big); }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(port); memcpy(&a.sin_addr, ip, 4);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0 && errno != EINPROGRESS && errno != EWOULDBLOCK) { terr = "connection refused"; close(fd); fd = -1; return 0; }
    int r = ready(POLLOUT, ms), e = 0; socklen_t n = sizeof e;
    if (r <= 0) terr = r ? "connection failed" : "connection timed out";
    else if ((r & (POLLERR | POLLHUP)) || (getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &n) == 0 && e)) terr = "connection refused";
    else return 1;
    close(fd); fd = -1; return 0;
}
int tcp_send(const h_u8 *d, h_u32 n) {
    u32 at = 0;
    while (at < n) {
        if (fd < 0) { terr = "not connected"; return -1; }
        u32 k = n - at; if (k > 16384) k = 16384; int r = send(fd, d + at, k, 0);
        if (r > 0) { at += (u32)r; continue; }
        if (r < 0 && errno != EWOULDBLOCK && errno != EAGAIN) { terr = "connection reset"; return -1; }
        if (ready(POLLOUT, 20000) <= 0) { terr = "send timed out"; return -1; }
    }
    return (int)at;
}
int tcp_recv(h_u8 *b, h_u32 max, h_u32 ms) {
    if (fd < 0) { terr = "not connected"; return -1; }
    h_u32 t0 = plat_ms();
    for (;;) {
        int r = recv(fd, b, max > 32768 ? 32768 : max, 0);
        if (r >= 0) return r;
        if (errno != EWOULDBLOCK && errno != EAGAIN) { terr = "connection reset"; return -1; }
        h_u32 gone = plat_ms() - t0; if (gone >= ms) break;
        r = ready(POLLIN, ms - gone); if (r < 0) { terr = "Wi-Fi link lost"; return -1; } if (!r) break;
    }
    terr = "receive timed out"; return -1;
}
int tcp_recv_some(h_u8 *b, h_u32 max, h_u32 ms) { int r = tcp_recv(b, max, ms); return r < 0 && fd >= 0 && terr[0] == 'r' && terr[2] == 'c' ? -2 : r; }
void tcp_close(void) { if (fd >= 0) { shutdown(fd, SHUT_WR); close(fd); } fd = -1; }

/* the Wi-Fi hardware is the system's */
int  plat_wifi_probe(WifiInfo *i, void (*log)(int, const char *)) { i->stage = 0; log(0, "Wi-Fi is set up in System Settings"); return 0; }
void plat_wifi_off(void) {}
int  plat_wifi_connected(void) { return net_cfg.up; }
int  plat_wifi_ready(void) { return net_cfg.up; }
void plat_wifi_key(h_u8 k[32]) { memset(k, 0, 32); }
int  plat_wifi_connect(WifiNet *n, const char *p, void (*log)(int, const char *)) { (void)n; (void)p; (void)log; return 0; }
int  plat_wifi_scan_quick(WifiNet *o, int m, void (*log)(int, const char *)) { (void)o; (void)m; (void)log; return -1; }
int  plat_wifi_scan(WifiNet *o, int m, void (*log)(int, const char *)) { (void)o; (void)m; (void)log; return -1; }
int  plat_wifi_upload(const void *f, void (*log)(int, const char *)) { (void)f; (void)log; return 0; }
