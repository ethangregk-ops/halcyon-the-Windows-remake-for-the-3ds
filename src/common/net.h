#ifndef HALCYON_NET_H
#define HALCYON_NET_H
#include "gfx.h"
/* Halcyon's small IPv4 stack: ARP, IPv4, UDP, ICMP echo and a DHCP client. */
typedef struct {
    u8 ip[4], mask[4], gw[4], dns[4], server[4];
    u32 lease;
    u8 gw_mac[6]; int have_gw_mac, up;
} NetCfg;
extern NetCfg net_cfg;
int  net_dhcp(void (*log)(int ok, const char *msg));                         /* 1 = configured */
int  net_ping(const u8 ip[4], int count, void (*log)(int ok, const char *msg));   /* replies received */
void net_poll(u32 ms);                                                       /* answer ARP / ping while idle */
void ip_str(const u8 ip[4], char *out);

/* DNS (A records) */
int  net_dns(const char *name, u8 ip[4], void (*log)(int ok, const char *msg));   /* 1 found, 0 not found/failed */
/* One TCP connection at a time (active open). */
int  tcp_connect(const u8 ip[4], u16 port, u32 timeout_ms);   /* 1 = established */
int  tcp_send(const u8 *data, u32 n);                         /* bytes sent and acknowledged, -1 on error */
int  tcp_recv(u8 *buf, u32 max, u32 timeout_ms);              /* >0 bytes, 0 closed by peer, -1 error/timeout */
void tcp_close(void);
extern void (*net_line_hook)(void);                           /* told once when another connection is about to replace the open one */
const char *tcp_error(void);
/* HTTP/1.1 with keep-alive (one kept connection) and in-memory cookies. Returns the status
 * code (0 on failure); the body (de-chunked, un-gzipped) is copied to buf. */
extern char http_location[2200];   /* Location header of the last response */
int  http_get(const char *host, u16 port, const char *path, u8 *buf, u32 max, u32 *len, int secure, void (*log)(int ok, const char *msg));   /* secure: 1 = https, 2 = https allowing an untrusted certificate. -1: TLS failed, -2: certificate not trusted */
extern char http_auth[2100];                     /* an extra header line for requests, with \r\n ("" = none) */
int  http_request(const char *method, const char *host, u16 port, const char *path, const u8 *body, u32 blen, const char *ctype,
                  u8 *buf, u32 max, u32 *len, int secure, void (*log)(int ok, const char *msg));   /* body: POST data, or 0 */
void http_close(void);
/* Proxies for plain http:// (e.g. Protoweb): "host:port" each; the secondary is used when the
 * primary can't be reached (and for a minute after it failed). https:// always goes direct. */
void http_proxy_set(int on, const char *primary, const char *secondary);
extern int http_no_home;
extern int http_no_cookies; extern const char *http_accept; extern char *http_heads; extern u32 http_heads_max;   /* for pages' scripts: see net.c */
void http_cookie_js_get(const char *host, const char *path, int secure, char *out, int max);
void http_cookie_js_set(const char *host, const char *path, const char *line, int secure);
extern int http_as_browser;                    /* set while the Web program asks */
extern int http_proxy_used;                    /* last request: 0 primary, 1 secondary, -1 direct */            /* drop the kept connection */
int  http_cookie_count(void);
void http_cookies_clear(void);
int  http_cookies_dirty(void);                 /* changed since the last save */
u32  http_cookies_save(char *out, u32 max);    /* as text, for the SD card */
void http_cookies_load(const char *text, u32 len);
extern char http_ctype[64];
extern int http_keepable;
extern char http_last_request[700], http_last_headers[1200];   /* the last request sent and reply headers received */                    /* Content-Type of the last response */
/* Streaming download (plain http, through the proxies too): Video reads a file while it plays.
 * from: first byte wanted (a Range request when not 0). Returns the status (0 = failed). */
int  http_stream_open(const char *host, u16 port, const char *path, u32 from, void (*log)(int ok, const char *msg));
int  http_stream_open2(const char *host, u16 port, const char *path, u32 from, int secure, void (*log)(int ok, const char *msg));   /* secure 1: https; -1 TLS failed */
int  http_stream_read(u8 *buf, u32 max, u32 budget_ms);   /* >0 bytes, 0 complete, -1 failed, -2 nothing yet */
void http_stream_close(void);
void http_stream_take(void);                   /* another program needs the line: the stream stops, its owner is told */
int  http_stream_state(void);                  /* 0 closed, 1 open, 2 interrupted (another request needed the line) */
/* for one http_stream_open2 (then forgotten): send this as a POST; an extra header, "Name: value\r\n", which may be a secret */
extern const u8 *http_stream_body; extern u32 http_stream_blen; extern const char *http_stream_head;
extern u32 http_stream_to; extern int http_stream_keep;   /* the last byte wanted (0: to the end); keep the connection for the next part */
extern const char *http_agent;                 /* another User-Agent (0: Halcyon's) */
extern u32 http_stream_total, http_stream_start;   /* whole file's size (0 unknown); where this reply starts */
extern int http_stream_status;
extern void (*http_stream_hook)(void);
extern char http_stream_referer[256];          /* sent as Referer with stream requests ("" = none) */         /* called when another request interrupts the stream */
#endif
