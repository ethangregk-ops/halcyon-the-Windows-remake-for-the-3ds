/* Clock tools, in System > Clock: an alarm (once or every day), a countdown timer and a
 * stopwatch with laps. Alarm and timer ring even with System closed: a balloon and a chime
 * every few seconds for a minute, until a button or tap. Saved: the alarm, in LOOK.CFG. */
#include "ui.h"
#include "sound.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void two(char *o, int v) { char t[12]; if (v < 10) cat_(o, "0"); itoa_(v, t); cat_(o, t); }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
void apps_save_look(void);
u32 ui_last_input_ms(void);

int ct_panel;                                   /* 0 the date, 1 alarm, 2 timer, 3 stopwatch, 4 world clocks */
static int hot = -1;
int radio_count(void); const char *radio_name(int i); int radio_wake(const char *name);
/* ---- ringing: a chime every 3 s for a minute, until any input ---- */
static u32 ring_since, ring_last; static int ringing; static char ring_what[40];
static void ring(const char *what) {
    ringing = 1; ring_since = ring_last = plat_ms();
    int k = 0; for (; what[k] && k < 39; k++) ring_what[k] = what[k]; ring_what[k] = 0;
    ui_notify(ring_what, 1, 60000); sound_play(SND_TADA); ui_dirty();
}
/* ---- timer ---- */
static u32 tm_set = 5 * 60, tm_left_ms, tm_end; static int tm_run, tm_paused;
static u32 tm_left(void) { if (tm_run && !tm_paused) { s32 d = (s32)(tm_end - plat_ms()); return d > 0 ? (u32)d : 0; } return tm_paused ? tm_left_ms : tm_set * 1000; }
/* ---- stopwatch ---- */
static u32 sw_base, sw_acc; static int sw_run; static u32 sw_laps[6]; static int sw_nlaps;
static u32 sw_now(void) { return sw_acc + (sw_run ? plat_ms() - sw_base : 0); }
int ct_live(void) { return ct_panel == 3 && sw_run; }     /* System redraws every frame */

/* every second, from ui.c */
void clocktools_tick(void) {
    u32 now = plat_ms();
    if (ringing) {
        if (ui_last_input_ms() > ring_since || now - ring_since > 60000) { ringing = 0; ui_notify("", 1, 1); }
        else if (now - ring_last >= 3000) { ring_last = now; sound_play(SND_TADA); }
    }
    if (tm_run && !tm_paused && (s32)(tm_end - now) <= 0) { tm_run = 0; ring("Time's up! (Timer)"); }
    static int last_min = -1;
    if (ui_look.alarm_on) {
        RtcTime t; plat_rtc(&t);
        int m = t.hour * 60 + t.min, since = last_min < 0 ? 0 : (m - last_min + 1440) % 1440, late = (m - ui_look.alarm_hm + 1440) % 1440;
        if (t.ok) last_min = m;
        if (t.ok && since <= 3 && late < since) {            /* its minute has come (or just went by, while Halcyon waited for the network) */
            m = ui_look.alarm_hm; char w[64] = "Alarm "; two(w, m / 60); cat_(w, ":"); two(w, m % 60);
            if (ui_look.alarm_radio[0] && radio_wake(ui_look.alarm_radio)) { cat_(w, ": "); cat_(w, ui_look.alarm_radio); ui_notify(w, 1, 20000); sound_play(SND_DING); }
            else ring(w);                                    /* no station (or no Wi-Fi): the chime */
            if (!ui_look.alarm_daily) { ui_look.alarm_on = 0; apps_save_look(); }
        }
    } else last_min = -1;
}
static void big_time(int x, int y, u32 ms, int tenths) {
    char b[16] = ""; u32 s = ms / 1000;
    if (s >= 3600) { two(b, (int)(s / 3600)); cat_(b, ":"); }
    two(b, (int)(s / 60 % 60)); cat_(b, ":"); two(b, (int)(s % 60));
    if (tenths) { char d[4] = { '.', (char)('0' + ms / 100 % 10), 0 }; cat_(b, d); }
    gfx_text2x(x, y, b, C_TEXT);
}
/* the right-hand panel of the Clock tab: x, y its corner (120 x 128) */
static void world_draw(int x, int y); static int world_press(int x, int y);
void ct_draw(int x, int y) {
    if (ct_panel == 4) { world_draw(x, y); return; }
    if (ct_panel == 1) {
        gfx_text(x, y, "Alarm", C_TEXT); gfx_text(x + 1, y, "Alarm", C_TEXT);
        int h = ui_look.alarm_hm / 60, m = ui_look.alarm_hm % 60; char b[8] = ""; two(b, h); cat_(b, ":"); two(b, m);
        field(x + 20, y + 16, 76, 26, C_PAPER); gfx_text2x(x + 28, y + 21, b, ui_look.alarm_on ? C_TEXT : C_SHADOW);
        gfx_button(x, y + 16, 18, 12, hot == 1, "+"); gfx_button(x, y + 30, 18, 12, hot == 2, "-");          /* hours */
        gfx_button(x + 98, y + 16, 18, 12, hot == 3, "+"); gfx_button(x + 98, y + 30, 18, 12, hot == 4, "-"); /* minutes */
        gfx_text(x + 2, y + 46, "hour", C_SHADOW); gfx_text(x + 84, y + 46, "min", C_SHADOW);
        gfx_button(x, y + 60, 116, 15, hot == 5, ui_look.alarm_on ? "On (tap: off)" : "Off (tap: on)");
        gfx_button(x, y + 78, 116, 15, hot == 6, ui_look.alarm_daily ? "Every day" : "Once");
        char sb[48] = "Wake to: "; cat_(sb, ui_look.alarm_radio[0] ? ui_look.alarm_radio : "Chime");
        gfx_clip(x, y + 96, 116, 15); gfx_button(x, y + 96, 116, 15, hot == 7, sb); gfx_noclip(); gfx_clip(x - 146, y - 22, 270, 196);
        gfx_text(x, y + 114, "Rings with the 3DS open.", C_SHADOW);
    } else if (ct_panel == 2) {
        gfx_text(x, y, "Timer", C_TEXT); gfx_text(x + 1, y, "Timer", C_TEXT);
        field(x, y + 16, 116, 26, C_PAPER); big_time(x + 10, y + 21, tm_left() + (tm_run && !tm_paused ? 999 : 0), 0);
        static const char *const st[4] = { "+1 min", "-1 min", "+10 s", "-10 s" };
        for (int i = 0; i < 4; i++) gfx_button(x + (i & 1) * 59, y + 46 + (i / 2) * 16, 57, 14, hot == 10 + i, st[i]);
        gfx_button(x, y + 82, 57, 16, hot == 14, !tm_run ? "Start" : tm_paused ? "Go on" : "Pause");
        gfx_button(x + 59, y + 82, 57, 16, hot == 15, "Reset");
        gfx_text(x, y + 104, tm_run ? (tm_paused ? "Paused" : "Counting down...") : "Set it, then Start", C_SHADOW);
    } else if (ct_panel == 3) {
        gfx_text(x, y, "Stopwatch", C_TEXT); gfx_text(x + 1, y, "Stopwatch", C_TEXT);
        field(x, y + 16, 116, 26, C_PAPER); big_time(x + 6, y + 21, sw_now(), 1);
        gfx_button(x, y + 46, 37, 16, hot == 20, sw_run ? "Stop" : "Start");
        gfx_button(x + 39, y + 46, 37, 16, hot == 21, "Lap");
        gfx_button(x + 78, y + 46, 38, 16, hot == 22, "Reset");
        for (int i = 0; i < sw_nlaps; i++) {
            char b[24] = "Lap "; char n[4]; itoa_(i + 1, n); cat_(b, n); cat_(b, "  ");
            u32 ms = sw_laps[i]; two(b, (int)(ms / 60000 % 60)); cat_(b, ":"); two(b, (int)(ms / 1000 % 60)); char d[4] = { '.', (char)('0' + ms / 100 % 10), 0 }; cat_(b, d);
            gfx_text(x + 2, y + 68 + i * 10, b, C_TEXT);
        }
    }
}
int ct_press(int x, int y, int px, int py) {    /* the panel at (px, py); 1 if it took the tap */
    x -= px; y -= py; hot = -1;
    if (ct_panel == 4) return world_press(x, y);
    if (ct_panel == 1) {
        int hm = ui_look.alarm_hm;
        if (in(x, y, 0, 16, 18, 12)) { hot = 1; hm += 60; } else if (in(x, y, 0, 30, 18, 12)) { hot = 2; hm -= 60; }
        else if (in(x, y, 98, 16, 18, 12)) { hot = 3; hm += 1; } else if (in(x, y, 98, 30, 18, 12)) { hot = 4; hm -= 1; }
        else if (in(x, y, 0, 60, 116, 15)) { hot = 5; ui_look.alarm_on = !ui_look.alarm_on; }
        else if (in(x, y, 0, 78, 116, 15)) { hot = 6; ui_look.alarm_daily = !ui_look.alarm_daily; }
        else if (in(x, y, 0, 96, 116, 15)) {                 /* Chime, then each Radio station in turn */
            hot = 7; int n = radio_count(), i = -1;
            for (int k = 0; k < n; k++) if (!mem_cmp(radio_name(k), ui_look.alarm_radio, strlen_(ui_look.alarm_radio) + 1)) i = k;
            i = ui_look.alarm_radio[0] ? i + 1 : 0; ui_look.alarm_radio[0] = 0;
            if (i < n) { const char *s = radio_name(i); int k = 0; for (; s[k] && k < 35; k++) ui_look.alarm_radio[k] = s[k]; ui_look.alarm_radio[k] = 0; }
        }
        else return 0;
        hm = (hm + 1440) % 1440; ui_look.alarm_hm = (u16)hm;
        if (hot >= 1 && hot <= 4) ui_look.alarm_on = 1;          /* setting the time turns it on */
        apps_save_look(); sound_play(SND_CLICK); return 1;
    }
    if (ct_panel == 2) {
        static const int d[4] = { 60, -60, 10, -10 };
        for (int i = 0; i < 4; i++) if (in(x, y, (i & 1) * 59, 46 + (i / 2) * 16, 57, 14)) {
            hot = 10 + i; if (tm_run) return 1;
            int v = (int)tm_set + d[i]; if (v < 10) v = 10; if (v > 99 * 60) v = 99 * 60; tm_set = (u32)v; return 1;
        }
        if (in(x, y, 0, 82, 57, 16)) {
            hot = 14;
            if (!tm_run) { tm_run = 1; tm_paused = 0; tm_end = plat_ms() + tm_set * 1000; }
            else if (!tm_paused) { tm_left_ms = tm_left(); tm_paused = 1; }
            else { tm_paused = 0; tm_end = plat_ms() + tm_left_ms; }
            sound_play(SND_CLICK); return 1;
        }
        if (in(x, y, 59, 82, 57, 16)) { hot = 15; tm_run = 0; tm_paused = 0; sound_play(SND_CLICK); return 1; }
        return 0;
    }
    if (ct_panel == 3) {
        if (in(x, y, 0, 46, 37, 16)) { hot = 20; if (sw_run) { sw_acc = sw_now(); sw_run = 0; } else { sw_base = plat_ms(); sw_run = 1; } sound_play(SND_CLICK); return 1; }
        if (in(x, y, 39, 46, 37, 16)) { hot = 21; if (sw_run || sw_acc) { if (sw_nlaps == 6) { for (int i = 1; i < 6; i++) sw_laps[i - 1] = sw_laps[i]; sw_nlaps--; } sw_laps[sw_nlaps++] = sw_now(); } return 1; }
        if (in(x, y, 78, 46, 38, 16)) { hot = 22; sw_run = 0; sw_acc = 0; sw_nlaps = 0; return 1; }
        return 0;
    }
    return 0;
}
void ct_release(void) { hot = -1; }

/* ---- world clocks: "Here" (the city the 3DS clock is set to) and four others ---- */
typedef struct { const char *name; s16 std; u8 rule; } City;   /* standard offset from UTC in minutes; daylight time: 1 US, 2 EU, 3 Australia, 4 New Zealand */
static const City cities[] = {
    { "Honolulu", -600, 0 }, { "Anchorage", -540, 1 }, { "Los Angeles", -480, 1 }, { "Denver", -420, 1 }, { "Phoenix", -420, 0 },
    { "Chicago", -360, 1 }, { "Mexico City", -360, 0 }, { "New York", -300, 1 }, { "Halifax", -240, 1 }, { "Sao Paulo", -180, 0 },
    { "Reykjavik", 0, 0 }, { "London", 0, 2 }, { "Paris", 60, 2 }, { "Berlin", 60, 2 }, { "Rome", 60, 2 }, { "Athens", 120, 2 },
    { "Istanbul", 180, 0 }, { "Moscow", 180, 0 }, { "Dubai", 240, 0 }, { "Karachi", 300, 0 }, { "Delhi", 330, 0 },
    { "Bangkok", 420, 0 }, { "Beijing", 480, 0 }, { "Singapore", 480, 0 }, { "Tokyo", 540, 0 }, { "Seoul", 540, 0 },
    { "Sydney", 600, 3 }, { "Auckland", 720, 4 } };
#define NCITY ((int)(sizeof cities / sizeof *cities))
static s32 days_civil(int y, int m, int d) {             /* days since 1970-01-01 */
    y -= m <= 2; int era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static int wday(s32 days) { return (int)((days % 7 + 11) % 7); }   /* 0 = Sunday (1970-01-01 was a Thursday) */
static s32 nth_sunday(int y, int m, int n) { s32 d = days_civil(y, m, 1); while (wday(d)) d++; return d + (n - 1) * 7; }
static s32 last_sunday(int y, int m) { s32 d = days_civil(m == 12 ? y + 1 : y, m == 12 ? 1 : m + 1, 1) - 1; while (wday(d)) d--; return d; }
static int dst(const City *c, s32 utc_min, int year) {     /* is it summer time there at this moment (minutes since 1970, UTC)? */
    s32 a, b;
    switch (c->rule) {
    case 1: a = nth_sunday(year, 3, 2) * 1440 + 120 - c->std; b = nth_sunday(year, 11, 1) * 1440 + 120 - c->std - 60; return utc_min >= a && utc_min < b;
    case 2: a = last_sunday(year, 3) * 1440 + 60; b = last_sunday(year, 10) * 1440 + 60; return utc_min >= a && utc_min < b;
    case 3: a = nth_sunday(year, 4, 1) * 1440 + 120 - c->std; b = nth_sunday(year, 10, 1) * 1440 + 120 - c->std; return !(utc_min >= a && utc_min < b);
    case 4: a = nth_sunday(year, 4, 1) * 1440 + 120 - c->std; b = last_sunday(year, 9) * 1440 + 120 - c->std; return !(utc_min >= a && utc_min < b);
    }
    return 0;
}
static const char *const wdn[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static int city(int slot) { int i = ui_look.world[slot]; return i < NCITY ? i : 0; }
static void world_draw(int x, int y) {
    RtcTime t; plat_rtc(&t);
    if (!t.ok) { gfx_text(x, y, "The clock can't be read", C_TEXT); return; }
    s32 here_local = days_civil(t.year, t.month, t.day) * 1440 + t.hour * 60 + t.min;
    const City *h = &cities[city(0)];
    s32 utc = here_local - h->std; if (dst(h, utc - 60, t.year)) utc -= 60;   /* the 3DS clock shows Here's time */
    for (int r = 0; r < 5; r++) {
        const City *c = &cities[city(r)]; int yy = y + r * 25;
        s32 loc = utc + c->std; int summer = dst(c, utc, t.year); if (summer) loc += 60;
        s32 dd = loc >= 0 ? loc / 1440 : (loc - 1439) / 1440; int mm = (int)(loc - dd * 1440);
        char b[24] = ""; if (ui_look.clock12) { int hh = mm / 60 % 12; if (!hh) hh = 12; char n[4]; itoa_(hh, n); cat_(b, n); cat_(b, ":"); two(b, mm % 60); cat_(b, mm < 720 ? "a" : "p"); }
        else { two(b, mm / 60); cat_(b, ":"); two(b, mm % 60); }
        cat_(b, " "); cat_(b, wdn[wday(dd)]);
        gfx_clip(x, yy, 88, 22);
        gfx_text(x, yy, c->name, C_TEXT); gfx_text(x + 1, yy, c->name, C_TEXT);
        int e = gfx_text(x, yy + 10, b, C_TEXT);
        if (!r) gfx_text(e + 4, yy + 10, "here", RGB(40, 90, 180));      /* the city the 3DS clock is set to */
        gfx_noclip(); gfx_clip(x - 146, y - 22, 270, 196);
        gfx_button(x + 90, yy + 2, 13, 16, hot == 30 + r * 2, "<"); gfx_button(x + 104, yy + 2, 13, 16, hot == 31 + r * 2, ">");
    }
}
static int world_press(int x, int y) {
    for (int r = 0; r < 5; r++) {
        int yy = r * 25 + 2, d = in(x, y, 90, yy, 13, 16) ? -1 : in(x, y, 104, yy, 13, 16) ? 1 : 0;
        if (!d) continue;
        hot = 30 + r * 2 + (d > 0);
        ui_look.world[r] = (u8)((city(r) + d + NCITY) % NCITY); apps_save_look(); sound_play(SND_CLICK); return 1;
    }
    return 0;
}
