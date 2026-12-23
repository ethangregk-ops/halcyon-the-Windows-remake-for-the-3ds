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

u32  plat_buttons(void);
u32  plat_ms(void);
void plat_rtc(RtcTime *t);
int  plat_battery(void);          /* percent, -1 if unknown */
const char *plat_model(void);
const char *plat_cpu(void);
int  plat_ram_mb(void);
void plat_present(void);          /* push gfx_fb to the screens */
void plat_power(int reboot);      /* never returns on hardware */
#endif
