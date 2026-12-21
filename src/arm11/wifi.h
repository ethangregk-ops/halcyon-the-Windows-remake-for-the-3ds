#ifndef HALCYON_WIFI_H
#define HALCYON_WIFI_H
#include "../common/platform.h"
int  wifi_probe(WifiInfo *info, void (*log)(int ok, const char *msg));
void wifi_off(void);
int  wifi_is_connected(void);
int  wifi_is_ready(void);                  /* firmware running */              /* associated with the access point (keys installed) */
#include "../common/wififw.h"
void wifi_mac(u8 m[6]);
int  wifi_net_send(const u8 dst[6], u16 type, const u8 *p, u16 n);
int  wifi_net_recv(u8 src[6], u16 *type, u8 *buf, u16 max, u16 *n, u32 timeout_ms);
int  wifi_connect(WifiNet *n, const char *pass, void (*log)(int ok, const char *msg));
int  wifi_scan(WifiNet *out, int max, void (*log)(int ok, const char *msg));
int  wifi_fw_upload(const WifiFw *fw, void (*log)(int ok, const char *msg));
#endif
