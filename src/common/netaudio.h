#ifndef HALCYON_NETAUDIO_H
#define HALCYON_NETAUDIO_H
#include "gfx.h"
/* MP3 from the web (radio stations, podcast episodes): see netaudio.c */
enum { NA_OFF, NA_CONNECTING, NA_BUFFERING, NA_PLAYING, NA_PAUSED, NA_ERROR, NA_ENDED };
int  na_play(const char *url, const char *title, u32 from_byte);   /* 1 = started (connecting/buffering) */
void na_stop(void);
void na_pause(void);                     /* pause / carry on */
void na_skip(int secs);                  /* not for live stations */
int  na_state(void);
int  na_live(void);                      /* a station (no length) */
const char *na_title(void);
const char *na_url(void);
const char *na_why(void);                /* why it stopped (NA_ERROR) */
const char *na_log(void);                /* what happened while connecting (for Details) */
u32  na_pos_ms(void), na_total_ms(void), na_pos_bytes(void);
void na_volume(int v);
int  na_get_volume(void);
void netaudio_yield(void);               /* Music or Video takes the sound */
extern void (*ui_netaudio)(void);        /* called every frame while it plays */
void na_sleep(int minutes);              /* 0 = off; stops the sound after that long */
int  na_sleep_left(void);                /* minutes left (0 = off) */
extern void (*na_before_sleep)(void);    /* Podcasts: remember the place first */
#endif
