#ifndef HALCYON_GFX_H
#define HALCYON_GFX_H
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
typedef signed char s8; typedef short s16; typedef int s32;
typedef volatile u8 vu8; typedef volatile u16 vu16; typedef volatile u32 vu32;

/* Virtual dual-screen desktop: top LCD is (0,0)-(399,239); bottom LCD is
 * (40,240)-(359,479), centred under the top screen. */
#define VW 400
#define VH 480
#define BOT_X0 40
#define BOT_Y0 240
#define BOT_W 320

#define RGB(r,g,b) ((u16)((((r)>>3)<<11)|(((g)>>2)<<5)|((b)>>3)))

/* Halcyon palette (original). Window colours and text are settings (System > Look). */
extern u16 g_face, g_light, g_shadow, g_dark, g_paper, g_text, g_sel;
#define C_BLACK   RGB(0,0,0)
#define C_WHITE   RGB(255,255,255)
#define C_FACE g_face
#define C_LIGHT g_light
#define C_SHADOW g_shadow
#define C_DARK g_dark
#define C_DESK1   RGB(38,52,84)      /* indigo slate desktop */
#define C_DESK2   RGB(46,64,100)
#define C_TITLE1  RGB(196,92,36)     /* rust -> amber title gradient */
#define C_TITLE2  RGB(236,170,64)
#define C_ITITLE1 RGB(120,110,96)
#define C_ITITLE2 RGB(170,160,142)
#define C_SEL g_sel
#define C_PAPER g_paper
#define C_TEXT g_text

typedef struct { s16 x0, y0, x1, y1; } Rect;   /* x1/y1 exclusive */

extern u16 *gfx_fb;            /* VW*VH RGB565 back buffer */
extern const u8 font_ext[128][10];   /* 0x80..0xFF (text.h), from two rows above */
extern const u8 font5x8[96][8];   /* 32..126, and 127: the degree sign */

void gfx_clip(int x, int y, int w, int h);
void gfx_noclip(void);
void gfx_pixel(int x, int y, u16 c);
void gfx_fill(int x, int y, int w, int h, u16 c);
void gfx_hline(int x, int y, int w, u16 c);
void gfx_vline(int x, int y, int h, u16 c);
void gfx_rect(int x, int y, int w, int h, u16 c);
void gfx_line(int x0, int y0, int x1, int y1, u16 c);
void gfx_vgrad(int x, int y, int w, int h, u16 a, u16 b);
void gfx_hgrad(int x, int y, int w, int h, u16 a, u16 b);
extern int g_style;                                           /* the theme's style: 0 classic, 1 silver, 2 glass */
u16  gfx_mix(u16 a, u16 b, int k);                             /* k = 0 (a) .. 32 (b) */
void gfx_tint(int x, int y, int w, int h, u16 c, int k);       /* k/32 of c over what's there */
void gfx_blur(int x, int y, int w, int h, int r);
void gfx_icon_smooth(int x, int y, const char *const *art);    /* 32x32, smoothed */
void gfx_bevel(int x, int y, int w, int h, int sunken);
void gfx_button(int x, int y, int w, int h, int pressed, const char *label);
int  gfx_text(int x, int y, const char *s, u16 c);           /* returns end x */
int  gfx_text2x(int x, int y, const char *s, u16 c);
int  gfx_textz(int x, int y, const char *s, u16 c, int z);    /* z: 0 small, 1 normal, 2 1.5x, 3 2x, 4 2.5x */
/* smooth letters of their own widths (web pages) */
int  wf_ready(const u8 *file, u32 n); int wf_width(u8 k, int z, int bold); void wf_text(int x, int y, const char *s, int n, u16 c, int z, int bold); extern u8 wf_lh[5], wf_base[5];
extern const u8 gfx_tw[5], gfx_th[5];
const u8 *gfx_glyph(u8 k, int *rows, int *up);
void gfx_round(int x, int y, int w, int h, int rad, u16 a, u16 b, int across);
void gfx_round_line(int x, int y, int w, int h, int rad, u16 c);
void gfx_corners(int x, int y, int w, int h, int rad, u16 c);
int  gfx_textw(const char *s);
void gfx_textc(int x, int y, int w, const char *s, u16 c);   /* centred */
void gfx_icon(int x, int y, const char *const *art);         /* 16x16 art */
void gfx_icon_scaled(int x, int y, const char *const *art, int s);
void gfx_disc(int cx, int cy, int r, u16 c);

/* tiny libc */
void *memset(void *d, int v, __SIZE_TYPE__ n);
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n);
void *memmove(void *d, const void *s, __SIZE_TYPE__ n);
int strlen_(const char *s);
void itoa_(int v, char *out);
/* add text to a string. Where the compiler can see how big the buffer is, the text is cut to fit it */
void cat_n(char *d, __SIZE_TYPE__ room, const char *s);
#define cat_(d, s) cat_n((d), __builtin_object_size((d), 1), (s))
int mem_cmp(const void *a, const void *b, int n);
#endif
