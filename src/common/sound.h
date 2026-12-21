#ifndef HALCYON_SOUND_H
#define HALCYON_SOUND_H
enum { SND_STARTUP, SND_SHUTDOWN, SND_DING, SND_ERROR, SND_CLICK, SND_OPEN, SND_CLOSE, SND_MINIMIZE, SND_TADA, NSND };
void sound_init(void);
void sound_play(int id);
int  sound_set_custom(int id, const unsigned char *wav, unsigned len);  /* any PCM WAV; 1 = ok */
const char *sound_file_name(int id);           /* STARTUP.WAV, ... */
unsigned sound_length_ms(int id);
int  sound_play_wav(const unsigned char *wav, unsigned len);   /* 16-bit mono PCM only */
#endif
