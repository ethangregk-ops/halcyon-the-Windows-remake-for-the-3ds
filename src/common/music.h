#ifndef HALCYON_MUSIC_H
#define HALCYON_MUSIC_H
int  music_open_file(const char *path);   /* play an MP3 or WAV (from Files) */
void music_yield(void);                   /* Video takes the sound: pause */
int  music_playing(void);
#endif
