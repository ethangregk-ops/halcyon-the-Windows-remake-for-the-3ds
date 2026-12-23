/* Weather: the forecast for a place you choose, from Open-Meteo (a free service, no account).
 * Now: the weather at the moment and the next 24 hours; Week: the next 7 days. Icons are
 * Halcyon's own, drawn from shapes. The place and the units are kept in WEATHER.CFG. */
#include "text.h"
#include "ui.h"
#include "net.h"
#include "fat.h"
#include "sound.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
static void two(char *o, int v) { char t[12]; if (v < 10) cat_(o, "0"); itoa_(v, t); cat_(o, t); }
const char *apps_cfg_dir(void); int apps_sd(void); void fat_now(u16 *fd, u16 *ft);

/* ---- what we know ---- */
static char place[64], lat[16], lon[16]; static int fahr = 1, tab, hot = -1, have, busy, hscroll;
static char status[64];
static char bad_reply[4096]; static u32 bad_len;        /* an answer Weather couldn't read: shown by Details */
void reader_open_text(const char *title, const char *text, u32 len);
static int cur_t, cur_feel, cur_hum, cur_wind, cur_code, cur_day = 1; static char cur_time[20];
#define NH 48
static int h_n, h_t[NH], h_code[NH], h_rain[NH], h_day[NH]; static char h_time[NH][6];   /* "14:00" */
static int d_n, d_max[7], d_min[7], d_code[7], d_rain[7]; static char d_date[7][11];
static u32 fetched_ms, tried_ms;
/* search results */
static int s_n; static char s_name[6][64], s_lat[6][16], s_lon[6][16];
static int mode;                                          /* 0 the forecast, 1 choosing from search results */
static char query[48];

/* ---- a little JSON: numbers (to tenths) and strings, by key, within a part of the reply ---- */
static const char *find_key(const char *j, const char *end, const char *key) {
    int L = strlen_(key);
    for (const char *p = j; p + L + 2 < end; p++) if (*p == '"' && !mem_cmp(p + 1, key, L) && p[1 + L] == '"') { p += L + 2; while (p < end && (*p == ' ' || *p == ':')) p++; return p; }
    return 0;
}
static const char *num10(const char *p, int *v) {          /* "12.34" -> 123; null -> 0 */
    while (*p == ' ') p++;
    int neg = 0, a = 0, frac = -1; if (*p == '-') { neg = 1; p++; }
    if (*p == 'n') { *v = 0; return p + 4; }
    for (; (*p >= '0' && *p <= '9') || *p == '.'; p++) {
        if (*p == '.') { frac = 0; continue; }
        if (a > 9999) continue;                               /* (no weather has such a number) */
        if (frac < 0) a = a * 10 + (*p - '0'); else if (frac++ == 0) a = a * 10 + (*p - '0');
    }
    if (frac <= 0) a *= 10;
    *v = neg ? -a : a; return p;
}
static int arr10(const char *j, const char *end, const char *key, int *out, int max) {   /* [1.5, 2, ...] */
    const char *p = find_key(j, end, key); if (!p || *p != '[') return 0;
    int n = 0; p++;
    while (p < end && *p != ']' && n < max) { while (*p == ' ' || *p == ',') p++; if (*p == ']') break; p = num10(p, &out[n++]); }
    return n;
}
static int arrstr(const char *j, const char *end, const char *key, char *out, int w, int max, int from) {   /* ["2026-12-21T14:00", ...] (from: skip characters) */
    const char *p = find_key(j, end, key); if (!p || *p != '[') return 0;
    int n = 0; p++;
    while (p < end && *p != ']' && n < max) {
        while (*p == ' ' || *p == ',') p++; if (*p != '"') break; p++;
        int k = 0, i = 0; while (*p && *p != '"') { if (i++ >= from && k < w - 1) out[n * w + k++] = *p; p++; }
        out[n * w + k] = 0; n++; if (*p == '"') p++;
    }
    return n;
}
static int str(const char *j, const char *end, const char *key, char *out, int max) {
    const char *p = find_key(j, end, key); if (!p || *p != '"') { out[0] = 0; return 0; }
    p++; int k = 0; while (p < end && *p != '"' && k < max - 1) out[k++] = *p++; out[k] = 0; text_to_font(out, (u32)k); return 1;
}
static const char *section(const char *j, const char *end, const char *key, const char **send) {   /* "key": { ... } */
    const char *p = find_key(j, end, key); if (!p || *p != '{') return 0;
    int d = 0; const char *q = p;
    for (; q < end; q++) { if (*q == '{') d++; else if (*q == '}' && --d == 0) break; }
    *send = q; return p;
}

/* ---- the weather's words and pictures (WMO weather codes) ---- */
static const char *code_name(int c) {
    if (c == 0) return "Clear"; if (c == 1) return "Mostly clear"; if (c == 2) return "Partly cloudy"; if (c == 3) return "Cloudy";
    if (c == 45 || c == 48) return "Fog"; if (c >= 51 && c <= 55) return "Drizzle"; if (c == 56 || c == 57) return "Freezing drizzle";
    if (c == 61) return "Light rain"; if (c == 63) return "Rain"; if (c == 65) return "Heavy rain"; if (c == 66 || c == 67) return "Freezing rain";
    if (c == 71) return "Light snow"; if (c == 73) return "Snow"; if (c == 75) return "Heavy snow"; if (c == 77) return "Snow grains";
    if (c >= 80 && c <= 82) return "Showers"; if (c == 85 || c == 86) return "Snow showers"; if (c == 95) return "Thunderstorm"; if (c >= 96) return "Storm, hail";
    return "?";
}
static int kind(int c) {                                     /* 0 sun, 1 sun+cloud, 2 cloud, 3 fog, 4 rain, 5 snow, 6 storm */
    if (c <= 1) return 0; if (c == 2) return 1; if (c == 3) return 2; if (c == 45 || c == 48) return 3;
    if ((c >= 51 && c <= 67) || (c >= 80 && c <= 82)) return 4; if ((c >= 71 && c <= 77) || c == 85 || c == 86) return 5; if (c >= 95) return 6; return 2;
}
#define SUN RGB(250, 196, 40)
#define CLOUD RGB(236, 240, 246)
#define CLOUD_D RGB(150, 160, 176)
#define RAIN RGB(60, 120, 230)
static void cloud(int x, int y, int s, u16 c, u16 edge) {   /* a cloud about 2s wide, centred on x, y */
    gfx_disc(x - s / 2, y + s / 6, s / 2 + 1, edge); gfx_disc(x + s / 2, y + s / 5, s / 2, edge); gfx_disc(x, y - s / 6, s * 2 / 3 + 1, edge);
    gfx_disc(x - s / 2, y + s / 6, s / 2, c); gfx_disc(x + s / 2, y + s / 5, s / 2 - 1, c); gfx_disc(x, y - s / 6, s * 2 / 3, c);
    gfx_fill(x - s / 2, y + s / 6, s, s / 2, c);
}
static void sun(int x, int y, int r, int day) {
    if (!day) { gfx_disc(x, y, r, RGB(240, 236, 200)); gfx_disc(x + r / 2, y - r / 3, r, RGB(30, 40, 90)); return; }   /* a crescent moon */
    static const s8 d[8][2] = { { 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 } };
    for (int i = 0; i < 8; i++) { int a = r + 2, b = r + r / 2 + 2; if (d[i][0] && d[i][1]) { a = a * 7 / 10; b = b * 7 / 10; }
        gfx_line(x + d[i][0] * a, y + d[i][1] * a, x + d[i][0] * b, y + d[i][1] * b, SUN); }
    gfx_disc(x, y, r, SUN);
}
static void wicon(int x, int y, int s, int code, int day) {   /* s: 8 small .. 20 big; x, y the centre */
    int k = kind(code);
    if (k == 0) { sun(x, y, s * 2 / 3, day); return; }
    if (k == 1) { sun(x - s / 3, y - s / 3, s / 2, day); cloud(x + s / 5, y + s / 5, s * 2 / 3, CLOUD, CLOUD_D); return; }
    if (k == 3) { for (int i = 0; i < 4; i++) gfx_fill(x - s + (i & 1) * s / 3, y - s / 2 + i * s / 3, s * 2 - s / 3, s / 6 + 1, CLOUD_D); return; }
    cloud(x, y - s / 5, s * 3 / 4, k == 6 ? RGB(120, 128, 150) : k == 2 ? CLOUD : RGB(200, 206, 216), CLOUD_D);
    if (k == 4) for (int i = -1; i <= 1; i++) gfx_line(x + i * s / 2, y + s / 2, x + i * s / 2 - s / 5, y + s / 2 + s / 3, RAIN);
    if (k == 5) for (int i = -1; i <= 1; i++) { gfx_disc(x + i * s / 2, y + s / 2 + (i & 1) * 2, s / 8 + 1, RGB(255, 255, 255)); gfx_pixel(x + i * s / 2, y + s / 2 + (i & 1) * 2, CLOUD_D); }
    if (k == 6) { int bx = x, by = y + s / 3; gfx_line(bx + 2, by, bx - 2, by + s / 3, SUN); gfx_line(bx - 2, by + s / 3, bx + 3, by + s / 3, SUN); gfx_line(bx + 3, by + s / 3, bx - 1, by + s * 2 / 3, SUN); }
}

/* ---- temperatures ---- */
static int conv(int c10) { return fahr ? (c10 * 9 / 5 + 320) : c10; }   /* tenths of a degree C -> shown unit, tenths */
static void deg(char *o, int c10) { int v = conv(c10); int r = v >= 0 ? (v + 5) / 10 : -((-v + 5) / 10); char t[8]; itoa_(r, t); cat_(o, t); cat_(o, "\x7F"); }

/* ---- the settings file ---- */
static void save(void) {
    char t[200] = "place="; cat_(t, place); cat_(t, "\nlat="); cat_(t, lat); cat_(t, "\nlon="); cat_(t, lon); cat_(t, "\nunit="); cat_(t, fahr ? "F" : "C"); cat_(t, "\n");
    u16 fd, ft; fat_now(&fd, &ft); if (apps_sd()) fat_save(apps_cfg_dir(), "WEATHER.CFG", t, (u32)strlen_(t), fd, ft);
}
static void load(void) {
    static int done; if (done || !apps_sd_soon()) return; done = 1;
    static char t[256]; u32 got = 0;
    char path[40] = ""; cat_(path, apps_cfg_dir()); if (path[1]) cat_(path, "/"); cat_(path, "WEATHER.CFG");
    if (!fat_read(path, t, sizeof t - 1, &got)) return; t[got] = 0;
    for (char *l = t; *l;) {
        char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; if (e > l && e[-1] == '\r') e[-1] = 0;
        char *dst = 0; int max = 0;
        if (!mem_cmp(l, "place=", 6)) { dst = place; max = 63; l += 6; } else if (!mem_cmp(l, "lat=", 4)) { dst = lat; max = 15; l += 4; }
        else if (!mem_cmp(l, "lon=", 4)) { dst = lon; max = 15; l += 4; } else if (!mem_cmp(l, "unit=", 5)) fahr = l[5] != 'C';
        if (dst) { int k = 0; for (; l[k] && k < max; k++) dst[k] = l[k]; dst[k] = 0; }
        *e = sv; l = *e ? e + 1 : e;
    }
}
static void wlog(int ok, const char *m) { (void)ok; status[0] = 0; int k = 0; for (; m[k] && k < 62; k++) status[k] = m[k]; status[k] = 0; ui_draw_now(); }

/* ---- fetching ---- */
static void urlenc(char *o, const char *s) { int k = strlen_(o);
    for (; *s; s++) { u8 c = (u8)*s; if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.') o[k++] = (char)c; else k += font_url(c, o + k); } o[k] = 0; }
static u8 *reply(u32 *n) { u32 hs; u8 *h = plat_heap(&hs); (void)hs; *n = 0; return h + (16u << 20); }
static int get(const char *host, const char *path, u32 *n) {
    if (!net_cfg.up) { wlog(0, "Not online: join Wi-Fi first"); return 0; }
    u8 *b = reply(n); busy = 1; wlog(1, "Asking Open-Meteo...");
    int st = http_get(host, 443, path, b, (1u << 20) - 1, n, 1, 0); http_close(); busy = 0;
    if (st != 200) { char m[48] = "Couldn't get the weather ("; char k[8]; itoa_(st, k); cat_(m, st == -2 ? "certificate not trusted" : st < 0 ? "no connection" : k); cat_(m, ")"); wlog(0, m); sound_play(SND_ERROR); return 0; }
    b[*n] = 0; return 1;
}
static void fetch(void) {
    if (!lat[0]) return; tried_ms = plat_ms();
    static char path[400]; path[0] = 0;
    cat_(path, "/v1/forecast?latitude="); cat_(path, lat); cat_(path, "&longitude="); cat_(path, lon);
    cat_(path, "&current=temperature_2m,apparent_temperature,relative_humidity_2m,wind_speed_10m,weather_code,is_day");
    cat_(path, "&hourly=temperature_2m,weather_code,precipitation_probability,is_day&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max");
    cat_(path, "&timezone=auto&forecast_days=7&forecast_hours=48");
    u32 n; if (!get("api.open-meteo.com", path, &n)) return;
    const char *j = (const char *)reply(&n); u32 len = (u32)strlen_(j); const char *end = j + len, *se;
    const char *c = section(j, end, "current", &se);
    if (!c) {                                             /* keep the answer, to look at (Details) */
        static char r[80]; if (str(j, end, "reason", r, sizeof r)) { char m[64] = "Open-Meteo: "; int k = strlen_(m); for (int i = 0; r[i] && k < 62; i++) m[k++] = r[i]; m[k] = 0; wlog(0, m); }
        else wlog(0, "Unexpected answer: tap Details");
        u32 k = len < sizeof bad_reply - 1 ? len : sizeof bad_reply - 1; memcpy(bad_reply, j, k); bad_reply[k] = 0; bad_len = k;
        return;
    }
    int v; const char *p;
    if ((p = find_key(c, se, "temperature_2m"))) num10(p, &cur_t);
    if ((p = find_key(c, se, "apparent_temperature"))) num10(p, &cur_feel);
    if ((p = find_key(c, se, "relative_humidity_2m"))) { num10(p, &v); cur_hum = v / 10; }
    if ((p = find_key(c, se, "wind_speed_10m"))) { num10(p, &v); cur_wind = v; }   /* km/h, tenths */
    if ((p = find_key(c, se, "weather_code"))) { num10(p, &v); cur_code = v / 10; }
    if ((p = find_key(c, se, "is_day"))) { num10(p, &v); cur_day = v / 10; }
    str(c, se, "time", cur_time, sizeof cur_time);
    const char *h = section(j, end, "hourly", &se);
    if (h) {
        static char times[NH * 20]; int nt = arrstr(h, se, "time", times, 20, NH, 0);
        int t[NH], cd[NH], rn[NH], dy[NH]; int a = arr10(h, se, "temperature_2m", t, NH), b2 = arr10(h, se, "weather_code", cd, NH);
        int r2 = arr10(h, se, "precipitation_probability", rn, NH), d2 = arr10(h, se, "is_day", dy, NH);
        h_n = nt < a ? nt : a; if (b2 < h_n) h_n = b2;
        for (int i = 0; i < h_n; i++) { h_t[i] = t[i]; h_code[i] = cd[i] / 10; h_rain[i] = i < r2 ? rn[i] / 10 : 0; h_day[i] = i < d2 ? dy[i] / 10 : 1;
            const char *tm = times + i * 20; int k = 0; while (tm[k] && tm[k] != 'T') k++; int q = 0; if (tm[k]) for (k++; tm[k] && q < 5; k++) h_time[i][q++] = tm[k]; h_time[i][q] = 0; }
    }
    const char *d = section(j, end, "daily", &se);
    if (d) {
        int mx[7], mn[7], cd[7], rn[7]; int a = arr10(d, se, "temperature_2m_max", mx, 7), b2 = arr10(d, se, "temperature_2m_min", mn, 7);
        int c2 = arr10(d, se, "weather_code", cd, 7), r2 = arr10(d, se, "precipitation_probability_max", rn, 7);
        int nt = arrstr(d, se, "time", &d_date[0][0], 11, 7, 0);
        d_n = a < b2 ? a : b2; if (c2 < d_n) d_n = c2; if (nt < d_n) d_n = nt;
        for (int i = 0; i < d_n; i++) { d_max[i] = mx[i]; d_min[i] = mn[i]; d_code[i] = cd[i] / 10; d_rain[i] = i < r2 ? rn[i] / 10 : 0; }
    }
    have = 1; fetched_ms = plat_ms(); hscroll = 0; bad_len = 0;
    status[0] = 0; cat_(status, "Updated "); { int k = 0; while (cur_time[k] && cur_time[k] != 'T') k++; if (cur_time[k]) cat_(status, cur_time + k + 1); }
    ui_dirty();
}
static void search_done(int ok) {
    if (!ok || !query[0]) return;
    static char path[200]; path[0] = 0; cat_(path, "/v1/search?count=6&language=en&format=json&name="); urlenc(path, query);
    u32 n; if (!get("geocoding-api.open-meteo.com", path, &n)) return;
    const char *j = (const char *)reply(&n), *end = j + strlen_(j);
    s_n = 0;
    const char *p = find_key(j, end, "results");
    if (p && *p == '[') {
        for (p++; p < end && s_n < 6;) {
            while (p < end && *p != '{' && *p != ']') p++; if (p >= end || *p == ']') break;
            const char *q = p; int dd = 0; for (; q < end; q++) { if (*q == '{') dd++; else if (*q == '}' && --dd == 0) break; }
            char nm[40], a1[40], co[40]; str(p, q, "name", nm, sizeof nm); str(p, q, "admin1", a1, sizeof a1); str(p, q, "country", co, sizeof co);
            const char *la = find_key(p, q, "latitude"), *lo = find_key(p, q, "longitude");
            if (la && lo && nm[0]) {
                s_name[s_n][0] = 0; cat_(s_name[s_n], nm); if (a1[0]) { cat_(s_name[s_n], ", "); cat_(s_name[s_n], a1); } if (co[0] && strlen_(s_name[s_n]) + strlen_(co) < 60) { cat_(s_name[s_n], ", "); cat_(s_name[s_n], co); }
                int k = 0; while ((la[k] >= '0' && la[k] <= '9') || la[k] == '.' || la[k] == '-') { if (k < 15) s_lat[s_n][k] = la[k]; k++; } s_lat[s_n][k < 15 ? k : 15] = 0;
                k = 0; while ((lo[k] >= '0' && lo[k] <= '9') || lo[k] == '.' || lo[k] == '-') { if (k < 15) s_lon[s_n][k] = lo[k]; k++; } s_lon[s_n][k < 15 ? k : 15] = 0;
                s_n++;
            }
            p = q + 1;
        }
    }
    if (!s_n) { wlog(0, "No place by that name"); sound_play(SND_ERROR); return; }
    mode = 1; status[0] = 0; cat_(status, "Tap the place you mean"); ui_dirty();
}
static void choose(int i) {
    place[0] = 0; cat_(place, s_name[i]); lat[0] = 0; cat_(lat, s_lat[i]); lon[0] = 0; cat_(lon, s_lon[i]);
    mode = 0; have = 0; save(); ui_draw_now(); fetch();         /* (not the last place's weather under the new name) */
}

/* ---- the window ---- */
#define W_W 290
#define W_H 186
static void w_open(int arg) {
    (void)arg; load();
    if (lat[0] && net_cfg.up && (!have || plat_ms() - fetched_ms > 15 * 60000)) { ui_draw_now(); fetch(); }
}
static const char *const wd[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static int weekday(const char *date) {                     /* "2026-12-21" */
    int y = 0, m = 0, d = 0, i = 0; for (; i < 4; i++) y = y * 10 + (date[i] - '0'); m = (date[5] - '0') * 10 + date[6] - '0'; d = (date[8] - '0') * 10 + date[9] - '0';
    if (m < 3) { m += 12; y--; } return (((d + 13 * (m + 1) / 5 + y + y / 4 - y / 100 + y / 400 + 6) % 7) + 7) % 7;
}
static void w_draw(int cx, int cy) {
    gfx_fill(cx, cy, W_W, W_H, C_FACE);
    /* toolbar: the place, Place..., the unit, Refresh, the tabs */
    field(cx + 2, cy + 2, 146, 15, C_PAPER); gfx_clip(cx + 3, cy + 2, 144, 15); gfx_text(cx + 5, cy + 6, place[0] ? place : "No place chosen", place[0] ? C_TEXT : C_SHADOW); gfx_noclip(); gfx_clip(cx, cy, W_W, W_H);
    gfx_button(cx + 150, cy + 2, 40, 15, hot == 0, "Place");
    gfx_button(cx + 192, cy + 2, 26, 15, hot == 1, fahr ? "\x7F" "F" : "\x7F" "C");
    gfx_button(cx + 220, cy + 2, 30, 15, hot == 2 || busy, "Get");
    gfx_button(cx + 252, cy + 2, 36, 15, hot == 3, tab ? "Now" : "Week");
    gfx_clip(cx + 2, cy + W_H - 12, W_W - 4, 11); gfx_text(cx + 4, cy + W_H - 11, status, C_SHADOW); gfx_noclip(); gfx_clip(cx, cy, W_W, W_H);
    if (bad_len) gfx_button(cx + W_W - 50, cy + W_H - 14, 48, 13, hot == 6, "Details");
    int y0 = cy + 20, ah = W_H - 34;
    if (mode == 1) {                                      /* search results */
        field(cx + 2, y0, W_W - 4, ah, C_PAPER);
        for (int i = 0; i < s_n; i++) { gfx_clip(cx + 4, y0 + 4 + i * 20, W_W - 8, 18); gfx_button(cx + 4, y0 + 4 + i * 20, W_W - 8, 18, hot == 10 + i, 0); gfx_text(cx + 10, y0 + 9 + i * 20, s_name[i], C_TEXT); gfx_noclip(); gfx_clip(cx, cy, W_W, W_H); }
        return;
    }
    /* a sky behind it all: day or night */
    if (cur_day || !have) gfx_vgrad(cx + 2, y0, W_W - 4, ah, RGB(110, 170, 230), RGB(200, 226, 246));
    else gfx_vgrad(cx + 2, y0, W_W - 4, ah, RGB(20, 28, 70), RGB(60, 70, 120));
    gfx_bevel(cx + 2, y0, W_W - 4, ah, 1);
    u16 ink = cur_day || !have ? RGB(20, 30, 60) : RGB(230, 236, 255), soft = cur_day || !have ? RGB(50, 70, 110) : RGB(170, 180, 220);
    if (!have) {
        gfx_text(cx + 12, y0 + 12, place[0] ? "Tap Get to fetch the forecast." : "Tap Place and type a town or city.", ink);
        gfx_text(cx + 12, y0 + 30, "Forecasts come from Open-Meteo,", soft); gfx_text(cx + 12, y0 + 40, "a free weather service.", soft);
        wicon(cx + W_W / 2, y0 + 90, 20, 2, 1); return;
    }
    gfx_clip(cx + 3, y0 + 1, W_W - 6, ah - 2);
    if (tab == 0) {
        wicon(cx + 34, y0 + 30, 18, cur_code, cur_day);
        char b[24] = ""; deg(b, cur_t); gfx_text2x(cx + 66, y0 + 10, b, ink); gfx_text2x(cx + 67, y0 + 10, b, ink);
        gfx_text(cx + 66, y0 + 32, code_name(cur_code), ink);
        int rx = cx + 172;
        b[0] = 0; cat_(b, "Feels like "); deg(b, cur_feel); gfx_text(rx, y0 + 8, b, ink);
        b[0] = 0; cat_(b, "Humidity "); { char t[6]; itoa_(cur_hum, t); cat_(b, t); } cat_(b, "%"); gfx_text(rx, y0 + 20, b, ink);
        b[0] = 0; cat_(b, "Wind "); { int w = fahr ? cur_wind * 62 / 1000 : cur_wind / 10; char t[6]; itoa_(w, t); cat_(b, t); } cat_(b, fahr ? " mph" : " km/h"); gfx_text(rx, y0 + 32, b, ink);
        /* the next hours, from now */
        int start = 0; for (int i = 0; i < h_n; i++) { if (mem_cmp(h_time[i], cur_time + 11, 2) == 0) { start = i; break; } }
        int cols = 7, cw = (W_W - 8) / cols, hy = y0 + 56;
        gfx_hline(cx + 4, hy - 4, W_W - 8, soft);
        for (int c = 0; c < cols; c++) {
            int i = start + hscroll + c; if (i >= h_n) break;
            int x = cx + 4 + c * cw;
            char t[8] = ""; if (c == 0 && !hscroll) cat_(t, "Now"); else { int hr = (h_time[i][0] - '0') * 10 + h_time[i][1] - '0';
                if (ui_look.clock12) { int h12 = hr % 12; if (!h12) h12 = 12; itoa_(h12, t); cat_(t, hr < 12 ? "am" : "pm"); } else { two(t, hr); cat_(t, "h"); } }
            gfx_textc(x, hy, cw, t, soft);
            wicon(x + cw / 2, hy + 24, 8, h_code[i], h_day[i]);
            t[0] = 0; deg(t, h_t[i]); gfx_textc(x, hy + 40, cw, t, ink);
            if (h_rain[i] >= 20) { t[0] = 0; itoa_(h_rain[i], t); cat_(t, "%"); gfx_textc(x, hy + 52, cw, t, RGB(40, 90, 200)); }
        }
        gfx_button(cx + 4, y0 + ah - 18, 20, 15, hot == 4, "<"); gfx_button(cx + W_W - 28, y0 + ah - 18, 20, 15, hot == 5, ">");
        gfx_textc(cx + 26, y0 + ah - 14, W_W - 56, "the next hours", soft);
    } else {
        for (int i = 0; i < d_n; i++) {
            int y = y0 + 4 + i * 19;
            gfx_text(cx + 10, y + 5, i == 0 ? "Today" : wd[weekday(d_date[i])], ink);
            wicon(cx + 62, y + 8, 7, d_code[i], 1);
            gfx_text(cx + 78, y + 5, code_name(d_code[i]), ink);
            char t[12] = ""; deg(t, d_max[i]); gfx_text(cx + 186, y + 5, t, ink);
            t[0] = 0; deg(t, d_min[i]); gfx_text(cx + 216, y + 5, t, soft);
            if (d_rain[i] >= 10) { t[0] = 0; itoa_(d_rain[i], t); cat_(t, "%"); gfx_text(cx + 250, y + 5, t, RGB(40, 90, 200)); }
            if (i + 1 < d_n) gfx_hline(cx + 8, y + 18, W_W - 16, soft);
        }
    }
    gfx_noclip(); gfx_clip(cx, cy, W_W, W_H);
}
static void w_press(int x, int y, int btn, int dbl) {
    (void)dbl;
    if (busy) return;
    if (bad_len && in(x, y, W_W - 50, W_H - 14, 48, 13)) { hot = 6; reader_open_text("Open-Meteo's answer", bad_reply, bad_len); return; }
    if (btn == 1) { if (mode) { mode = 0; status[0] = 0; } return; }
    if (in(x, y, 150, 2, 40, 15) || in(x, y, 2, 2, 146, 15)) { hot = 0; query[0] = 0; ui_keyboard("Weather for which town or city?", query, 40, 0, search_done); return; }
    if (in(x, y, 192, 2, 26, 15)) { hot = 1; fahr = !fahr; if (lat[0]) save(); return; }
    if (in(x, y, 220, 2, 30, 15)) { hot = 2; if (!lat[0]) { query[0] = 0; ui_keyboard("Weather for which town or city?", query, 40, 0, search_done); } else { ui_draw_now(); fetch(); } return; }
    if (in(x, y, 252, 2, 36, 15)) { hot = 3; tab = !tab; return; }
    if (mode == 1) { for (int i = 0; i < s_n; i++) if (in(x, y, 4, 24 + i * 20, W_W - 8, 18)) { hot = 10 + i; choose(i); return; } return; }
    if (have && tab == 0) {
        int ah = W_H - 34;
        if (in(x, y, 4, 20 + ah - 18, 20, 15)) { hot = 4; hscroll -= 6; if (hscroll < 0) hscroll = 0; }
        if (in(x, y, W_W - 28, 20 + ah - 18, 20, 15)) { hot = 5; hscroll += 6; if (hscroll > 24) hscroll = 24; }
    }
}
static void w_release(void) { hot = -1; }
static void w_tick(void) { if (lat[0] && net_cfg.up && have && !busy && plat_ms() - fetched_ms > 30 * 60000 && plat_ms() - tried_ms > 5 * 60000) fetch(); }   /* every half hour while open; no answer: again after 5 minutes */
const char *const icon_weather[] = {
"................","..y..y..........","...yyy..........",".yyyyyyy........","..yyyyy.kkk.....",".y.yyykkwwwkk...","...y.kwwwwwwwk..","....kwwwwwwwwwk.",
"..kkwwwwwwwwwwk.",".kwwwwwwwwwwwwk.",".kwwwwwwwwwwwwk.","..kkkkkkkkkkkk..","...b...b...b....","..b...b...b.....",".b...b...b......","................"};
const App app_weather = { "Weather", icon_weather, W_W, W_H, w_open, w_draw, w_press, 0, w_release, w_tick };
