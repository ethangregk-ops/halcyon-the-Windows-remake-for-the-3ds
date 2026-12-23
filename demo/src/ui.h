#ifndef HALCYON_UI_H
#define HALCYON_UI_H
#include "gfx.h"
#include "platform.h"

typedef struct App {
    const char *name;
    const char *const *icon;
    int cw, ch;                                   /* client size */
    void (*open)(int arg);
    void (*draw)(int cx, int cy);                 /* client origin */
    void (*press)(int x, int y, int btn, int dbl);/* client coords; btn 0=A 1=B */
    void (*drag)(int x, int y);                   /* A held + moved (captured) */
    void (*release)(void);
    void (*tick)(void);                           /* once per second while open */
} App;

enum { APP_SYSTEM, APP_FILES, APP_READER, APP_ABACUS, APP_SKETCH, APP_SWEEPER, APP_CLOCK, NAPPS };
extern const App *const apps[NAPPS];
extern const char *const icon_system[], *const icon_files[], *const icon_reader[], *const icon_abacus[],
    *const icon_sketch[], *const icon_sweeper[], *const icon_clock[], *const icon_sun[], *const icon_power[],
    *const icon_restart[], *const icon_doc[];

void ui_init(void);
int  ui_step(const Input *in, u32 now_ms);   /* returns 1 if a redraw is needed */
void ui_render(void);
void ui_open(int app, int arg);
void ui_set_title(int app, const char *t);
void ui_dirty(void);
void ui_warp(int x, int y);
u32  ui_uptime_s(void);
extern int ui_clock24;
extern char ui_user[24];
#endif
