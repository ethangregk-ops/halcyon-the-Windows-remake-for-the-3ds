#ifndef HALCYON_PAGE_H
#define HALCYON_PAGE_H
#include "gfx.h"
/* Page view: styled text (see html_styled in html.h) laid out to a width and drawn in a
 * rectangle - the Web window's page area, which grows when the window is maximised. */
typedef struct { int w, h; const u16 *px; int spacer; u16 bg; u8 rad; } PagePic;   /* spacer: a 1-2 pixel layout picture (kept as space, not drawn) */
#define PAGE_TEXT_W 386                           /* widest layout (a maximised window on the top screen) */
void page_load(const char *text, u32 len, const PagePic *(*getpic)(int link), int width);   /* lays out, scrolls to the top */
void page_set_width(int width);                   /* the window changed size */
int  page_width(void);
void page_text_size(int z);
u32  page_colour(u32 rgb);
void page_smooth(int on);                       /* modern pages in smooth letters (once wf_ready) */                       /* 0 small, 1 normal, 2 large */
void page_relayout(void);                         /* keep the scroll position (a picture arrived) */
void page_draw(int x, int y, int w, int h);
int  page_hit(int x, int y);                      /* point (as drawn) -> link number, 0 if none */
void page_scroll(int dy);
int  page_scroll_pos(void);
void page_set_scroll(int y);
int  page_height(void);
int  page_total_width(void);                      /* how wide the laid-out page is (may exceed the window) */
void page_hscroll(int dx);                        /* sideways */
int  page_scroll_x(void);
void page_set_scroll_x(int x);
int  page_find(const char *words, int next);       /* 1 found, 2 found (from the top again), 0 not there */
int  page_goto(u32 off);                          /* scroll to a place in the text (html_anchor) */
void page_find_clear(void);
int  page_pos_at(int x, int y);                   /* point (as drawn) -> position in the text, -1 if none */
void page_select(u32 a, u32 b);                   /* a == b: nothing selected */
void page_select_word(u32 at);
int  page_selected(void);
u32  page_selection_text(char *out, u32 max);
#endif
