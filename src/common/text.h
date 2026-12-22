#ifndef HALCYON_TEXT_H
#define HALCYON_TEXT_H
#include "gfx.h"
int  font_put(u32 cp, char *o);                   /* a code point -> 0..3 bytes for the font */
char font_ch(u32 cp);                             /* one byte; 0: nothing to show */
u32  font_cp(u8 b);                               /* and back */
u32  cp1252(u8 b);
u32  utf8_get(const char **p, const char *e);
u32  text_to_font(char *s, u32 n);                /* UTF-8, in place; the new length */
void latin1_to_font(char *s, u32 n);
int  font_utf8(u8 b, char *o);                    /* 1..3 bytes */
int  font_url(u8 b, char *o);                     /* percent-encoded UTF-8, up to 9 bytes */
int  text_has_high(const char *s, u32 n);
u32  html_entity(const char *s, int n);
#endif
