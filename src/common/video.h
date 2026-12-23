#ifndef HALCYON_VIDEO_H
#define HALCYON_VIDEO_H
#include "gfx.h"
/* What other programs ask of Video */
int  video_open_url(const char *url);
int  video_open_file(const char *name, const char *path);
/* a video whose pictures and sound are two files on the web, each with a list of its parts at the front (YouTube).
 * index_end: the last byte of that list. */
#define VIDEO_URL 2200
typedef struct { char url[VIDEO_URL]; u32 index_end; } VideoTrack;
int  video_open_tracks(const char *name, const VideoTrack *pictures, const VideoTrack *sound, u32 dur_ms, const char *agent);
int  video_net_spare(void);                   /* YouTube: a short request now would not stop the video */
int  video_busy_net(void);                      /* it is downloading: other requests would interrupt it */
int  video_active(void);
u32  video_at(void);                            /* where it is, ms */
#endif
