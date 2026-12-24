#ifndef HALCYON_UI_H
#define HALCYON_UI_H
#include "gfx.h"
#include "platform.h"

int apps_sd_soon(void);                                /* the SD card is there (looked for again every 5 s when it isn't) */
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
    int resizable;                                /* 1: uses a maximised window's extra room (ui_client_size) */
    void (*close)(void);                          /* the window was closed */
    void (*scroll)(int dx, int dy);               /* C-stick: move the content (pixels; dy > 0 = further down) */
} App;

enum { APP_SYSTEM, APP_FILES, APP_READER, APP_ABACUS, APP_SKETCH, APP_SWEEPER, APP_WEB, APP_VIDEO, APP_NETWORK, APP_RECYCLE, APP_MUSIC, APP_SOLITAIRE, APP_PINBALL, APP_RECORDER, APP_CALENDAR, APP_PICTURES, APP_HELP, APP_WELCOME, APP_WEATHER, APP_CAMERA, APP_REVERSI, APP_NEWS, APP_RADIO, APP_PODCASTS, APP_CHESS, APP_WIKI, APP_MAPS, APP_UPDATE, APP_THEMES, APP_CHAT, APP_BOOKS, APP_YOUTUBE, APP_STORE, NAPPS };
#define APP_INBOX APP_READER
#define APP_NOTES APP_READER
extern const App *const apps[NAPPS];
extern const char *const icon_system[], *const icon_files[], *const icon_reader[], *const icon_abacus[],
    *const icon_sketch[], *const icon_sweeper[], *const icon_clock[], *const icon_sun[], *const icon_power[],
    *const icon_restart[], *const icon_doc[], *const icon_network[], *const icon_web[], *const icon_video[],
    *const icon_inbox[], *const icon_notes[], *const icon_music[], *const icon_cards[], *const icon_pinball[], *const icon_recorder[], *const icon_calendar[], *const icon_pictures[], *const icon_recycle[], *const icon_recycle_full[], *const icon_folder[], *const icon_help[], *const icon_weather[], *const icon_camera[], *const icon_reversi[], *const icon_news[], *const icon_radio[], *const icon_podcast[];
/* the icon to show for an app: its art (the Recycle Bin looks full when it has things in it), and a
 * 32x32 picture from /halcyon/icons when the card has one (RGB565, ICON_CLEAR = see-through) */
const char *const *apps_icon_art(int app);
const u16 *apps_icon_pic(int app);
#define ICON_CLEAR 0xF81F

void ui_init(void);
int  ui_step(const Input *in, u32 now_ms);   /* returns 1 if a redraw is needed */
void ui_render(void);
void ui_open(int app, int arg);
void ui_close(int app);
extern int ui_hold;                               /* a program in full screen needs the shared memory: Web waits */
/* the clipboard: text copied in Inbox or Web, pasted in notes and any keyboard field */
void ui_clip_set(const char *text, u32 n);
const char *ui_clip_get(u32 *n);
int  help_topic(const char *name);              /* Help: the topic whose title starts so (-1: none) */
void ui_set_title(int app, const char *t);
void ui_dirty(void);
void ui_dirty_top(void);                         /* only the top screen's picture (ui_top_plain) changed */
int  ui_render_top(void);
const u16 *ui_render_right(void);                 /* 3D on: the top screen's right-eye picture (else 0) */
int  ui_depth3d(void);                           /* 0 (3D off) .. 10, from the 3D slider */
void ui_draw_now(void);
/* On-screen keyboard (modal, bottom screen). done(ok) is called on OK or Cancel. */
/* live keyboard (Notes): key(ch) gets each character, 8 = delete, '\n' = Enter, 0x11-0x14 = left, right,
 * up, down; line(&cur) gives the text line shown above the keys and where the cursor is in it */
void ui_keyboard_live(const char *title, void (*key)(int ch), const char *(*line)(int *cur), void (*done)(int ok));
void ui_move_to_top(int app);
void ui_move_to_bottom(int app);
void ui_keyboard(const char *title, char *buf, int maxlen, int secret, void (*done)(int ok));   /* render + present immediately (before a blocking operation) */
void ui_warp(int x, int y);
void ui_client_size(int app, int *w, int *h);
void ui_set_client(int app, int w, int h);       /* a window's new size (0, 0: the program's own) */    /* current client area (bigger when maximised) */
/* Full screen: one program takes both screens (no windows, no taskbar). The keyboard still works. */
typedef struct {
    void (*draw)(void);
    void (*press)(int x, int y);                  /* stylus down / A, canvas coordinates */
    void (*drag)(int x, int y);
    void (*release)(int x, int y);
    void (*keys)(u32 down, u32 held, int cx, int cy);   /* buttons and Circle Pad, every frame */
    void (*home)(void);                           /* HOME; 0: back to the desktop */
} UiFull;
extern int ui_full_touch;                         /* in press(): 1 if it's the stylus, 0 if it's the A button */
void ui_fullscreen(const UiFull *f);              /* 0: back to the desktop */
int  ui_is_fullscreen(void);
void ui_notify(const char *msg, int ok, u32 ms);   /* balloon above the tray */
int  ui_is_shown(int app);                      /* open and not minimised */
extern void (*ui_top_draw)(void);
extern void (*ui_top_plain)(void);             /* a top-screen drawer that hides the status line (Video) */
extern void (*ui_music)(void);
extern void (*ui_media_extra)(void);           /* Sound Recorder's work, every frame */                 /* Music's playback work, every frame */
extern void (*ui_spare)(void);                 /* called when there is time left before the next step */
extern void (*ui_media)(void);                 /* playback work, run every frame (even while a button is held) */
extern int ui_idle_quiet;                     /* set by a step that changed nothing on the screen */
extern void (*ui_idle)(void);                  /* one step of background work, run once per frame */              /* drawn over the top-screen wallpaper (Pictures) */
u32  ui_uptime_s(void);
extern int ui_clock24;
extern char ui_user[24];
/* The look (System > Look): indexes into the palettes below, the name, and a picture's path */
#define LOOK_WALLS 6
#define LOOK_DESKS 6
#define LOOK_ACCENTS 8
#define LOOK_FACES 7
#define LOOK_TEXTS 6
#define LOOK_LABELS 3
typedef struct { u8 wall, desk, accent, face, text, label, clock12; char user[24]; char pic[128];
                 char boot[128], shut[128]; u8 startico; char startlbl[12]; u8 post_off, audio; char icons[256]; u8 sol_draw3, sw_level, pin_mute, saver_wait; char saver[128]; u8 welcome_off;
                 u16 alarm_hm; u8 alarm_on, alarm_daily, bright, rv_level; u8 world[5]; char alarm_radio[36]; u8 ch_level, wiki_lang; u8 upd_off; u32 upd_day; char upd_new[16]; u8 style; char theme[32]; u16 col_on, col[10]; } UiLook;   /* style: 0 classic, 1 silver, 2 glass; theme: its folder in /halcyon/themes ("" = built in) */   /* updates: alerts off, the day last looked (yyyymmdd), a newer version seen */   /* world: city numbers, Here first */   /* alarm: minutes after midnight; bright: 0..4 */
/* screen savers (saver.c) */
int saver_on(void); void saver_begin(void); void saver_end(void); void saver_draw(void); u32 saver_wait_ms(void);
int saver_count(void); const char *saver_choice_name(int i); int saver_choice_of(const char *saved); void saver_set_choice(int i); const char *saver_wait_name(void); void saver_scan(void);   /* audio: 0 automatic, 1 speakers, 2 headphones */
#define HALCYON_VER "1.9.3"
void post_run(void);                            /* the hardware check before the startup screen */   /* boot/shut: pictures for those screens */
void ui_draw_boot(int pct);                     /* the startup screen (default or the chosen picture) */
const u16 *apps_screen(int shutdown, int fresh); /* the chosen startup/shutdown picture, 400x240, or 0 */
void apps_boot_screen(void);                    /* very early at start-up: find the startup picture */
int  apps_start_icon(int x, int y, int draw);   /* the Start button's icon: 1 if it has one */
void ui_preview_screen(int shutdown);           /* show that screen until a tap or a few seconds pass */
extern UiLook ui_look;
extern const char *const look_wall_names[], *const look_desk_names[], *const look_accent_names[], *const look_face_names[], *const look_text_names[], *const look_label_names[];
void ui_look_palette(int desk, int accent, int face, int text, u16 *o);   /* desk1 desk2 title1 title2 face light shadow dark paper text */
void ui_look_apply(void);                       /* colours, wallpaper and name from ui_look */
#endif
