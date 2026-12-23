/* Calendar: a month at a time; tap a day to see its notes, add one with the keyboard, or delete
 * one. Notes are kept in CALENDAR.TXT next to LOOK.CFG ("2026-12-25|Lunch with Sam" lines). On
 * a day that has notes, a balloon shows them when Halcyon starts and when the day begins. */
#include "text.h"
#include "platform.h"
#include "ui.h"
#include "fat.h"
#include "sound.h"

#define CW_ 250
#define CH_ 196
#define NMAX 400
typedef struct { u16 y; u8 m, d; char text[60]; } Note;
static Note notes[NMAX]; static int nn, loaded;
static int vy, vm, sel_d = 1, hot = -1, sel_note = -1, armed;    /* the month shown, the day picked */
static char typing[60];
static const char *const mon[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
static int sd_ok(void) { if (fat_mounted()) return 1; SdInfo info; char e[96]; return plat_sd_init(&info) && fat_mount(info.sectors, e, sizeof e); }
static const char *cdir(void) { FatEnt e; return fat_stat("/halcyon", &e) && e.dir ? "/halcyon" : "/"; }
static int dim(int y, int m) { static const u8 d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }; return m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0) ? 29 : d[m - 1]; }
static int wday(int y, int m, int d) { if (m < 3) { m += 12; y--; } return (d + 13 * (m + 1) / 5 + y + y / 4 - y / 100 + y / 400 + 6) % 7; }   /* 0 = Sunday */
static void load(void) {
    static char t[NMAX * 72]; u32 got = 0; char p[40];
    if (!apps_sd_soon()) return;                            /* no card yet: look again later */
    loaded = 1; nn = 0;
    p[0] = 0; cat_(p, cdir()); if (p[1]) cat_(p, "/"); cat_(p, "CALENDAR.TXT");
    if (!fat_read(p, t, sizeof t - 1, &got)) { FatEnt e; if (fat_stat(p, &e)) loaded = 0; return; }      /* (there, but unreadable: never saved over) */
    t[got] = 0;
    for (char *l = t; *l && nn < NMAX;) {
        char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; if (e > l && e[-1] == '\r') e[-1] = 0;
        int y = 0, m = 0, d = 0; char *q = l;
        while (*q >= '0' && *q <= '9') y = y * 10 + (*q++ - '0'); if (*q == '-') q++;
        while (*q >= '0' && *q <= '9') m = m * 10 + (*q++ - '0'); if (*q == '-') q++;
        while (*q >= '0' && *q <= '9') d = d * 10 + (*q++ - '0');
        if (*q == '|' && y > 1900 && y < 10000 && m >= 1 && m <= 12 && d >= 1 && d <= 31) {
            Note *n = &notes[nn++]; n->y = (u16)y; n->m = (u8)m; n->d = (u8)d; int k = 0; for (q++; *q && k < 59; q++) n->text[k++] = *q; n->text[k] = 0;
        }
        *e = sv; l = *e ? e + 1 : e;
    }
}
static void save(void) {
    static char t[NMAX * 72]; t[0] = 0; char n[8];
    for (int i = 0; i < nn; i++) {
        itoa_(notes[i].y, n); cat_(t, n); cat_(t, "-"); if (notes[i].m < 10) cat_(t, "0"); itoa_(notes[i].m, n); cat_(t, n);
        cat_(t, "-"); if (notes[i].d < 10) cat_(t, "0"); itoa_(notes[i].d, n); cat_(t, n); cat_(t, "|"); cat_(t, notes[i].text); cat_(t, "\n");
    }
    void fat_now(u16 *, u16 *); u16 fd, ft; fat_now(&fd, &ft);
    if (!loaded || !sd_ok() || !fat_save(cdir(), "CALENDAR.TXT", t, (u32)strlen_(t), fd, ft)) ui_notify("Calendar not saved (SD card?)", 0, 4000);
}
static int has(int y, int m, int d) { for (int i = 0; i < nn; i++) if (notes[i].y == y && notes[i].m == m && notes[i].d == d) return 1; return 0; }
/* the notes of the day picked, in order: index into notes[] of the k-th one, or -1 */
static int day_note(int k) { for (int i = 0; i < nn; i++) if (notes[i].y == vy && notes[i].m == vm && notes[i].d == sel_d && k-- == 0) return i; return -1; }
static void today(int *y, int *m, int *d) { RtcTime t; plat_rtc(&t); if (t.ok) { *y = t.year; *m = t.month; *d = t.day; } else { *y = 2026; *m = 1; *d = 1; } }
/* the reminder: once a day (at start-up, and when the date changes) */
void calendar_remind(void) {
    static int last_d = -1; int y, m, d; today(&y, &m, &d);
    if (d == last_d) return;
    if (!loaded) load(); if (!loaded) return;
    last_d = d;
    char msg[96] = ""; int c = 0;
    for (int i = 0; i < nn; i++) if (notes[i].y == y && notes[i].m == m && notes[i].d == d) { if (!c) { cat_(msg, "Today: "); int k = strlen_(msg); for (int j = 0; notes[i].text[j] && k < 80; j++) msg[k++] = notes[i].text[j]; msg[k] = 0; } c++; }
    if (c > 1) { char n[8]; cat_(msg, " (+"); itoa_(c - 1, n); cat_(msg, n); cat_(msg, ")"); }
    if (c) { ui_notify(msg, 1, 15000); sound_play(SND_DING); }
}
static void add_done(int ok) {
    if (!ok || !typing[0]) return; if (nn >= NMAX) { ui_notify("The calendar is full: delete old notes first", 0, 5000); sound_play(SND_ERROR); return; }
    Note *n = &notes[nn++]; n->y = (u16)vy; n->m = (u8)vm; n->d = (u8)sel_d; int k = 0; for (; typing[k] && k < 59; k++) n->text[k] = typing[k]; n->text[k] = 0;
    save(); ui_dirty();
}

/* ---- Google Calendar (read only): the events of the month shown, with the Google sign-in in MAIL.CFG ---- */
#include "net.h"
#include "mail.h"
void apps_mail_cfg(void);
#define GMAX 160
typedef struct { u16 y; u8 m, d; s16 hm; char text[56]; } GEv;        /* hm: minutes after midnight, -1 all day */
static GEv gev[GMAX]; static int ng, g_y, g_m, g_on;                    /* g_y/g_m: the month fetched; g_on: Google is in use */
static char g_err[96], g_status[96], glog[6144]; static u32 glog_n; static int g_bad;
static void g_log(int ok, const char *m) {                              /* everything, for Details; the last failure */
    if (!ok) { int k = 0; for (; m[k] && k < 95; k++) g_err[k] = m[k]; g_err[k] = 0; }
    if (!ok && glog_n + 2 < sizeof glog) glog[glog_n++] = '!', glog[glog_n++] = ' ';
    for (const char *c = m; *c && glog_n + 2 < sizeof glog; c++) glog[glog_n++] = *c;
    if (glog_n + 1 < sizeof glog) glog[glog_n++] = '\n'; glog[glog_n] = 0;
}
static void g_say(const char *m, int ok) { int k = 0; for (; m[k] && k < 95; k++) g_status[k] = m[k]; g_status[k] = 0; g_bad = !ok; ui_notify(m, ok, ok ? 3000 : 8000); ui_dirty(); }
static int g_has(int y, int m, int d) { for (int i = 0; i < ng; i++) if (gev[i].y == y && gev[i].m == m && gev[i].d == d) return 1; return 0; }
static int g_day(int k) { for (int i = 0; i < ng; i++) if (gev[i].y == vy && gev[i].m == vm && gev[i].d == sel_d && k-- == 0) return i; return -1; }
static const char *jfind(const char *s, const char *e, const char *key) {      /* "key": -> just after the colon */
    int L = strlen_(key);
    for (const char *p = s; p + L + 2 < e; p++) if (*p == '"' && !mem_cmp(p + 1, key, L) && p[1 + L] == '"') { p += L + 2; while (p < e && (*p == ' ' || *p == ':' || *p == '\n' || *p == '\r' || *p == '\t')) p++; return p; }
    return 0;
}
static void junesc(const char *p, const char *e, char *o, int max) {        /* a JSON string, ASCII-ish */
    int k = 0; if (p >= e || *p != '"') { o[0] = 0; return; } p++;
    while (p < e && *p != '"' && k < max - 1) {
        char c = *p++;
        if (c == '\\' && p < e) { char x = *p++; if (x == 'n' || x == 't' || x == 'r') c = ' '; else if (x == 'u' && p + 4 <= e) { int v = 0; for (int i = 0; i < 4; i++) { char h = *p++; v = v * 16 + (h <= '9' ? h - '0' : (h | 32) - 'a' + 10); } c = font_ch((u32)v); if (!c) continue; } else c = x; }
        o[k++] = c;
    }
    o[k] = 0; text_to_font(o, (u32)k);
}
static void g_fetch(void) {
    if (!net_cfg.up) { g_say("Google: join Wi-Fi first", 0); return; }
    apps_mail_cfg(); g_err[0] = 0; glog_n = 0; glog[0] = 0; g_status[0] = 0;
    ui_notify("Google Calendar: signing in...", 1, 2000); ui_draw_now();
    const char *tk = mail_google_token(g_log);
    if (!tk) { g_say(g_err[0] ? g_err : "Google sign-in failed", 0); sound_play(SND_ERROR); return; }
    http_auth[0] = 0; cat_(http_auth, "Authorization: Bearer "); cat_(http_auth, tk); cat_(http_auth, "\r\n");
    static char path[400]; char n[8]; int ny = vm == 12 ? vy + 1 : vy, nm = vm == 12 ? 1 : vm + 1, py = vm == 1 ? vy - 1 : vy, pm = vm == 1 ? 12 : vm - 1;
    /* (a day more at both ends: the times asked for are in UTC, and the month's last evening may be the next one there) */
    path[0] = 0; cat_(path, "/calendar/v3/calendars/primary/events?singleEvents=true&orderBy=startTime&maxResults=250&fields=items(summary%2Cstart)&timeMin=");
    itoa_(py, n); cat_(path, n); cat_(path, pm < 10 ? "-0" : "-"); itoa_(pm, n); cat_(path, n); cat_(path, "-"); itoa_(dim(py, pm), n); cat_(path, n); cat_(path, "T00%3A00%3A00Z&timeMax=");
    itoa_(ny, n); cat_(path, n); cat_(path, nm < 10 ? "-0" : "-"); itoa_(nm, n); cat_(path, n); cat_(path, "-02T00%3A00%3A00Z");
    u32 hs; u8 *b = (u8 *)plat_heap(&hs) + (16u << 20); u32 len = 0;
    ui_notify("Google Calendar: getting this month...", 1, 2000); ui_draw_now();
    int st = http_get("www.googleapis.com", 443, path, b, (2u << 20) - 1, &len, 1, g_log);
    http_close(); http_auth[0] = 0;
    if (st != 200) {
        b[st > 0 ? len : 0] = 0;
        char m[96] = "Google: ";
        if (st == 403) cat_(m, "no access - tick Calendar on the setup page and turn on the Calendar API");
        else if (st == 401) cat_(m, "sign-in refused - run the setup page again");
        else if (st <= 0) cat_(m, "couldn't connect");
        else { cat_(m, "the server said "); itoa_(st, n); cat_(m, n); }
        { char t[12]; itoa_(st, t); g_log(1, "Reply:"); g_log(1, t); if (st > 0) g_log(1, (const char *)b); } g_say(m, 0); sound_play(SND_ERROR); return;
    }
    b[len] = 0; ng = 0; const char *e = (const char *)b + len;
    const char *it = jfind((const char *)b, e, "items"); if (!it) it = e;
    while (it < e && *it != '[') it++;
    for (const char *p = it; p < e && ng < GMAX; p++) {
        if (*p != '{') continue;
        const char *z = p; int dep = 0, inq = 0;
        for (; z < e; z++) { if (inq) { if (*z == '\\') z++; else if (*z == '"') inq = 0; continue; } if (*z == '"') inq = 1; else if (*z == '{') dep++; else if (*z == '}' && --dep == 0) break; }
        GEv *g = &gev[ng]; const char *s = jfind(p, z, "summary"); junesc(s ? s : z, z, g->text, sizeof g->text); if (!g->text[0]) cat_(g->text, "(busy)");
        const char *st_ = jfind(p, z, "start"); const char *dt = st_ ? jfind(st_, z, "dateTime") : 0, *dd = st_ ? jfind(st_, z, "date") : 0;
        const char *v = dt ? dt : dd;
        if (v && *v == '"') { v++; int y = 0, mo = 0, d = 0, hh = -1, mm = 0;
            for (int i = 0; i < 4; i++) y = y * 10 + (v[i] - '0'); mo = (v[5] - '0') * 10 + (v[6] - '0'); d = (v[8] - '0') * 10 + (v[9] - '0');
            if (dt && v[10] == 'T') { hh = (v[11] - '0') * 10 + (v[12] - '0'); mm = (v[14] - '0') * 10 + (v[15] - '0'); }
            if (y == vy && mo == vm && d >= 1 && d <= 31) { g->y = (u16)y; g->m = (u8)mo; g->d = (u8)d; g->hm = (s16)(hh < 0 ? -1 : hh * 60 + mm); ng++; } }
        p = z;
    }
    g_y = vy; g_m = vm; g_on = 1;
    char m[48] = "Google: "; itoa_(ng, n); cat_(m, n); cat_(m, ng == 1 ? " event in " : " events in "); cat_(m, mon[vm - 1]); g_say(m, 1);
}
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
static void cal_draw(int cx, int cy) {
    if (!loaded) load();
    int ty, tm, td; today(&ty, &tm, &td);
    gfx_fill(cx, cy, CW_, CH_, C_FACE);
    gfx_button(cx + 2, cy + 2, 20, 15, hot == 0, "<"); gfx_button(cx + CW_ - 22, cy + 2, 20, 15, hot == 1, ">");
    char t[40] = ""; cat_(t, mon[vm - 1]); cat_(t, " "); char n[8]; itoa_(vy, n); cat_(t, n);
    gfx_textc(cx, cy + 6, CW_, t, C_TEXT);
    gfx_button(cx + 24, cy + 2, 40, 15, hot == 2, "Today");
    gfx_button(cx + CW_ - 70, cy + 2, 46, 15, hot == 5, "Google");
    static const char *const wd[7] = { "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa" };
    int gx = cx + 6, gy = cy + 22, bw = 34, bh = 15;
    for (int i = 0; i < 7; i++) gfx_textc(gx + i * bw, gy, bw, wd[i], i == 0 || i == 6 ? RGB(170, 40, 30) : C_SHADOW);
    field(gx - 2, gy + 10, 7 * bw + 4, 6 * bh + 4, C_PAPER);
    int first = wday(vy, vm, 1), nd = dim(vy, vm);
    for (int d = 1; d <= nd; d++) {
        int k = first + d - 1, x = gx + (k % 7) * bw, y = gy + 12 + (k / 7) * bh;
        int is_today = vy == ty && vm == tm && d == td, is_sel = d == sel_d;
        if (is_sel) gfx_fill(x + 1, y, bw - 2, bh - 1, C_SEL);
        else if (is_today) gfx_rect(x + 1, y, bw - 2, bh - 1, RGB(200, 60, 40));
        itoa_(d, n); gfx_textc(x, y + 4, bw, n, is_sel ? C_WHITE : C_TEXT);
        if (has(vy, vm, d)) gfx_fill(x + bw - 8, y + 2, 4, 4, is_sel ? C_WHITE : RGB(40, 110, 200));
        if (g_has(vy, vm, d)) gfx_fill(x + bw - 8, y + 8, 4, 4, is_sel ? C_WHITE : RGB(40, 160, 70));
    }
    /* the day's notes */
    int ny = gy + 12 + 6 * bh + 4;
    t[0] = 0; itoa_(sel_d, n); cat_(t, n); cat_(t, " "); cat_(t, mon[vm - 1]); cat_(t, ":");
    gfx_text(cx + 6, ny, t, C_TEXT);
    gfx_button(cx + CW_ - 92, ny - 3, 42, 14, hot == 3, "Add");
    gfx_button(cx + CW_ - 48, ny - 3, 46, 14, hot == 4 || armed, armed ? "Sure?" : "Delete");
    field(cx + 4, ny + 12, CW_ - 8, CH_ - (ny - cy) - 16, C_PAPER);
    int any = 0;
    int rows = g_status[0] ? 3 : 4;
    for (int k = 0; k < rows; k++) { int i = day_note(k); if (i < 0) break; any = 1;
        int yy = ny + 15 + k * 11;
        if (i == sel_note) gfx_fill(cx + 6, yy - 1, CW_ - 12, 11, C_SEL);
        gfx_clip(cx + 6, yy - 1, CW_ - 12, 11); gfx_text(cx + 8, yy, notes[i].text, i == sel_note ? C_WHITE : C_TEXT); gfx_noclip(); }
    int shown = 0; for (int k = 0; k < rows; k++) if (day_note(k) >= 0) shown++;
    for (int k = 0; shown < rows; k++, shown++) { int i = g_day(k); if (i < 0) break; any = 1;      /* Google's events, after your notes */
        int yy = ny + 15 + shown * 11; char t2[72] = "";
        if (gev[i].hm >= 0) { char h[4]; itoa_(gev[i].hm / 60, h); if (gev[i].hm < 600) cat_(t2, "0"); cat_(t2, h); cat_(t2, gev[i].hm % 60 < 10 ? ":0" : ":"); itoa_(gev[i].hm % 60, h); cat_(t2, h); cat_(t2, " "); }
        cat_(t2, gev[i].text);
        gfx_fill(cx + 6, yy + 2, 3, 5, RGB(40, 160, 70));
        gfx_clip(cx + 6, yy - 1, CW_ - 12, 11); gfx_text(cx + 12, yy, t2, RGB(20, 90, 40)); gfx_noclip(); }
    if (!any) gfx_text(cx + 10, ny + 16, g_on ? "Nothing on this day." : "No notes. Tap Add to write one.", C_SHADOW);
    if (g_status[0]) {                                                  /* how the last Google fetch went */
        int sy = cy + CH_ - 15;
        gfx_clip(cx + 6, sy, CW_ - (g_bad ? 64 : 12), 11); gfx_text(cx + 8, sy + 1, g_status, g_bad ? RGB(170, 40, 30) : RGB(20, 110, 50)); gfx_noclip();
        if (g_bad) gfx_button(cx + CW_ - 56, sy - 1, 50, 12, hot == 6, "Details");
    }
}
static void month(int d) { vm += d; if (vm < 1) { vm = 12; vy--; } if (vm > 12) { vm = 1; vy++; } if (sel_d > dim(vy, vm)) sel_d = dim(vy, vm); sel_note = -1; armed = 0;
    if (g_on && (g_y != vy || g_m != vm) && net_cfg.up) { ui_draw_now(); g_fetch(); } }
static void cal_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    int gx = 6, gy = 22, bw = 34, bh = 15, ny = gy + 12 + 6 * bh + 4;
    if (y < 18) {
        if (x < 22) { hot = 0; month(-1); } else if (x >= CW_ - 22) { hot = 1; month(1); }
        else if (x >= 24 && x < 64) { hot = 2; int d; today(&vy, &vm, &d); sel_d = d; sel_note = -1; if (g_on && (g_y != vy || g_m != vm) && net_cfg.up) g_fetch(); }
        else if (x >= CW_ - 70 && x < CW_ - 24) { hot = 5; g_fetch(); }
        return;
    }
    if (y >= gy + 12 && y < gy + 12 + 6 * bh && x >= gx && x < gx + 7 * bw) {
        int k = ((y - gy - 12) / bh) * 7 + (x - gx) / bw, d = k - wday(vy, vm, 1) + 1;
        if (d >= 1 && d <= dim(vy, vm)) { sel_d = d; sel_note = -1; armed = 0; if (dbl) { typing[0] = 0; ui_keyboard("A note for this day", typing, 58, 0, add_done); } }
        return;
    }
    if (y >= ny - 3 && y < ny + 11) {
        if (x >= CW_ - 92 && x < CW_ - 50) { hot = 3; armed = 0; typing[0] = 0; ui_keyboard("A note for this day", typing, 58, 0, add_done); }
        else if (x >= CW_ - 48) {
            hot = 4;
            if (sel_note < 0) { sel_note = day_note(0); if (sel_note < 0) return; }
            if (!armed) { armed = 1; return; }
            for (int i = sel_note; i + 1 < nn; i++) notes[i] = notes[i + 1]; nn--; sel_note = -1; armed = 0; save();
        }
        return;
    }
    if (g_bad && g_status[0] && y >= CH_ - 22 && x >= CW_ - 60) { void reader_open_text(const char *, const char *, u32); hot = 6; reader_open_text("Google Calendar details", glog[0] ? glog : g_status, glog[0] ? glog_n : (u32)strlen_(g_status)); return; }
    if (y >= ny + 13) { int k = (y - ny - 14) / 11, i = day_note(k); sel_note = i; armed = 0; }
}
static void cal_release(void) { hot = -1; }
static void cal_open(int arg) { (void)arg; if (!vy) { int d; today(&vy, &vm, &d); sel_d = d; } load(); }
static void cal_tick(void) { calendar_remind(); }
const App app_calendar = { "Calendar", icon_calendar, CW_, CH_, cal_open, cal_draw, cal_press, 0, cal_release, cal_tick, 0, 0, 0 };
