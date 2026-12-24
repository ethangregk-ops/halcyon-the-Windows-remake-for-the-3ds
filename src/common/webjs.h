#ifndef HALCYON_WEBJS_H
#define HALCYON_WEBJS_H
#include "gfx.h"
/* Modern web pages' scripts: QuickJS (third_party/quickjs) with src/js/page.js as the page they see.
 * One page at a time. It needs the memory only a New 3DS has; without it webjs_ok() is 0 and the
 * small engine for old pages (js.c) is used alone. The page stays alive after it opened, so taps and typing
 * reach its scripts. */
typedef struct {
    int changed;                        /* the page isn't what webjs_html last gave */
    int back, scripts, errors, stopped; /* stopped: out of time, or B was pressed */
    char nav[1024];                     /* the scripts want to go here ("" = no) */
    char url[1024];                     /* the page's address now (scripts can change it) */
    char alerts[200], error[96];
    const char *post_body; u32 post_len;/* with nav: send this (a form) */
} WebJsState;
int  webjs_ok(void);
int  webjs_open(const char *html, u32 n, const char *url, void (*log)(int ok, const char *msg));   /* runs the page's scripts; 0: couldn't start */
int  webjs_live(void);                  /* a page's scripts are loaded */
u32  webjs_html(char *out, u32 max);    /* the page as it is now, hj="n" on what can be tapped; 0: failed or no room */
void webjs_tap(int n);
void webjs_type(int n, const char *value);   /* a field's new text (or a list's choice) */
void webjs_state(WebJsState *s);        /* asking clears the requests in it */
void webjs_close(void);
u8  *webjs_apps(u32 *size);             /* the part of it that is kept for programs from the Store, or 0 */
/* the platform */
u8  *plat_js_area(u32 *size);           /* memory for it (8-byte aligned), or 0 */
void plat_js_call(void (*f)(void *), void *arg);   /* on a stack of 1 MB */
#endif
