/* Video: plays Flash Video (.flv: Sorenson Spark pictures, MP3 sound) and MP4 (H.264 pictures, AAC sound)
 * from the web (while they download, like the 2005-2007 Flash players did), from the SD card, and for the
 * YouTube program, where pictures and sound are two files sent in parts (yt_*).
 * The picture fills the top screen; the window on the bottom screen has the controls.
 *
 * Memory (plat_heap): [VID_BASE, +10 MB) decoder frames, an MP4's own index, then the tag index, then the file itself.
 * While Video holds it, picture decoding is limited to the space below VID_BASE. */
#include "ui.h"
#include "net.h"
#include "html.h"
#include "image.h"
#include "sound.h"
#include "flv.h"
#include "spark.h"
#include "mp3.h"
#include "fat.h"
#include "mp4.h"
#include "h264.h"
#include "aac.h"
#include "video.h"

#define VID_BASE   (40u << 20)
#define VID_SPARK  (10u << 20)
#define VID_MOOV   (2u << 20)
#define VID_INDEX  (4u << 20)
#define MAX_TAGS   (VID_INDEX / sizeof(FlvTag))
#define RING       65536u               /* sound ring, samples per channel */
#define LEAD_MS    (V.mp4 ? 1000u : 400u)                  /* sound decoded ahead of what is playing */
#define START_MS   2500                 /* buffered before playing starts (or resumes) */

enum { V_NONE, V_CONNECT, V_BUFFER, V_PLAY, V_PAUSE, V_END, V_ERROR };
static struct {
    int state, from_sd, have_mem;
    char url[VIDEO_URL], name[64], msg[80], note[80];
    u8 *file; u32 cap, have, total;      /* file bytes [0, have); total: its size when known */
    int complete, truncated, net_fail, retries; u32 retry_ms, skip;
    u32 base;                            /* the file's byte at V.file[0] (earlier, watched parts are let go) */
    char sd_path[160];                   /* playing from the SD card: read in parts as it plays */
    /* MP4 */
    int mp4, moov_ok; u32 track_end[2]; u8 *moov, *dec; int h264; u32 want;
    int yt, seek_first;                  /* YouTube: two files in parts; begin at a key picture */
    FlvTag *tag; u32 ntag, parse_pos, parsed;
    FlvMeta meta;
    int has_video, has_audio, vcodec, aformat;
    /* playback */
    u32 vi, ai;                          /* next video / audio tag */
    u32 t0;                              /* media time (ms) where the clock started */
    u32 wall0;                           /* clock without sound: plat_ms() at t0 */
    int audio_on, ach, ahz;              /* sound stream running; its channels and rate */
    u32 aw, az;                          /* samples written to the ring; zeroed up to */
    s16 *ring;
    u32 last_ts, pause_ms, shown_ts;
    int volume, frame_ready, bad_frames, skipped, gave_up;
    u32 fps_t, fps_n; int fps;          /* pictures shown per second (for the info line) */
} V;
static Mp4 mp4f, mp4s[2];                        /* the file's index; YouTube: pictures' and sound's */
static SparkFrame vcur; static int vf_w, vf_h;  /* the picture on show (it stays in the decoder's memory) */
static int vsize = 2;                             /* top screen: 0 fit (whole picture), 1 fill (trim edges), 2 stretch */
static void video_step(void);
static void yt_step(void); static void fill_audio(void); static void stop_sound(void);
static void rep(const char *t);
static char cands[10][256]; static int ncand, cand_i;
static char page_bits[3200], report[7000], page_url[256];
static void show_details(void);

/* ---------------- memory ---------------- */
static int vid_mem(void) {
    u32 sz; u8 *h = plat_heap(&sz);
    if (!h || sz < VID_BASE + VID_SPARK + VID_MOOV + VID_INDEX + (4u << 20) + IMAGE_HEAP_TAIL) return 0;
    spark_init(h + VID_BASE, VID_SPARK);
    V.dec = h + VID_BASE; V.moov = h + VID_BASE + VID_SPARK;
    V.tag = (FlvTag *)(h + VID_BASE + VID_SPARK + VID_MOOV);
    V.file = h + VID_BASE + VID_SPARK + VID_MOOV + VID_INDEX;
    V.cap = sz - (VID_BASE + VID_SPARK + VID_MOOV + VID_INDEX) - IMAGE_HEAP_TAIL;
#ifdef VIDEO_CAP_TEST
    V.cap = VIDEO_CAP_TEST;                              /* tests: a small buffer, to exercise letting go */
#endif
    image_heap_cap = VID_BASE - IMAGE_HEAP_RESERVED;
    V.have_mem = 1;
    return 1;
}

/* ---------------- the clock ---------------- */
static u32 media_ms(void) {
    if (V.state != V_PLAY) return V.pause_ms;
    if (V.audio_on) return V.t0 + (u32)((unsigned long long)plat_stream_pos() * 1000u / (u32)V.ahz);
    return V.t0 + (plat_ms() - V.wall0);
}

/* ---------------- reading the file ---------------- */
static Mp4Sample nx[2]; static int hn[2];                    /* a plain MP4: each track's next piece */
static void add_tag(const FlvTag *t) {                     /* in time order: MP4 keeps pictures and sound in runs */
    if (V.ntag >= MAX_TAGS) return;
    u32 i = V.ntag; while (i && V.tag[i - 1].ts > t->ts) { V.tag[i] = V.tag[i - 1]; i--; }
    V.tag[i] = *t; V.ntag++; if (i < V.vi) V.vi++; if (i < V.ai) V.ai++;
}
static void sample_out(int k, const Mp4Sample *q) {        /* q->off: in V.file */
    u32 cts = q->pts - q->dts; if (cts > 60000) cts = 60000;
    if (!q->size) return;
    FlvTag t = { q->off, q->size, q->dts, (u8)(k ? 8 : 9), (u8)(k ? 0xAF : q->key ? 0x17 : 0x27), (u16)cts };
    add_tag(&t); if (q->dts >= V.track_end[k]) V.track_end[k] = q->dts + 1;
}
static int tdone[2];                                         /* no more of this track to come */
static void ends(void) {                                    /* loaded up to where: as far as there is both */
    u32 e = 0xFFFFFFFFu; int has[2] = { V.has_video && V.h264, V.has_audio };
    for (int k = 0; k < 2; k++) if (has[k] && !tdone[k] && !V.complete && V.track_end[k] < e) e = V.track_end[k];
    if (e == 0xFFFFFFFFu) { e = 0; for (int k = 0; k < 2; k++) if (V.track_end[k] > e) e = V.track_end[k]; }
    V.last_ts = e;
}
static int mp4_tracks(Mp4 *m, int only) {                  /* what is in it, and the decoders' settings: 0 = nothing playable */
    if (m->dur_ms > V.meta.duration_ms) V.meta.duration_ms = m->dur_ms;
    if (only != 1 && m->t[0].kind) {
        V.has_video = 1; V.vcodec = 7;
        if (m->t[0].kind == 1) { if (h264_config(m->t[0].cfg, m->t[0].cfgn)) V.h264 = 1; else { V.note[0] = 0; cat_(V.note, h264_error()); } }
        else { V.note[0] = 0; cat_(V.note, "not H.264"); }
        V.meta.width = (u32)m->t[0].w; V.meta.height = (u32)m->t[0].h;
        if (!V.h264 && m->t[0].kind == 1) m->t[0].kind = -1;
    }
    if (only != 0 && m->t[1].kind) { V.has_audio = 1; V.aformat = m->t[1].kind == 2 ? 10 : 15; }
    return m->t[0].kind > 0 || m->t[1].kind > 0;
}
static void mp4_no(const char *why) { V.state = V_ERROR; V.msg[0] = 0; cat_(V.msg, why); }
static void parse_mp4(void) {
    u32 ty, h, z;
    while (!V.moov_ok || mp4f.parts) {                       /* the boxes of the file, one after another */
        u32 at = V.parse_pos; if (at < V.base) { mp4_no("The video file is damaged"); return; } at -= V.base; if (at >= V.have) break;
        int r = mp4_box(V.file + at, V.have - at, &ty, &h, &z); if (r < 0) { if (V.ntag) break; mp4_no("The video file is damaged, or too long"); return; }
        if (!r) break;
        if (ty == MP4_FCC('m','o','o','v') && !V.moov_ok) {
            if (z - h > VID_MOOV) { mp4_no("The video is too long for Halcyon"); return; }
            if (z > V.have - at) break;
            memcpy(V.moov, V.file + at + h, z - h);
            if (!mp4_moov(&mp4f, V.moov, z - h) || !mp4_tracks(&mp4f, -1)) { char why[80] = "Halcyon can't play this kind of MP4"; if (V.note[0] && mp4f.t[0].kind) { cat_(why, ": "); cat_(why, V.note); } why[79] = 0; mp4_no(why); return; }
            V.moov_ok = 1;
        } else if (ty == MP4_FCC('m','o','o','f') && V.moov_ok && z) {        /* a part: its index, then its data */
            u32 t2, h2, z2; if (z > V.have - at) break;
            int r2 = mp4_box(V.file + at + z, V.have - at - z, &t2, &h2, &z2); if (r2 <= 0) break;
            if (t2 == MP4_FCC('m','d','a','t') && (!z2 || z2 > V.have - at - z)) { if (!V.complete) break; z2 = V.have - at - z; }
            mp4_part(&mp4f, V.file + at + h, z - h, at, -1, sample_out); z += z2;
        } else if (!z) break;
        if (V.parse_pos + z < V.parse_pos) break;
        if (ty == MP4_FCC('m','d','a','t') && !V.moov_ok && V.total > V.cap && !V.from_sd) { mp4_no("A long MP4 with its index at the end: save it to the SD card first"); return; }
        V.parse_pos += z;
    }
    if (V.moov_ok && !mp4f.parts) {                          /* the pieces that have arrived, in the file's order */
        if (V.moov_ok == 1) { V.moov_ok = 2; for (int k = 0; k < 2; k++) hn[k] = mp4_next(&mp4f, k, &nx[k]); }
        for (;;) {
            int k = hn[0] && (!hn[1] || nx[0].off <= nx[1].off) ? 0 : 1; if (!hn[k] || V.ntag >= MAX_TAGS) break;
            if (nx[k].off + nx[k].size > V.base + V.have) break;
            if (nx[k].off >= V.base) { Mp4Sample q = nx[k]; q.off -= V.base; sample_out(k, &q); }
            hn[k] = mp4_next(&mp4f, k, &nx[k]);
        }
        for (int k = 0; k < 2; k++) tdone[k] = !hn[k];
    }
    ends();
}
static void parse_tags(void) {
    if (V.yt) return;                                        /* (YouTube's parts: yt_step) */
    if (!V.parsed && V.have >= 8 && !V.mp4 && !mem_cmp(V.file + 4, "ftyp", 4)) { V.mp4 = 1; V.parsed = 1; h264_init(V.dec, VID_SPARK); aac_reset(); }
    if (V.mp4) { parse_mp4(); return; }
    if (!V.parsed) {
        u32 first; int r = flv_header(V.file, V.have, &first);
        if (r < 0) {
            V.state = V_ERROR;
            { cat_(V.msg, "Not an MP4 or Flash video"); if (http_ctype[0] && !V.from_sd) { cat_(V.msg, " ("); cat_(V.msg, http_ctype); cat_(V.msg, ")"); } }
            return;
        }
        if (!r) return;
        V.parsed = 1; V.parse_pos = first;
    }
    FlvTag t;
    while (V.ntag < MAX_TAGS) {
        int r = flv_next(V.file, V.have, &V.parse_pos, &t);
        if (r <= 0) { if (r < 0 && !V.ntag) { V.state = V_ERROR; cat_(V.msg, "The video file is damaged"); } break; }
        if (t.type == 18) { flv_meta(V.file + t.off, t.size, &V.meta); continue; }
        if (!t.size) continue;
        if (t.type == 9) { if ((t.first >> 4) == 5) continue;            /* video info/command frame */
            if (!V.has_video) { V.has_video = 1; V.vcodec = t.first & 15; } }
        if (t.type == 8 && !V.has_audio) { V.has_audio = 1; V.aformat = t.first >> 4; }
        V.tag[V.ntag++] = t;
        if (t.ts > V.last_ts) V.last_ts = t.ts;
    }
}
static const char *base_name(const char *u);
static void set_title(void);
static void vlog(int ok, const char *m) { (void)ok; int k = 0; for (; m[k] && k < 79; k++) V.note[k] = m[k]; V.note[k] = 0; }
static int start_download(u32 from) {
    static char u[VIDEO_URL], nu[VIDEO_URL], path[VIDEO_URL]; int k = 0; for (; V.url[k] && k < VIDEO_URL - 1; k++) u[k] = V.url[k]; u[k] = 0;
    for (int hop = 0; hop < 6; hop++) {
        char host[96]; u16 port;
        int sec = url_split(u, host, sizeof host, &port, path, sizeof path);
        if (!sec) { cat_(V.msg, "Bad video address"); return 0; }
        { int q = 0; for (; page_url[q] && q < 255; q++) http_stream_referer[q] = page_url[q]; http_stream_referer[q] = 0; }
        int st = http_stream_open2(host, port, path, from, sec == 2, vlog);
        if (st >= 300 && st < 400 && http_location[0]) {
            url_resolve(u, http_location, nu, sizeof nu);
            k = 0; for (; nu[k] && k < VIDEO_URL - 1; k++) u[k] = nu[k]; u[k] = 0;
            for (k = 0; u[k] && k < VIDEO_URL - 1; k++) V.url[k] = u[k]; V.url[k] = 0;   /* resume from the real file */
            { const char *b = base_name(u); int q = 0; for (; b[q] && b[q] != '?' && q < 63; q++) V.name[q] = b[q]; if (q) { V.name[q] = 0; set_title(); } }
            rep("   -> "); { char t[8]; itoa_(st, t); rep(t); } rep(" to "); rep(u); rep("\n");
            vlog(1, "Redirect..."); continue;
        }
        if (st == 200 && from) V.skip = from;           /* the server ignored the range: skip what we have */
        if (!from) { rep("   -> "); char t[8]; itoa_(st, t); rep(st ? t : "no answer"); if (http_ctype[0]) { rep(", "); rep(http_ctype); } if (http_stream_total) { rep(", "); itoa_((int)http_stream_total, t); rep(t); rep(" bytes"); } rep("\n"); }
        if (st != 200 && st != 206) {
            http_stream_close();
            if (st <= 0) { cat_(V.msg, "Couldn't connect: "); cat_(V.msg, V.note); }
            else { char t[8]; cat_(V.msg, "The server answered "); itoa_(st, t); cat_(V.msg, t); }
            return 0;
        }
        if (st == 206 && http_stream_start != from) { http_stream_close(); cat_(V.msg, "The server resumed at the wrong place"); return 0; }
        if (http_stream_total) V.total = http_stream_total;
        return 1;
    }
    cat_(V.msg, "Too many redirects"); return 0;
}
/* Long videos: when the buffer is full, let go of what has been played (keeping about 20 seconds
 * before the playing point, from a key picture, for jumping back) and move the rest down. */
static u32 media_ms(void);
static u32 keyframe_before(u32 ms);
void *memmove(void *d, const void *s, __SIZE_TYPE__ n);
static int compact(void) {
    if (!V.ntag) return 0;
    u32 need = V.vi < V.ai ? V.vi : V.ai; if (need > V.ntag) need = V.ntag;
    u32 now = V.state == V_PLAY ? media_ms() : V.pause_ms;
    /* keep 20 seconds back; if that frees too little, from the key picture before now; else just
     * what is still to be played */
    u32 cand[3] = { keyframe_before(now > 20000 ? now - 20000 : 0), keyframe_before(now), need }, k = 0, drop = 0;
    for (int c = 0; c < 3; c++) {
        k = cand[c]; if (k >= V.ntag || k > need) k = need; if (k >= V.ntag) k = V.ntag - 1;
        drop = V.tag[k].off >= 11 ? V.tag[k].off - 11 : 0;     /* from that tag's header on */
        if (V.mp4) { drop = V.parse_pos - (V.yt ? 0 : V.base); if (V.moov_ok == 2) { drop = V.have; for (int q = 0; q < 2; q++) if (hn[q] && nx[q].off >= V.base && nx[q].off - V.base < drop) drop = nx[q].off - V.base; } for (u32 i = k; i < V.ntag; i++) if (V.tag[i].off < drop) drop = V.tag[i].off; }
        if (drop >= V.cap / 8) break;
    }
    if (drop < V.cap / 8) return 0;                               /* too little would come free: wait */
    memmove(V.file, V.file + drop, V.have - drop);
    V.have -= drop; V.base += drop; if (!V.mp4 || V.yt) V.parse_pos -= drop;
    for (u32 i = k; i < V.ntag; i++) { V.tag[i - k] = V.tag[i]; V.tag[i - k].off -= drop; }
    V.ntag -= k; V.vi -= k < V.vi ? k : V.vi; V.ai -= k < V.ai ? k : V.ai;
    return 1;
}
static int keep_reading(void) {                          /* SD: read ahead only while less than a minute is buffered */
    u32 now = V.state == V_PLAY ? media_ms() : V.pause_ms;
    return V.state != V_PLAY || V.last_ts < now + 60000;
}
static void sd_read_some(void) {
    if (V.complete || !keep_reading()) return;
    if (V.have + (256u << 10) > V.cap && !compact()) return;
    u32 got = 0, size = 0;
    if (!fat_read_at(V.sd_path, V.base + V.have, V.file + V.have, 256u << 10, &got, &size)) { V.complete = 1; V.net_fail = 1; return; }
    V.have += got; V.total = size;
    if (!got || V.base + V.have >= size) V.complete = 1;
    parse_tags();
}
/* ---- YouTube: two files, each with a list of parts; the parts are fetched in turn over one connection ---- */
static struct { VideoTrack f[2]; Mp4Part *p[2]; int n[2], next[2], inited[2]; int cur, act, init; u32 at, got, want, fpos; int fails; u32 wait; const char *agent; } yt;
#define YT_MAXP 40000
static void yt_over(void) { yt.act = 0; http_stream_to = 0; http_stream_keep = 0; http_agent = 0; }
static u32 yt_part_ms(int k, int i) { return i < yt.n[k] ? yt.p[k][i].ms : V.meta.duration_ms; }
static void yt_boxes(void) {                                /* the whole parts among what has come */
    u32 ty, h, z, t2, h2, z2; int k = yt.cur;
    while (V.parse_pos < V.have) {
        u32 at = V.parse_pos, left = V.have - at;
        if (mp4_box(V.file + at, left, &ty, &h, &z) <= 0 || !z || z > left) break;
        if (ty == MP4_FCC('m','o','o','f')) {
            if (mp4_box(V.file + at + z, left - z, &t2, &h2, &z2) <= 0 || !z2 || z2 > left - z) break;
            mp4_part(&mp4s[k], V.file + at + h, z - h, at, k, sample_out); z += z2;
        }
        V.parse_pos += z; yt.fpos += z;
        while (yt.next[k] < yt.n[k] && yt.p[k][yt.next[k]].off < yt.fpos) yt.next[k]++;
    }
}
static void yt_settle(void) {                               /* after a request: what is left */
    V.have = V.parse_pos; yt.act = 0; for (int k = 0; k < 2; k++) tdone[k] = yt.inited[k] && yt.next[k] >= yt.n[k];
    V.complete = tdone[0] && tdone[1]; ends();
}
static int yt_index(int k) {                                /* the front of a file: its index and the list of parts */
    u8 *d = V.moov + (k << 19); u32 n = yt.got, at = 0, ty, h, z, du = 0;
    while (at < n && mp4_box(d + at, n - at, &ty, &h, &z) > 0 && z && z <= n - at) {
        if (ty == MP4_FCC('m','o','o','v') && mp4_moov(&mp4s[k], d + at + h, z - h)) mp4_tracks(&mp4s[k], k);
        if (ty == MP4_FCC('s','i','d','x')) yt.n[k] = mp4_sidx(d + at + h, z - h, at + z, yt.p[k], YT_MAXP, &du);
        at += z;
    }
    if (du > V.meta.duration_ms) V.meta.duration_ms = du;
    yt.inited[k] = 1; if (yt.n[k] < 1 || mp4s[k].t[k].kind <= 0) { char why[80] = "This video's format can't be played"; if (V.note[0] && !k) { cat_(why, ": "); cat_(why, V.note); } why[79] = 0; mp4_no(why); return 0; }
    return 1;
}
static void yt_place(void) {                                 /* both tracks at the part with pause_ms in it */
    for (int k = 0; k < 2; k++) { int i = 0; while (i + 1 < yt.n[k] && yt.p[k][i + 1].ms <= V.pause_ms) i++; yt.next[k] = i; tdone[k] = 0; }
}
static int yt_ask(int k, u32 from, u32 to) {
    static char path[VIDEO_URL]; char host[96]; u16 port; int sec = url_split(yt.f[k].url, host, sizeof host, &port, path, sizeof path);
    if (V.state == V_PLAY) for (int i = 0; i < 4; i++) fill_audio();    /* asking takes a moment: sound for it */
    http_stream_referer[0] = 0; http_stream_keep = 1; http_stream_to = to; http_agent = yt.agent;
    int st = sec ? http_stream_open2(host, port, path, from, sec == 2, vlog) : 0; http_stream_to = 0; http_agent = 0;
    char t[12]; if (st != 206 && st != 200) { rep("   "); rep(k ? "sound " : "pictures "); rep(host); rep(" -> "); itoa_(st, t); rep(t); rep(st <= 0 ? " " : ""); rep(st <= 0 ? V.note : ""); rep("\n"); }
    if (st == 206 && http_stream_start == from) return 1;
    if (st == 200 && !from) return 1;
    http_stream_close(); if (st == 206 || st == 200) st = 0;
    if (++yt.fails >= (st == 403 || st == 404 || st == 410 ? 2 : 6)) {
        if (V.frame_ready || V.ntag) { V.net_fail = 1; tdone[0] = tdone[1] = 1; V.complete = 1; ends(); return 0; }
        char m[80] = "YouTube refused the video (answer "; if (st > 0) { itoa_(st, t); cat_(m, t); cat_(m, ")"); } else { m[0] = 0; cat_(m, "Can't reach the video: "); int q = strlen_(m); for (int i = 0; V.note[i] && q < 78; i++) m[q++] = V.note[i]; m[q] = 0; }
        mp4_no(m);
    }
    yt.wait = plat_ms() + (u32)yt.fails * 700; return 0;
}
static void yt_step(void) {
    if (V.complete || V.state == V_ERROR || V.state == V_NONE) return;
    if (yt.act) {
        if (http_stream_state() != 1) { yt_settle(); if (++yt.fails > 8) { V.net_fail = 1; V.complete = 1; ends(); } yt.wait = plat_ms() + 800; return; }      /* interrupted: on from the last whole part */
        static u32 did; u32 t0 = plat_ms(); int easy = V.state == V_PLAY && yt_part_ms(0, yt.next[0]) > media_ms() + 8000 && yt_part_ms(1, yt.next[1]) > media_ms() + 8000;
        if (easy && t0 - did < 12) return;                       /* enough in hand: the picture first */
        while (yt.got < yt.want && plat_ms() - t0 < (easy ? 3u : 8u)) {
            u32 room = yt.want - yt.got; if (room > 32768) room = 32768;
            int r = http_stream_read((yt.init ? V.moov + (yt.cur << 19) + yt.got : V.file + V.have), room, easy ? 0 : 4);
            if (r == -2) break;
            if (r <= 0) { http_stream_close(); return; }
            yt.got += (u32)r; if (!yt.init) V.have += (u32)r;
        }
        did = plat_ms();
        if (!yt.init) yt_boxes();
        if (yt.got >= yt.want) {
            u8 c; http_stream_read(&c, 1, 0);                     /* (tells the connection it is free for the next part) */
            yt.fails = 0; int init = yt.init, k = yt.cur; yt.init = 0;
            if (init) { yt.act = 0; if (yt_index(k) && yt.inited[0] && yt.inited[1]) yt_place(); } else { yt_boxes(); if (yt.next[k] < yt.n[k] && yt.fpos == yt.at) yt.next[k]++; yt_settle(); }
        } else ends();
        return;
    }
    if ((s32)(plat_ms() - yt.wait) < 0) return;
    for (int k = 0; k < 2; k++) if (!yt.inited[k]) {
        u32 n = yt.f[k].index_end + 1; if (n > (1u << 19)) { mp4_no("The video is too long for Halcyon"); return; }
        if (yt_ask(k, 0, n - 1)) { yt.act = yt.init = 1; yt.cur = k; yt.got = 0; yt.want = n; }
        return;
    }
    int k = tdone[0] || (!tdone[1] && yt_part_ms(1, yt.next[1]) < yt_part_ms(0, yt.next[0])) ? 1 : 0;
    u32 now = V.state == V_PLAY ? media_ms() : V.pause_ms, at = yt_part_ms(k, yt.next[k]);
    if (at > now + 90000) return;                               /* a minute and a half is enough in hand */
    int i = yt.next[k], j = i; u32 n = 0, room = V.cap / 5, span = at < now + 12000 ? 5000 : 15000;       /* short pieces until there is some in hand */
    while (j < yt.n[k] && (j == i || (n + yt.p[k][j].size < room && yt.p[k][j].ms < at + span))) n += yt.p[k][j++].size;
    if (n > V.cap / 2) { mp4_no("The video's parts are too big for the memory"); return; }
    if (V.have + n > V.cap && (!compact() || V.have + n > V.cap)) return;
    yt.cur = k; yt.fpos = yt.at = yt.p[k][i].off; V.parse_pos = V.have;
    if (yt_ask(k, yt.at, yt.at + n - 1)) { yt.act = 1; yt.init = 0; yt.got = 0; yt.want = n; }
}
static void yt_jump(u32 ms) {                               /* to somewhere that isn't loaded */
    if (V.state == V_PLAY || V.state == V_BUFFER || V.state == V_PAUSE || V.state == V_END) { } else return;
    if (!yt.inited[0] || !yt.inited[1]) return;
    stop_sound(); http_stream_close(); yt.act = 0; yt.wait = 0; yt.fails = 0; V.have = V.parse_pos = 0; V.base = 1; V.ntag = V.vi = V.ai = 0; V.track_end[0] = V.track_end[1] = 0; V.complete = V.net_fail = 0;
    if (V.meta.duration_ms > 1500 && ms > V.meta.duration_ms - 1500) ms = V.meta.duration_ms - 1500;
    V.pause_ms = ms; V.seek_first = 1; V.state = V_BUFFER; yt_place(); ends(); h264_reset(); ui_dirty();
}
static void download_some(void) {
    if (V.yt) { yt_step(); return; }
    if (V.from_sd) { if (V.state != V_ERROR && V.state != V_NONE) sd_read_some(); return; }
    if (V.complete || V.state == V_ERROR || V.state == V_NONE) return;
    int s = http_stream_state();
    if (s != 1) {                                         /* interrupted (another request used the line) or failed: resume */
        if (plat_ms() - V.retry_ms < (s == 2 ? 1500u : 4000u)) return;
        V.retry_ms = plat_ms();
        if (V.retries++ > 8) { V.complete = 1; V.net_fail = 1; return; }
        V.msg[0] = 0;
        if (!start_download(V.base + V.have)) { V.msg[0] = 0; return; }
    }
    u32 t0 = plat_ms();
    while (plat_ms() - t0 < 8) {
        if (V.have + 32768 > V.cap && !compact()) break;   /* full: let go of the played part, or wait for playing to move on */
        u32 room = V.cap - V.have; if (room > 32768) room = 32768;
        if (V.skip && room > V.skip) room = V.skip;
        int r = http_stream_read(V.file + V.have, room, 4);
        if (r == -2) break;
        if (r == 0) { V.complete = 1; break; }
        if (r < 0) { V.retry_ms = plat_ms(); break; }
        V.retries = 0;
        if (V.skip) { V.skip -= (u32)r; continue; }     /* bytes we already had */
        V.have += (u32)r;
    }
    parse_tags();
}

/* ---------------- sound ---------------- */
static s16 pcm[1152 * 2 * 4];
static inline s16 boost(int v, int g) { v = (v * g) >> 8; return (s16)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
/* Automatic level: videos of the time were mastered quietly, so each block of sound is raised
 * towards full level - up to 8 times (18 dB) - from a slowly falling peak estimate. Loud moments
 * lower the gain at once (no crackle); it climbs back over about a second. */
static int agc_env = 32767, agc_gain = 256;          /* peak estimate; gain in 1/256 */
static void ring_put(const s16 *p, int n, int ch) {
    int pk = 0, cnt = n * (ch > 1 ? 2 : 1);
    for (int i = 0; i < cnt; i++) { int a = p[i] < 0 ? -p[i] : p[i]; if (a > pk) pk = a; }
    if (pk > agc_env) agc_env = pk; else agc_env -= (agc_env - pk) / 48 + 1;
    if (agc_env < 3000) agc_env = 3000;                /* don't lift near-silence (hiss) */
    int top = plat_audio_out(-1) == 2 ? 2 * 256 : 8 * 256;            /* headphones: much less boost */
    int want = 28000 * 256 / agc_env; if (want > top) want = top; if (want < 256) want = 256;
    if (want < agc_gain) agc_gain = want;              /* louder sound: back off now */
    else agc_gain += (want - agc_gain) / 24 + 1;       /* quieter: rise slowly */
    if (agc_gain > want) agc_gain = want;
    int g = agc_gain * V.volume / 100;                 /* and the Video volume (up to 200%) */
    if (pk && g * pk / 256 > 32767) g = 32767 * 256 / pk;   /* never clip this block */
    for (int i = 0; i < n; i++) {
        u32 at = (V.aw + (u32)i) % RING;
        if (V.ach == 2) { V.ring[at] = boost(p[i * ch], g); V.ring[RING + at] = boost(p[i * ch + (ch > 1)], g); }
        else V.ring[at] = boost(ch > 1 ? (p[i * 2] + p[i * 2 + 1]) / 2 : p[i], g);
    }
    V.aw += (u32)n;
}
static int decode_audio_tag(u32 i, int *ch, int *hz) {   /* into pcm[]; samples per channel */
    const FlvTag *t = &V.tag[i];
    int fmt = t->first >> 4;
    const u8 *d = V.file + t->off + 1; u32 n = t->size - 1;
    if (fmt == FLV_AF_MP3) return mp3_decode(d, n, pcm, 1152 * 4, ch, hz);
    if (fmt == 10) {                                         /* AAC: a header in front makes it a frame of its own */
        static u8 fr[8192]; const Mp4Track *a = &(V.yt ? &mp4s[1] : &mp4f)->t[1]; if (t->size > 8184 || !mp4_adts(a, t->size, fr)) return 0;
        memcpy(fr + 7, V.file + t->off, t->size); return aac_decode(fr, t->size + 7, pcm, ch, hz);
    }
    if (fmt == FLV_AF_PCM_LE || fmt == FLV_AF_PCM_NE) {   /* uncompressed */
        static const int rates[4] = { 5512, 11025, 22050, 44100 };
        int st = t->first & 1, b16 = (t->first >> 1) & 1, k = 0;
        *ch = st + 1; *hz = rates[(t->first >> 2) & 3];
        u32 per = (u32)(b16 ? 2 : 1) * (u32)*ch, cnt = n / per; if (cnt > 1152 * 4) cnt = 1152 * 4;
        for (u32 s = 0; s < cnt * (u32)*ch; s++) pcm[k++] = b16 ? (s16)(d[s * 2] | (d[s * 2 + 1] << 8)) : (s16)(((int)d[s] - 128) << 8);
        return (int)cnt;
    }
    return 0;
}
static int audio_playable(void) { return V.has_audio && (V.aformat == 10 || V.aformat == FLV_AF_MP3 || V.aformat == FLV_AF_PCM_LE || V.aformat == FLV_AF_PCM_NE); }
static void fill_audio(void) {
    if (!V.audio_on) return;
    u32 pos = plat_stream_pos();
    u32 lead = (u32)V.ahz * LEAD_MS / 1000;
    int guard = 0;
    while (V.aw < pos + lead && guard++ < (V.mp4 ? 6 : 24)) {
        while (V.ai < V.ntag && V.tag[V.ai].type != 8) V.ai++;
        if (V.ai >= V.ntag) break;
        int ch = V.ach, hz = V.ahz;
        int n = decode_audio_tag(V.ai, &ch, &hz);
        V.ai++;
        if (n > 0) {
            if (V.aw < pos) V.aw = pos;                    /* fell behind: skip ahead rather than play late */
            ring_put(pcm, n, ch);
        }
    }
    /* silence past what was written, so a stall plays quiet rather than old sound */
    if (V.az < V.aw) V.az = V.aw;
    while (V.az < V.aw + (V.mp4 ? RING / 4 : RING / 2)) { u32 at = V.az % RING; V.ring[at] = 0; if (V.ach == 2) V.ring[RING + at] = 0; V.az++; }
    plat_stream_commit();
}

/* ---------------- playing ---------------- */
static u32 first_tag_at(u32 ms, int type) {
    u32 lo = 0, hi = V.ntag;                               /* tags are nearly in time order: binary search, then step */
    while (lo < hi) { u32 m = (lo + hi) / 2; if (V.tag[m].ts < ms) lo = m + 1; else hi = m; }
    while (lo < V.ntag && V.tag[lo].type != type) lo++;
    return lo;
}
static u32 keyframe_before(u32 ms) {                   /* index of the last key picture at or before ms */
    u32 i = first_tag_at(ms + 1, 9), best = V.ntag;
    if (i > V.ntag) i = V.ntag;
    for (u32 k = i; k-- > 0;) if (V.tag[k].type == 9 && (V.tag[k].first >> 4) == 1) { best = k; break; }
    if (best == V.ntag) best = first_tag_at(0, 9);
    return best;
}
static void stop_sound(void) { if (V.audio_on) { plat_stream_stop(); V.audio_on = 0; } }
/* start the clock at media time ms (from a key picture when seek is set) */
static void play_from(u32 ms, int seek) {
    stop_sound();
    if (seek && V.has_video) {
        u32 k = keyframe_before(ms);
        if (k < V.ntag) { V.vi = k; ms = V.tag[k].ts; spark_reset(); if (V.h264) h264_reset(); }
    }
    V.ai = first_tag_at(ms, 8);
    V.t0 = ms; V.wall0 = plat_ms(); V.shown_ts = ms;
    if (audio_playable() && V.ai < V.ntag) {
        if (V.aformat == 10) aac_reset(); else mp3_reset();
        int ch = 1, hz = 0, n = 0; u32 i = V.ai;
        for (int tries = 0; tries < 8 && i < V.ntag && n <= 0; tries++) {   /* the first frames after a jump may not decode */
            while (i < V.ntag && V.tag[i].type != 8) i++;
            if (i >= V.ntag) break;
            n = decode_audio_tag(i++, &ch, &hz);
        }
        if (n > 0 && hz >= 4000) {
            V.ach = ch > 1 ? 2 : 1; V.ahz = hz;
            { void music_yield(void); music_yield(); void netaudio_yield(void); netaudio_yield(); }
            V.ring = plat_stream_start((u32)hz, V.ach == 2, RING, 100);
            V.aw = 0; V.az = 0; V.audio_on = 1; V.ai = i;
            V.t0 = ms;
            ring_put(pcm, n, ch);
            fill_audio();
        }
    }
    V.state = V_PLAY;
}
static void pause_at(u32 ms, int state) { V.pause_ms = ms; stop_sound(); V.state = state; }
static u32 dec_ms, dec_n, dec_avg, dec_out, skip0;
static void show_frame(const SparkFrame *f) {
    vcur = *f; vf_w = f->w; vf_h = f->h; V.frame_ready = 1;
    ui_dirty_top();                                       /* just the top screen: drawn straight from the decoder */
    V.fps_n++;
    if (plat_ms() - V.fps_t >= 1000) { V.fps = (int)V.fps_n; dec_avg = dec_n ? dec_ms / dec_n : 0; dec_ms = dec_n = 0; dec_out = V.skipped - skip0; skip0 = V.skipped; V.fps_n = 0; V.fps_t = plat_ms(); }
}
/* H.264: pictures come in decoding order, some ahead of when they are shown. Decoding runs a few pictures ahead,
 * which evens out the slow ones; when it is late, pictures nothing else needs are left out. */
static void h264_frames(u32 now_ms) {
    SparkFrame f; u32 t0 = plat_ms(), pts;
    if (V.vi < V.ntag && V.tag[V.vi].ts + 1500 < now_ms) {       /* hopelessly behind: on to a later key picture */
        u32 k = keyframe_before(now_ms); if (k < V.ntag && k > V.vi && V.tag[k].type == 9) { V.vi = k; h264_reset(); }
    }
    if (h264_show(now_ms, &f, &pts)) { V.shown_ts = pts; show_frame(&f); return; }      /* one is ready and due: on the screen with it, then on with the next */
    while (V.vi < V.ntag) {
        const FlvTag *t = &V.tag[V.vi]; if (t->type != 9) { V.vi++; continue; }
        int due = t->ts <= now_ms; if (!due && (int)h264_waiting() >= h264_spare()) break;
        u32 show = t->ts + t->cts, d0 = plat_ms(); int late = (show + 60 < now_ms) | (show < now_ms + 10) << 1;      /* 2: a little late, less polish */
        int r = h264_decode(V.file + t->off, t->size, show, late); V.vi++;
        dec_ms += plat_ms() - d0; dec_n++;
        if (!r) V.bad_frames++; else if (r == 2) V.skipped++;
        if (plat_ms() - t0 >= 12) break;                          /* (then it is shown: the next ones come in the next round) */
    }
    if (V.state == V_PLAY) now_ms = media_ms();
    if (h264_show(now_ms, &f, &pts)) { V.shown_ts = pts; show_frame(&f); }
}
/* time left over (main.c): the next picture is decoded early, unless one is to be shown at once or enough are waiting */
static void video_spare(void) {
    if (V.state != V_PLAY || !V.h264 || !V.frame_ready) return;
    u32 now = media_ms(), k = V.vi; if ((int)h264_waiting() >= h264_spare() || h264_due(now + 6)) return;
    while (k < V.ntag && V.tag[k].type != 9) k++;
    V.vi = k; if (k >= V.ntag || V.tag[k].ts + 1500 < now) return;
    const FlvTag *t = &V.tag[k]; u32 show = t->ts + t->cts, d0 = plat_ms(); int r = h264_decode(V.file + t->off, t->size, show, (show + 60 < now) | (show < now + 10) << 1);
    V.vi++; dec_ms += plat_ms() - d0; dec_n++; if (!r) V.bad_frames++; else if (r == 2) V.skipped++;
}
static void video_frames(u32 now_ms) {
    if (V.h264) { h264_frames(now_ms); return; }
    if (!V.has_video || V.vcodec != 2) return;
    int decoded = 0; SparkFrame f; int got = 0;
    if (V.vi < V.ntag && V.tag[V.vi].ts + 400 < now_ms) {      /* far behind (slow decoding): jump to a later key picture */
        u32 k = keyframe_before(now_ms);
        if (k < V.ntag && k > V.vi) V.vi = k;
    }
    while (V.vi < V.ntag && decoded < 4) {
        const FlvTag *t = &V.tag[V.vi];
        if (t->type != 9) { V.vi++; continue; }
        if (t->ts > now_ms) break;
        int ok = spark_decode(V.file + t->off + 1, t->size - 1, &f);
        V.vi++; decoded++;
        if (ok) got = 1; else V.bad_frames++;
        V.shown_ts = t->ts;
    }
    if (got) show_frame(&f);
}
static void check_end_and_stall(u32 now) {
        int ahead = V.last_ts > now + 300;
    if (V.complete) {
        u32 end = V.last_ts + 100;
        if (now >= end && (!V.audio_on || V.ai >= V.ntag)) { pause_at(V.last_ts, V_END); sound_play(SND_DING); }
        return;
    }
    if (!ahead) pause_at(now, V_BUFFER);                   /* caught up with the download: wait for more */
}
static void video_step(void) {
    if (V.state == V_NONE) return;
    if (V.state == V_CONNECT) {
        V.state = V_BUFFER; V.msg[0] = 0;
        { char t[8]; itoa_(cand_i + 1, t); rep("\n"); rep(t); rep(". "); rep(V.url); rep("\n"); }
        if (!start_download(0)) V.state = V_ERROR;
        ui_dirty();
    }
    if (V.state != V_ERROR) download_some();
    if (V.state == V_ERROR) {
        if (!V.gave_up) {
            if (!V.ntag && V.have) {                    /* what came instead of a video: its first words */
                rep("   starts: \""); char t[2] = { 0, 0 }; u32 lim = V.have < 160 ? V.have : 160;
                for (u32 i = 0; i < lim; i++) { u8 c = V.file[i]; t[0] = c >= 32 && c < 127 ? (char)c : ' '; rep(t); } rep("\"\n");
            }
            rep("   "); rep(V.msg[0] ? V.msg : "failed"); rep("\n");
            if (!V.from_sd && cand_i + 1 < ncand) {      /* try the page's next address */
                http_stream_close();
                cand_i++;
                int k = 0; for (; cands[cand_i][k] && k < 255; k++) V.url[k] = cands[cand_i][k]; V.url[k] = 0;
                V.have = 0; V.total = 0; V.ntag = 0; V.parsed = 0; V.last_ts = 0; V.complete = 0; V.skip = 0; V.retries = 0;
                V.has_video = V.has_audio = 0; V.msg[0] = 0; V.state = V_CONNECT;
                ui_dirty(); return;
            }
            if (ncand > 1 && !V.from_sd) { V.msg[0] = 0; cat_(V.msg, "No video at the page's addresses - tap Details"); }
            V.gave_up = 1; sound_play(SND_ERROR);
        }
        stop_sound(); ui_dirty(); return;
    }
    if (V.state == V_BUFFER) {
        if (V.parsed && V.ntag && (V.complete || V.last_ts >= V.pause_ms + START_MS || (V.yt && V.meta.duration_ms && V.last_ts + 300 >= V.meta.duration_ms))) {
            if (!V.has_video && !audio_playable()) { V.state = V_ERROR; cat_(V.msg, "No picture or sound Halcyon can play"); ui_dirty(); return; }
            { int sk = V.seek_first; V.seek_first = 0; play_from(V.pause_ms, sk || (V.h264 && !V.frame_ready)); }
        }
        static u32 last; if (plat_ms() - last > 250) { last = plat_ms(); ui_dirty(); }
        return;
    }
    if (V.state != V_PLAY) { static u32 last; if (plat_ms() - last > 500) { last = plat_ms(); ui_dirty(); } return; }
    /* a stall (the loop was busy elsewhere): the sound ring ran past what was written */
    if (V.audio_on && plat_stream_pos() > V.aw + (u32)V.ahz / 10) {
        u32 at = V.t0 + (u32)((unsigned long long)V.aw * 1000u / (u32)V.ahz);
        play_from(at, 0);
    }
    fill_audio();
    u32 now = media_ms();
    video_frames(now);
    check_end_and_stall(now);
    static u32 last; if (plat_ms() - last > 500) { last = plat_ms(); ui_dirty(); }
}

/* ---------------- the top screen ---------------- */
static void vid_top(void) {
    if (V.state == V_NONE) return;
    if (V.frame_ready && vf_w) {
        int w = vf_w, h = vf_h, dw = 400, dh = 240, cx = 0, cy = 0, cw = w, ch = h;
        if (vsize == 0) { if (w * 240 > h * 400) dh = h * 400 / w; else dw = w * 240 / h; }      /* fit: whole picture */
        else if (vsize == 1) { if (w * 240 > h * 400) { cw = h * 400 / 240; cx = (w - cw) / 2; } else { ch = w * 240 / 400; cy = (h - ch) / 2; } }   /* fill: trim */
        if (dw < 1) dw = 1; if (dh < 1) dh = 1;
        int ox = (400 - dw) / 2, oy = (240 - dh) / 2;
        if (dw < 400 || dh < 240) for (int y = 0; y < 240; y++) for (int x = 0; x < 400; x++) if (x < ox || x >= ox + dw || y < oy || y >= oy + dh) gfx_fb[y * VW + x] = 0;
        yuv_to_rgb565(&vcur, gfx_fb + oy * VW + ox, VW, dw, dh, cx, cy, cw, ch);
    } else {
        for (int i = 0; i < 400 * 240; i++) gfx_fb[i] = 0;
        const char *m = V.state == V_ERROR ? "Can't play this video" : V.state == V_BUFFER || V.state == V_CONNECT ? "Loading video..." : "";
        if (V.has_video && V.vcodec != 2 && !V.h264 && V.state != V_ERROR && !(V.mp4 && (V.state == V_BUFFER || V.state == V_CONNECT))) {
            static const char *const names[] = { "?", "JPEG", "Sorenson", "Screen video", "On2 VP6", "On2 VP6 alpha", "Screen video 2", "H.264", "?" };
            static char mb[80]; mb[0] = 0; cat_(mb, "(picture format "); cat_(mb, V.mp4 ? "of this .mp4" : names[V.vcodec < 8 ? V.vcodec : 8]); cat_(mb, " isn't supported yet - sound only)"); m = mb;
        }
        gfx_textc(0, 116, 400, m, RGB(200, 200, 210));
    }
}

/* ---------------- the window ---------------- */
#define VW_W 260
#define VW_H 74
static int hot = -1, dragging;
static void fmt_time(char *o, u32 ms) {
    u32 s = ms / 1000; char t[8];
    if (s >= 3600) { itoa_((int)(s / 3600), t); cat_(o, t); cat_(o, ":"); s %= 3600; if (s / 60 < 10) cat_(o, "0"); }
    itoa_((int)(s / 60), t); cat_(o, t); cat_(o, ":"); if (s % 60 < 10) cat_(o, "0"); itoa_((int)(s % 60), t); cat_(o, t);
}
static u32 duration(void) {
    if (V.meta.duration_ms) return V.meta.duration_ms;
    if (V.total && V.have && V.last_ts && V.total > V.base + V.have) return (u32)((unsigned long long)V.last_ts * V.total / (V.base + V.have));
    return V.last_ts;
}
static void vid_draw(int cx, int cy) {
    gfx_fill(cx, cy, VW_W, VW_H, C_FACE);
    /* status line */
    char s[96] = "";
    switch (V.state) {
    case V_NONE: cat_(s, "Open an .mp4 or .flv from Web or Files"); break;
    case V_CONNECT: cat_(s, "Connecting..."); break;
    case V_BUFFER: {
        cat_(s, V.parsed ? "Buffering" : "Loading");
        if (V.parsed && !V.complete) { char t[8]; u32 need = V.pause_ms + START_MS, got = V.last_ts > V.pause_ms ? V.last_ts - V.pause_ms : 0;
            cat_(s, " "); itoa_((int)(got * 100 / START_MS > 99 ? 99 : got * 100 / START_MS), t); cat_(s, t); cat_(s, "%"); (void)need; }
        cat_(s, "..."); break; }
    case V_PLAY: cat_(s, "Playing"); break;
    case V_PAUSE: cat_(s, "Paused"); break;
    case V_END: cat_(s, "Finished"); break;
    case V_ERROR: cat_(s, V.msg[0] ? V.msg : "Can't play this video"); break;
    }
    if (V.state != V_ERROR && V.state != V_NONE) {
        if (V.has_audio && !audio_playable()) cat_(s, " (no sound: format)");
        else if (V.has_video && V.vcodec != 2 && !V.h264) cat_(s, " (sound only)");
        if (V.truncated) cat_(s, " - only the start fits (secure)");
        else if (V.net_fail) cat_(s, " - download stopped");
    }
    gfx_clip(cx + 3, cy + 2, VW_W - 6, 11); gfx_text(cx + 4, cy + 3, s, V.state == V_ERROR ? RGB(170, 30, 20) : C_TEXT); gfx_noclip();
    /* seek bar: downloaded part shaded, the playing point a thumb */
    int bx = cx + 4, by = cy + 16, bw = VW_W - 8, bh = 10;
    gfx_fill(bx, by, bw, bh, C_PAPER); gfx_bevel(bx, by, bw, bh, 1);
    u32 dur = duration();
    if (dur) {
        u32 got = V.complete ? dur : V.last_ts; if (got > dur) got = dur;
        u32 from = V.base && V.ntag ? V.tag[0].ts : 0; if (from > got) from = got;   /* what is still kept */
        int gx = (int)((unsigned long long)(bw - 4) * from / dur), gw = (int)((unsigned long long)(bw - 4) * got / dur);
        gfx_fill(bx + 2 + gx, by + 2, gw - gx, bh - 4, RGB(170, 190, 220));
        u32 at = V.want ? V.want - 1 : V.state == V_PLAY ? media_ms() : V.pause_ms;
        if (at > dur) at = dur;
        int tx = bx + 2 + (int)((unsigned long long)(bw - 8) * at / dur);
        gfx_button(tx - 1, by - 2, 7, bh + 4, 0, 0);
    }
    /* buttons */
    int y = cy + 32;
    const char *pl = V.state == V_PLAY ? "Pause" : "Play";
    gfx_button(cx + 4, y, 44, 16, hot == 0, pl);
    gfx_button(cx + 50, y, 40, 16, hot == 1, "Stop");
    gfx_button(cx + 92, y, 22, 16, hot == 2, "-");
    gfx_button(cx + 116, y, 22, 16, hot == 3, "+");
    if (V.state == V_ERROR && !V.from_sd) { gfx_button(cx + 142, y, 56, 16, hot == 4, "Details"); goto info_line; }
    char vt[12]; itoa_(V.volume, vt); cat_(vt, "%");
    gfx_text(cx + 142, y + 5, vt, C_TEXT);
    char tm[32] = ""; u32 at = V.state == V_PLAY ? media_ms() : V.pause_ms; fmt_time(tm, at); cat_(tm, " / "); fmt_time(tm, dur);
    gfx_text(cx + VW_W - 4 - gfx_textw(tm), y + 5, tm, C_TEXT);
info_line:
    /* where it comes from */
    { static const char *const sz[3] = { "Fit", "Fill", "Stretch" }; gfx_button(cx + VW_W - 52, cy + 53, 48, 15, hot == 5, sz[vsize]); }
    gfx_clip(cx + 3, cy + 52, VW_W - 58, 20);
    char info[80] = "";
    if (V.state != V_NONE) {
        if (V.has_video && (V.vcodec == 2 || V.h264) && vf_w) { char t[8]; itoa_(V.meta.width ? (int)V.meta.width : vf_w, t); cat_(info, t); cat_(info, "x"); itoa_(V.meta.height ? (int)V.meta.height : vf_h, t); cat_(info, t); cat_(info, "  "); }
        if (V.state == V_PLAY && V.fps) { char t[8]; itoa_(V.fps, t); cat_(info, t); cat_(info, " fps"); if (V.h264) { cat_(info, " ("); itoa_((int)dec_avg, t); cat_(info, t); cat_(info, " ms"); if (dec_out) { cat_(info, ", -"); itoa_((int)dec_out, t); cat_(info, t); } cat_(info, ")"); } cat_(info, "  "); }
        if (V.audio_on) { char t[8]; itoa_(V.ahz, t); cat_(info, t); cat_(info, V.ach == 2 ? " Hz stereo  " : " Hz mono  "); }
        if (!V.from_sd) { char t[12]; itoa_((int)((V.base + V.have) / 1024), t); cat_(info, t); cat_(info, " KB"); if (V.total) { cat_(info, " of "); itoa_((int)(V.total / 1024), t); cat_(info, t); cat_(info, " KB"); } }
    }
    gfx_text(cx + 4, cy + 54, info, RGB(90, 90, 100));
    gfx_text(cx + 4, cy + 64, V.name, RGB(90, 90, 100));
    gfx_noclip();
}
static void seek_ms(u32 ms);
static void seek_to_x(int x) {
    int bw = VW_W - 8; u32 dur = duration(); if (!dur || (!V.ntag && !V.yt)) return;
    int k = x - 6; if (k < 0) k = 0; if (k > bw - 8) k = bw - 8;
    u32 ms = (u32)((unsigned long long)dur * (u32)k / (u32)(bw - 8));
    if (V.yt && dragging) { V.want = ms + 1; ui_dirty(); return; }
    seek_ms(ms);
}
static void seek_ms(u32 ms) {
    if (V.yt && (V.state == V_BUFFER || !V.ntag || ms + 500 > V.last_ts || ms < V.tag[0].ts)) { yt_jump(ms); return; }
    if (!V.complete && ms > V.last_ts) ms = V.last_ts > 1000 ? V.last_ts - 1000 : 0;   /* only the downloaded part */
    if (V.base && ms < V.tag[0].ts) ms = V.tag[0].ts;                                  /* and not what was let go */
    int was = V.state;
    play_from(ms, 1);
    if (was == V_PAUSE || was == V_END) pause_at(V.t0, V_PAUSE);
    video_frames(V.t0);
    ui_dirty();
}
static void vid_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    if (y >= 53 && y < 68 && x >= VW_W - 52 && x < VW_W - 4) { hot = 5; vsize = (vsize + 1) % 3; ui_dirty(); return; }
    if (y >= 14 && y < 28 && x >= 4 && x < VW_W - 4) { if ((V.state >= V_PLAY && V.state <= V_END) || (V.yt && V.state == V_BUFFER)) { dragging = 1; seek_to_x(x); } return; }
    if (y >= 32 && y < 48) {
        if (x >= 4 && x < 48) { hot = 0;
            if (V.state == V_PLAY) pause_at(media_ms(), V_PAUSE);
            else if (V.state == V_PAUSE) { if (V.yt && !V.ntag) V.state = V_BUFFER; else play_from(V.pause_ms, 0); }
            else if (V.state == V_END) { if (V.yt) yt_jump(0); else { V.vi = 0; play_from(0, 1); } }
        }
        else if (x >= 50 && x < 90) { hot = 1; if (V.yt && V.state >= V_BUFFER && V.state <= V_END) { yt_jump(0); V.state = V_PAUSE; } else if (V.state >= V_PLAY && V.state <= V_END) { V.vi = 0; play_from(0, 1); pause_at(0, V_PAUSE); video_frames(0); } }
        else if (x >= 92 && x < 114) { hot = 2; V.volume = V.volume > 10 ? V.volume - 10 : 0; }
        else if (x >= 142 && x < 198 && V.state == V_ERROR && !V.from_sd) { hot = 4; show_details(); }
        else if (x >= 116 && x < 138) { hot = 3; V.volume = V.volume < 200 ? V.volume + 10 : 200; }
    }
}
static void vid_drag(int x, int y) { (void)y; if (dragging) seek_to_x(x); }
static void vid_release(void) { hot = -1; dragging = 0; if (V.want) { u32 ms = V.want - 1, d = duration(); V.want = 0; if (d) { V.want = 0; seek_ms(ms); } } }

static void video_stop_all(void) {
    stop_sound(); http_stream_close(); if (V.yt) yt_over();
    V.state = V_NONE; V.frame_ready = 0; vf_w = 0;
    if (ui_top_draw == vid_top) ui_top_draw = 0;
    ui_media = 0; ui_spare = 0; image_heap_cap = 0;
}
static void vid_close(void) { video_stop_all(); }
static void reset_for(const char *name) {
    video_stop_all();
    u8 *keep_file = V.file, *keep_moov = V.moov, *keep_dec = V.dec; FlvTag *keep_tag = V.tag; u32 keep_cap = V.cap; int hm = V.have_mem, vol = V.volume;
    memset(&V, 0, sizeof V);
    agc_env = 8000; agc_gain = 256 * 28000 / 8000;     /* a new video: start a little raised */
    V.file = keep_file; V.moov = keep_moov; V.dec = keep_dec; V.tag = keep_tag; V.cap = keep_cap; V.have_mem = hm; V.volume = vol ? vol : 100;
    int k = 0; for (; name[k] && k < 63; k++) V.name[k] = name[k]; V.name[k] = 0;
}
static void net_taken(void);
static void begin(void) {
    ui_top_draw = vid_top; ui_media = video_step; ui_spare = video_spare; ui_top_plain = vid_top; http_stream_hook = net_taken;
    { extern void pictures_hide(void); pictures_hide(); ui_top_draw = vid_top; }
    ui_open(APP_VIDEO, -3);
    set_title();
}
static void set_title(void) {
    char t[40] = "Video - "; int k = strlen_(t); for (int i = 0; V.name[i] && k < 27; i++) t[k++] = V.name[i]; t[k] = 0;
    ui_set_title(APP_VIDEO, t); ui_dirty();
}
static const char *base_name(const char *u) {
    const char *nm = u; for (const char *q = u; *q && *q != '?'; q++) if (*q == '/' && q[1] && q[1] != '?') nm = q + 1;
    return nm;
}
/* Play a video from the web (streams while it plays) */
int video_open_url(const char *url) {
    char nm[64]; const char *b = base_name(url); int k = 0; for (; b[k] && b[k] != '?' && k < 63; k++) nm[k] = b[k]; nm[k] = 0;
    reset_for(nm[0] ? nm : "video");
    if (!vid_mem()) { V.state = V_ERROR; cat_(V.msg, "Not enough memory"); begin(); return 0; }
    if (!ncand || mem_cmp(url, cands[0], strlen_(url) + 1)) {      /* not from the last page: just this address */
        ncand = 1; k = 0; for (; url[k] && k < 255; k++) cands[0][k] = url[k]; cands[0][k] = 0;
        page_url[0] = 0; page_bits[0] = 0;
    }
    report[0] = 0;
    cand_i = 0;
    k = 0; for (; url[k] && k < VIDEO_URL - 1; k++) V.url[k] = url[k]; V.url[k] = 0;
    if (!net_cfg.up) { V.state = V_ERROR; cat_(V.msg, "Not online: join Wi-Fi in System > Network first"); begin(); return 0; }
    V.state = V_CONNECT;
    begin();
    return 1;
}
/* an MP4 whose index comes after its data (on the SD card): fetch the index first */
static void sd_moov(const char *path, u32 size) {
    u32 at = 0, ty, h, z, got, sz; u8 b[16];
    for (int g = 0; g < 200 && at + 8 <= size; g++) {
        if (!fat_read_at(path, at, b, 16, &got, &sz) || mp4_box(b, got, &ty, &h, &z) <= 0 || !z || at + z < at) return;
        if (ty == MP4_FCC('m','o','o','v')) {
            if (at + z <= V.have || z - h > VID_MOOV) return;       /* it is in the part already read: the usual way */
            if (!fat_read_at(path, at + h, V.moov, z - h, &got, &sz) || got < z - h) return;
            h264_init(V.dec, VID_SPARK); aac_reset(); V.mp4 = V.parsed = 1;
            if (mp4_moov(&mp4f, V.moov, z - h) && mp4_tracks(&mp4f, -1)) V.moov_ok = 1; else mp4_no("Halcyon can't play this kind of MP4");
            return;
        }
        at += z;
    }
}
/* Play a .flv or .mp4 from the SD card */
int video_open_file(const char *name, const char *path) {
    reset_for(name);
    if (!vid_mem()) { V.state = V_ERROR; cat_(V.msg, "Not enough memory"); begin(); return 0; }
    V.from_sd = 1;
    { int k = 0; for (; path[k] && k < 159; k++) V.sd_path[k] = path[k]; V.sd_path[k] = 0; }
    ui_notify("Reading the video...", 1, 2000); ui_draw_now();
    u32 got = 0, size = 0, first = 4u << 20;                     /* the first 4 MB now; the rest as it plays */
    if (first > V.cap) first = V.cap;
    if (!fat_read_at(path, 0, V.file, first, &got, &size)) { V.state = V_ERROR; cat_(V.msg, "Couldn't read the file"); begin(); return 0; }
    V.have = got; V.total = size; V.complete = got >= size;
    V.state = V_BUFFER;
    if (got >= 8 && !mem_cmp(V.file + 4, "ftyp", 4)) sd_moov(path, size);
    if (V.state != V_ERROR) parse_tags();
    begin();
    return 1;
}
int video_open_tracks(const char *name, const VideoTrack *pictures, const VideoTrack *sound, u32 dur_ms, const char *agent) {
    reset_for(name); page_url[0] = page_bits[0] = report[0] = 0; ncand = 0; cand_i = 0;
    if (!vid_mem()) { V.state = V_ERROR; cat_(V.msg, "Not enough memory"); begin(); return 0; }
    memset(&yt, 0, sizeof yt); yt.f[0] = *pictures; yt.f[1] = *sound; yt.agent = agent; yt.p[0] = (Mp4Part *)(void *)(V.moov + (2u << 19)); yt.p[1] = (Mp4Part *)(void *)(V.moov + (3u << 19));
    h264_init(V.dec, VID_SPARK); aac_reset(); tdone[0] = tdone[1] = 0;
    V.yt = V.mp4 = V.parsed = 1; V.has_video = V.has_audio = 1; V.h264 = 0; V.vcodec = 7; V.aformat = 10; V.meta.duration_ms = dur_ms; V.state = V_BUFFER; begin(); return 1;
}
u32 video_at(void) { return V.state == V_PLAY ? media_ms() : V.pause_ms; }
/* another request took the network (a page is loading, and the loop will be busy): stop the
 * sound now, and carry on once the download is back */
static void net_taken(void) { if (V.state == V_PLAY) pause_at(media_ms(), V_BUFFER); }
int video_busy_net(void) { return V.state != V_NONE && V.state != V_ERROR && !V.complete && !V.from_sd; }
/* YouTube's parts come with pauses between them: 1 when the line is free and there are 12 s in hand */
int video_net_spare(void) {
    if (!V.yt || yt.act || !yt.inited[0] || !yt.inited[1]) return 0;
    for (int k = 0; k < 2; k++) if (!tdone[k] && yt_part_ms(k, yt.next[k]) < video_at() + 12000) return 0;
    return 1;
}
/* after sleep: the sound hardware was silenced, so pause */
void video_wake(void) { if (V.state == V_PLAY) pause_at(media_ms(), V_PAUSE); }
int video_busy(void) { return V.state == V_PLAY; }
void video_yield(void) { if (V.state == V_PLAY) { pause_at(media_ms(), V_PAUSE); ui_dirty(); } }   /* Music wants the sound */
int video_active(void) { return V.state != V_NONE; }
static void vid_open(int arg) { (void)arg; if (!V.volume) V.volume = 100; if (V.state != V_NONE) { ui_top_draw = vid_top; ui_media = video_step; ui_spare = video_spare; } }
const App app_video = { "Video", icon_video, VW_W, VW_H, vid_open, vid_draw, vid_press, vid_drag, vid_release, 0, 0, vid_close };

/* ---------------- finding the video in a web page ----------------
 * The Flash players of the time were given their video in the page: an .flv address in the
 * <embed>/<object> tags, their flashvars or a script (SWFObject), or - for YouTube-style
 * players - a video_id (and a t= token) that the player turned into /get_video?video_id=..&t=.. */
static int lowc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int stop_l(int c) { return c == '"' || c == '\'' || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '=' || c == '(' || c == ')' || c == '<' || c == '>' || c == ',' || c == ';' || c == '|' || c == '[' || c == ']' || c == '{' || c == '}' || c == '\\'; }
static int stop_r(int c) { return c == '"' || c == '\'' || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '<' || c == '>' || c == '&' || c == ')' || c == ',' || c == ';' || c == '|' || c == ']' || c == '}' || c == '\\'; }
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static void url_unescape(const u8 *s, u32 n, char *o, int max) {
    int k = 0;
    for (u32 i = 0; i < n && k < max - 1; i++) {
        if (s[i] == '%' && i + 2 < n && hexv(s[i + 1]) >= 0 && hexv(s[i + 2]) >= 0) { o[k++] = (char)(hexv(s[i + 1]) * 16 + hexv(s[i + 2])); i += 2; }
        else if (s[i] == '&' && i + 4 < n && !mem_cmp(s + i, "&amp;", 5)) { o[k++] = '&'; i += 4; }
        else o[k++] = (char)s[i];
    }
    o[k] = 0;
}
static int at_word(const u8 *p, u32 n, u32 i, const char *w) {   /* case-insensitive match at i */
    for (u32 k = 0; w[k]; k++) if (i + k >= n || lowc(p[i + k]) != w[k]) return 0;
    return 1;
}
/* candidates found in the last page, tried in turn; and what was seen, for Details */
#define NCAND 10
/* Details: everything about the last attempt, to read (or photograph) in Reader */
static void show_details(void) {
    static char d[12000]; d[0] = 0;
    #define D(t) do { const char *t_ = (t); int k_ = strlen_(d); for (int i_ = 0; t_[i_] && k_ < (int)sizeof d - 1; i_++) d[k_++] = t_[i_]; d[k_] = 0; } while (0)
    D("Video details (Halcyon " HALCYON_VER ")\n\n");
    if (page_url[0]) { D("Page: "); D(page_url); D("\n"); }
    if (page_bits[0]) { D("\nThe page's player (bits of the page that mention it):\n"); D(page_bits); }
    D("\nWhat happened:"); D(report[0] ? report : "\n(nothing tried yet)\n");
    #undef D
    extern void reader_open_text(const char *title, const char *text, u32 len);
    reader_open_text("Video details", d, (u32)strlen_(d));
}
static void rep(const char *t) { int k = strlen_(report); for (int i = 0; t[i] && k < (int)sizeof report - 1; i++) report[k++] = t[i]; report[k] = 0; }
static void add_cand(const char *base, const char *rel) {
    char abs[256];
    if (ncand >= NCAND || !rel[0] || !url_resolve(base, rel, abs, sizeof abs)) return;
    for (int i = 0; i < ncand; i++) if (!mem_cmp(cands[i], abs, strlen_(abs) + 1)) return;
    int k = 0; for (; abs[k] && k < 255; k++) cands[ncand][k] = abs[k]; cands[ncand][k] = 0; ncand++;
}
static int ends_with(const char *v, const char *e) {           /* before any '?', any case */
    int n = 0; while (v[n] && v[n] != '?') n++; int m = strlen_(e); if (n < m) return 0;
    for (int i = 0; i < m; i++) if (lowc((u8)v[n - m + i]) != e[i]) return 0;
    return 1;
}
static u32 token(const u8 *p, u32 n, u32 i, u32 *a) {          /* the address-like run of text around position i */
    u32 s0 = i; while (s0 > 0 && i - s0 < 250 && !stop_l(p[s0 - 1])) s0--;
    u32 e = i; while (e < n && e - s0 < 250 && !stop_r(p[e])) e++;
    *a = s0; return e;
}
int video_find(const u8 *p, u32 n, const char *page, char *out, int max, int *other) {
    char v[256], base[256];
    *other = 0; out[0] = 0; ncand = 0; cand_i = 0;
    /* the player's own address: its get_video lives beside it */
    int k = 0; for (; page[k] && k < 255; k++) base[k] = page[k]; base[k] = 0;
    for (u32 i = 0; i + 4 <= n; i++) if (p[i] == '.' && at_word(p, n, i, ".swf")) {
        u32 a, e = token(p, n, i, &a); url_unescape(p + a, e - a, v, sizeof v);
        char abs[256]; if (url_resolve(page, v, abs, sizeof abs)) { for (k = 0; abs[k] && k < 255; k++) base[k] = abs[k]; base[k] = 0; }
        break;
    }
    /* 0. quoted addresses that mention flv (download links: '/download/download.cgi?video_id=..&format=flv') */
    for (u32 i = 0; i + 2 < n; i++) {
        if (p[i] != '"' && p[i] != '\'') continue;
        u8 q = p[i]; u32 j = i + 1;
        if (!(p[j] == '/' || at_word(p, n, j, "http"))) continue;
        u32 e = j; while (e < n && e - j < 250 && p[e] != q && p[e] != '<' && p[e] != '>' && p[e] != ' ' && p[e] != '\n') e++;
        if (e >= n || p[e] != q) continue;
        int has = 0; for (u32 z = j; z + 3 <= e; z++) if (at_word(p, n, z, "flv")) has = 1;
        if (has) { url_unescape(p + j, e - j, v, sizeof v); if (!ends_with(v, ".swf")) add_cand(page, v); }
    }
    /* 1. .flv and .mp4 addresses anywhere */
    for (u32 i = 0; i + 4 <= n; i++) {
        if (p[i] != '.' || (!at_word(p, n, i, ".flv") && !at_word(p, n, i, ".mp4"))) continue;
        if (i + 4 < n && !stop_r(p[i + 4]) && p[i + 4] != '?' && p[i + 4] != '%') continue;   /* ".flvplayer" and the like */
        u32 a, e = token(p, n, i, &a); if (e - a < 6) continue;
        url_unescape(p + a, e - a, v, sizeof v); add_cand(page, v);
    }
    /* 2. a player's settings: file=, flv=, video=, url=... (flashvars, the movie's query, addVariable) */
    static const char *const keys[] = { "file", "flv", "video", "videofile", "video_url", "videourl", "flvurl", "url", "src", "source", "movie", "path" };
    for (u32 i = 1; i + 4 < n; i++) {
        u8 c = p[i - 1];
        if (!(c == '&' || c == '?' || c == '"' || c == '\'' || c == ' ' || c == ';' || c == '{' || c == ',')) continue;
        for (int q = 0; q < 12; q++) {
            if (!at_word(p, n, i, keys[q])) continue;
            u32 j = i + (u32)strlen_(keys[q]);
            if (j >= n || (p[j] != '=' && p[j] != '"' && p[j] != '\'' && p[j] != ':')) continue;
            if (p[j] == '=' && j + 1 < n && (p[j + 1] == '"' || p[j + 1] == '\'')) continue;               /* an HTML attribute (src="...") is not a setting */
            while (j < n && (p[j] == '=' || p[j] == '"' || p[j] == '\'' || p[j] == ':' || p[j] == ',' || p[j] == ' ')) j++;
            u32 e = j; while (e < n && e - j < 250 && !stop_r(p[e])) e++;
            if (e - j < 3) continue;
            url_unescape(p + j, e - j, v, sizeof v);
            if (ends_with(v, ".swf") || ends_with(v, ".jpg") || ends_with(v, ".gif") || ends_with(v, ".png") || ends_with(v, ".xml") || ends_with(v, ".html") || ends_with(v, ".htm") || ends_with(v, ".js")) continue;
            if (v[0] != '/' && mem_cmp(v, "http", 4) && !ends_with(v, ".flv")) { int dot = 0; for (int z = 0; v[z]; z++) if (v[z] == '.' || v[z] == '?') dot = 1; if (!dot) continue; }
            add_cand(base, v);
        }
    }
    /* 3. YouTube-style players: video_id (and the t token) for get_video beside the player */
    for (u32 i = 0; i + 9 <= n; i++) {
        if (lowc(p[i]) != 'v' || !at_word(p, n, i, "video_id")) continue;
        u32 j = i + 8; while (j < n && (p[j] == '"' || p[j] == '\'' || p[j] == ':' || p[j] == '=' || p[j] == ' ')) j++;
        char id[48]; int m = 0;
        while (j < n && m < 47 && ((p[j] >= 'a' && p[j] <= 'z') || (p[j] >= 'A' && p[j] <= 'Z') || (p[j] >= '0' && p[j] <= '9') || p[j] == '_' || p[j] == '-')) id[m++] = (char)p[j++];
        id[m] = 0;
        if (m < 3) continue;
        char tok[96] = "";
        for (u32 q = i > 400 ? i - 400 : 0; q + 3 < n && q < i + 400; q++) {
            if (p[q] != 't' || (p[q + 1] != '=' && !(p[q + 1] == '"' && p[q + 2] == ':'))) continue;
            if (q && p[q - 1] != '&' && p[q - 1] != '?' && p[q - 1] != '"' && p[q - 1] != '\'' && p[q - 1] != ' ' && p[q - 1] != ';') continue;
            u32 r = q + 1; while (r < n && (p[r] == '=' || p[r] == '"' || p[r] == ':' || p[r] == ' ')) r++;
            int z = 0; while (r < n && z < 95 && !stop_r(p[r]) && p[r] != '"') tok[z++] = (char)p[r++];
            tok[z] = 0; if (z) break;
        }
        static const char *const ep[] = { "/get_video?video_id=", "/get_video.php?video_id=", "get_video?video_id=", "/get_flv?video_id=" };
        for (int z = 0; z < 4; z++) {
            char rel[200] = ""; cat_(rel, ep[z]); cat_(rel, id); if (tok[0]) { cat_(rel, "&t="); cat_(rel, tok); }
            add_cand(base, rel);
            if (z == 0 && mem_cmp(base, page, strlen_(page) + 1)) add_cand(page, rel);
        }
        { char rel[200] = "/get_video?video_id="; cat_(rel, id); add_cand(base, rel); }
        break;
    }
    /* what the page says about its player, for Details */
    page_bits[0] = 0;
    { static const char *const kw[] = { ".swf", "flashvars", "video_id", ".flv", "addvariable", "get_video", "<embed", "<param", "swfobject", "player" };
      u32 last = 0; int pk = 0;
      for (u32 i = 0; i < n && pk < (int)sizeof page_bits - 300; i++) {
          if (i < last) continue;
          int hit = 0; for (int q = 0; q < 10 && !hit; q++) hit = at_word(p, n, i, kw[q]);
          if (!hit) continue;
          u32 a = i > 60 ? i - 60 : 0; if (a < last) a = last; u32 e = i + 200 < n ? i + 200 : n;
          page_bits[pk++] = '['; for (u32 z = a; z < e; z++) { u8 c = p[z]; page_bits[pk++] = c >= 32 && c < 127 ? (char)c : ' '; } page_bits[pk++] = ']'; page_bits[pk++] = '\n'; page_bits[pk] = 0;
          last = e;
      } }
    static const char *const kinds[] = { ".ram", ".rpm", "rtsp://", "pnm://", ".asx", ".wmv", "mms://", ".rm\"", ".rm'", ".webm", ".mov" };
    for (u32 i = 0; i + 4 < n && !*other; i++) for (int q = 0; q < 11; q++) if (at_word(p, n, i, kinds[q])) { *other = q < 4 || q == 7 || q == 8 ? 1 : q < 7 ? 2 : 3; break; }
    for (k = 0; page[k] && k < 255; k++) page_url[k] = page[k]; page_url[k] = 0;
    if (!ncand) return 0;
    for (k = 0; cands[0][k] && k < max - 1; k++) out[k] = cands[0][k]; out[k] = 0;
    return 1;
}
void video_reclaim_top(void) { if (V.state != V_NONE) ui_top_draw = vid_top; }
