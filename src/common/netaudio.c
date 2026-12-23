/* Network audio: plays an MP3 stream (a radio station) or file (a podcast episode) straight
 * from the web, http or https, a piece at a time between screen frames. Shared by Radio and
 * Podcasts; it keeps playing while you use other programs. Only MP3 (most stations offer it). */
#include "platform.h"
#include "ui.h"
#include "net.h"
#include "mp3.h"
#include "aac.h"
#include "music.h"
#include "netaudio.h"
#include "dsp.h"

#define RING 65536u                                   /* sound ring, frames */
#define LEAD 22050u                                   /* keep about half a second decoded ahead */
#define PREBUF 24576u                                 /* bytes before starting (about 1.5 s at 128 kbit/s) */
static u8 in[65536]; static u32 in_n, in_pos;
static s16 *ring; static u32 aw, az; static int hz, ch, kbps;
static s16 pcm[1152 * 2 * 2]; static int is_aac;   /* the stream is AAC (ADTS), not MP3 */
static int state;                                     /* NA_OFF, NA_CONNECTING, NA_BUFFERING, NA_PLAYING, NA_PAUSED, NA_ERROR, NA_ENDED */
static u32 sleep_end;
static char url[1024], title[80], why[160];
static u32 byte0, got, total, played_bytes;           /* where the stream started in the file; bytes received; the file's size (0: a live stream) */
static int volume = 80, live;
static u32 underruns;
void (*ui_netaudio)(void);
int na_state(void) { return state; }
const char *na_title(void) { return title; }
const char *na_url(void) { return url; }
const char *na_why(void) { return why; }
int na_live(void) { return live; }
u32 na_total_ms(void) { return total && kbps ? (u32)((unsigned long long)total * 8 / (u32)kbps) : 0; }
u32 na_pos_bytes(void) { return played_bytes; }
static void fail(const char *m) { state = NA_ERROR; { int k = 0; for (; m[k] && k < 159; k++) why[k] = m[k]; why[k] = 0; } if (ring) { viz_source(0, 0, 0, 0); plat_stream_stop(); ring = 0; } http_stream_close(); ui_dirty(); }
/* what happened while connecting: shown by Details */
static char nlog[12288]; static u32 nlog_n; static char cur_host[100];
const char *na_log(void) { return nlog; }
static void log_add(const char *a, const char *b) {
    for (const char *s = a; s && *s && nlog_n + 2 < sizeof nlog; s++) nlog[nlog_n++] = *s;
    for (const char *s = b; s && *s && nlog_n + 2 < sizeof nlog; s++) nlog[nlog_n++] = *s;
    if (nlog_n + 1 < sizeof nlog) nlog[nlog_n++] = '\n'; nlog[nlog_n] = 0;
}
static char last_err[80];
static void na_log_cb(int ok, const char *m) {
    log_add(ok ? "  " : "  ! ", m);
    if (!ok) { int k = 0; for (; m[k] && k < 79; k++) last_err[k] = m[k]; last_err[k] = 0; }
}
static void fail_at(const char *what) {               /* "what" plus the server and the last thing that went wrong */
    char m[80] = ""; cat_(m, what); if (cur_host[0]) { cat_(m, " ("); int k = strlen_(m); for (int i = 0; cur_host[i] && k < 60; i++) m[k++] = cur_host[i]; m[k] = 0; cat_(m, ")"); }
    if (last_err[0]) { cat_(m, ": "); int k = strlen_(m); for (int i = 0; last_err[i] && k < 78; i++) m[k++] = last_err[i]; m[k] = 0; }
    log_add("Stopped: ", m);
    int k = 0; for (; m[k] && k < 159; k++) why[k] = m[k]; why[k] = 0;
    state = NA_ERROR; if (ring) { viz_source(0, 0, 0, 0); plat_stream_stop(); ring = 0; } http_stream_close(); ui_dirty();
}
static int split(const char *u, char *host, u16 *port, char *path, int *secure) {
    *secure = 0; *port = 80;
    if (!mem_cmp(u, "https://", 8)) { *secure = 1; *port = 443; u += 8; } else if (!mem_cmp(u, "http://", 7)) u += 7; else return 0;
    int k = 0; while (*u && *u != '/' && *u != ':' && k < 99) host[k++] = *u++; host[k] = 0;
    if (*u == ':') { u32 v = 0; for (u++; *u >= '0' && *u <= '9'; u++) v = v * 10 + (u32)(*u - '0'); *port = (u16)v; }
    k = 0; if (*u != '/') path[k++] = '/'; while (*u && k < 1023) path[k++] = *u++; path[k] = 0;
    return host[0] != 0;
}
static int open_at(u32 from) {                        /* connect (following redirects); 1 = the stream is open */
    static char u[1024]; u[0] = 0; cat_(u, url);
    for (int hop = 0; hop < 8; hop++) {
        char host[100]; static char path[1024]; u16 port; int sec;
        if (!split(u, host, &port, path, &sec)) { log_add("Not an address: ", u); fail("That address doesn't look right (it should start with http:// or https://)"); return 0; }
        { int k = 0; for (; host[k] && k < 99; k++) cur_host[k] = host[k]; cur_host[k] = 0; }
        log_add(sec ? "Connecting securely to " : "Connecting to ", u); last_err[0] = 0;
        int st = http_stream_open2(host, port, path, from, sec, na_log_cb);
        if (st == -1) { fail_at("Secure connection failed"); return 0; }
        if (st <= 0) { fail_at("Couldn't connect"); return 0; }
        { char t[12]; itoa_(st, t); log_add("  Reply ", t); if (http_ctype[0]) log_add("  Type: ", http_ctype); }
        if (st >= 300 && st < 400 && http_location[0]) {
            http_stream_close();
            if (http_location[0] == '/') { static char t[1024]; t[0] = 0; cat_(t, sec ? "https:" : "http:"); if (http_location[1] != '/') { cat_(t, "//"); cat_(t, host); if (port != (sec ? 443 : 80)) { char pn[8]; itoa_(port, pn); cat_(t, ":"); cat_(t, pn); } } int k = strlen_(t); for (int i = 0; http_location[i] && k < 1023; i++) t[k++] = http_location[i]; t[k] = 0; u[0] = 0; cat_(u, t); }
            else { int k = 0; for (; http_location[k] && k < 1023; k++) u[k] = http_location[k]; u[k] = 0; }
            log_add("  Moved to ", u);
            continue;
        }
        if (st != 200 && st != 206) { char m[40] = "The server said "; char t[8]; itoa_(st, t); cat_(m, t); last_err[0] = 0; fail_at(m); return 0; }
        char lc[64]; int k = 0; for (; http_ctype[k] && k < 63; k++) lc[k] = (char)(http_ctype[k] >= 'A' && http_ctype[k] <= 'Z' ? http_ctype[k] + 32 : http_ctype[k]); lc[k] = 0;
        is_aac = 0; for (int i = 0; lc[i]; i++) if (!mem_cmp(lc + i, "aac", 3)) is_aac = 1;
        for (int i = 0; lc[i]; i++) if (!mem_cmp(lc + i, "ogg", 3) || !mem_cmp(lc + i, "opus", 4) || !mem_cmp(lc + i, "mp4", 3) || !mem_cmp(lc + i, "flac", 4) || !mem_cmp(lc + i, "mpegurl", 7)) { fail("Not MP3 or AAC: Halcyon plays MP3 and AAC streams"); return 0; }
        if (is_aac) log_add("  ", "AAC stream");
        byte0 = st == 206 ? http_stream_start : 0; total = http_stream_total; got = 0; played_bytes = byte0;
        live = !total;
        return 1;
    }
    fail("Too many redirections"); return 0;
}
void na_stop(void) {
    if (ring) { viz_source(0, 0, 0, 0); plat_stream_stop(); ring = 0; }
    http_stream_close(); if (state != NA_ERROR) state = NA_OFF; ui_netaudio = 0; ui_dirty();
}
void na_step(void);
int na_play(const char *u, const char *t, u32 from_byte) {
    na_stop(); if (sleep_end && (s32)(sleep_end - plat_ms()) <= 0) sleep_end = 0;   /* a timer that ran out unheard */
    music_yield(); { void video_yield(void); video_yield(); }
    url[0] = 0; int k = 0; for (; u[k] && k < 1023; k++) url[k] = u[k]; url[k] = 0;
    title[0] = 0; k = 0; for (; t[k] && k < 79; k++) title[k] = t[k]; title[k] = 0;
    played_bytes = from_byte; why[0] = 0; in_n = in_pos = 0; hz = ch = kbps = 0; underruns = 0; nlog_n = 0; nlog[0] = 0; cur_host[0] = 0; last_err[0] = 0;
    if (!net_cfg.up) { fail("Not online: join Wi-Fi first"); return 0; }
    state = NA_CONNECTING; ui_draw_now();
    if (!open_at(from_byte)) return 0;
    mp3_reset(); aac_reset(); state = NA_BUFFERING; ui_netaudio = na_step; ui_dirty();
    return 1;
}
static void pull(u32 budget) {                        /* bytes from the network into `in` */
    if (in_pos > sizeof in / 2) { memmove(in, in + in_pos, in_n - in_pos); in_n -= in_pos; in_pos = 0; }
    if (in_n >= sizeof in - 4096 || !http_stream_state()) return;
    int r = http_stream_read(in + in_n, sizeof in - in_n, budget);
    if (r > 0) { in_n += (u32)r; got += (u32)r; }
    else if (r == 0) { if (live) fail("The station stopped sending"); }          /* a file: the end is reached */
    else if (r == -1) { if (http_stream_state() == 2 || live) fail("The connection was lost"); }
}
static int decode_one(void) {                         /* frames of sound into pcm, 0 if not enough data yet */
    for (int tries = 0; tries < 8; tries++) {
        if (in_n - in_pos < 1500 && http_stream_state()) return 0;
        if (in_pos >= in_n) return 0;
        int used = 0, c = 0, h = 0, kb = 0, n;
        if (is_aac) {                                     /* ADTS: find a frame, decode it */
            u32 avail = in_n - in_pos; const u8 *q = in + in_pos; u32 skip = 0;
            while (skip + 7 <= avail && !aac_frame_length(q + skip, avail - skip)) skip++;
            if (skip) { in_pos += skip; played_bytes += skip; continue; }
            int fl = aac_frame_length(q, avail); if (!fl) return 0;
            if ((u32)fl > avail) { if (!http_stream_state()) in_pos = in_n; return 0; }
            n = aac_decode(q, (u32)fl, pcm, &c, &h); used = fl;
        } else
        n = mp3_decode_one(in + in_pos, in_n - in_pos, pcm, &c, &h, &used, &kb);
        if (!used) { in_pos = in_n; return 0; }
        in_pos += (u32)used; played_bytes += (u32)used;
        if (n > 0) {
            if (!hz) { hz = h; ch = c; }
            if (kb && !kbps) kbps = kb;
            if (c != ch) { for (int i = 0; i < n; i++) pcm[i] = c == 2 ? pcm[i * 2] : pcm[i]; if (ch == 2) for (int i = n - 1; i >= 0; i--) pcm[i * 2] = pcm[i * 2 + 1] = pcm[i]; }
            return n;
        }
    }
    return 0;
}
static void put(int n) {
    eq_apply(pcm, n, ch, hz);
    for (int i = 0; i < n; i++) { u32 at = (aw + (u32)i) % RING; if (ch == 2) { ring[at] = pcm[i * 2]; ring[RING + at] = pcm[i * 2 + 1]; } else ring[at] = pcm[i]; }
    aw += (u32)n;
}
/* every frame: fetch, decode, keep the sound ring filled */
/* the sleep timer: stops whatever plays when it runs out */
void (*na_before_sleep)(void);
void na_sleep(int minutes) { sleep_end = minutes > 0 ? plat_ms() + (u32)minutes * 60000u : 0; if (sleep_end == 0 && minutes > 0) sleep_end = 1; ui_dirty(); }
int na_sleep_left(void) { if (!sleep_end) return 0; s32 d = (s32)(sleep_end - plat_ms()); return d > 0 ? (int)((d + 59999) / 60000) : 0; }
void na_step(void) {
    if (sleep_end && (s32)(sleep_end - plat_ms()) <= 0) {
        sleep_end = 0; if (na_before_sleep) na_before_sleep();
        na_stop(); ui_notify("Sleep timer: the sound is off. Good night!", 1, 8000); return;
    }
    if (state == NA_PAUSED || state == NA_OFF || state == NA_ERROR) return;
    pull(state == NA_BUFFERING ? 20 : 4);
    if (state == NA_BUFFERING) {
        if (in_n - in_pos < PREBUF && http_stream_state()) { static u32 t; if (++t % 15 == 0) ui_dirty(); return; }
        int n = decode_one();
        if (n <= 0) { if (!http_stream_state()) fail(is_aac ? "No AAC sound Halcyon can play in that stream" : "No MP3 sound in that stream"); return; }
        if (hz < 8000) { fail("Unusual MP3 (not playable)"); return; }
        if (!ring) { ring = plat_stream_start((u32)hz, ch == 2, RING, volume); if (!ring) { fail("No sound"); return; } aw = az = 0; }
        else aw = az = plat_stream_pos();
        viz_source(ring, RING, ch == 2, hz); viz_line1[0] = 0; cat_(viz_line1, title); viz_line2[0] = 0; cat_(viz_line2, live ? "Radio" : "Podcast"); viz_art = 0;
        put(n); state = NA_PLAYING; ui_dirty();
    }
    u32 pos = plat_stream_pos(); int guard = 0;
    while (aw < pos + LEAD && guard++ < 12) {
        int n = decode_one();
        if (n <= 0) break;
        if (aw < pos) aw = pos;
        put(n);
    }
    if (az < aw) az = aw;
    while (az < aw + RING / 4) { u32 at = az % RING; ring[at] = 0; if (ch == 2) ring[RING + at] = 0; az++; }
    plat_stream_commit();
    if (pos >= aw) {                                     /* ran dry */
        if (!http_stream_state() && in_pos >= in_n) { if (ring) { viz_source(0, 0, 0, 0); plat_stream_stop(); ring = 0; } state = live ? NA_ERROR : NA_ENDED; if (live) { why[0] = 0; cat_(why, "The station stopped"); } ui_netaudio = 0; ui_dirty(); return; }
        underruns++; state = NA_BUFFERING; ui_dirty();     /* wait for more, then carry on */
    }
    static u32 last; u32 s = plat_ms() / 1000; if (s != last) { last = s; ui_dirty(); }
}
void na_pause(void) {
    if (state == NA_PLAYING || state == NA_BUFFERING) {
        if (live) { na_stop(); state = NA_PAUSED; return; }   /* a station: stop; Play reconnects */
        u32 at = played_bytes; if (ring) { viz_source(0, 0, 0, 0); plat_stream_stop(); ring = 0; } http_stream_close(); state = NA_PAUSED; played_bytes = at; ui_netaudio = 0; ui_dirty();
    } else if (state == NA_PAUSED) {
        static char u[1024]; char t[80] = ""; u[0] = 0; cat_(u, url); cat_(t, title);
        na_play(u, t, live ? 0 : played_bytes);
    }
}
void na_skip(int secs) {                              /* podcasts: about secs seconds on or back (by the bitrate) */
    if (live || !kbps || (state != NA_PLAYING && state != NA_PAUSED && state != NA_BUFFERING)) return;
    s32 at = (s32)played_bytes + secs * kbps * 1000 / 8; if (at < 0) at = 0;
    if (total && (u32)at >= total) at = (s32)total - 1;
    static char u[1024]; char t[80] = ""; u[0] = 0; cat_(u, url); cat_(t, title);
    na_play(u, t, (u32)at);
}
u32 na_pos_ms(void) { return kbps ? (u32)((unsigned long long)played_bytes * 8 / (u32)kbps) : 0; }
void na_volume(int v) { volume = v < 0 ? 0 : v > 100 ? 100 : v; if (ring) plat_stream_volume(volume); }
int na_get_volume(void) { return volume; }
void netaudio_yield(void) { if (state == NA_PLAYING || state == NA_BUFFERING) { if (live) na_stop(); else na_pause(); } }   /* Music or Video takes the sound */
