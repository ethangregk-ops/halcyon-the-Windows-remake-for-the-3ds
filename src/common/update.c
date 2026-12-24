/* Halcyon Update (Start menu; System > About > Updates): the newest Halcyon from GitHub, as a
 * little website of its own, the way updates looked around the turn of the century.
 * Asks GitHub's API for the latest release of the Halcyon repository; Install downloads its
 * halcyon.firm, checks it (size, FIRM header, every section's SHA-256, and that it is Halcyon),
 * keeps the old one as halcyon.firm.bak and writes the new one where the old one was.
 * Older versions: the one you had before (the .bak, no internet needed) and the list of every release; the one you pick is
 * installed in the same way.
 * Alerts: once a day, when nothing else is going on, it looks by itself; a balloon and an icon
 * in the tray say when there is a newer one. /halcyon/UPDATE.CFG ("repo=owner/name") points it
 * at another repository; UPDATE.LOG is the history. */
#include "text.h"
#include "ui.h"
#include "net.h"
#include "tls.h"
#include "fat.h"
#include "sound.h"
#include "crypto.h"
#include "netaudio.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
const char *apps_cfg_dir(void); int apps_sd(void); void fat_now(u16 *fd, u16 *ft); void apps_save_look(void);
void reader_open_text(const char *title, const char *text, u32 len);

#define UW 308
#define UH 196
#define BAN 30                                                    /* the banner */
#define SIDE 100                                                  /* the list of links */
#define PX (SIDE + 8)                                             /* the page */
#define PW (UW - PX - 6)
static void load_cfg(void);
static char repo[100] = "ethangregk-ops/halcyon-the-Windows-remake-for-the-3ds";
const char *update_repo(void) { load_cfg(); return repo; }      /* the Store is there too */
static char latest[32], rel_name[64], firm_url[1024], status[128];
static u32 firm_size, have, step_n;
static int state, hot = -1;                                       /* 0 not looked, 1 up to date, 2 newer there, 3 installed, 4 failed, 5 working */
enum { P_WELCOME, P_FIND, P_NEWS, P_OLD, P_HISTORY, P_ALERTS, P_ABOUT };
static int page;
static char notes[8192];
/* Older versions: every release with a halcyon.firm, the newest first. While one is looked at (old), latest, notes and firm_* are its */
#define MAXV 60
#define ROWS 6
static struct { u32 num, id, date, size; char ver[16]; } vers[MAXV];
static int nvers, vfirst, old, vstate;                            /* vstate: 0 not asked, 1 the list, 2 one of them, 3 couldn't, 4 asking, 5 go back to the one before? */
static char prev[16]; static int prev_ok;                         /* the backup's version ("": there's none that can be used); looked at already */
#define OY (prev[0] ? 20 : 0)                                     /* the strip that offers it */
static void drop_old(void) { if (old && state != 3) { old = 0; state = 0; latest[0] = 0; notes[0] = 0; firm_url[0] = 0; status[0] = 0; } if (vstate == 2 || vstate == 5) vstate = nvers ? 1 : 0; }

static void say(const char *m) { status[0] = 0; int k = 0; for (; m[k] && k < 126; k++) status[k] = m[k]; status[k] = 0; ui_draw_now(); }
static void failed(const char *m) { state = 4; say(m); sound_play(SND_ERROR); }
static const char *jkey(const char *s, const char *e, const char *key) {
    int L = strlen_(key);
    for (const char *p = s; p + L + 2 < e; p++) if (*p == '"' && !mem_cmp(p + 1, key, L) && p[1 + L] == '"') { p += L + 2; while (p < e && (*p == ' ' || *p == ':')) p++; return p; }
    return 0;
}
static u32 jstr(const char *p, const char *e, char *o, u32 max) {     /* a JSON string (escapes decoded; non-ASCII to '?') */
    u32 k = 0; if (p >= e || *p != '"') { o[0] = 0; return 0; } p++;
    while (p < e && *p != '"' && k + 1 < max) {
        char c = *p++;
        if (c == '\\' && p < e) { char x = *p++; c = x == 'n' ? '\n' : x == 'r' ? '\r' : x == 't' ? ' ' : x; if (x == 'u' && p + 4 <= e) { u32 v = 0; for (int i = 0; i < 4; i++) { char h = *p++; v = v * 16 + (u32)(h <= '9' ? h - '0' : (h | 32) - 'a' + 10); } c = font_ch(v); if (!c) continue; } }
        else if ((u8)c >= 0x80) { p--; c = font_ch(utf8_get(&p, e)); if (!c) continue; }
        if (c != '\r') o[k++] = c;
    }
    o[k] = 0; return k;
}
static void load_cfg(void) {
    static int done; if (done || !apps_sd_soon()) return; done = 1;
    char p[48] = "", t[160]; u32 n = 0; cat_(p, apps_cfg_dir()); if (p[1]) cat_(p, "/"); cat_(p, "UPDATE.CFG");
    if (!apps_sd() || !fat_read(p, t, sizeof t - 1, &n)) return; t[n] = 0;
    for (char *l = t; *l;) {
        char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0;
        if (!mem_cmp(l, "repo=", 5)) { int k = 0; for (char *q = l + 5; *q && *q != '\r' && *q != ' ' && k < 99; q++) repo[k++] = *q; repo[k] = 0; }
        *e = sv; l = *e ? e + 1 : e;
    }
}
/* "v1.2.3" / "1.2.3" -> 1002003 (each part up to 999) */
static u32 ver_num(const char *v) {
    if (*v == 'v' || *v == 'V') v++;
    u32 r = 0; for (int part = 0; part < 3; part++) { u32 n = 0; while (*v >= '0' && *v <= '9') n = n * 10 + (u32)(*v++ - '0'); r = r * 1000 + (n > 999 ? 999 : n); if (*v == '.') v++; }
    return r;
}
/* the version in a tag or a title: "v1.0.2", "Halcyon 1.0.2" -> "1.0.2". Digits, a dot, digits: "release#1" has none */
static int find_ver(const char *t, char *o, int max) {
    o[0] = 0;
    for (const char *p = t; *p; p++) {
        if (*p < '0' || *p > '9' || (p > t && ((p[-1] >= '0' && p[-1] <= '9') || p[-1] == '.'))) continue;
        const char *q = p; while (*q >= '0' && *q <= '9') q++;
        if (*q != '.' || q[1] < '0' || q[1] > '9') continue;
        int k = 0; while (((*p >= '0' && *p <= '9') || (*p == '.' && p[1] >= '0' && p[1] <= '9')) && k < max - 1) o[k++] = *p++;
        o[k] = 0; return 1;
    }
    return 0;
}
static u8 *buf(void) { u32 hs; return (u8 *)plat_heap(&hs) + (16u << 20); }
int update_has_new(void) { return !ui_look.upd_off && ui_look.upd_new[0] && ver_num(ui_look.upd_new) > ver_num(HALCYON_VER); }
static u32 today(void) { RtcTime t; plat_rtc(&t); return t.ok ? (u32)(t.year * 10000 + t.month * 100 + t.day) : 0; }
static void put_date(char *o, u32 d) {                             /* 20261221 -> 2026-12-21 */
    char t[12]; itoa_((int)d, t); int k = strlen_(o); for (int i = 0; t[i]; i++) { o[k++] = t[i]; if (i == 3 || i == 5) o[k++] = '-'; } o[k] = 0;
}

/* ---- getting things: streamed, so there's something to show, and no shared memory is needed for the daily look ---- */
static void quiet_line(void) {                                    /* the one connection: a podcast keeps its place, a video waits */
    int a = na_state(); if (a != NA_OFF && a != NA_PAUSED) { if (na_before_sleep) na_before_sleep(); na_stop(); }
    http_stream_take();
}
static void (*get_tick)(u32);
static int get(const char *url, u8 *b, u32 max, u32 *n, int show) {   /* follows redirects; the HTTP status, 0 or less: no connection */
    static char u[1024], path[1024]; int k = 0; for (; url[k] && k < 1023; k++) u[k] = url[k]; u[k] = 0;
    static char ref[256]; memcpy(ref, http_stream_referer, 256); http_stream_referer[0] = 0;   /* a video's page is nobody's business */
    int st = 0; *n = 0;
    for (int hop = 0, again = 0; hop < 6; hop++) {
        char host[100]; const char *q = u; if (mem_cmp(q, "https://", 8)) { st = 0; break; } q += 8;
        k = 0; while (*q && *q != '/' && k < 99) host[k++] = *q++; host[k] = 0;
        k = 0; while (*q && k < 1023) path[k++] = *q++; path[k] = 0;
        st = http_stream_open2(host, 443, path, 0, 1, 0);
        if (st <= 0 && !again) { again = 1; tls_prefer12(host); hop--; continue; }        /* once more, over TLS 1.2 */
        if (st >= 300 && st < 400 && http_location[0]) {
            http_stream_close(); u[0] = 0; if (http_location[0] == '/') { cat_(u, "https:"); if (http_location[1] != '/') { cat_(u, "//"); cat_(u, host); } }
            int l = strlen_(u); for (int i = 0; http_location[i] && l < 1023; i++) u[l++] = http_location[i]; u[l] = 0; continue;
        }
        break;
    }
    memcpy(http_stream_referer, ref, 256);
    if (st != 200) { http_stream_close(); return st; }
    u32 last = plat_ms(), drawn = 0;
    while (*n < max) {
        int r = http_stream_read(b + *n, max - *n > 16384 ? 16384 : max - *n, 50);
        if (r > 0) { *n += (u32)r; last = plat_ms(); }
        else if (r == 0) break;
        else if (r == -1 || plat_ms() - last > 20000) { http_stream_close(); return 0; }
        if (show && plat_ms() - drawn > 200) { drawn = plat_ms(); have = *n; if (get_tick) get_tick(*n); else ui_draw_now(); }
    }
    http_stream_close(); have = *n; return st;
}
int update_get(const char *url, u8 *b, u32 max, u32 *n, void (*tick)(u32)) { quiet_line(); u32 h = have; get_tick = tick; int st = get(url, b, max, n, tick != 0); get_tick = 0; have = h; return st; }     /* for Books */
static int bad_answer(int st, char *why) {                          /* 1: not a good one, why is filled in */
    if (st == 200) return 0;
    if (st == 404) cat_(why, "There's no release on GitHub yet.");
    else if (st == 403 || st == 429) cat_(why, "GitHub has had too many questions from this network. Try again in an hour.");
    else { char t[8]; itoa_(st, t); cat_(why, "GitHub didn't answer ("); cat_(why, st <= 0 ? "no connection" : t); cat_(why, ")."); }
    return 1;
}
static u32 num_at(const char *q, const char *e) { u32 v = 0; if (q) for (; q < e && *q >= '0' && *q <= '9'; q++) v = v * 10 + (u32)(*q - '0'); return v; }
/* a release (0: the latest one, else its id) -> latest, rel_name, notes, firm_url, firm_size. 1 ok, else why is filled in */
static int ask_github(u32 id, char *why) {
    load_cfg(); latest[0] = 0; firm_url[0] = 0; notes[0] = 0; rel_name[0] = 0; firm_size = 0; why[0] = 0;
    static u8 js[96 * 1024]; u32 n = 0; static char url[200];
    url[0] = 0; cat_(url, "https://api.github.com/repos/"); cat_(url, repo); cat_(url, "/releases/"); if (id) { char t[12]; itoa_((int)id, t); cat_(url, t); } else cat_(url, "latest");
    int st = get(url, js, sizeof js - 1, &n, 0);
    if (bad_answer(st, why)) return 0;
    js[n] = 0; const char *s = (const char *)js, *e = s + n;
    static char tag[64]; tag[0] = 0;
    const char *t = jkey(s, e, "tag_name"); if (t) jstr(t, e, tag, sizeof tag);
    const char *nm = jkey(s, e, "name"); if (nm) jstr(nm, e, rel_name, sizeof rel_name);
    if (!find_ver(tag, latest, sizeof latest)) find_ver(rel_name, latest, sizeof latest);   /* the tag, else the title */
    const char *bd = jkey(s, e, "body"); if (bd) jstr(bd, e, notes, sizeof notes);
    const char *as = jkey(s, e, "assets");
    for (const char *an = as ? jkey(as, e, "name") : 0; an;) {     /* the asset called halcyon.firm */
        char name[64]; jstr(an, e, name, sizeof name);
        const char *nx = jkey(an, e, "name");
        if (!mem_cmp(name, "halcyon.firm", 13)) {
            const char *u = jkey(an, nx ? nx : e, "browser_download_url"), *sz = jkey(an, nx ? nx : e, "size");
            if (u) jstr(u, e, firm_url, sizeof firm_url);
            firm_size = num_at(sz, e);
            break;
        }
        an = nx;
    }
    if (!latest[0]) { cat_(why, t ? "The newest release has no version number in its tag or title." : "GitHub's answer made no sense."); return 0; }
    if (id) return 1;
    /* remember it: the date, and the version if it's newer (the tray shows that until it's installed) */
    int newer = ver_num(latest) > ver_num(HALCYON_VER) && firm_url[0]; ui_look.upd_day = today(); ui_look.upd_new[0] = 0;
    if (newer) for (int i = 0; i < 15 && latest[i]; i++) { ui_look.upd_new[i] = latest[i]; ui_look.upd_new[i + 1] = 0; }
    apps_save_look(); return 1;
}
/* every release -> vers. 1 ok, else why is filled in */
static int ask_list(char *why) {
    load_cfg(); nvers = 0; why[0] = 0; char *js = (char *)buf(); u32 n = 0; static char url[200];
    url[0] = 0; cat_(url, "https://api.github.com/repos/"); cat_(url, repo); cat_(url, "/releases?per_page=60");
    if (bad_answer(get(url, (u8 *)js, (4u << 20) - 1, &n, 0), why)) return 0;
    js[n] = 0; int depth = 0, str = 0; const char *s = 0;
    for (const char *p = js, *z = js + n; p < z && nvers < MAXV; p++) {
        if (str) { if (*p == '\\') p++; else if (*p == '"') str = 0; continue; }
        if (*p == '"') { str = 1; continue; }
        if (*p == '{' || *p == '[') { if (++depth == 2) s = p; continue; }
        if (*p != '}' && *p != ']') continue;
        if (--depth != 1 || !s) continue;
        const char *e = p; char t[64] = "", v[16]; u32 size = 0; int has = 0;            /* one release: s to e */
        const char *tg = jkey(s, e, "tag_name"); if (!tg) continue;
        jstr(tg, e, t, sizeof t); if (!find_ver(t, v, sizeof v)) { t[0] = 0; const char *nm = jkey(tg, e, "name"); if (nm) jstr(nm, e, t, sizeof t); if (!find_ver(t, v, sizeof v)) continue; }
        const char *as = jkey(s, e, "assets"); for (const char *an = as ? jkey(as, e, "name") : 0; an && !has; an = jkey(an, e, "name")) { jstr(an, e, t, sizeof t); if (!mem_cmp(t, "halcyon.firm", 13)) { has = 1; size = num_at(jkey(an, e, "size"), e); } }
        u32 id = num_at(jkey(s, e, "id"), e); if (!has || !id || id > 0x7FFFFFFF) continue;
        u32 d = 0; const char *pd = jkey(s, e, "published_at"); if (pd && *pd == '"') for (int i = 1; i <= 10 && pd + i < e; i++) if (pd[i] >= '0' && pd[i] <= '9') d = d * 10 + (u32)(pd[i] - '0');
        int i = nvers++; u32 num = ver_num(v); while (i > 0 && vers[i - 1].num < num) { vers[i] = vers[i - 1]; i--; }
        vers[i].num = num; vers[i].id = id; vers[i].date = d; vers[i].size = size; memcpy(vers[i].ver, v, sizeof v);
    }
    if (!nvers) { cat_(why, "There's no Halcyon to install in the list GitHub sent."); return 0; }
    return 1;
}
static void look_prev(void);
static void old_list(void) {                                      /* "Older versions" */
    static char why[128]; vfirst = 0; status[0] = 0; nvers = 0; vstate = 4; ui_draw_now(); look_prev();
    if (!net_cfg.up) { cat_(status, "You're not online. Join Wi-Fi first, then try again."); vstate = 3; sound_play(SND_ERROR); return; }
    ui_draw_now(); quiet_line();
    if (ask_list(why)) vstate = 1; else { cat_(status, why); vstate = 3; sound_play(SND_ERROR); }
    ui_dirty();
}
static void old_pick(int i) {                                     /* one of them: its notes and its file */
    static char why[128]; vstate = 4; status[0] = 0; ui_draw_now(); quiet_line(); old = 1; state = 0;
    int ok = net_cfg.up && ask_github(vers[i].id, why); if (!net_cfg.up) { why[0] = 0; cat_(why, "You're not online. Join Wi-Fi first, then try again."); }
    if (ok && !firm_url[0]) { ok = 0; cat_(why, "This release has no halcyon.firm."); }
    if (ok) { vstate = 2; state = 2; } else { drop_old(); cat_(status, why); vstate = 3; sound_play(SND_ERROR); }
    ui_dirty();
}
static void look(void) {                                          /* "Find updates" */
    page = P_FIND; state = 0; step_n = 0;
    if (!net_cfg.up) { failed("You're not online. Join Wi-Fi first, then try again."); return; }
    state = 5; say("Looking for updates..."); quiet_line();
    static char why[128]; drop_old(); if (!ask_github(0, why)) { failed(why); return; }
    if (ver_num(latest) > ver_num(HALCYON_VER)) {
        if (!firm_url[0]) { failed("There's a newer Halcyon, but its release has no halcyon.firm yet."); return; }
        state = 2; say(""); sound_play(SND_DING);
    } else { state = 1; say(""); }
}
/* once a day, when you're not busy and nothing else uses the line (called every few seconds) */
void update_bg_tick(void) {
#ifdef HALCYON_APP
    return;                                                   /* releases are the .firm */
#endif
    static u32 online, next; u32 now = plat_ms();
    if (ui_look.upd_off || !net_cfg.up) { online = 0; return; }
    if (!online) { online = now ? now : 1; next = now + 60000; return; }        /* a minute after going online */
    if ((s32)(now - next) < 0) return;
    u32 d = today(); static u32 done_up; static int done;
    if (d ? ui_look.upd_day == d : done && now - done_up < 86400000u) return;
    extern int video_busy(void); int ui_quiet(u32 ms);
    if (state == 5 || video_busy() || net_line_hook || http_stream_state() == 1 || na_state() == NA_PLAYING || na_state() == NA_BUFFERING || !apps_sd() || !ui_quiet(15000)) return;
    if (old) { if (state == 3) return; drop_old(); }                 /* (an older one that waits for the restart stays as it is) */
    int keep = state; static char why[128];
    if (!ask_github(0, why)) { next = plat_ms() + 30 * 60000; if (keep == 2) state = 0; return; }   /* couldn't: again in half an hour */
    done = 1; done_up = plat_ms();
    if (state != 3) state = ver_num(latest) > ver_num(HALCYON_VER) && firm_url[0] ? 2 : 1;
    if (state != 3) status[0] = 0;
    if (update_has_new() && state != 3) { char m[48] = "Halcyon "; cat_(m, ui_look.upd_new); cat_(m, " is out (tap the tray)"); ui_notify(m, 1, 15000); sound_play(SND_DING); }
    ui_dirty();
}
void update_open_new(void) { drop_old(); page = P_FIND; ui_open(APP_UPDATE, -4); if (state != 2 && state != 3) { ui_draw_now(); look(); } }

/* the FIRM: header, section hashes, and Halcyon inside */
static int firm_ok(const u8 *f, u32 n, char *why) {
    if (n < 0x200 || mem_cmp(f, "FIRM", 4)) { cat_(why, "not a FIRM file"); return 0; }
    for (int i = 0; i < 4; i++) {
        const u8 *h = f + 0x40 + 0x30 * i;
        u32 off = h[0] | h[1] << 8 | h[2] << 16 | (u32)h[3] << 24, size = h[8] | h[9] << 8 | h[10] << 16 | (u32)h[11] << 24;
        if (!size) continue;
        if (off < 0x200 || off + size > n || off + size < off) { cat_(why, "a section is outside the file"); return 0; }
        u8 d[32]; sha256(f + off, size, d);
        if (mem_cmp(d, h + 16, 32)) { cat_(why, "a section's checksum is wrong (damaged download)"); return 0; }
    }
    int found = 0; for (u32 i = 0; i + 8 < n && !found; i++) if (f[i] == 'H' && !mem_cmp(f + i, "Halcyon/", 8)) found = 1;
    if (!found) { cat_(why, "it isn't Halcyon"); return 0; }
    return 1;
}
static char where[96];                                            /* the firm Halcyon was started from (best guess) */
static void find_target(void) {
    FatEnt e; where[0] = 0;
    static const char *const c[4] = { "/luma/payloads/halcyon.firm", "/halcyon.firm", "/gm9/payloads/halcyon.firm", 0 };
    for (int i = 0; c[i]; i++) if (fat_stat(c[i], &e) && !e.dir) { cat_(where, c[i]); return; }
    cat_(where, "/luma/payloads/halcyon.firm");                       /* not found: where Luma's chainloader looks */
}
/* for restarting: the Halcyon on the card -> b, checked; its size, or 0. Another name in Luma's folder is found too */
u32 update_load_firm(u8 *b, u32 max) {
    u32 n = 0; char why[100] = ""; find_target();
    if (fat_read(where, b, max, &n) && firm_ok(b, n, why)) return n;
    static FatEnt l[64]; int c = fat_list("/luma/payloads", l, 64);
    for (int i = 0; i < c; i++) {
        int k = strlen_(l[i].name); if (l[i].dir || l[i].size > max || k < 5) continue;
        const char *x = l[i].name + k - 5; if (x[0] != '.' || (x[1] | 32) != 'f' || (x[2] | 32) != 'i' || (x[3] | 32) != 'r' || (x[4] | 32) != 'm') continue;
        char p[96] = "/luma/payloads/"; cat_(p, l[i].name); n = 0; why[0] = 0;
        if (fat_read(p, b, max, &n) && firm_ok(b, n, why)) return n;
    }
    return 0;
}
static void history_add(void) {
    char l[80] = ""; u32 d = today(); if (d) put_date(l, d); else cat_(l, "(no date)"); cat_(l, "|" HALCYON_VER "|"); cat_(l, latest); cat_(l, "\n");
    char p[48] = ""; cat_(p, apps_cfg_dir()); if (p[1]) cat_(p, "/"); cat_(p, "UPDATE.LOG");
    static char t[4096]; u32 n = 0; if (!fat_read(p, t, sizeof t - 100, &n)) n = 0; t[n] = 0;
    if (n > 3500) n = 0, t[0] = 0;
    cat_(t, l); u16 fd, ft; fat_now(&fd, &ft); fat_save(apps_cfg_dir(), "UPDATE.LOG", t, (u32)strlen_(t), fd, ft);
}
static void install(void) {
    if (state != 2 || !firm_url[0]) return;
    if (!apps_sd()) { failed("There's no SD card to install to."); return; }
    if (!net_cfg.up) { failed("You're not online. Join Wi-Fi first, then try again."); return; }
    u8 *b = buf(); u32 n = 0;
    state = 5; step_n = 1; have = 0; say("Downloading..."); quiet_line();
    int st = get(firm_url, b, 8u << 20, &n, 1);
    if (st != 200) { char m[80] = "The download failed ("; char t[8]; itoa_(st, t); cat_(m, st <= 0 ? "the connection was lost" : t); cat_(m, "). Nothing was changed."); failed(m); return; }
    step_n = 2; say("Checking it...");
    if (firm_size && n != firm_size) { failed("The download is incomplete. Nothing was changed: try again."); return; }
    char why[100] = "Not installed: "; if (!firm_ok(b, n, why)) { failed(why); return; }
    step_n = 3; say("Installing...");
    find_target();
    char dir[96] = "", name[40] = ""; { int s = strlen_(where); while (s > 0 && where[s - 1] != '/') s--; for (int i = 0; i < s - 1; i++) dir[i] = where[i]; dir[s > 1 ? s - 1 : 0] = 0; if (!dir[0]) { dir[0] = '/'; dir[1] = 0; } int k = 0; for (int i = s; where[i] && k < 39; i++) name[k++] = where[i]; name[k] = 0; }
    u16 fd, ft; fat_now(&fd, &ft); FatEnt e;
    if (!fat_stat(dir, &e)) {                                          /* /luma/payloads: make it */
        if (!fat_stat("/luma", &e)) fat_mkdir("/", "luma", fd, ft);
        fat_mkdir("/luma", "payloads", fd, ft);
    }
    char bak[110] = ""; cat_(bak, where); cat_(bak, ".bak"); char bakname[48] = ""; cat_(bakname, name); cat_(bakname, ".bak");
    int had = fat_stat(where, &e) && !e.dir;
    if (had) { if (fat_stat(bak, &e)) fat_erase(bak, 0); if (!fat_rename(where, bakname)) { char m[120] = "Couldn't keep the old one: "; cat_(m, fat_write_error()); failed(m); return; } }
    int ok = fat_save(dir, name, b, n, fd, ft), bad = 0;
    if (ok) { u32 got = 0; u8 *c = b + (8u << 20); if (!fat_read(where, c, 8u << 20, &got) || got != n || mem_cmp(c, b, (int)n)) { ok = 0; bad = 1; } }      /* read it back: a worn card can lie */
    if (!ok) {
        char m[120] = "Not saved: "; cat_(m, bad ? "the card didn't keep it whole" : fat_write_error());
        FatEnt x; if (fat_stat(where, &x)) fat_erase(where, 0);
        if (had) fat_rename(bak, name);                                 /* put the old one back */
        failed(m); return;
    }
    history_add(); ui_look.upd_new[0] = 0; apps_save_look(); prev_ok = 0;
    step_n = 4; state = 3; say(""); sound_play(SND_TADA);
}
/* going back without the internet: the .bak and the firm change places, so it can be undone in the same way */
static void bak_path(char *o) { find_target(); o[0] = 0; cat_(o, where); cat_(o, ".bak"); }
static int load_prev(u8 *b, u32 *n, char *why) {                    /* the backup -> b, checked */
    char p[110]; bak_path(p); *n = 0; FatEnt e;
    if (!apps_sd() || !fat_stat(p, &e) || e.dir) { cat_(why, "there's no backup on the card"); return 0; }
    if (e.size > (8u << 20) || !fat_read(p, b, 8u << 20, n) || *n != e.size) { cat_(why, "the backup can't be read"); return 0; }
    return firm_ok(b, *n, why);
}
static void look_prev(void) {
    if (prev_ok) return; prev[0] = 0; u8 *b = buf(); u32 n; char why[100] = ""; if (!apps_sd()) return; prev_ok = 1;
    if (!load_prev(b, &n, why)) return;
    for (u32 i = 0; i + 24 < n; i++) if (b[i] == 'H' && !mem_cmp(b + i, "Halcyon/", 8) && b[i + 8] >= '0' && b[i + 8] <= '9') {
        char t[16]; int k = 0; for (; k < 15 && ((b[i + 8 + (u32)k] >= '0' && b[i + 8 + (u32)k] <= '9') || b[i + 8 + (u32)k] == '.'); k++) t[k] = (char)b[i + 8 + (u32)k]; t[k] = 0;
        if (find_ver(t, prev, sizeof prev)) return; }
}
static void go_back(void) {
    old = 1; page = P_FIND; latest[0] = 0; cat_(latest, prev); notes[0] = 0; rel_name[0] = 0; firm_url[0] = 0;
    state = 5; step_n = 2; say("Checking it...");
    char why[120] = "Nothing was changed: "; u32 n; if (!load_prev(buf(), &n, why)) { prev_ok = 0; failed(why); return; }
    step_n = 3; say("Putting it back...");
    char bak[110], tmp[110] = "", name[40] = "", bn[48] = "", tn[48] = ""; bak_path(bak); cat_(tmp, where); cat_(tmp, ".was");
    { int s = strlen_(where), k = 0; while (s > 0 && where[s - 1] != '/') s--; for (int i = s; where[i] && k < 39; i++) name[k++] = where[i]; name[k] = 0; } cat_(bn, name); cat_(bn, ".bak"); cat_(tn, name); cat_(tn, ".was");
    FatEnt e; int had = fat_stat(where, &e) && !e.dir; char m[120] = "Nothing was changed: ";
    if (had && fat_stat(tmp, &e)) fat_erase(tmp, 0);                  /* left by one that was cut off: the two that count are both here */
    if (had && !fat_rename(where, tn)) { cat_(m, fat_write_error()); failed(m); return; }
    if (!fat_rename(bak, name)) { cat_(m, fat_write_error()); if (had) fat_rename(tmp, name); failed(m); return; }
    if (had) fat_rename(tmp, bn);
    prev_ok = 0; history_add(); ui_look.upd_new[0] = 0; apps_save_look();
    step_n = 4; state = 3; say(""); sound_play(SND_TADA);
}
static void show_notes(void) {                                     /* the release notes, made plain */
    static char o[8192]; u32 k = 0; const char *p = notes;
    if (rel_name[0]) { for (const char *q = rel_name; *q && k < 100; q++) o[k++] = *q; o[k++] = '\n'; o[k++] = '\n'; }
    while (*p && k + 4 < sizeof o) {
        if (p[0] == '!' && p[1] == '[') { while (*p && *p != '\n') p++; continue; }   /* pictures: left out */
        if (p[0] == '[') {                                            /* [text](link) -> text */
            const char *c = p + 1; while (*c && *c != ']' && *c != '\n') c++;
            if (*c == ']' && c[1] == '(') { for (const char *q = p + 1; q < c && k + 4 < sizeof o; q++) o[k++] = *q; p = c + 2; while (*p && *p != ')') p++; if (*p) p++; continue; }
        }
        if (*p == '#' && (p == notes || p[-1] == '\n')) { while (*p == '#' || *p == ' ') p++; continue; }
        if (*p == '*' || *p == '`') { p++; continue; }
        o[k++] = *p++;
    }
    o[k] = 0;
    reader_open_text(old ? "Release notes" : "What's new", k ? o : "No notes with this release.", k ? k : 27);
}


/* ---- drawing ---- */
#define INK   RGB(34, 40, 110)
#define LINK  RGB(30, 80, 190)
#define PAPER RGB(255, 253, 246)
#define SIDEC RGB(226, 230, 246)
#define GREEN RGB(46, 150, 70)
static void bold(int x, int y, const char *s, u16 c) { gfx_text(x, y, s, c); gfx_text(x + 1, y, s, c); }
static void link_(int x, int y, const char *s, int on) { u16 c = on ? RGB(200, 60, 30) : LINK; gfx_text(x, y, s, c); gfx_hline(x, y + 9, gfx_textw(s) - 1, c); }
static int para(int x, int y, int w, const char *s, u16 c) {        /* wrapped text; the y below it */
    int cols = w / 6;
    while (*s) {
        int len = 0; while (s[len] && s[len] != '\n') len++;
        int cut = len; if (len > cols) { cut = cols; while (cut > 0 && s[cut] != ' ') cut--; if (!cut) cut = cols; }
        char t[56]; int k = 0; for (; k < cut && k < 55; k++) t[k] = s[k]; t[k] = 0; gfx_text(x, y, t, c); y += 10;
        s += cut; while (*s == ' ') s++; if (*s == '\n') s++;
    }
    return y;
}
static void go_arrow(int x, int y, u16 c) { gfx_disc(x + 5, y + 5, 5, c); gfx_hline(x + 2, y + 5, 6, C_WHITE); gfx_line(x + 6, y + 3, x + 8, y + 5, C_WHITE); gfx_line(x + 6, y + 7, x + 8, y + 5, C_WHITE); }
static void tick_(int x, int y, u16 c) { for (int i = 0; i < 2; i++) { gfx_line(x, y + 3 + i, x + 2, y + 5 + i, c); gfx_line(x + 2, y + 5 + i, x + 7, y + i, c); } }
/* the list down the side: page -1 is a heading */
static const struct { const char *t; int page; } nav[] = {
    { "Halcyon Update", -1 }, { "Welcome", P_WELCOME }, { "Find updates", P_FIND }, { "Your updates", -1 }, { "What's new", P_NEWS }, { "Older versions", P_OLD }, { "Update history", P_HISTORY },
    { "Options", -1 }, { "Update alerts", P_ALERTS }, { "See also", -1 }, { "About updates", P_ABOUT } };
#define NNAV 11
static int nav_y(int i) { int y = BAN + 6; for (int k = 0; k < i; k++) y += 13; for (int k = 1; k <= i; k++) if (nav[k].page < 0) y += 4; return y; }
static void size_text(char *o, u32 b) { char t[8]; u32 k = b * 10 / 1048576; itoa_((int)(k / 10), t); cat_(o, t); cat_(o, "."); itoa_((int)(k % 10), t); cat_(o, t); cat_(o, " MB"); }
static int summary(char *o, int max) {                              /* the notes' first real sentence */
    const char *p = notes;
    while (*p) {
        while (*p == '\n' || *p == ' ') p++;
        const char *e = p; while (*e && *e != '\n') e++;
        if (*p && *p != '#' && *p != '!' && *p != '-' && *p != '`' && *p != '>' && e - p > 12) { int k = 0; for (const char *q = p; q < e && k < max - 4; q++) if (*q != '*' && *q != '`') o[k++] = *q; if (e - p > max - 4) { while (k > 0 && o[k - 1] != ' ') k--; if (k) k--; o[k++] = '.'; o[k++] = '.'; o[k++] = '.'; } o[k] = 0; return 1; }
        p = e;
    }
    o[0] = 0; return 0;
}
static char hist_t[4096]; static int hist_ok;
static void load_history(void) { hist_ok = 1; hist_t[0] = 0; u32 n = 0; char p[48] = ""; cat_(p, apps_cfg_dir()); if (p[1]) cat_(p, "/"); cat_(p, "UPDATE.LOG"); if (apps_sd() && fat_read(p, hist_t, sizeof hist_t - 1, &n)) hist_t[n] = 0; }
static void draw_page(int x, int y) {                              /* the page: x, y its corner */
    int y0 = y; char b[120];
    if (page == P_WELCOME) {
        bold(x, y, "Welcome to Halcyon Update", INK); y += 15;
        y = para(x, y, PW, "New programs, fixes and improvements for your 3DS, straight from the internet.", C_TEXT) + 5;
        if (update_has_new()) {
            gfx_fill(x - 2, y, PW + 2, 16, RGB(255, 240, 180)); gfx_rect(x - 2, y, PW + 2, 16, RGB(226, 180, 70));
            b[0] = 0; cat_(b, "Halcyon "); cat_(b, ui_look.upd_new); cat_(b, " is ready!"); bold(x + 4, y + 4, b, RGB(150, 80, 10)); 
        }
        y = y0 + 68; go_arrow(x, y, GREEN); link_(x + 15, y + 1, update_has_new() ? "See the update" : "Find updates now", hot == 100); y += 22;
        gfx_hline(x, y, PW, RGB(206, 210, 230)); y += 7;
        gfx_text(x, y, "Your Halcyon:  " HALCYON_VER, C_TEXT); y += 12;
        b[0] = 0; cat_(b, "Last looked:   "); if (!ui_look.upd_day) cat_(b, "never"); else if (ui_look.upd_day == today()) cat_(b, "today"); else put_date(b, ui_look.upd_day); gfx_text(x, y, b, C_TEXT); y += 12;
        gfx_text(x, y, ui_look.upd_off ? "Alerts:        off" : "Alerts:        on", C_TEXT);
    } else if (page == P_FIND) {
        bold(x, y, state == 1 ? "You're up to date" : state == 2 ? "An update is ready" : state == 3 ? old ? "It's installed" : "Update installed" : state == 4 ? "That didn't work" : state == 5 ? "One moment..." : "Find updates", INK); y += 15;
        if (state == 0) { y = para(x, y, PW, "Halcyon will ask GitHub if there's a newer version. Nothing is installed until you say so.", C_TEXT) + 8; go_arrow(x, y, GREEN); link_(x + 15, y + 1, "Look now", hot == 100); }
        else if (state == 1) {
            gfx_disc(x + 9, y + 11, 9, GREEN); tick_(x + 5, y + 7, C_WHITE);
            para(x + 26, y + 1, PW - 26, "This is the newest Halcyon. There's nothing to install.", C_TEXT); y += 34;
            gfx_text(x, y, "Your Halcyon:  " HALCYON_VER, C_TEXT); y += 12; b[0] = 0; cat_(b, "Newest:        "); cat_(b, latest); gfx_text(x, y, b, C_TEXT); y += 22;
            go_arrow(x, y, GREEN); link_(x + 15, y + 1, "Look again", hot == 100);
        } else if (state == 2) {
            gfx_fill(x - 2, y - 2, PW + 2, 74, C_WHITE); gfx_rect(x - 2, y - 2, PW + 2, 74, RGB(180, 188, 222));
            gfx_fill(x + 3, y + 3, 9, 9, C_WHITE); gfx_rect(x + 3, y + 3, 9, 9, INK); tick_(x + 4, y + 4, GREEN);
            b[0] = 0; cat_(b, "Halcyon "); cat_(b, latest); bold(x + 18, y + 4, b, INK); b[0] = 0; if (firm_size) size_text(b, firm_size); gfx_text(x + PW - 6 - gfx_textw(b), y + 4, b, C_SHADOW);
            static char sm[128]; if (summary(sm, 120)) para(x + 18, y + 17, PW - 24, sm, C_TEXT); else para(x + 18, y + 17, PW - 24, "A newer version of Halcyon.", C_TEXT);
            link_(x + 18, y + 59, "Read what's new", hot == 101); y += 80;
            gfx_button(x, y, 92, 18, hot == 102, "Install now"); y += 24;
            gfx_text(x, y, "You have " HALCYON_VER ". It's kept as", C_SHADOW); gfx_text(x, y + 10, "a backup.", C_SHADOW);
        } else if (state == 3) {
            gfx_disc(x + 9, y + 11, 9, GREEN); tick_(x + 5, y + 7, C_WHITE);
            b[0] = 0; cat_(b, "Halcyon "); cat_(b, latest); cat_(b, " is on your SD card. Restart to start using it."); para(x + 26, y + 1, PW - 26, b, C_TEXT); y += 38;
            gfx_button(x, y, 92, 18, hot == 102, "Restart now"); y += 26;
            para(x, y, PW, old ? "The Halcyon you had is next to it, as halcyon.firm.bak." : "Your old Halcyon is next to it, as halcyon.firm.bak.", C_SHADOW);
        } else if (state == 4) {
            gfx_disc(x + 9, y + 11, 9, RGB(200, 60, 40)); gfx_fill(x + 8, y + 5, 3, 8, C_WHITE); gfx_fill(x + 8, y + 15, 3, 3, C_WHITE);
            y = para(x + 26, y + 1, PW - 26, status, C_TEXT); if (y < y0 + 50) y = y0 + 50; go_arrow(x, y, GREEN); link_(x + 15, y + 1, old ? "Back" : "Try again", hot == 100);
        } else if (!step_n) { para(x, y, PW, "Looking for updates on GitHub...", C_TEXT); }
        else {                                                     /* installing: the steps, and how far the download is */
            static const char *const dl[3] = { "Download it", "Check it", "Install it" }, *const bk[3] = { "Find it on the card", "Check it", "Put it back" };
            int card = old && !firm_url[0]; const char *const *st = card ? bk : dl;
            for (u32 i = 0; i < 3; i++) { int yy = y + (int)i * 14; if (step_n > i + 1) tick_(x + 1, yy, GREEN); else if (step_n == i + 1) go_arrow(x - 1, yy - 1, LINK); else gfx_rect(x + 2, yy + 1, 7, 7, C_SHADOW);
                if (step_n == i + 1) bold(x + 16, yy, st[i], INK); else gfx_text(x + 16, yy, st[i], step_n > i + 1 ? C_TEXT : C_SHADOW); }
            y += 50; gfx_fill(x, y, PW - 4, 14, C_WHITE); gfx_bevel(x, y, PW - 4, 14, 1);
            int full = PW - 10, w = step_n > 1 ? full : firm_size ? (int)((unsigned long long)full * (have < firm_size ? have : firm_size) / firm_size) : 0;
            for (int i = 0; i + 7 <= w; i += 9) gfx_vgrad(x + 3 + i, y + 3, 7, 8, RGB(250, 190, 90), RGB(220, 110, 50));
            y += 19; b[0] = 0; if (!card) size_text(b, have); if (!card && firm_size) { cat_(b, " of "); size_text(b, firm_size); } gfx_text(x, y, b, C_TEXT); y += 14;
            para(x, y, PW, "Don't turn off the 3DS.", C_SHADOW);
        }
    } else if (page == P_OLD) {
        if (state == 3) {
            bold(x, y, "Older versions", INK); y += 15; b[0] = 0; cat_(b, "Halcyon "); cat_(b, latest); cat_(b, " is installed and waits for a restart. After that you can choose another one.");
            y = para(x, y, PW, b, C_TEXT) + 8; gfx_button(x, y0 + 58, 92, 18, hot == 102, "Restart now");
        } else if (vstate == 2) {
            u32 v = ver_num(latest), me = ver_num(HALCYON_VER);
            b[0] = 0; cat_(b, "Halcyon "); cat_(b, latest); bold(x, y, b, INK); b[0] = 0; if (firm_size) size_text(b, firm_size); gfx_text(x + PW - 6 - gfx_textw(b), y, b, C_SHADOW); y += 15;
            link_(x, y, "Read its notes", hot == 101); link_(x + PW - 6 - gfx_textw("Back to the list"), y, "Back to the list", hot == 103); y += 17;
            if (v == me) para(x, y, PW, "This is the one you have.", C_TEXT);
            else {
                gfx_button(x, y, 92, 18, hot == 102, v < me ? "Go back to it" : "Install now"); y += 25;
                if (v > me) para(x, y, PW, "It's newer than yours. You have " HALCYON_VER ", which is kept as a backup.", C_TEXT);
                else {
                    y = para(x, y, PW, "Older ones don't have the latest repairs, so take care with web pages and files you don't trust.", C_TEXT) + 4;
                    y = para(x, y, PW, "Choices for newer things may be forgotten. Your files stay, and this Halcyon is kept as a backup.", C_TEXT) + 4;
                    if (v < 1000001) para(x, y, PW, "It has no updater: to leave it, copy a halcyon.firm by hand.", RGB(180, 60, 30));
                }
            }
        } else if (vstate == 5) {
            b[0] = 0; cat_(b, "Go back to Halcyon "); cat_(b, prev); cat_(b, "?"); bold(x, y, b, INK); y += 15;
            y = para(x, y, PW, "It's the one you had before, and it's still on your SD card. No internet is needed.", C_TEXT) + 4;
            y = para(x, y, PW, "Your files stay. " HALCYON_VER " is kept too, so you can change your mind later.", C_TEXT) + 4;
            if (ver_num(prev) < ver_num(HALCYON_VER)) para(x, y, PW, "Choices for newer things may be forgotten.", C_TEXT);
            gfx_button(x, y0 + 114, 92, 18, hot == 102, "Go back"); gfx_button(x + 100, y0 + 114, 70, 18, hot == 103, "Cancel");
        } else {
            bold(x, y, "Older versions", INK); y += 15;
            if (prev[0]) {
                gfx_fill(x - 2, y - 3, PW + 2, 16, RGB(255, 240, 180)); gfx_rect(x - 2, y - 3, PW + 2, 16, RGB(226, 180, 70));
                b[0] = 0; cat_(b, "Had before: "); cat_(b, prev); gfx_text(x + 3, y + 1, b, C_TEXT); link_(x + PW - 6 - gfx_textw("Go back"), y + 1, "Go back", hot == 105); y += OY;
            }
            if (vstate == 1) {
                gfx_fill(x - 2, y - 2, PW + 2, 13, SIDEC); gfx_text(x, y, "Version", INK); gfx_text(x + 60, y, "Date", INK); gfx_text(x + 134, y, "Size", INK); y += 14;
                for (int i = vfirst; i < nvers && i < vfirst + ROWS; i++, y += 13) {
                    link_(x, y, vers[i].ver, hot == 200 + i); b[0] = 0; if (vers[i].date) put_date(b, vers[i].date); gfx_text(x + 60, y, b, C_TEXT);
                    b[0] = 0; if (vers[i].num == ver_num(HALCYON_VER)) cat_(b, "yours"); else size_text(b, vers[i].size); gfx_text(x + 134, y, b, vers[i].num == ver_num(HALCYON_VER) ? GREEN : C_TEXT);
                }
                y = y0 + 139; if (vfirst) link_(x, y, "Newer", hot == 103); if (vfirst + ROWS < nvers) link_(x + PW - 6 - gfx_textw("Older"), y, "Older", hot == 104);
            } else if (vstate == 3) { y = para(x, y, PW, status, C_TEXT) + 8; if (y < y0 + 50 + OY) y = y0 + 50 + OY; go_arrow(x, y, GREEN); link_(x + 15, y + 1, "Try again", hot == 100); }
            else para(x, y, PW, "Asking GitHub...", C_TEXT);
        }
    } else if (page == P_HISTORY) {
        bold(x, y, "Update history", INK); y += 15; if (!hist_ok) load_history();
        if (!hist_t[0]) para(x, y, PW, "Nothing here yet. Updates you install from this page are listed here.", C_TEXT);
        else {
            gfx_fill(x - 2, y - 2, PW + 2, 13, SIDEC); gfx_text(x, y, "Date", INK); gfx_text(x + 78, y, "From", INK); gfx_text(x + 128, y, "To", INK); y += 14;
            const char *e = hist_t + strlen_(hist_t); for (int r = 0; r < 9 && e > hist_t; r++) {      /* the newest first */
                const char *p = e - 1; while (p > hist_t && p[-1] != '\n') p--;
                static const u8 cx_[3] = { 0, 78, 128 }; const char *q = p; for (int c = 0; c < 3; c++) { int k = 0; while (q < e && *q != '|' && *q != '\n') { if (k < 11) b[k++] = *q; q++; } b[k] = 0; if (q < e) q++; gfx_text(x + cx_[c], y, b, C_TEXT); }
                y += 12; e = p;
            }
        }
    } else if (page == P_ALERTS) {
        bold(x, y, "Update alerts", INK); y += 15;
        y = para(x, y, PW, "Halcyon can look for a new version once a day, when you're online and not busy.", C_TEXT) + 6;
        gfx_fill(x, y, 11, 11, C_WHITE); gfx_bevel(x, y, 11, 11, 1); if (!ui_look.upd_off) tick_(x + 2, y + 2, GREEN); gfx_text(x + 17, y + 2, "Tell me about new versions", C_TEXT); y += 20;
        para(x, y, PW, "You'll see a balloon, and an icon next to the clock until it's installed. Nothing is ever installed without you.", C_SHADOW);
    } else if (page == P_ABOUT) {
        bold(x, y, "About updates", INK); y += 15;
        y = para(x, y, PW, "Every download is checked before it replaces anything, and your old Halcyon is kept as halcyon.firm.bak.", C_TEXT) + 5;
        y = para(x, y, PW, "To go back, tap Older versions. If Halcyon won't start, rename that file to halcyon.firm on a computer.", C_TEXT) + 5;
        gfx_text(x, y, "Updates come from:", C_SHADOW); y += 11; b[0] = 0; cat_(b, "github.com/"); int k = strlen_(b); for (int i = 0; repo[i] && k < 118; i++) b[k++] = repo[i]; b[k] = 0; para(x, y, PW, b, LINK);
    }
}
static void u_draw(int cx, int cy) {
    /* the banner: dusk, and Halcyon's sun going down */
    gfx_clip(cx, cy, UW, BAN);
    gfx_hgrad(cx, cy, UW * 2 / 3, BAN, RGB(38, 40, 108), RGB(120, 70, 130)); gfx_hgrad(cx + UW * 2 / 3, cy, UW - UW * 2 / 3, BAN, RGB(120, 70, 130), RGB(240, 150, 80));
    int sx = cx + UW - 40, sy = cy + BAN + 2; for (int i = -3; i <= 3; i++) gfx_line(sx + i * 8, sy - (i < 0 ? 24 + i * 3 : 24 - i * 3), sx + i * 11, sy - (i < 0 ? 32 + i * 4 : 32 - i * 4), RGB(255, 226, 150));
    gfx_disc(sx, sy, 18, RGB(255, 214, 110)); gfx_disc(sx, sy, 14, RGB(255, 236, 170));
    gfx_text2x(cx + 11, cy + 8, "Halcyon Update", RGB(20, 20, 60)); gfx_text2x(cx + 10, cy + 7, "Halcyon Update", C_WHITE);
    gfx_noclip(); gfx_clip(cx, cy, UW, UH);
    gfx_hline(cx, cy + BAN, UW, RGB(20, 20, 60));
    /* the list of links */
    gfx_fill(cx, cy + BAN + 1, SIDE, UH - BAN - 1, SIDEC); gfx_vline(cx + SIDE, cy + BAN + 1, UH - BAN - 1, RGB(170, 178, 214));
    for (int i = 0; i < NNAV; i++) {
        int y = cy + nav_y(i);
        if (nav[i].page < 0) { if (!i) { gfx_fill(cx + 3, y - 2, SIDE - 6, 13, INK); bold(cx + 6, y + 1, nav[i].t, C_WHITE); } else bold(cx + 6, y + 1, nav[i].t, INK); continue; }
        int on = nav[i].page == page || hot == i;
        gfx_fill(cx + 6, y + 2, 5, 5, on ? RGB(240, 150, 60) : C_WHITE); gfx_rect(cx + 6, y + 2, 5, 5, INK);
        gfx_text(cx + 15, y + 1, nav[i].t, on ? RGB(190, 80, 20) : LINK);
    }
    /* the page */
    gfx_fill(cx + SIDE + 1, cy + BAN + 1, UW - SIDE - 1, UH - BAN - 1, PAPER);
    draw_page(cx + PX, cy + BAN + 8);
}
static void u_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl; if (state == 5 || vstate == 4) return;
    if (x < SIDE) {
        for (int i = 0; i < NNAV; i++) if (nav[i].page >= 0 && y >= nav_y(i) - 1 && y < nav_y(i) + 12) {
            hot = i; sound_play(SND_CLICK); drop_old();
            if (nav[i].page == P_NEWS) { if (!latest[0]) look(); if (latest[0]) show_notes(); return; }     /* opens in Inbox */
            page = nav[i].page; hist_ok = 0; if (page == P_FIND && state == 0) look(); if (page == P_OLD && state != 3) old_list();
            return;
        }
        return;
    }
    int px = x - PX, py = y - BAN - 8;
    if (page == P_WELCOME && in(px, py, -4, 62, PW, 22)) { hot = 100; sound_play(SND_CLICK); if (state == 2 || state == 3) page = P_FIND; else look(); return; }
    if (page == P_ALERTS && in(px, py, -4, 46, PW, 26)) { ui_look.upd_off = !ui_look.upd_off; apps_save_look(); sound_play(SND_CLICK); return; }
    if (page == P_OLD) {
        if (state == 3) { if (in(px, py, 0, 58, 92, 18)) { hot = 102; ui_draw_now(); plat_sleep_ms(400); plat_power(1); } return; }
        if (vstate == 5) {
            if (in(px, py, 0, 114, 92, 18)) { hot = 102; ui_draw_now(); go_back(); } else if (in(px, py, 100, 114, 70, 18)) { hot = 103; sound_play(SND_CLICK); drop_old(); if (!vstate) old_list(); }
            return;
        }
        if ((vstate == 1 || vstate == 3) && prev[0] && in(px, py, -2, 12, PW + 2, 17)) { hot = 105; sound_play(SND_CLICK); vstate = 5; return; }
        if (vstate == 3) { if (py >= 36 + OY) { hot = 100; sound_play(SND_CLICK); old_list(); } return; }
        if (vstate == 2) {
            if (in(px, py, -4, 11, 96, 18)) { hot = 101; show_notes(); }
            else if (in(px, py, 90, 11, 110, 18)) { hot = 103; sound_play(SND_CLICK); drop_old(); }
            else if (in(px, py, 0, 32, 92, 18) && ver_num(latest) != ver_num(HALCYON_VER)) { hot = 102; ui_draw_now(); page = P_FIND; install(); }
            return;
        }
        if (vstate != 1) return;
        int r = (py - 27 - OY) / 13; if (py >= 27 + OY && r < ROWS && vfirst + r < nvers) { hot = 200 + vfirst + r; sound_play(SND_CLICK); old_pick(vfirst + r); return; }
        if (py >= 133 && px < 60 && vfirst) { hot = 103; sound_play(SND_CLICK); vfirst -= ROWS; }
        else if (py >= 133 && px > PW - 60 && vfirst + ROWS < nvers) { hot = 104; sound_play(SND_CLICK); vfirst += ROWS; }
        return;
    }
    if (page != P_FIND) return;
    if (state == 2) {
        if (in(px, py, 10, 70, 120, 16)) { hot = 101; show_notes(); }
        else if (in(px, py, 0, 93, 92, 22)) { hot = 102; ui_draw_now(); install(); }
    } else if (state == 3) { if (in(px, py, 0, 51, 92, 22)) { hot = 102; ui_draw_now(); plat_sleep_ms(400); plat_power(1); } }
    else if (py >= 36) { hot = 100; sound_play(SND_CLICK); if (old && firm_url[0]) { page = P_OLD; vstate = 2; state = 2; } else if (old) { state = 0; drop_old(); page = P_OLD; old_list(); } else look(); }
}
static void u_release(void) { hot = -1; }
static void u_open(int arg) { load_cfg(); hist_ok = 0; if (arg != -4) { drop_old(); if (state != 3) page = P_WELCOME; } }
const char *const icon_update[] = {                               /* the sun over the sea, and an arrow down from it */
"................",".kkkkkkkkkkkkkk.",".kvvvvvvvvvvvvk.",".kvvvvvyyvvvvvk.",".kvvvyyyyyyvvvk.",".kvvyyywwyyyvvk.",".kooyyywwyyyook.",".koyyyywwyyyyok.",
".kbbbwwwwwwbbbk.",".kbbbbwwwwbbbbk.",".kbbbbbwwbbbbbk.",".kbbccbbbbccbbk.",".kbbbbbbbbbbbbk.",".kkkkkkkkkkkkkk.","................","................"};
const App app_update = { "Halcyon Update", icon_update, UW, UH, u_open, u_draw, u_press, 0, u_release, 0 };
