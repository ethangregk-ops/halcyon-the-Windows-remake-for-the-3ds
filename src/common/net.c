/* Halcyon IPv4 stack (RFC 826 ARP, RFC 791 IPv4, RFC 768 UDP, RFC 792 ICMP,
 * RFC 2131/2132 DHCP). Frames go through plat_net_send / plat_net_recv. */
#include "net.h"
#include "inflate.h"
#include "platform.h"
#include "crypto.h"
#include "tls.h"
#include "ui.h"

NetCfg net_cfg;
static u8 mac[6];
static const u8 bcast_mac[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static u8 txb[1600], rxb[1600];
static u16 ip_id = 1;
static char line[64];
#define LOG(ok, ...) do { line[0] = 0; __VA_ARGS__; if (log) log(ok, line); } while (0)

static u16 rd16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
static u32 rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static void w16(u8 *p, u16 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void w32(u8 *p, u32 v) { w16(p, (u16)(v >> 16)); w16(p + 2, (u16)v); }
static int ipeq(const u8 *a, const u8 *b) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3]; }
static u32 csum_add(u32 s, const u8 *p, u32 n) { for (u32 i = 0; i + 1 < n; i += 2) s += (u32)(p[i] << 8 | p[i + 1]); if (n & 1) s += (u32)p[n - 1] << 8; return s; }
static u16 csum_fold(u32 s) { while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return (u16)~s; }

void ip_str(const u8 ip[4], char *o) {
    o[0] = 0; char t[4];
    for (int i = 0; i < 4; i++) { itoa_(ip[i], t); cat_(o, t); if (i < 3) cat_(o, "."); }
}
static void put(const char *s) { cat_(line, s); }
static void puti(const u8 ip[4]) { char t[16]; ip_str(ip, t); cat_(line, t); }
static void putn(u32 v) { char t[12]; itoa_((int)v, t); cat_(line, t); }

#ifdef HALCYON_APP                                /* the app edition: src/app/netsys.c, on the system's sockets */
int tcp_recv_some(u8 *buf, u32 max, u32 budget);
#define terr tcp_error()
#else
/* ---------------- sending ---------------- */
static int send_ip(const u8 dst_mac[6], const u8 src[4], const u8 dst[4], u8 proto, const u8 *payload, u16 n) {
    u8 *h = txb;
    if (n + 20 > sizeof txb) return -1;
    h[0] = 0x45; h[1] = 0; w16(h + 2, (u16)(20 + n)); w16(h + 4, ip_id++); w16(h + 6, 0);
    h[8] = 64; h[9] = proto; w16(h + 10, 0);
    memcpy(h + 12, src, 4); memcpy(h + 16, dst, 4);
    w16(h + 10, csum_fold(csum_add(0, h, 20)));
    memcpy(h + 20, payload, n);
    return plat_net_send(dst_mac, 0x0800, h, (u16)(20 + n));
}
static int send_udp(const u8 dst_mac[6], const u8 src[4], u16 sport, const u8 dst[4], u16 dport, const u8 *data, u16 n) {
    static u8 u[1500];
    if (n + 8 > sizeof u) return -1;
    w16(u, sport); w16(u + 2, dport); w16(u + 4, (u16)(8 + n)); w16(u + 6, 0);
    memcpy(u + 8, data, n);
    u8 ph[12]; memcpy(ph, src, 4); memcpy(ph + 4, dst, 4); ph[8] = 0; ph[9] = 17; w16(ph + 10, (u16)(8 + n));
    u16 c = csum_fold(csum_add(csum_add(0, ph, 12), u, 8u + n)); if (!c) c = 0xFFFF;
    w16(u + 6, c);
    return send_ip(dst_mac, src, dst, 17, u, (u16)(8 + n));
}
static void send_arp(u16 op, const u8 tmac[6], const u8 tip[4], const u8 dst_mac[6]) {
    u8 a[28];
    w16(a, 1); w16(a + 2, 0x0800); a[4] = 6; a[5] = 4; w16(a + 6, op);
    memcpy(a + 8, mac, 6); memcpy(a + 14, net_cfg.ip, 4);
    memcpy(a + 18, tmac, 6); memcpy(a + 24, tip, 4);
    plat_net_send(dst_mac, 0x0806, a, 28);
}

/* ---------------- receiving ---------------- */
static struct { u8 ip[4], mac[6]; int ok; } arp_cache[4]; static int arp_next;
static u8 dhcp_buf[600]; static u16 dhcp_len; static int dhcp_got;
static u16 ping_id, ping_seq_got; static int ping_got;
static u8 arp_want[4]; static int arp_got;

static void handle(const u8 *src_mac, u16 type, const u8 *p, u16 n) {
    if (type == 0x0806 && n >= 28 && rd16(p) == 1 && rd16(p + 2) == 0x0800) {
        u16 op = rd16(p + 6);
        if (op == 1 && net_cfg.up && ipeq(p + 24, net_cfg.ip)) send_arp(2, p + 8, p + 14, p + 8);   /* who-has us */
        if (op == 2 && ipeq(p + 14, arp_want)) { memcpy(net_cfg.gw_mac, p + 8, 6); arp_got = 1; }
        if (op == 2) { int k = arp_next++ & 3; memcpy(arp_cache[k].ip, p + 14, 4); memcpy(arp_cache[k].mac, p + 8, 6); arp_cache[k].ok = 1; }
        return;
    }
    if (type != 0x0800 || n < 20 || (p[0] >> 4) != 4) return;
    u16 hl = (u16)((p[0] & 15) * 4), tl = rd16(p + 2);
    if (hl < 20 || tl > n || tl < hl || csum_fold(csum_add(0, p, hl)) != 0) return;
    const u8 *dst = p + 16, *b = p + hl; u16 bn = (u16)(tl - hl);
    int for_us = net_cfg.up ? ipeq(dst, net_cfg.ip) : 0, bc = dst[0] == 255 && dst[1] == 255 && dst[2] == 255 && dst[3] == 255;
    if (p[9] == 17 && bn >= 8 && for_us && rd16(b) == 53) { void dns_input(const u8 *, u16); dns_input(b, bn); return; }
    if (p[9] == 17 && bn >= 8 && rd16(b + 2) == 68 && (for_us || bc || !net_cfg.up)) {       /* DHCP to the client port */
        u16 dl = (u16)(rd16(b + 4) - 8); if (dl > sizeof dhcp_buf || dl + 8 > bn) return;
        memcpy(dhcp_buf, b + 8, dl); dhcp_len = dl; dhcp_got = 1;
        return;
    }
    if (p[9] == 6 && for_us) { void tcp_input(const u8 *ip, const u8 *seg, u16 n); tcp_input(p, b, bn); return; }
    if (p[9] == 1 && bn >= 8 && for_us && csum_fold(csum_add(0, b, bn)) == 0) {
        if (b[0] == 8) {                                                                       /* echo request: answer */
            static u8 r[1500]; if (bn > sizeof r) return;
            memcpy(r, b, bn); r[0] = 0; w16(r + 2, 0); w16(r + 2, csum_fold(csum_add(0, r, bn)));
            send_ip(src_mac, net_cfg.ip, p + 12, 1, r, bn);
        } else if (b[0] == 0 && rd16(b + 4) == ping_id) { ping_seq_got = rd16(b + 6); ping_got = 1; }
    }
}
/* receive for up to ms, stopping early once *flag becomes set */
static int pump(u32 ms, int *flag) {
    u32 t0 = plat_ms();
    while (plat_ms() - t0 < ms) {
        u8 src[6]; u16 type, n;
        u32 left = ms - (plat_ms() - t0);
        int r = plat_net_recv(src, &type, rxb, sizeof rxb, &n, left < 50 ? (left ? left : 1) : 50);
        if (r < 0) return -1;
        if (r > 0) handle(src, type, rxb, n);
        if (flag && *flag) return 1;
    }
    return 0;
}
void net_poll(u32 ms) { pump(ms, 0); }

/* ---------------- DHCP ---------------- */
static u32 xid;
static u16 dhcp_build(u8 *d, u8 msgtype, const u8 *req_ip, const u8 *server) {
    memset(d, 0, 240);
    d[0] = 1; d[1] = 1; d[2] = 6; w32(d + 4, xid); w16(d + 10, 0x8000);   /* BOOTREQUEST, Ethernet, broadcast reply */
    memcpy(d + 28, mac, 6);
    d[236] = 99; d[237] = 130; d[238] = 83; d[239] = 99;                 /* magic cookie */
    u8 *o = d + 240;
    *o++ = 53; *o++ = 1; *o++ = msgtype;
    *o++ = 61; *o++ = 7; *o++ = 1; memcpy(o, mac, 6); o += 6;
    static const char host[] = "halcyon-3ds";
    *o++ = 12; *o++ = (u8)(sizeof host - 1); memcpy(o, host, sizeof host - 1); o += sizeof host - 1;
    if (req_ip) { *o++ = 50; *o++ = 4; memcpy(o, req_ip, 4); o += 4; }
    if (server) { *o++ = 54; *o++ = 4; memcpy(o, server, 4); o += 4; }
    *o++ = 55; *o++ = 6; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 15; *o++ = 51; *o++ = 54;
    *o++ = 255;
    while ((o - d) < 300) *o++ = 0;                                        /* BOOTP minimum size */
    return (u16)(o - d);
}
/* parse a reply for our xid; returns the DHCP message type, fills offer fields */
static int dhcp_parse(u8 *yi, u8 *mask, u8 *gw, u8 *dns, u8 *server, u32 *lease) {
    const u8 *d = dhcp_buf; u16 n = dhcp_len;
    if (n < 244 || d[0] != 2 || rd32(d + 4) != xid || mem_cmp(d + 28, mac, 6) || d[236] != 99 || d[239] != 99) return 0;
    memcpy(yi, d + 16, 4);
    int type = 0;
    for (u16 i = 240; i < n;) {
        u8 c = d[i]; if (c == 255) break; if (c == 0) { i++; continue; }
        if (i + 1 >= n) break;
        u8 l = d[i + 1]; const u8 *v = d + i + 2; if (i + 2 + l > n) break;
        if (c == 53 && l >= 1) type = v[0];
        else if (c == 1 && l >= 4) memcpy(mask, v, 4);
        else if (c == 3 && l >= 4) memcpy(gw, v, 4);
        else if (c == 6 && l >= 4) memcpy(dns, v, 4);
        else if (c == 54 && l >= 4) memcpy(server, v, 4);
        else if (c == 51 && l >= 4) *lease = rd32(v);
        i += 2 + l;
    }
    return type;
}
static int wait_dhcp(int want, u8 *yi, u8 *mask, u8 *gw, u8 *dns, u8 *server, u32 *lease, u32 ms) {
    u32 t0 = plat_ms();
    while (plat_ms() - t0 < ms) {
        dhcp_got = 0;
        int r = pump(ms - (plat_ms() - t0), &dhcp_got);
        if (r < 0) return -1;
        if (!dhcp_got) return 0;
        int t = dhcp_parse(yi, mask, gw, dns, server, lease);
        if (t == want || t == 6) return t;                                  /* 6 = NAK */
    }
    return 0;
}

int net_dhcp(void (*log)(int, const char *)) {
    plat_net_mac(mac);
    memset(&net_cfg, 0, sizeof net_cfg);
    u8 seed[16]; u32 t = plat_ms(); memcpy(seed, mac, 6); memcpy(seed + 6, &t, 4); memcpy(seed + 10, &ip_id, 2);
    u8 h[20]; sha1(seed, sizeof seed, h); xid = rd32(h);
    static const u8 zero[4] = { 0, 0, 0, 0 }, all[4] = { 255, 255, 255, 255 };
    u8 yi[4], mask[4] = { 255, 255, 255, 0 }, gw[4] = { 0 }, dns[4] = { 0 }, server[4] = { 0 }; u32 lease = 0;
    static u8 d[400];
    for (int attempt = 0; attempt < 2; attempt++) {
        int got = 0;
        for (int i = 0; i < 4 && !got; i++) {
            u16 n = dhcp_build(d, 1, 0, 0);
            send_udp(bcast_mac, zero, 68, all, 67, d, n);
            LOG(1, put(i ? "DHCP discover (retry)" : "DHCP discover"));
            int r = wait_dhcp(2, yi, mask, gw, dns, server, &lease, 3000);
            if (r < 0) { LOG(0, put("Wi-Fi link lost")); return 0; }
            got = r == 2;
        }
        if (!got) { LOG(0, put("No DHCP offer from the router")); return 0; }
        LOG(1, put("Offer "); puti(yi); put(" from "); puti(server));
        u8 offered[4]; memcpy(offered, yi, 4);
        int r = 0;
        for (int i = 0; i < 3 && r != 5 && r != 6; i++) {
            u16 n = dhcp_build(d, 3, offered, server);
            send_udp(bcast_mac, zero, 68, all, 67, d, n);
            r = wait_dhcp(5, yi, mask, gw, dns, server, &lease, 3000);
            if (r < 0) { LOG(0, put("Wi-Fi link lost")); return 0; }
        }
        if (r == 6) { LOG(0, put("Router declined (NAK), starting over")); continue; }
        if (r != 5) { LOG(0, put("No DHCP acknowledgement")); return 0; }
        memcpy(net_cfg.ip, yi, 4); memcpy(net_cfg.mask, mask, 4); memcpy(net_cfg.gw, gw, 4);
        memcpy(net_cfg.dns, dns, 4); memcpy(net_cfg.server, server, 4); net_cfg.lease = lease; net_cfg.up = 1;
        int bits = 0; for (int k = 0; k < 4; k++) for (int b = 7; b >= 0; b--) bits += (mask[k] >> b) & 1;
        LOG(1, put("Address "); puti(net_cfg.ip); put("/"); putn((u32)bits));
        LOG(1, put("Router "); puti(gw); put("  DNS "); puti(dns));
        LOG(1, put("Lease "); putn(lease / 60); put(" minutes"));
        /* announce ourselves, then learn the router's MAC address */
        send_arp(1, (const u8 *)"\0\0\0\0\0\0", net_cfg.ip, bcast_mac);
        if (gw[0] || gw[1] || gw[2] || gw[3]) {
            memcpy(arp_want, gw, 4); arp_got = 0; memset(arp_cache, 0, sizeof arp_cache);      /* (after a new connection the old answers no longer count) */
            for (int i = 0; i < 3 && !arp_got; i++) {
                arp_got = 0; send_arp(1, (const u8 *)"\0\0\0\0\0\0", gw, bcast_mac);
                if (pump(1000, &arp_got) < 0) break;
            }
            net_cfg.have_gw_mac = arp_got;
            if (arp_got) {
                LOG(1, put("Router MAC ");
                    for (int k = 0; k < 6; k++) { const char *hx = "0123456789ABCDEF"; char t2[3] = { hx[net_cfg.gw_mac[k] >> 4], hx[net_cfg.gw_mac[k] & 15], 0 }; put(t2); if (k < 5) put(":"); });
            } else LOG(0, put("Router did not answer ARP"));
        }
        return 1;
    }
    LOG(0, put("DHCP failed"));
    return 0;
}

/* ---------------- ping ---------------- */
int net_ping(const u8 ip[4], int count, void (*log)(int, const char *)) {
    if (!net_cfg.up || !net_cfg.have_gw_mac) { LOG(0, put("Not configured: run DHCP first")); return 0; }
    ping_id = (u16)(0x4800 | (plat_ms() & 0xFF));
    int replies = 0; u32 total = 0;
    for (int s = 1; s <= count; s++) {
        u8 e[40]; e[0] = 8; e[1] = 0; w16(e + 2, 0); w16(e + 4, ping_id); w16(e + 6, (u16)s);
        for (int i = 8; i < 40; i++) e[i] = (u8)('a' + (i - 8) % 23);
        w16(e + 2, csum_fold(csum_add(0, e, 40)));
        u32 t0 = plat_ms(); ping_got = 0;
        send_ip(net_cfg.gw_mac, net_cfg.ip, ip, 1, e, 40);           /* on-link: the router's MAC */
        int r = pump(1500, &ping_got);
        if (r < 0) { LOG(0, put("Wi-Fi link lost")); return replies; }
        if (ping_got && ping_seq_got == s) {
            u32 dt = plat_ms() - t0; total += dt; replies++;
            LOG(1, put("Reply from "); puti(ip); put(": "); putn(dt); put(" ms"));
        } else LOG(0, put("Request timed out"));
    }
    LOG(replies > 0, put("Ping: "); putn((u32)replies); put("/"); putn((u32)count); put(" replies"); if (replies) { put(", avg "); putn(total / (u32)replies); put(" ms"); });
    return replies;
}

/* ---------------- next hop ---------------- */
static int next_hop(const u8 ip[4], u8 mac_out[6]) {
    int local = 1;
    for (int i = 0; i < 4; i++) if ((ip[i] & net_cfg.mask[i]) != (net_cfg.ip[i] & net_cfg.mask[i])) local = 0;
    if (!local || ipeq(ip, net_cfg.gw)) { if (!net_cfg.have_gw_mac) return 0; memcpy(mac_out, net_cfg.gw_mac, 6); return 1; }
    for (int i = 0; i < 4; i++) if (arp_cache[i].ok && ipeq(arp_cache[i].ip, ip)) { memcpy(mac_out, arp_cache[i].mac, 6); return 1; }
    for (int t = 0; t < 3; t++) {
        send_arp(1, (const u8 *)"\0\0\0\0\0\0", ip, bcast_mac);
        u32 t0 = plat_ms();
        while (plat_ms() - t0 < 700) {
            if (pump(50, 0) < 0) return 0;
            for (int i = 0; i < 4; i++) if (arp_cache[i].ok && ipeq(arp_cache[i].ip, ip)) { memcpy(mac_out, arp_cache[i].mac, 6); return 1; }
        }
    }
    return 0;
}
static u16 rand16(void) {
    static u32 s = 0x9E3779B9; static int seeded;
    if (!seeded) { u32 r = 0; plat_random((u8 *)&r, 4); s ^= r; seeded = 1; }   /* different ports each start: a server may still remember the last ones */
    s ^= plat_ms() * 2654435761u; s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (u16)(s ^ (s >> 16)); }

/* ---------------- DNS (RFC 1035), A records ---------------- */
static u8 dns_rx[600]; static u16 dns_rx_len, dns_port, dns_id; static int dns_got;
void dns_input(const u8 *udp, u16 n) {
    if (n < 8 || (udp[0] << 8 | udp[1]) != 53 || (udp[2] << 8 | udp[3]) != dns_port) return;
    u16 l = (u16)(n - 8); if (l > sizeof dns_rx) l = sizeof dns_rx;
    memcpy(dns_rx, udp + 8, l); dns_rx_len = l; dns_got = 1;
}
static int skip_name(const u8 *m, u16 n, u16 i) {
    while (i < n) { u8 l = m[i]; if (l == 0) return i + 1; if ((l & 0xC0) == 0xC0) return i + 2; i += 1 + l; }
    return -1;
}
int net_dns(const char *name, u8 ip[4], void (*log)(int, const char *)) {
    if (!net_cfg.up) { LOG(0, put("Not online")); return 0; }
    /* dotted address already? */
    int dots = 0, num = 1; for (const char *c = name; *c; c++) { if (*c == '.') dots++; else if (*c < '0' || *c > '9') num = 0; }
    if (num && dots == 3) { int v = 0, k = 0; for (const char *c = name;; c++) { if (*c == '.' || !*c) { ip[k++] = (u8)v; v = 0; if (!*c) break; } else v = v * 10 + (*c - '0'); } return 1; }
    u8 mac_to[6]; if (!next_hop(net_cfg.dns, mac_to)) { LOG(0, put("DNS server unreachable")); return 0; }
    static u8 q[340]; u16 k = 12;
    for (int t = 0; t < 3; t++) {
        dns_id = rand16(); dns_port = (u16)(49152 + (rand16() & 0x3FFF));
        memset(q, 0, 12); w16(q, dns_id); w16(q + 2, 0x0100); w16(q + 4, 1);       /* recursion desired, 1 question */
        k = 12;
        const char *s = name;
        while (*s && k < 250) { const char *e = s; while (*e && *e != '.') e++; int l = (int)(e - s); if (l > 63) return 0; q[k++] = (u8)l; memcpy(q + k, s, (u32)l); k += (u16)l; s = *e ? e + 1 : e; }
        q[k++] = 0; w16(q + k, 1); w16(q + k + 2, 1); k += 4;
        dns_got = 0;
        send_udp(mac_to, net_cfg.ip, dns_port, net_cfg.dns, 53, q, k);
        u32 t0 = plat_ms();
        while (plat_ms() - t0 < 2000) {
            dns_got = 0;
            if (pump(2000 - (plat_ms() - t0), &dns_got) < 0) return 0;
            if (!dns_got) break;
            const u8 *m = dns_rx; u16 n = dns_rx_len;
            if (n < 12 || (m[0] << 8 | m[1]) != dns_id || !(m[2] & 0x80)) continue;
            int rcode = m[3] & 15;
            if (rcode == 3) { LOG(0, put("No such host: "); put(name)); return 0; }
            if (rcode == 2 && t < 2) break;                              /* the server stumbled: ask again */
            if (rcode) { LOG(0, put("DNS error "); putn((u32)rcode)); return 0; }
            u16 qd = rd16(m + 4), an = rd16(m + 6); int i = 12;
            for (u16 j = 0; j < qd && i >= 0; j++) { i = skip_name(m, n, (u16)i); if (i >= 0) i += 4; }
            for (u16 j = 0; j < an && i >= 0 && i < n; j++) {
                i = skip_name(m, n, (u16)i); if (i < 0 || i + 10 > n) break;
                u16 type = rd16(m + i), cls = rd16(m + i + 2), rl = rd16(m + i + 8);
                if (type == 1 && cls == 1 && rl == 4 && i + 14 <= n) { memcpy(ip, m + i + 10, 4); return 1; }
                i += 10 + rl;                                         /* CNAMEs etc.: keep looking */
            }
            LOG(0, put("No address for "); put(name)); return 0;
        }
    }
    LOG(0, put("DNS server did not answer")); return 0;
}

/* ---------------- TCP (RFC 793 / 9293), one connection ---------------- */
#define TF_FIN 0x01
#define TF_SYN 0x02
#define TF_RST 0x04
#define TF_PSH 0x08
#define TF_ACK 0x10
enum { T_CLOSED, T_SYN_SENT, T_EST, T_FIN_WAIT };
static struct {
    int state, rst, fin, was_shut;          /* was_shut: we advertised a (nearly) closed window */
    u8 rip[4], rmac[6]; u16 lport, rport, mss, swnd;
    u32 iss, snd_una, snd_nxt, rcv_nxt;
    u8 rx[49152]; u32 rx_head, rx_len;
} T;
/* out-of-order segments waiting for a gap to be filled */
#define OOO_N 32
static struct { u32 seq; u16 len; int used, fin; u8 data[1400]; } ooo[OOO_N];
static const char *terr = "";
const char *tcp_error(void) { return terr; }
static int sgt(u32 a, u32 b) { return (s32)(a - b) > 0; }
static int sge(u32 a, u32 b) { return (s32)(a - b) >= 0; }
static u16 rx_free(void) { u32 f = sizeof T.rx - T.rx_len; return (u16)(f > 65535 ? 65535 : f); }
static void tcp_out(u8 flags, u32 seq, const u8 *data, u16 n) {
    static u8 s[1500]; u16 hl = (flags & TF_SYN) ? 24 : 20;
    if (n + hl > sizeof s) return;
    w16(s, T.lport); w16(s + 2, T.rport); w32(s + 4, seq); w32(s + 8, (flags & TF_ACK) ? T.rcv_nxt : 0);
    s[12] = (u8)((hl / 4) << 4); s[13] = flags; w16(s + 14, rx_free());
    if (rx_free() < T.mss) T.was_shut = 1; w16(s + 16, 0); w16(s + 18, 0);
    if (flags & TF_SYN) { s[20] = 2; s[21] = 4; w16(s + 22, 1360); }         /* MSS option */
    if (n) memcpy(s + hl, data, n);
    u8 ph[12]; memcpy(ph, net_cfg.ip, 4); memcpy(ph + 4, T.rip, 4); ph[8] = 0; ph[9] = 6; w16(ph + 10, (u16)(hl + n));
    w16(s + 16, csum_fold(csum_add(csum_add(0, ph, 12), s, (u32)hl + n)));
    send_ip(T.rmac, net_cfg.ip, T.rip, 6, s, (u16)(hl + n));
}
void tcp_input(const u8 *ip, const u8 *s, u16 n) {
    if (T.state == T_CLOSED || n < 20 || !ipeq(ip + 12, T.rip) || rd16(s) != T.rport || rd16(s + 2) != T.lport) return;
    u8 ph[12]; memcpy(ph, ip + 12, 4); memcpy(ph + 4, ip + 16, 4); ph[8] = 0; ph[9] = 6; w16(ph + 10, n);
    if (csum_fold(csum_add(csum_add(0, ph, 12), s, n)) != 0) return;
    u32 seq = rd32(s + 4), ack = rd32(s + 8); u8 fl = s[13]; u16 hl = (u16)((s[12] >> 4) * 4);
    if (hl < 20 || hl > n) return;
    const u8 *data = s + hl; u16 dl = (u16)(n - hl);
    if (fl & TF_RST) { if (T.state == T_SYN_SENT ? ack == T.snd_nxt : 1) { T.rst = 1; T.state = T_CLOSED; terr = "connection reset"; } return; }
    if (T.state == T_SYN_SENT) {
        if ((fl & (TF_SYN | TF_ACK)) == (TF_SYN | TF_ACK) && ack == T.iss + 1) {
            T.rcv_nxt = seq + 1; T.snd_una = ack; T.swnd = rd16(s + 14); T.state = T_EST;
            for (u16 i = 20; i + 1 < hl;) { u8 k = s[i]; if (k == 0) break; if (k == 1) { i++; continue; } u8 l = s[i + 1]; if (l < 2) break; if (k == 2 && l == 4) T.mss = rd16(s + i + 2); i += l; }
            if (T.mss > 1360 || !T.mss) T.mss = T.mss ? 1360 : 536;
            tcp_out(TF_ACK, T.snd_nxt, 0, 0);
        } else if ((fl & TF_ACK) && ack != T.iss + 1) tcp_out(TF_RST, ack, 0, 0);   /* an old connection's ACK (RFC 793/5961): reset it, the next SYN gets through */
        return;
    }
    if (fl & TF_ACK) {
        if (sgt(ack, T.snd_una) && sge(T.snd_nxt, ack)) T.snd_una = ack;
        T.swnd = rd16(s + 14);
    }
    int need_ack = 0;
    if (dl || (fl & TF_FIN)) {
        /* trim anything we already have */
        if (sgt(T.rcv_nxt, seq)) { u32 skip = T.rcv_nxt - seq; if (skip >= dl) { skip = dl; } data += skip; dl = (u16)(dl - skip); seq += skip; }
        if (seq == T.rcv_nxt) {
            u16 take = dl; if (take > rx_free()) take = rx_free();
            for (u16 i = 0; i < take; i++) T.rx[(T.rx_head + T.rx_len + i) % sizeof T.rx] = data[i];
            T.rx_len += take; T.rcv_nxt += take;
            if ((fl & TF_FIN) && take == dl) { T.rcv_nxt++; T.fin = 1; }
            /* pull in any queued segments that now line up */
            for (int again = 1; again && !T.fin;) {
                again = 0;
                for (int k = 0; k < OOO_N; k++) {
                    if (!ooo[k].used) continue;
                    if (sge(T.rcv_nxt, ooo[k].seq + ooo[k].len) && !(ooo[k].fin && ooo[k].seq + ooo[k].len == T.rcv_nxt)) { ooo[k].used = 0; continue; }
                    if (ooo[k].seq != T.rcv_nxt) continue;
                    if (ooo[k].len > rx_free()) break;
                    for (u16 i = 0; i < ooo[k].len; i++) T.rx[(T.rx_head + T.rx_len + i) % sizeof T.rx] = ooo[k].data[i];
                    T.rx_len += ooo[k].len; T.rcv_nxt += ooo[k].len;
                    if (ooo[k].fin) { T.rcv_nxt++; T.fin = 1; }
                    ooo[k].used = 0; again = 1;
                }
            }
        } else if (sgt(seq, T.rcv_nxt) && dl <= sizeof ooo[0].data && seq + dl - T.rcv_nxt <= sizeof T.rx) {
            int k, dup = 0;
            for (k = 0; k < OOO_N; k++) if (ooo[k].used && ooo[k].seq == seq) dup = 1;
            for (k = 0; k < OOO_N && !dup && ooo[k].used; k++) {}
            if (!dup && k < OOO_N) { ooo[k].used = 1; ooo[k].seq = seq; ooo[k].len = dl; ooo[k].fin = (fl & TF_FIN) != 0; memcpy(ooo[k].data, data, dl); }
        }
        need_ack = 1;                     /* in order: acknowledge; out of order or duplicate: re-acknowledge */
    }
    else if (seq != T.rcv_nxt) need_ack = 1;   /* an empty probe (keep-alive / window probe): answer with our state */
    if (need_ack) tcp_out(TF_ACK, T.snd_nxt, 0, 0);
}
void (*net_line_hook)(void);
int tcp_connect(const u8 ip[4], u16 port, u32 timeout_ms) {
    if (net_line_hook) { void (*f)(void) = net_line_hook; net_line_hook = 0; f(); }      /* Chat had the connection */
    memset(&T, 0, sizeof T); memset(ooo, 0, sizeof ooo);
    if (!net_cfg.up) { terr = "not online"; return 0; }
    memcpy(T.rip, ip, 4);
    if (!next_hop(ip, T.rmac)) { terr = "host unreachable (no ARP reply)"; return 0; }
    T.rport = port; T.lport = (u16)(49152 + (rand16() & 0x3FFF));
    T.iss = ((u32)rand16() << 16) | rand16(); T.snd_una = T.iss; T.snd_nxt = T.iss + 1; T.mss = 536;
    T.state = T_SYN_SENT;
    u32 t0 = plat_ms(), rto = 1000;
    while (plat_ms() - t0 < timeout_ms) {
        tcp_out(TF_SYN, T.iss, 0, 0);
        u32 ts = plat_ms();
        while (plat_ms() - ts < rto && T.state == T_SYN_SENT && !T.rst) if (pump(50, 0) < 0) { terr = "Wi-Fi link lost"; return 0; }
        if (T.state == T_EST) return 1;
        if (T.rst) { terr = "connection refused"; return 0; }
        rto *= 2;
    }
    T.state = T_CLOSED; terr = "connection timed out"; return 0;
}
int tcp_send(const u8 *d, u32 n) {
    u32 done = 0;
    while (done < n) {
        if (T.state != T_EST) { terr = T.rst ? "connection reset" : "not connected"; return -1; }
        u32 chunk = n - done; if (chunk > T.mss) chunk = T.mss;
        if (T.swnd && chunk > T.swnd) chunk = T.swnd;
        u32 seq = T.snd_nxt; T.snd_nxt += chunk;
        u32 rto = 600; int tries = 0;
        while (sgt(T.snd_nxt, T.snd_una)) {
            if (tries++ >= 7) { terr = "send timed out"; T.state = T_CLOSED; return -1; }
            tcp_out(TF_ACK | TF_PSH, seq, d + done, (u16)chunk);
            u32 ts = plat_ms();
            while (plat_ms() - ts < rto && sgt(T.snd_nxt, T.snd_una) && !T.rst) if (pump(30, 0) < 0) { terr = "Wi-Fi link lost"; return -1; }
            if (T.rst) { terr = "connection reset"; return -1; }
            rto *= 2;
        }
        done += chunk;
    }
    return (int)done;
}
static u32 nudge, last;      /* kept between calls, so short polls (streams) still nudge a stuck gap */
int tcp_recv(u8 *buf, u32 max, u32 timeout_ms) {
    u32 t0 = plat_ms();
    if (T.rcv_nxt != last) { last = T.rcv_nxt; nudge = t0; }
    while (!T.rx_len && !T.fin && !T.rst && plat_ms() - t0 < timeout_ms) {
        if (pump(timeout_ms < 30 ? timeout_ms : 30, 0) < 0) { terr = "Wi-Fi link lost"; return -1; }
        /* a gap that stays open (segments queued past it): three duplicate ACKs ask for a fast resend */
        if (T.rcv_nxt != last) { last = T.rcv_nxt; nudge = plat_ms(); if (rx_free() >= T.mss) T.was_shut = 0; }
        int gap = 0; for (int k = 0; k < OOO_N; k++) gap |= ooo[k].used;
        if (gap && plat_ms() - nudge > 250) { for (int k = 0; k < 3; k++) tcp_out(TF_ACK, T.snd_nxt, 0, 0); nudge = plat_ms(); }
        /* the window reopened but nothing came: the update may have been lost, so repeat it */
        else if (T.was_shut && rx_free() >= T.mss && plat_ms() - nudge > 300) { T.was_shut = 0; tcp_out(TF_ACK, T.snd_nxt, 0, 0); if (T.was_shut) {} nudge = plat_ms(); T.was_shut = 1; }
    }
    if (T.rx_len) {
        int was_full = rx_free() < T.mss;
        u32 k = T.rx_len < max ? T.rx_len : max;
        for (u32 i = 0; i < k; i++) buf[i] = T.rx[(T.rx_head + i) % sizeof T.rx];
        T.rx_head = (T.rx_head + k) % sizeof T.rx; T.rx_len -= k;
        if (was_full) tcp_out(TF_ACK, T.snd_nxt, 0, 0);          /* window update */
        return (int)k;
    }
    if (T.fin) return 0;
    if (T.rst) { terr = "connection reset"; return -1; }
    terr = "receive timed out"; return -1;
}
/* for streams: like tcp_recv, but waits at most `budget` ms and returns -2 when nothing came yet */
static int tcp_recv_some(u8 *buf, u32 max, u32 budget) {
    if (T.state != T_EST && !T.rx_len) { if (T.fin) return 0; terr = T.rst ? "connection reset" : "not connected"; return -1; }
    int r = tcp_recv(buf, max, budget);
    if (r < 0 && !T.rst && T.state == T_EST && terr[0] == 'r' && terr[1] == 'e' && terr[2] == 'c') return -2;   /* "receive timed out" */
    return r;
}
void tcp_close(void) {
    if (T.state == T_EST) {
        u32 fseq = T.snd_nxt; T.snd_nxt++; T.state = T_FIN_WAIT;
        for (int t = 0; t < 3 && sgt(T.snd_nxt, T.snd_una); t++) {
            tcp_out(TF_FIN | TF_ACK, fseq, 0, 0);
            u32 ts = plat_ms(); while (plat_ms() - ts < 500 && sgt(T.snd_nxt, T.snd_una)) if (pump(30, 0) < 0) break;
        }
    }
    T.state = T_CLOSED;
}

#endif
/* ---------------- HTTP/1.1 client: keep-alive, cookies, GET and POST ---------------- */
static int header_has(const u8 *b, u32 n, const char *name, const char *val) {   /* any case */
    int nl = strlen_(name), vl = strlen_(val);
    for (u32 k = 0; k + (u32)nl < n; k++) {
        if (b[k] != '\n') continue;
        int m = 1; for (int c = 0; c < nl && m; c++) { u8 ch = b[k + 1 + c]; if (ch >= 'A' && ch <= 'Z') ch += 32; m = ch == (u8)name[c]; }
        if (!m) continue;
        for (u32 v = k + 1 + (u32)nl; v + (u32)vl <= n && b[v] != '\r' && b[v] != '\n'; v++) {
            int w = 1; for (int c = 0; c < vl && w; c++) { u8 ch = b[v + c]; if (ch >= 'A' && ch <= 'Z') ch += 32; w = ch == (u8)val[c]; }
            if (w) return 1;
        }
    }
    return 0;
}
/* value of the idx-th header `name` ("name:" lower case), trimmed; 1 if found */
static int header_val(const u8 *b, u32 n, const char *name, int idx, char *out, int max) {
    int nl = strlen_(name);
    for (u32 k = 0; k + (u32)nl < n; k++) {
        if (b[k] != '\n') continue;
        int m = 1; for (int c = 0; c < nl && m; c++) { u8 ch = b[k + 1 + c]; if (ch >= 'A' && ch <= 'Z') ch += 32; m = ch == (u8)name[c]; }
        if (!m || idx--) continue;
        u32 v = k + 1 + (u32)nl; while (v < n && (b[v] == ' ' || b[v] == '\t')) v++;
        int o = 0; while (v < n && b[v] != '\r' && b[v] != '\n' && o < max - 1) out[o++] = (char)b[v++];
        out[o] = 0; return 1;
    }
    return 0;
}
static u32 dechunk(u8 *b, u32 n) {                             /* "size CRLF data CRLF ... 0 CRLF", in place */
    u32 r = 0, w = 0;
    for (;;) {
        u32 sz = 0; int digits = 0;
        while (r < n) { u8 c = b[r]; int v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; if (v < 0) break; sz = sz * 16 + (u32)v; r++; digits++; }
        while (r < n && b[r] != '\n') r++;                    /* chunk extensions, CRLF */
        r++;
        if (!digits || !sz || r > n) break;
        if (sz > n - r) sz = n - r;                            /* truncated: keep what arrived */
        memcpy(b + w, b + r, sz); w += sz; r += sz;
        while (r < n && b[r] != '\n') r++; r++;
        if (r >= n) break;
    }
    return w;
}
/* 1 once a chunked body is complete (the zero-size chunk and the blank line after any trailers) */
static int chunks_complete(const u8 *b, u32 n) {
    u32 r = 0;
    for (;;) {
        u32 sz = 0; int digits = 0;
        while (r < n) { u8 c = b[r]; int v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; if (v < 0) break; sz = sz * 16 + (u32)v; r++; digits++; }
        while (r < n && b[r] != '\n') r++;
        if (r >= n || !digits) return 0;
        r++;
        if (!sz) {                                             /* trailers until an empty line */
            for (;;) { if (r + 1 < n && b[r] == '\r' && b[r + 1] == '\n') return 1; if (r < n && b[r] == '\n') return 1;
                       while (r < n && b[r] != '\n') r++; if (r >= n) return 0; r++; }
        }
        if (sz > n || n - r < sz + 2) return 0;
        r += sz; while (r < n && b[r] != '\n') r++; if (r >= n) return 0; r++;
    }
}

/* ---- cookies (kept in memory until the system restarts) ---- */
#define CK_MAX 64
static u8 lc(u8 c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
typedef struct { char dom[64], path[48], name[48], val[400]; u8 host_only, secure, used, http; u32 exp; } Cookie;   /* exp: day number, 0 = this session */
static Cookie jar[CK_MAX]; static int jar_dirty;
static s32 days_from_civil(int y, int m, int d) {           /* days since 1970-01-01 */
    y -= m <= 2; int era = (y >= 0 ? y : y - 399) / 400; int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static s32 today(void) { RtcTime r; plat_rtc(&r); return r.ok && r.year >= 2020 ? days_from_civil(r.year, r.month, r.day) : 0; }
static int expired(const Cookie *c) { s32 t = today(); return c->exp && t && (s32)c->exp < t; }
static u32 parse_expires(const char *v) {                   /* "Wdy, DD Mon YYYY HH:MM:SS GMT" (or with dashes) */
    static const char *const mon = "janfebmaraprmayjunjulaugsepoctnovdec";
    int d = 0, m = 0, y = 0, i = 0;
    while (v[i] && !(v[i] >= '0' && v[i] <= '9')) i++;
    while (v[i] >= '0' && v[i] <= '9') d = d * 10 + (v[i++] - '0');
    while (v[i] == ' ' || v[i] == '-') i++;
    for (int k = 0; k < 12; k++) if (lc((u8)v[i]) == mon[3 * k] && lc((u8)v[i + 1]) == mon[3 * k + 1] && lc((u8)v[i + 2]) == mon[3 * k + 2]) m = k + 1;
    while (v[i] && v[i] != ' ' && v[i] != '-') i++; while (v[i] == ' ' || v[i] == '-') i++;
    while (v[i] >= '0' && v[i] <= '9') y = y * 10 + (v[i++] - '0');
    if (y < 100) y += y < 70 ? 2000 : 1900;
    if (!d || !m || y < 1970) return 0;
    s32 n = days_from_civil(y, m, d); return n > 0 ? (u32)n : 1;
}
static int ieq_n(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if (lc((u8)a[i]) != lc((u8)b[i])) return 0; return 1; }
static int js_asks;                                          /* a page's script is asking */
static int dom_match(const Cookie *c, const char *host) {
    int hl = strlen_(host), dl = strlen_(c->dom);
    if (hl == dl && ieq_n(host, c->dom, hl)) return 1;
    return !c->host_only && hl > dl && host[hl - dl - 1] == '.' && ieq_n(host + hl - dl, c->dom, dl);
}
static void cookie_set(const char *host, const char *path, const char *h) {   /* one Set-Cookie value */
    Cookie c; memset(&c, 0, sizeof c); c.host_only = 1; c.used = 1;
    int i = 0, k = 0;
    while (h[i] == ' ') i++;
    while (h[i] && h[i] != '=' && h[i] != ';' && k < 47) c.name[k++] = h[i++]; c.name[k] = 0;
    if (h[i] != '=' || !k) return;
    i++; k = 0; while (h[i] && h[i] != ';' && k < 399) c.val[k++] = h[i++]; c.val[k] = 0; if (h[i] && h[i] != ';') return;      /* too long to keep: half of it would only confuse the site */
    k = 0; for (; host[k] && k < 63; k++) c.dom[k] = (char)lc((u8)host[k]); c.dom[k] = 0;
    k = 0; { int last = 0; for (int j = 0; path[j] && path[j] != '?'; j++) if (path[j] == '/') last = j; for (; k < last && k < 47; k++) c.path[k] = path[k]; } 
    if (!k) c.path[k++] = '/'; c.path[k] = 0;
    int remove = 0, max_age = 0;
    while (h[i] == ';') {
        i++; while (h[i] == ' ') i++;
        char an[16], av[64]; int a = 0, v = 0;
        while (h[i] && h[i] != '=' && h[i] != ';' && a < 15) an[a++] = (char)lc((u8)h[i++]); an[a] = 0;
        if (h[i] == '=') { i++; while (h[i] && h[i] != ';' && v < 63) av[v++] = h[i++]; }
        av[v] = 0; while (h[i] && h[i] != ';') i++;
        if (!mem_cmp(an, "httponly", 9)) c.http = 1;
        if (!mem_cmp(an, "domain", 7) && v) {
            const char *d = av[0] == '.' ? av + 1 : av; int dl = strlen_(d), hl = strlen_(host);
            if (!(dl <= hl && ieq_n(host + hl - dl, d, dl) && (dl == hl || host[hl - dl - 1] == '.'))) return;   /* not ours */
            k = 0; for (; d[k] && k < 63; k++) c.dom[k] = (char)lc((u8)d[k]); c.dom[k] = 0; c.host_only = 0;
        } else if (!mem_cmp(an, "path", 5) && v && av[0] == '/') { k = 0; for (; av[k] && k < 47; k++) c.path[k] = av[k]; c.path[k] = 0; }
        else if (!mem_cmp(an, "secure", 7)) c.secure = 1;
        else if (!mem_cmp(an, "max-age", 8)) {
            if (av[0] == '0' || av[0] == '-') remove = 1;
            else { u32 sec = 0; for (int q = 0; av[q] >= '0' && av[q] <= '9' && q < 10; q++) sec = sec * 10 + (u32)(av[q] - '0'); s32 t = today(); c.exp = t ? (u32)(t + (s32)(sec / 86400) + 1) : 0; max_age = 1; }
        }
        else if (!mem_cmp(an, "expires", 8) && !max_age) { c.exp = parse_expires(av); if (c.exp && today() && (s32)c.exp < today()) remove = 1; }
    }
    int slot = -1, freeslot = -1;
    for (int j = 0; j < CK_MAX; j++) {
        if (!jar[j].used) { if (freeslot < 0) freeslot = j; continue; }
        if (!mem_cmp(jar[j].name, c.name, 48) && !mem_cmp(jar[j].dom, c.dom, 64) && !mem_cmp(jar[j].path, c.path, 48)) slot = j;
    }
    if (js_asks && (c.http || (slot >= 0 && jar[slot].http))) return;
    if (remove) { if (slot >= 0) { jar[slot].used = 0; jar_dirty = 1; } return; }
    if (slot < 0) slot = freeslot;
    if (slot < 0) { static int turn; for (int j = 0; j < CK_MAX && slot < 0; j++) if (expired(&jar[j])) slot = j;      /* full: one that ran out, one for this session only, or each in its turn */
                    for (int j = 0; j < CK_MAX && slot < 0; j++) { int q = (turn + j) % CK_MAX; if (!jar[q].exp) slot = q; }
                    if (slot < 0) slot = turn; turn = (slot + 1) % CK_MAX; }
    if (mem_cmp(&jar[slot], &c, sizeof c)) { jar[slot] = c; jar_dirty = 1; }
}
static void cookie_header(const char *host, const char *path, int secure, char *out, int max) {
    out[0] = 0; int n = 0;
    for (int j = 0; j < CK_MAX; j++) {
        const Cookie *c = &jar[j];
        if (js_asks && c->http) continue;
        if (!c->used || !dom_match(c, host) || (c->secure && !secure) || expired(c)) continue;
        int pl = strlen_(c->path); if (pl > 1 && (mem_cmp(path, c->path, pl) || (path[pl] && path[pl] != '/' && path[pl] != '?' && c->path[pl - 1] != '/'))) continue;
        if (strlen_(out) + strlen_(c->name) + strlen_(c->val) + 4 >= max) break;
        if (n++) cat_(out, "; ");
        cat_(out, c->name); cat_(out, "="); cat_(out, c->val);
    }
}
/* document.cookie: without the ones marked HttpOnly, which scripts may neither see nor replace */
void http_cookie_js_get(const char *host, const char *path, int secure, char *out, int max) { js_asks = 1; cookie_header(host, path, secure, out, max); js_asks = 0; }
void http_cookie_js_set(const char *host, const char *path, const char *line, int secure) { (void)secure; js_asks = 1; cookie_set(host, path, line); js_asks = 0; }
int http_cookie_count(void) { int n = 0; for (int j = 0; j < CK_MAX; j++) n += jar[j].used; return n; }
void http_cookies_clear(void) { memset(jar, 0, sizeof jar); jar_dirty = 1; }
int http_cookies_dirty(void) { return jar_dirty; }
/* one cookie per line: domain, path, name, value, host-only, secure, expiry day (tab-separated) */
u32 http_cookies_save(char *out, u32 max) {
    out[0] = 0; u32 n = 0; jar_dirty = 0;
    #define CADD(str) do { const char *q_ = (str); while (*q_ && n + 1 < max) out[n++] = *q_++; out[n] = 0; } while (0)
    CADD("# Halcyon cookies (sign-ins). Delete this file to sign out everywhere.\n");
    for (int j = 0; j < CK_MAX; j++) {
        const Cookie *c = &jar[j]; char t[12];
        if (!c->used || expired(c)) continue;
        if (n + strlen_(c->dom) + strlen_(c->path) + strlen_(c->name) + strlen_(c->val) + 40 >= max) break;
        CADD(c->dom); CADD("\t"); CADD(c->path); CADD("\t"); CADD(c->name); CADD("\t"); CADD(c->val); CADD("\t");
        CADD(c->host_only ? "1" : "0"); CADD("\t"); CADD(c->secure ? "1" : "0"); CADD("\t"); itoa_((int)c->exp, t); CADD(t); if (c->http) CADD("\t1"); CADD("\n");
    }
    return n;
}
void http_cookies_load(const char *t, u32 len) {
    memset(jar, 0, sizeof jar); int j = 0; u32 i = 0;
    while (i < len && j < CK_MAX) {
        u32 e = i; while (e < len && t[e] != '\n') e++;
        if (t[i] != '#' && e > i) {
            Cookie c; memset(&c, 0, sizeof c); char *f[4] = { c.dom, c.path, c.name, c.val }; int lim[4] = { 63, 47, 47, 399 }, fld = 0, k = 0; u32 num[4] = {0, 0, 0, 0};
            for (u32 q = i; q < e; q++) {
                if (t[q] == '\t') { fld++; k = 0; continue; }
                if (t[q] == '\r') continue;
                if (fld < 4) { if (k < lim[fld]) { f[fld][k++] = t[q]; f[fld][k] = 0; } }
                else if (fld < 8 && t[q] >= '0' && t[q] <= '9') num[fld - 4] = num[fld - 4] * 10 + (u32)(t[q] - '0');
            }
            c.host_only = (u8)num[0]; c.secure = (u8)num[1]; c.exp = num[2]; c.http = (u8)num[3]; c.used = 1;
            if (fld >= 6 && c.name[0] && c.dom[0] && !expired(&c)) jar[j++] = c;
        }
        i = e + 1;
    }
    jar_dirty = 0;
}

/* ---- one request ---- */
char http_location[2200];
char http_auth[2100];                                   /* e.g. "Authorization: Bearer ...\r\n" for the next requests ("" = none) */
char http_ctype[64];
static struct { char host[96]; u16 port; int secure, alive; } conn;
void http_close(void) { if (conn.alive) { if (conn.secure) tls_close(); else tcp_close(); } conn.alive = 0; }
/* ---- HTTP proxies: a primary and a secondary, for plain http:// only ---- */
static struct { int on; char host[2][96]; u16 port[2]; u32 fail_ms[2]; int failed[2]; } px;
static int proxy_parse(const char *s, char *host, u16 *port) {      /* "host:port" (port 8080 if missing) */
    int k = 0; while (*s == ' ') s++;
    if (!mem_cmp(s, "http://", 7)) s += 7;
    while (*s && *s != ':' && *s != '/' && *s != ' ' && k < 95) host[k++] = *s++; host[k] = 0;
    u32 p = 0; if (*s == ':') { s++; while (*s >= '0' && *s <= '9') p = p * 10 + (u32)(*s++ - '0'); }
    *port = (u16)(p && p < 65536 ? p : 8080);
    return k > 0;
}
void http_proxy_set(int on, const char *primary, const char *secondary) {
    memset(&px, 0, sizeof px); px.on = on;
    if (!proxy_parse(primary ? primary : "", px.host[0], &px.port[0])) px.host[0][0] = 0;
    if (!proxy_parse(secondary ? secondary : "", px.host[1], &px.port[1])) px.host[1][0] = 0;
}
int http_no_home;                                                   /* a page's script asks: a plain http name that leads into the home network is refused (https: the certificate sees to that) */
int http_no_cookies;                                                /* neither sent nor kept: what a page's script asks of another site */
const char *http_accept;                                            /* another Accept line (0: the usual one) */
char *http_heads; u32 http_heads_max;                               /* the reply's header lines go here in full (0: nowhere) */
int http_keepable;                                                  /* the last reply may be kept on the card: no cookies went with the question or came back, and the site didn't say no */
int http_as_browser;                                                /* the Web program is asking (many sites serve only names that begin like this) */
int http_proxy_used = -1;                                          /* 0 primary, 1 secondary, -1 none (last request) */
static int proxy_pick(void) {                                       /* the primary, unless it failed in the last minute */
    if (!px.on) return -1;
    int have0 = px.host[0][0] != 0, have1 = px.host[1][0] != 0;
    if (have0 && !(px.failed[0] && plat_ms() - px.fail_ms[0] < 60000)) return 0;
    if (have1) return 1;
    return have0 ? 0 : -1;
}
/* Where a reply's headers end: "\r\n\r\n" normally, but also a bare "\n\n" (some older servers).
 * Returns the body's offset (0 = not yet), and the header length in *hl. */
static u32 head_end(const u8 *b, u32 n, u32 *hl) {
    for (u32 i = 0; i + 1 < n; i++) {
        if (b[i] != '\n') continue;
        if (b[i + 1] == '\n') { *hl = i; return i + 2; }
        if (i + 2 < n && b[i + 1] == '\r' && b[i + 2] == '\n') { *hl = i; return i + 3; }
    }
    return 0;
}
char http_last_request[700], http_last_headers[1200];          /* for View source */
static int sent_cookies;                                        /* with the last question */
static int old_style;                                           /* HTTP/1.0, no keep-alive, no gzip (a retry through a proxy) */
static int tls_was_up;                                          /* the last request got as far as a secure connection */
static int http_request1(const char *method, const char *host, u16 port, const char *path, const u8 *body, u32 blen, const char *ctype,
                 u8 *buf, u32 max, u32 *len, int secure, void (*log)(int, const char *));
int http_request(const char *method, const char *host, u16 port, const char *path, const u8 *body, u32 blen, const char *ctype,
                 u8 *buf, u32 max, u32 *len, int secure, void (*log)(int, const char *)) {
    old_style = 0;
    tls_was_up = 0;
    int st = http_request1(method, host, port, path, body, blen, ctype, buf, max, len, secure, log);
    if (secure && st == 0 && tls_was_up && tls_version() == 13) {    /* connected over TLS 1.3, but no reply: try TLS 1.2 */
        LOG(0, put("No reply over TLS 1.3: trying TLS 1.2"));
        http_close(); tls_prefer12(host); tls_was_up = 0;
        st = http_request1(method, host, port, path, body, blen, ctype, buf, max, len, secure, log);
    }
    if (st == 200 && !*len && http_proxy_used >= 0) {                /* an empty answer from a proxy: ask the 1990s way */
        LOG(0, put("Empty reply from the proxy; asking again (HTTP/1.0)"));
        http_close(); old_style = 1;
        st = http_request1(method, host, port, path, body, blen, ctype, buf, max, len, secure, log);
        old_style = 0;
    }
    return st;
}
/* Connect to host (or through a proxy: the primary, then the secondary). Returns 1 connected,
 * 0 failed, -1 TLS failed, -2 certificate not trusted. *pi: proxy used (-1 none). */
static int conn_open(const char *host, u16 port, int secure, int *pi, void (*log)(int, const char *)) {
    const char *chost = *pi >= 0 ? px.host[*pi] : host; u16 cport = *pi >= 0 ? px.port[*pi] : port;
    u8 ip[4]; int ok; u32 t0 = 0;
    for (;;) {                                               /* with a proxy: primary, then secondary */
        ok = net_dns(chost, ip, log);
        if (ok) { LOG(1, put(chost); put(" is "); puti(ip)); }
        if (ok && http_no_home && !secure && *pi < 0 && (ip[0] == 0 || ip[0] == 10 || ip[0] == 127 || (ip[0] == 192 && ip[1] == 168) || (ip[0] == 172 && (ip[1] & 0xF0) == 16) || (ip[0] == 169 && ip[1] == 254) || (ip[0] == 100 && (ip[1] & 0xC0) == 64))) { LOG(0, put("Refused: a page's script may not reach the home network")); return 0; }
        t0 = plat_ms();
        if (ok && secure) break;
        if (ok) { ok = tcp_connect(ip, cport, 8000); if (!ok) LOG(0, put("Connect failed: "); put(terr)); }
        if (ok || *pi < 0) break;
        px.failed[*pi] = 1; px.fail_ms[*pi] = plat_ms();
        if (*pi == 0 && px.host[1][0]) {
            *pi = 1; chost = px.host[1]; cport = px.port[1]; http_proxy_used = 1;
            LOG(0, put("Primary proxy unreachable: trying the secondary")); continue;
        }
        LOG(0, put(*pi == 1 ? "Secondary proxy unreachable too" : "Proxy unreachable")); break;
    }
    if (!ok) return 0;
    if (*pi >= 0) { px.failed[*pi] = 0; LOG(1, put(*pi ? "Via the secondary proxy " : "Via the primary proxy "); put(chost)); }
    if (secure) {
        if (!tls_connect(host, ip, port, secure == 2, log)) return tls_cert_failed() ? -2 : -1;
        tls_was_up = 1;
        LOG(1, put("Secure connection in "); putn(plat_ms() - t0); put(" ms"));
    } else LOG(1, put("Connected ("); putn(plat_ms() - t0); put(" ms), sending request"));
    int k = 0; for (; chost[k] && k < 95; k++) conn.host[k] = chost[k]; conn.host[k] = 0;
    conn.port = cport; conn.secure = secure; conn.alive = 1;
    return 1;
}
#define REQ_MAX 8192
static char req[REQ_MAX];
/* The request's head. extra: more header lines ("Name: value\r\n"), or 0 */
static void build_request(const char *method, const char *host, u16 port, const char *path, int pi, int secure,
                          const u8 *body, u32 blen, const char *ctype, const char *extra) {
    static char abs_url[2600], ck[2400];
    if (pi >= 0) { abs_url[0] = 0; cat_(abs_url, "http://"); cat_(abs_url, host); if (port != 80) { char t[8]; itoa_(port, t); cat_(abs_url, ":"); cat_(abs_url, t); } cat_(abs_url, path[0] ? path : "/"); }
    req[0] = 0;
    cat_n(req, REQ_MAX, method); cat_n(req, REQ_MAX, " "); cat_n(req, REQ_MAX, pi >= 0 ? abs_url : path[0] ? path : "/"); cat_n(req, REQ_MAX, old_style ? " HTTP/1.0\r\nHost: " : " HTTP/1.1\r\nHost: "); cat_n(req, REQ_MAX, host);
    if ((secure && port != 443) || (!secure && port != 80)) { char t[8]; itoa_(port, t); cat_n(req, REQ_MAX, ":"); cat_n(req, REQ_MAX, t); }
    if (http_agent) { cat_n(req, REQ_MAX, "\r\nUser-Agent: "); cat_n(req, REQ_MAX, http_agent); }
    else cat_n(req, REQ_MAX, pi >= 0 ? "\r\nUser-Agent: Mozilla/4.0 (compatible; Halcyon " HALCYON_VER "; Nintendo 3DS)" : http_as_browser ? "\r\nUser-Agent: Mozilla/5.0 (Nintendo 3DS; Mobile) Halcyon/" HALCYON_VER : "\r\nUser-Agent: Halcyon/" HALCYON_VER " (Nintendo 3DS homebrew; bare metal)");
    cat_n(req, REQ_MAX, "\r\nAccept: "); cat_n(req, REQ_MAX, http_accept ? http_accept : "text/html, text/plain, image/png, image/jpeg, image/gif, image/webp, */*;q=0.5"); cat_n(req, REQ_MAX, "\r\n");
    if (extra) cat_n(req, REQ_MAX, extra);
    if (!extra || extra == http_auth) cat_n(req, REQ_MAX, old_style ? "Connection: close\r\n" : "Accept-Encoding: gzip\r\nConnection: keep-alive\r\n");
    cookie_header(host, path[0] ? path : "/", secure != 0, ck, sizeof ck); if (http_no_cookies) ck[0] = 0;
    sent_cookies = ck[0] != 0;
    if (ck[0]) { cat_n(req, REQ_MAX, "Cookie: "); cat_n(req, REQ_MAX, ck); cat_n(req, REQ_MAX, "\r\n"); }
    if (body) { char t[12]; cat_n(req, REQ_MAX, "Content-Type: "); cat_n(req, REQ_MAX, ctype ? ctype : "application/x-www-form-urlencoded"); cat_n(req, REQ_MAX, "\r\nContent-Length: "); itoa_((int)blen, t); cat_n(req, REQ_MAX, t); cat_n(req, REQ_MAX, "\r\n"); }
    cat_n(req, REQ_MAX, "\r\n");
    { int k = 0; for (; req[k] && k + 1 < (int)sizeof http_last_request; k++) http_last_request[k] = req[k] == '\r' ? ' ' : req[k]; http_last_request[k] = 0; }
}
static void stream_interrupt(void);
static int http_request1(const char *method, const char *host, u16 port, const char *path, const u8 *body, u32 blen, const char *ctype,
                 u8 *buf, u32 max, u32 *len, int secure, void (*log)(int, const char *)) {
    *len = 0;
    stream_interrupt();                                       /* one connection at a time: a video download pauses */
    #define C_SEND(d, n) (secure ? tls_send(d, n) : tcp_send(d, n))
    #define C_RECV(b, m, t) (secure ? tls_recv(b, m, t) : tcp_recv(b, m, t))
    #define C_ERR() (secure ? tls_error() : terr)
    /* through a proxy: connect to it, and ask for the full address */
    int pi = secure ? -1 : proxy_pick();
    const char *chost = pi >= 0 ? px.host[pi] : host; u16 cport = pi >= 0 ? px.port[pi] : port;
    http_proxy_used = pi;
    int reuse = conn.alive && conn.port == cport && conn.secure == secure && !mem_cmp(conn.host, chost, strlen_(chost) + 1);
    if (!reuse) http_close();
    u32 got = 0, hdr = 0, hlen = 0, t0 = 0; int status = 0;
    for (int attempt = 0; attempt < 2; attempt++) {
        if (!reuse) {
            int r = conn_open(host, port, secure, &pi, log);
            if (r <= 0) return r;
        }
        build_request(method, host, port, path, pi, secure, body, blen, ctype, http_auth[0] ? http_auth : 0);
        int ok = C_SEND((const u8 *)req, (u32)strlen_(req)) >= 0 && (!body || !blen || C_SEND(body, blen) >= 0);
        got = 0; hdr = 0; hlen = 0; status = 0; t0 = plat_ms();
        int clen = -1, chunked = 0, close_after = 0, complete = 0, failed = !ok;
        while (ok) {
            if (got >= max) break;
            int r = C_RECV(buf + got, max - got, 30000);
            if (r == 0) { complete = !hdr || (clen < 0 && !chunked); break; }       /* closed: complete if length was "until close" */
            if (r < 0) { failed = 1; break; }
            got += (u32)r;
            if (!hdr) {
                u32 i, be = head_end(buf, got, &i);
                if (!be) continue;
                if (got > 12 && buf[0] == 'H' && buf[4] == '/') { u32 k = 9; status = 0; while (k < got && buf[k] >= '0' && buf[k] <= '9') status = status * 10 + (buf[k++] - '0'); }
                if (status == 100) { memcpy(buf, buf + be, got - be); got -= be; continue; }   /* 100 Continue */
                hdr = be; hlen = i;
                char v[24]; if (header_val(buf, i, "content-length:", 0, v, sizeof v)) { clen = 0; for (int q = 0; v[q] >= '0' && v[q] <= '9'; q++) clen = clen > 200000000 ? 2000000000 : clen * 10 + (v[q] - '0'); }
                chunked = header_has(buf, i, "transfer-encoding:", "chunked");
                close_after = header_has(buf, i, "connection:", "close") || buf[7] == '0';         /* HTTP/1.0 reply */
                if (status == 204 || status == 304 || (status >= 100 && status < 200) || !mem_cmp(method, "HEAD", 4)) clen = 0;
            }
            if (hdr && clen >= 0 && got - hdr >= (u32)clen) { complete = 1; break; }
            if (hdr && chunked && chunks_complete(buf + hdr, got - hdr)) { complete = 1; break; }
        }
        if (reuse && !got && attempt == 0) {                   /* the kept connection had gone stale: reconnect once */
            http_close(); reuse = 0; LOG(1, put("Reconnecting...")); continue;
        }
        if (failed && !got) { LOG(0, put("Receive failed: "); put(C_ERR())); }
        conn.alive = complete && !close_after && hdr && got < max;
        if (!conn.alive) { if (secure) tls_close(); else tcp_close(); }
        break;
    }
    u32 dt = plat_ms() - t0;
    LOG(1, put("Received "); putn(got); put(" bytes in "); putn(dt); put(" ms"); if (reuse) put(" (same connection)");
           if (dt > 50 && got > 2048) { put(" ("); putn(got / dt); put(" KB/s)"); });
    if (!hdr) {
        u32 hl, be = head_end(buf, got, &hl);
        if (be) { hdr = be; hlen = hl; if (got > 12 && buf[0] == 'H' && buf[4] == '/') { u32 k = 9; status = 0; while (k < got && buf[k] >= '0' && buf[k] <= '9') status = status * 10 + (buf[k++] - '0'); } }
        else if (got && mem_cmp(buf, "HTTP/", 5)) { hdr = 0; hlen = 0; status = 200; }            /* no headers at all (HTTP/0.9 style): all page */
        else { hdr = got; hlen = got; }
    }
    u32 i = hlen;
    { u32 k = 0; for (; k < i && k + 1 < sizeof http_last_headers; k++) http_last_headers[k] = buf[k] == '\r' ? ' ' : (char)buf[k]; http_last_headers[k] = 0; }
    if (http_heads) { u32 k = 0; for (u32 q = 0; q < i && k + 1 < http_heads_max; q++) if (buf[q] != '\r') http_heads[k++] = buf[q] ? (char)buf[q] : ' '; http_heads[k] = 0; }
    http_location[0] = 0; header_val(buf, i, "location:", 0, http_location, sizeof http_location);
    http_ctype[0] = 0; header_val(buf, i, "content-type:", 0, http_ctype, sizeof http_ctype);
    if (!http_no_cookies) { static char sc[900]; for (int k = 0; k < 40 && header_val(buf, i, "set-cookie:", k, sc, sizeof sc); k++) cookie_set(host, path[0] ? path : "/", sc); }
    { char sc[8]; http_keepable = !sent_cookies && !header_has(buf, i, "cache-control:", "no-store") && !header_has(buf, i, "cache-control:", "private") && !header_val(buf, i, "set-cookie:", 0, sc, sizeof sc); }
    int chunked = header_has(buf, i, "transfer-encoding:", "chunked"), gz = header_has(buf, i, "content-encoding:", "gzip");
    u32 bodyoff = hdr <= got ? hdr : got;
    memcpy(buf, buf + bodyoff, got - bodyoff);
    *len = got - bodyoff;
    if (chunked) *len = dechunk(buf, *len);
    if (gz && *len) {                                          /* inflate into scratch memory, then back */
        u32 hs; u8 *h = plat_heap(&hs), *scr = h + (16u << 20);
        if (buf < scr + max && buf + max > scr) scr = h + (30u << 20);   /* the caller's buffer is there (Weather, News): unzip elsewhere */
        if (h && hs >= (u32)(scr - h) + max && !(buf < scr + max && buf + max > scr)) {
            int r = gzip_decode(buf, *len, scr, max);
            if (r > 0) { memcpy(buf, scr, (u32)r); LOG(1, put("Unzipped "); putn(*len); put(" -> "); putn((u32)r); put(" bytes")); *len = (u32)r; }
            else LOG(0, put("Could not unzip the page"));
        }
    }
    return status;
}
int http_get(const char *host, u16 port, const char *path, u8 *buf, u32 max, u32 *len, int secure, void (*log)(int, const char *)) {
    return http_request("GET", host, port, path, 0, 0, 0, buf, max, len, secure, log);
}

/* ---------------- streaming downloads (Video) ----------------
 * A plain-http GET whose body is read a little at a time between screen frames. It uses the
 * one TCP connection, so any other request first interrupts it (http_stream_state says so). */
static struct { int on, chunked, interrupted, secure; u32 got, clen_known; s32 left_chunk; int chunk_state, keep; u8 hb[8192]; u32 hn, hpos; } sx;
u32 http_stream_total, http_stream_start;
int http_stream_status;
void (*http_stream_hook)(void);
char http_stream_referer[256];
const u8 *http_stream_body; u32 http_stream_blen; const char *http_stream_head;
u32 http_stream_to; int http_stream_keep; const char *http_agent;
static void stream_interrupt(void) { if (sx.on) { sx.on = 0; sx.interrupted = 1; tcp_close(); conn.alive = 0; if (http_stream_hook) http_stream_hook(); } }
int http_stream_state(void) { return sx.on ? 1 : sx.interrupted ? 2 : 0; }   /* 1 open, 2 interrupted by another request */
void http_stream_take(void) { stream_interrupt(); }
void http_stream_close(void) { if (sx.on) { if (sx.secure) tls_close(); else tcp_close(); conn.alive = 0; } sx.on = 0; sx.interrupted = 0; }
static void http_stream_close_raw(void) { if (sx.secure) tls_close(); else tcp_close(); conn.alive = 0; }
static int s_send(const u8 *d, u32 n) { return sx.secure ? tls_send(d, n) : tcp_send(d, n); }
int http_stream_open(const char *host, u16 port, const char *path, u32 from, void (*log)(int, const char *)) { return http_stream_open2(host, port, path, from, 0, log); }
/* secure: 1 https (the certificate checked), 0 plain http (through the proxies, when on) */
int http_stream_open2(const char *host, u16 port, const char *path, u32 from, int secure, void (*log)(int, const char *)) {
    const u8 *body = http_stream_body; u32 blen = http_stream_blen; const char *head = http_stream_head; http_stream_body = 0; http_stream_head = 0;
    http_stream_close();
    old_style = 0; sx.secure = secure;
    int pi = secure ? -1 : proxy_pick(); http_proxy_used = pi;
    int again = !body && !head && http_stream_keep && pi < 0 && conn.alive && conn.port == port && conn.secure == secure && !mem_cmp(conn.host, host, strlen_(host) + 1);
retry:
    if (!again) { http_close(); if (conn_open(host, port, secure, &pi, log) <= 0) return secure ? -1 : 0; }
    static char extra[600];
    extra[0] = 0;
    if (from || http_stream_to) { char t[12]; cat_(extra, "Range: bytes="); itoa_((int)from, t); cat_(extra, t); cat_(extra, "-"); if (http_stream_to) { itoa_((int)http_stream_to, t); cat_(extra, t); } cat_(extra, "\r\n"); }
    if (http_stream_referer[0]) { cat_(extra, "Referer: "); cat_(extra, http_stream_referer); cat_(extra, "\r\n"); }   /* the page the player was on */
    cat_(extra, http_stream_keep ? "Connection: keep-alive\r\n" : "Connection: close\r\n");
    if (head) cat_(extra, head);
    build_request(body ? "POST" : "GET", host, port, path, pi, secure, body, blen, "application/json", extra);
    int sent = s_send((const u8 *)req, (u32)strlen_(req)); if (head) { memset(req, 0, sizeof req); memset(extra, 0, sizeof extra); http_last_request[0] = 0; }      /* a secret isn't left lying about */
    for (u32 at = 0; sent >= 0 && body && at < blen; at += 8192) { sent = s_send(body + at, blen - at > 8192 ? 8192 : blen - at); }
    if (sent < 0) { if (again) { again = 0; goto retry; } LOG(0, put("Send failed: "); put(terr)); http_stream_close_raw(); return 0; }
    /* the reply's head */
    u32 n = 0, be = 0, hl = 0, t0 = plat_ms();
    while (!be) {
        if (n >= sizeof sx.hb) { LOG(0, put("Reply headers too long")); http_stream_close_raw(); return 0; }
        int r = sx.secure ? tls_recv(sx.hb + n, sizeof sx.hb - n, 20000) : tcp_recv(sx.hb + n, sizeof sx.hb - n, 20000);
        if (r <= 0 && again && !n) { again = 0; goto retry; }                    /* the kept connection had been closed meanwhile */
        if (r <= 0) { LOG(0, put(r ? "Receive failed: " : "Closed before replying"); if (r) put(terr)); http_stream_close_raw(); return 0; }
        n += (u32)r; be = head_end(sx.hb, n, &hl);
        if (!be && n > 12 && mem_cmp(sx.hb, "HTTP/", 5)) { be = 0; hl = 0; break; }   /* no headers at all */
        if (plat_ms() - t0 > 30000) break;
    }
    int status = 200;
    if (n > 12 && !mem_cmp(sx.hb, "HTTP/", 5)) { u32 k = 9; status = 0; while (k < n && sx.hb[k] >= '0' && sx.hb[k] <= '9') status = status * 10 + (sx.hb[k++] - '0'); }
    { u32 k = 0; for (; k < hl && k + 1 < sizeof http_last_headers; k++) http_last_headers[k] = sx.hb[k] == '\r' ? ' ' : (char)sx.hb[k]; http_last_headers[k] = 0; }
    http_location[0] = 0; header_val(sx.hb, hl, "location:", 0, http_location, sizeof http_location);
    http_ctype[0] = 0; header_val(sx.hb, hl, "content-type:", 0, http_ctype, sizeof http_ctype);
    { static char sc[900]; for (int k = 0; k < 40 && header_val(sx.hb, hl, "set-cookie:", k, sc, sizeof sc); k++) cookie_set(host, path[0] ? path : "/", sc); }
    char v[64]; u32 clen = 0; int have_len = 0;
    if (header_val(sx.hb, hl, "content-length:", 0, v, sizeof v)) { have_len = 1; for (int q = 0; v[q] >= '0' && v[q] <= '9'; q++) clen = clen * 10 + (u32)(v[q] - '0'); }
    http_stream_start = 0; http_stream_total = 0;
    if (status == 206 && header_val(sx.hb, hl, "content-range:", 0, v, sizeof v)) {      /* "bytes a-b/total" */
        int q = 0; while (v[q] && (v[q] < '0' || v[q] > '9')) q++;
        u32 a = 0; while (v[q] >= '0' && v[q] <= '9') a = a * 10 + (u32)(v[q++] - '0');
        while (v[q] && v[q] != '/') q++;
        u32 tot = 0; if (v[q] == '/') { q++; while (v[q] >= '0' && v[q] <= '9') tot = tot * 10 + (u32)(v[q++] - '0'); }
        http_stream_start = a; http_stream_total = have_len && http_stream_to ? a + clen : tot ? tot : (have_len ? a + clen : 0);
    } else if (have_len) http_stream_total = clen;
    sx.chunked = header_has(sx.hb, hl, "transfer-encoding:", "chunked");
    if (sx.chunked) http_stream_total = 0;
    sx.keep = http_stream_keep && pi < 0 && have_len && !sx.chunked && !header_has(sx.hb, hl, "connection:", "close");
    sx.chunk_state = 0; sx.left_chunk = 0;
    sx.hpos = be; sx.hn = n;                        /* body bytes that came with the head */
    sx.on = 1; sx.interrupted = 0; sx.got = 0;
    http_stream_status = status;
    LOG(1, put("Video reply "); putn((u32)status); if (http_stream_total) { put(", "); putn(http_stream_total / 1024); put(" KB"); });
    return status;
}
/* raw body bytes: those left from the head first, then the connection */
static int raw_read(u8 *buf, u32 max, u32 budget) {
    if (sx.hpos < sx.hn) {
        u32 k = sx.hn - sx.hpos; if (k > max) k = max;
        memcpy(buf, sx.hb + sx.hpos, k); sx.hpos += k; return (int)k;
    }
    return sx.secure ? tls_recv_some(buf, max, budget) : tcp_recv_some(buf, max, budget);
}
/* >0 bytes of the file, 0 = the file is complete, -1 = failed, -2 = nothing yet (call again) */
int http_stream_read(u8 *buf, u32 max, u32 budget_ms) {
    if (!sx.on) return -1;
    if (http_stream_total && http_stream_start + sx.got >= http_stream_total) { if (sx.keep) { sx.on = 0; sx.interrupted = 0; } else http_stream_close(); return 0; }      /* (kept: the next part can follow on the same connection) */
    if (!sx.chunked) {
        if (http_stream_total && max > http_stream_total - http_stream_start - sx.got) max = http_stream_total - http_stream_start - sx.got;
        int r = raw_read(buf, max, budget_ms);
        if (r > 0) sx.got += (u32)r;
        if (r == 0) { int complete = !http_stream_total || http_stream_start + sx.got >= http_stream_total; http_stream_close(); return complete ? 0 : -1; }
        if (r == -1) { http_stream_close_raw(); sx.on = 0; sx.interrupted = 1; }
        return r;
    }
    /* chunked: "size CRLF data CRLF ... 0 CRLF CRLF" */
    u32 out = 0; u32 t0 = plat_ms();
    while (out < max) {
        if (sx.chunk_state == 1 && sx.left_chunk > 0) {
            u32 k = max - out; if (k > (u32)sx.left_chunk) k = (u32)sx.left_chunk;
            int r = raw_read(buf + out, k, out ? 0 : budget_ms);
            if (r <= 0) { if (r == -2 || out) break; http_stream_close(); return -1; }
            out += (u32)r; sx.left_chunk -= r; sx.got += (u32)r;
            if (!sx.left_chunk) sx.chunk_state = 2;
            continue;
        }
        u8 c; int r = raw_read(&c, 1, plat_ms() - t0 < budget_ms ? budget_ms : 0);
        if (r <= 0) { if (r == -2 || out) break; http_stream_close(); return out ? (int)out : -1; }
        if (sx.chunk_state == 2) { if (c == '\n') { sx.chunk_state = 0; sx.left_chunk = 0; } continue; }   /* CRLF after data */
        if (sx.chunk_state == 3) { if (c == '\n') { sx.chunk_state = sx.left_chunk ? 1 : 4; if (sx.chunk_state == 4) { http_stream_close(); return out ? (int)out : 0; } } continue; }
        int hv = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (hv >= 0 && sx.left_chunk < 0x1000000) sx.left_chunk = sx.left_chunk * 16 + hv;
        else if (c == '\n') { sx.chunk_state = sx.left_chunk ? 1 : 4; if (!sx.left_chunk) { http_stream_close(); return out ? (int)out : 0; } }
        else sx.chunk_state = 3;                                       /* extension: skip to the line's end */
    }
    return out ? (int)out : -2;
}
