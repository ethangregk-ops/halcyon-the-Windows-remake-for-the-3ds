#ifndef HALCYON_CODEC_H
#define HALCYON_CODEC_H
typedef struct { int touch, tx, ty, cx, cy; } CodecInput;   /* raw 12-bit values */
void codec_init(void);
int  codec_read(CodecInput *in);
void csnd_play(int ch, const void *pcm16, unsigned bytes, unsigned rate, unsigned vol);
int  csnd_busy(int ch);
void csnd_loop(int ch, const void *pcm16, unsigned bytes, unsigned rate, unsigned vol_l, unsigned vol_r);   /* set up, stopped */
void csnd_start(int ch);
void csnd_stop(int ch);
void codec_volume(int slider);
int  codec_headphones_poll(void);          /* 1 speakers, 2 headphones */
int  codec_audio_out(int mode);            /* 0 automatic, 1 speakers, 2 headphones; -1: ask */
int  codec_headphones_in(void);
void codec_mic_on(void);
void codec_mic_off(void);
void codec_mic_regs(u8 *r);   /* 5 bytes */           /* 1 if something is plugged into the jack */   /* 0..63, the volume slider */
unsigned csnd_pos(int ch);
void csnd_volume(int ch, unsigned vol_l, unsigned vol_r);
#endif
