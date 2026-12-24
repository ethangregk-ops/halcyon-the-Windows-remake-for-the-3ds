#ifndef HALCYON_HPIANO_H
#define HALCYON_HPIANO_H
#include "gfx.h"
/* A piano for programs from the Store (hjs.c): 88 keys, 40 notes at once, and songs kept to the sound's own clock.
 * Its strings are worked out, not recorded: 30 of them, the first time they're needed, in memory of their own. In .jcode, like hjs.c. */
void hp_on(int key, int loud);           /* key 0-87 (A0 is 0, middle C 39), loud 1-127 */
void hp_off(int key);
void hp_song(const char *s, u32 n, u32 from_ms);     /* s must stay where it is; tools/mksong.py makes them */
int  hp_at(void);                        /* where the song is, in ms; -1: over, or none */
void hp_hush(void);                      /* song and notes */
int  hp_ready(void);                     /* 0-100; works on one more string if it isn't 100 */
void hp_step(void);                      /* every frame */
void hp_pause(void);                     /* the sound stops; hp_step carries on */
#endif
