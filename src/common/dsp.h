#ifndef HALCYON_DSP_H
#define HALCYON_DSP_H
#include "gfx.h"
/* Sound effects and pictures of sound, shared by Media Player, Radio and Podcasts. */
#define EQ_BANDS 8
extern s8 eq_gain[EQ_BANDS]; extern u8 eq_on;                  /* -12..12 dB */
void eq_apply(s16 *pcm, int n, int ch, int hz);               /* in place, as the sound is decoded */
/* what is playing: the sound ring (0: nothing), its frames, its rate */
void viz_source(const s16 *ring, u32 frames, int stereo, int hz);
#define VIZ_KINDS 6
extern const char *const viz_names[VIZ_KINDS];                /* Off, Bars, Waves, Tunnel, Stars, Cover */
extern int viz_kind; extern char viz_line1[80], viz_line2[80]; extern const u16 *viz_art; extern int viz_art_w, viz_art_h;
void viz_step(void);                                          /* every frame: shows them on the top screen while sound plays */
void viz_bands(u8 *out, int n);                               /* a small spectrum, 0..255, for the player's own display */
void viz_test_draw(void);
#endif
