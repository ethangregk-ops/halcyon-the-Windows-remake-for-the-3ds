#ifndef HALCYON_SOUND_H
#define HALCYON_SOUND_H
enum { SND_STARTUP, SND_SHUTDOWN, SND_DING, SND_ERROR, SND_CLICK, SND_OPEN, SND_CLOSE, SND_MINIMIZE, SND_TADA, NSND };
void sound_init(void);
void sound_play(int id);
#endif
