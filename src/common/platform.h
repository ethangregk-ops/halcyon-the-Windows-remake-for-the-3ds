#ifndef HALCYON_PLATFORM_H
#define HALCYON_PLATFORM_H
#include "gfx.h"
/* Button bits (active high), same order as the 3DS HID_PAD register */
#define BTN_A      (1u<<0)
#define BTN_B      (1u<<1)
#define BTN_SELECT (1u<<2)
#define BTN_START  (1u<<3)
#define BTN_RIGHT  (1u<<4)
#define BTN_LEFT   (1u<<5)
#define BTN_UP     (1u<<6)
#define BTN_DOWN   (1u<<7)
#define BTN_R      (1u<<8)
#define BTN_L      (1u<<9)
#define BTN_X      (1u<<10)
#define BTN_Y      (1u<<11)

typedef struct { int ok, hour, min, sec, day, month, year; } RtcTime;

/* One input sample. touch: tx/ty in bottom-screen pixels (0..319, 0..239).
 * cpad: Circle Pad deflection, roughly -1024..1024 after the dead zone,
 * positive = right / up. */
typedef struct { u32 held; int touch, tx, ty, cx, cy; } Input;
void plat_input(Input *in);

/* Sound: plat_sound_prepare makes PCM16 mono data playable by the hardware
 * (called once per sound at boot); plat_sound_play starts it. */
const void *plat_sound_prepare(const void *pcm, u32 bytes);
void plat_sound_play(const void *pcm, u32 bytes, u32 rate, int volume /*0..100*/);
void plat_sleep_ms(u32 ms);
/* Streaming sound (Video): a ring of `frames` samples per channel that plays in a loop from
 * plat_stream_start until plat_stream_stop. For stereo the ring holds the left channel's
 * samples, then the right's. Write ahead of plat_stream_pos() (samples played since the start,
 * counting every lap), then call plat_stream_commit() so the sound hardware sees them. */
s16 *plat_stream_start(u32 rate, int stereo, u32 frames, int volume /*0..100*/);
u32  plat_stream_pos(void);
void plat_stream_commit(void);
void plat_stream_volume(int volume);
void plat_stream_stop(void);
void plat_random(u8 *out, u32 n);     /* best-effort random bytes (keys, nonces) */

/* Wi-Fi groundwork. stage: 0 nothing, 1 powered, 2 card answered CMD5,
 * 3 selected, 4 4-bit bus, 5 identified, 6 function 1 ready, 7 CMD53 ok */
typedef struct { int stage, functions; u16 vendor, product, max_block; } WifiInfo;
/* SD card (read-only block device, 512-byte sectors) */
typedef struct { int ok, sdhc; u32 sectors; char err[48]; } SdInfo;
int  plat_sd_init(SdInfo *info);
int  plat_sd_read(u32 lba, u32 count, void *buf);
int  plat_sd_write(u32 lba, u32 count, const void *buf);   /* 0 ok; each sector is read back and compared */
const char *plat_sd_error(void);   /* detail of the last failed read (may contain a newline) */
/* copy a PCM16 buffer somewhere the sound hardware can read (reused each call) */
const void *plat_sound_scratch(const void *pcm, u32 bytes);
const void *plat_sound_slot(int slot, const void *pcm, u32 bytes);   /* the same place, in four parts of 64 KB */
/* memory that keeps sounds loaded from the SD card (outside plat_heap); flush after writing */
void *plat_sound_area(u32 *size);
void *plat_big_area(u32 *size);       /* 4 MB of work buffers outside the program (Files, Wi-Fi) */
void plat_sound_flush(void);

int  plat_wifi_probe(WifiInfo *info, void (*log)(int ok, const char *msg));
void plat_wifi_off(void);
int  plat_wifi_connected(void);
int  plat_wifi_ready(void);       /* firmware still running (not switched off) */   /* still associated with the access point */
struct WifiFwTag; 
/* Wi-Fi scan results */
enum { SEC_OPEN, SEC_WEP, SEC_WPA, SEC_WPA2 };
typedef struct { char ssid[33]; u8 bssid[6]; u8 channel, snr, sec; s8 rssi; u16 mhz; u8 grp, ccmp; } WifiNet;
void plat_wifi_key(u8 out[32]);   /* the network key (PMK) of the last WPA2 join */
int  plat_wifi_connect(WifiNet *net, const char *pass, void (*log)(int ok, const char *msg));   /* 1 = connected */
int  plat_wifi_scan(WifiNet *out, int max, void (*log)(int ok, const char *msg));   /* count, or -1 */
int  plat_wifi_scan_quick(WifiNet *out, int max, void (*log)(int ok, const char *msg));   /* one pass, not two; strongest first */
/* Network frames (Ethernet-style: destination MAC, EtherType, payload) */
void plat_net_mac(u8 mac[6]);
int  plat_net_send(const u8 dst[6], u16 type, const u8 *payload, u16 n);
int  plat_net_recv(u8 src[6], u16 *type, u8 *buf, u16 max, u16 *n, u32 timeout_ms);   /* 1 frame, 0 timeout, -1 link down */
int  plat_wifi_upload(const void *fw /* WifiFw */, void (*log)(int ok, const char *msg));

u32  plat_buttons(void);
u32  plat_ms(void);
void plat_rtc(RtcTime *t);
int  plat_audio_out(int mode);    /* 0 automatic, 1 speakers, 2 headphones; -1 asks. Returns 1 or 2 (now playing on) */
int  plat_headphones_in(void);
/* the microphone (Sound Recorder): 16-bit mono into a 7 MB area; start returns the sample rate */
int  plat_mic_start(void);
u32  plat_mic_stop(void);                         /* samples recorded */
const s16 *plat_mic_data(u32 *n, int *peak);       /* so far, and the loudest since the last call */
int  plat_mic_silent(void);
u32  plat_rec_max(void);
void plat_mic_diag(char *out);                    /* a line of details (about 100 characters) */    /* 1 if headphones are plugged in */
int  plat_battery(void);          /* percent, -1 if unknown */
const char *plat_model(void);
const char *plat_cpu(void);
int  plat_ram_mb(void);
void *plat_heap(u32 *size);       /* large scratch area for picture decoding (reused by each call) */
void plat_present(void);          /* push gfx_fb to the screens */
void plat_present_top(void);      /* push only the top screen */
void plat_present_stereo(const u16 *right);   /* plat_present, plus the top screen's right-eye picture (a VW-wide
                                                 buffer; 0 = 3D off) */
/* New 3DS extras: the C-stick chip's raw bytes (ok = it answered) and the 3D slider (0..255) */
#define EXTRA_ZR 0x02                 /* raw[1] bits */
#define EXTRA_ZL 0x04
typedef struct { int ok; u8 raw[16]; int slider3d; int cx, cy; } PlatExtra;
/* the C-stick's position from its centre (about -128..127; right and up are positive) */
#define EXTRA_CX(e) ((e).cx)
#define EXTRA_CY(e) ((e).cy)
void plat_cstick_center(void);    /* take the C-stick's current reading as its centre */
void plat_extra(PlatExtra *e);
void plat_power(int reboot);      /* never returns on hardware */
void plat_brightness(int level);
/* the cameras: 0 outer, 1 inner. Frames are 320x240 YUV422 (per word: Y0 U Y1 V), 38400 words */
int  plat_cam_start(int which, char *msg);   /* 1 = streaming; msg says why not */
const u32 *plat_cam_frame(u32 *seq);         /* the newest whole frame, or 0 (it stays valid until the next call) */
void plat_cam_stop(void);
void plat_cam_info(char *out);               /* counters, for a details line */
const u32 *plat_cam_big(char *msg);          /* one 640x480 photo (YUV422, 153600 words), or 0 (msg: why); the live picture carries on */  /* the screens' backlight: 0 (dim) .. 4 (brightest) */

/* Power button / lid events from the power controller (polled, clear on read) */
#define EVT_POWER_PRESS (1u << 0)     /* short press */
#define EVT_POWER_HELD  (1u << 1)     /* held for about 3 seconds */
#define EVT_HOME        (1u << 2)     /* the HOME button was pressed */
#define EVT_LID_CLOSE   (1u << 5)
#define EVT_LID_OPEN    (1u << 6)
u32  plat_events(void);
void plat_sleep(void);            /* screens off until the lid opens or POWER is pressed */
#endif
