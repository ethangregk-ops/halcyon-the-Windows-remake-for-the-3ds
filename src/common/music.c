/* Media Player: plays MP3, M4A, AAC and WAV files from /Music on the SD card (and anything opened
 * from Files or Podcasts), streamed from the card a piece at a time, so a long album plays in
 * little memory. It keeps playing while you use other programs; closing it stops it.
 * Playlists are M3U files in /Playlists. Long files (podcasts, audio books) carry on where they
 * were left (MUSPOS.TXT). The equalizer and the visualizations are in dsp.c. Skins: four of
 * Halcyon's own, more from /halcyon/skins/NAME.TXT (name=, colors= ten RRGGBB). */
#include "text.h"
#include "platform.h"
#include "ui.h"
#include "fat.h"
#include "mp3.h"
#include "aac.h"
#include "image.h"
#include "dsp.h"
#include "sound.h"
#include "music.h"

const char *ui_front_name(void); int apps_sd(void); void fat_now(u16 *fd, u16 *ft); const char *apps_cfg_dir(void); void theme_colors_read(const char *p, u16 *mask, u16 *col);
#define MU_MAX 1000
#define RING 65536u                                   /* sound ring, frames */
#define LEAD 22050u                                   /* keep about half a second ahead */
typedef struct { char path[160]; } Track;
static Track tr[MU_MAX]; static int ntr, cur = -1, sel = -1, top_row;    /* the list on show */
static char now[160];                                 /* the file that is playing */
static int playing, paused, shuffle, repeat;          /* repeat: 0 off, 1 all, 2 one */
static int volume = 80, hot = -1, scanned;
static char msg[64];
static char t_title[80], t_artist[64], t_album[64];
/* where the songs come from: 0 /Music, 1 /Podcasts, then the playlists */
#define NPL 24
static char pl_path[NPL][100]; static int npl, source;
/* the stream */
static u8 in[32768]; static u32 in_n, in_pos;         /* file bytes waiting to be decoded */
static u32 foff, fsize, data_start, data_end;         /* where in the file */
enum { K_MP3, K_WAV, K_M4A, K_AAC }; static int kind;
static int wav_ch, wav_bits, wav_align, hz, ch;
static u32 kbps, total_ms;                            /* the length, when it's known; else by the bitrate */
static s16 *ring; static u32 aw, az, base_ms;
static s16 pcm[1152 * 2 * 2];
static int ended;

static const char *base(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/') b = p + 1; return b; }
static void copy(char *o, const char *s, int max) { int k = 0; for (; s[k] && k < max - 1; k++) o[k] = s[k]; o[k] = 0; }
static int same(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int ext(const char *n, const char *e) {        /* e in capitals, e.g. "MP3" */
    const char *d = 0; for (const char *p = n; *p; p++) if (*p == '.') d = p;
    if (!d) return 0; d++;
    for (; *d && *e; d++, e++) { char c = *d; if (c >= 'a' && c <= 'z') c -= 32; if (c != *e) return 0; }
    return !*d && !*e;
}
static int playable(const char *n) { return ext(n, "MP3") || ext(n, "WAV") || ext(n, "M4A") || ext(n, "M4B") || ext(n, "MP4") || ext(n, "AAC"); }
static void name_of(const char *p, char *o, int max) {       /* "/Music/Song.mp3" -> "Song" */
    const char *b = base(p); int k = 0;
    for (; b[k] && k < max - 1; k++) o[k] = b[k]; o[k] = 0;
    for (int j = k - 1; j > 0; j--) if (o[j] == '.') { o[j] = 0; break; }
}
static void scan_dir(const char *dir, int depth) {
    static FatEnt ents[3][600];
    if (depth > 2) return;
    int n = fat_list(dir, ents[depth], 600);
    for (int i = 0; i < n && ntr < MU_MAX; i++) {
        FatEnt *e = &ents[depth][i];
        char p[160] = ""; if (strlen_(dir) + strlen_(e->name) + 2 >= 160) continue;
        cat_(p, dir); if (dir[1]) cat_(p, "/"); cat_(p, e->name);
        if (e->dir) { scan_dir(p, depth + 1); continue; }
        if (e->name[0] == '.' || !playable(e->name)) continue;
        copy(tr[ntr++].path, p, 160);
    }
}
static int sd_ok(void) {
    if (fat_mounted()) return 1;
    SdInfo info; char e[96];
    return plat_sd_init(&info) && fat_mount(info.sectors, e, sizeof e);
}

/* ---- playlists: M3U files ---- */
static void find_lists(void) {
    npl = 0; static FatEnt e[600]; static const char *const dirs[2] = { "/Playlists", "/Music" };
    for (int d = 0; d < 2; d++) { int n = fat_list(dirs[d], e, 600); for (int i = 0; i < n && npl < NPL; i++) if (!e[i].dir && (ext(e[i].name, "M3U") || ext(e[i].name, "M3U8"))) { pl_path[npl][0] = 0; cat_(pl_path[npl], dirs[d]); cat_(pl_path[npl], "/"); cat_(pl_path[npl], e[i].name); npl++; } }
}
static char *pl_text(void) { u32 hs; return (char *)plat_heap(&hs) + (26u << 20); }      /* only while a list is read or written */
static int list_read;                                         /* 0: the playlist could not be read */
static void read_list(const char *path) {
    u32 got = 0; char *t = pl_text(); list_read = 0; if (!fat_read(path, t, MU_MAX * 170 - 1, &got)) return;
    list_read = 1; t[got] = 0; if (got >= 3 && !mem_cmp(t, "\xEF\xBB\xBF", 3)) { memmove(t, t + 3, got - 2); got -= 3; } got = text_to_font(t, got); t[got] = 0;
    char dir[100]; copy(dir, path, 100); { int k = strlen_(dir); while (k > 0 && dir[k] != '/') k--; dir[k] = 0; }
    for (char *l = t; *l && ntr < MU_MAX;) {
        char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; char *z = e; while (z > l && (u8)z[-1] <= ' ') *--z = 0;
        while (*l == ' ') l++; if (l[0] && l[1] == ':') l += 2;                       /* "D:\Music\..." */
        if (*l && *l != '#' && strlen_(l) < 150) {
            for (char *q = l; *q; q++) if (*q == '\\') *q = '/';
            char *o = tr[ntr].path; o[0] = 0;
            if (*l != '/') { if (strlen_(dir) + strlen_(l) + 2 < 160) { cat_(o, dir); cat_(o, "/"); cat_(o, l[0] == '.' && l[1] == '/' ? l + 2 : l); } } else cat_(o, l);
            if (o[0] && playable(o)) ntr++;
        }
        *e = sv; l = *e ? e + 1 : e;
    }
}
static int write_list(const char *path) {                    /* the list on show, as UTF-8 */
    char *t = pl_text(); u32 k = 0; const char *h = "#EXTM3U\r\n"; while (*h) t[k++] = *h++;
    for (int i = 0; i < ntr; i++) { for (const char *p = tr[i].path; *p && k < MU_MAX * 170 - 8; p++) k += (u32)font_utf8((u8)*p, t + k); if (k > MU_MAX * 170 - 12) return 0; t[k++] = '\r'; t[k++] = '\n'; }
    char dir[100]; copy(dir, path, 100); int d = strlen_(dir); while (d > 0 && dir[d] != '/') d--; dir[d] = 0;
    u16 fd, ft; fat_now(&fd, &ft); return fat_save(dir, path + d + 1, t, k, fd, ft);
}
static const char *source_name(int s, char *o, int max) { if (s == 0) copy(o, "All music", max); else if (s == 1) copy(o, "Podcasts", max); else name_of(pl_path[s - 2], o, max); return o; }
static void rescan(void) {
    ntr = 0; scanned = 1; msg[0] = 0; top_row = 0; sel = -1; cur = -1;
    if (!sd_ok()) { cat_(msg, "No SD card"); return; }
    find_lists(); if (source >= npl + 2) source = 0;
    if (source == 0) scan_dir("/Music", 0); else if (source == 1) scan_dir("/Podcasts", 0); else read_list(pl_path[source - 2]);
    for (int i = 0; i < ntr; i++) if (now[0] && same(tr[i].path, now)) { cur = sel = i; break; }
}

/* ---- where long files were left ---- */
#define NPOS 40
static struct { char path[160]; u32 ms; } mpos[NPOS]; static int nmpos, mpos_ok;
static void mpos_load(void) {
    if (mpos_ok || !apps_sd_soon()) return; mpos_ok = 1; static char t[NPOS * 180]; u32 got = 0; char p[40] = ""; cat_(p, apps_cfg_dir()); if (p[1]) cat_(p, "/"); cat_(p, "MUSPOS.TXT");
    if (!sd_ok() || !fat_read(p, t, sizeof t - 1, &got)) return; t[got] = 0;
    for (char *l = t; *l && nmpos < NPOS;) { char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; u32 v = 0; char *q = l; while (*q >= '0' && *q <= '9') v = v * 10 + (u32)(*q++ - '0'); if (*q == '|' && q[1]) { copy(mpos[nmpos].path, q + 1, 160); mpos[nmpos++].ms = v; } *e = sv; l = *e ? e + 1 : e; }
}
static u32 mpos_get(const char *p) { mpos_load(); for (int i = 0; i < nmpos; i++) if (same(mpos[i].path, p)) return mpos[i].ms; return 0; }
static void mpos_set(const char *p, u32 ms) {               /* 0: heard to the end */
    mpos_load(); int i = 0; while (i < nmpos && !same(mpos[i].path, p)) i++;
    if (i == nmpos && !ms) return; if (i < nmpos && mpos[i].ms == ms) return;
    if (i < nmpos) { for (; i + 1 < nmpos; i++) mpos[i] = mpos[i + 1]; nmpos--; }
    if (ms) { if (nmpos == NPOS) { for (int j = 1; j < NPOS; j++) mpos[j - 1] = mpos[j]; nmpos--; } copy(mpos[nmpos].path, p, 160); mpos[nmpos++].ms = ms; }
    static char t[NPOS * 180]; t[0] = 0; for (int j = 0; j < nmpos; j++) { char n[12]; itoa_((int)mpos[j].ms, n); cat_(t, n); cat_(t, "|"); cat_(t, mpos[j].path); cat_(t, "\n"); }
    u16 fd, ft; fat_now(&fd, &ft); if (sd_ok()) fat_save(apps_cfg_dir(), "MUSPOS.TXT", t, (u32)strlen_(t), fd, ft);
}

/* ---- reading the file ---- */
static int refill(void) {
    if (in_pos) { memmove(in, in + in_pos, in_n - in_pos); in_n -= in_pos; in_pos = 0; }
    if (foff >= data_end || in_n >= sizeof in) return 1;
    u32 want = sizeof in - in_n, got = 0, size = 0; if (foff + want > data_end) want = data_end - foff;
    if (!fat_read_at(now, foff, in + in_n, want, &got, &size)) return 0;
    if (!got) { data_end = foff; return 1; }
    foff += got; in_n += got; return 1;
}
static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
/* small pieces from anywhere in the file, through a window */
static u8 win[4096]; static u32 win_off, win_n;
static const u8 *peek(u32 off, u32 n) {                     /* n <= 512; 0 past the end */
    if (n > 512 || off + n > fsize || off + n < off) return 0;
    if (off < win_off || off + n > win_off + win_n) { u32 size; win_off = off & ~511u; win_n = 0; if (!fat_read_at(now, win_off, win, sizeof win, &win_n, &size) || off + n > win_off + win_n) { win_n = 0; return 0; } }
    return win + (off - win_off);
}
static u32 art_off, art_len; static int art_unsync;

/* ---- ID3: title, artist, album, picture ---- */
static void id3_text(u32 off, u32 n, char *o, int max) {
    char b[400]; u32 k = 0; const u8 *p = peek(off, n > 380 ? 380 : n); if (!p || n < 2) return; if (n > 380) n = 380;
    int enc = p[0]; u32 i = 1, le = 1;
    if (enc == 1 || enc == 2) {                              /* UTF-16 */
        if (enc == 2) le = 0; if (i + 1 < n && ((p[i] == 0xFF && p[i + 1] == 0xFE) || (p[i] == 0xFE && p[i + 1] == 0xFF))) { le = p[i] == 0xFF; i += 2; }
        for (; i + 1 < n && k < sizeof b - 4; i += 2) { u32 c = le ? p[i] | p[i + 1] << 8 : p[i + 1] | p[i] << 8; if (!c) break; k += (u32)font_put(c, b + k); }
    } else { for (; i < n && p[i] && k < sizeof b - 4; i++) b[k++] = (char)p[i]; b[k] = 0; if (enc == 3) k = text_to_font(b, k); else latin1_to_font(b, k); }
    b[k] = 0; while (k && b[k - 1] == ' ') b[--k] = 0; if (k) copy(o, b, max);
}
static u32 id3(void) {                                       /* reads the tag; returns where the sound starts */
    const u8 *h = peek(0, 10); if (!h || h[0] != 'I' || h[1] != 'D' || h[2] != '3') return 0;
    int v = h[3], fl = h[5]; u32 end = 10 + ((u32)(h[6] & 0x7F) << 21 | (u32)(h[7] & 0x7F) << 14 | (u32)(h[8] & 0x7F) << 7 | (h[9] & 0x7F)), p = 10;
    if (fl & 0x40) { const u8 *x = peek(10, 4); if (x) p += v == 4 ? ((u32)x[0] << 21 | (u32)x[1] << 14 | (u32)x[2] << 7 | x[3]) : be32(x) + 4; }
    u32 hl = v == 2 ? 6 : 10;
    for (int guard = 0; guard < 80 && p + hl < end; guard++) {
        const u8 *f = peek(p, hl); if (!f || !f[0]) break; char id[5] = { (char)f[0], (char)f[1], (char)f[2], v == 2 ? 0 : (char)f[3], 0 };
        u32 n = v == 2 ? (u32)f[3] << 16 | f[4] << 8 | f[5] : v == 4 ? ((u32)(f[4] & 127) << 21 | (u32)(f[5] & 127) << 14 | (u32)(f[6] & 127) << 7 | (f[7] & 127)) : be32(f + 4);
        int f2 = v == 2 ? 0 : f[9]; u32 d = p + hl; if (!n || d + n > end) break;
        if (same(id, "TIT2") || same(id, "TT2")) id3_text(d, n, t_title, sizeof t_title);
        else if (same(id, "TPE1") || same(id, "TP1")) id3_text(d, n, t_artist, sizeof t_artist);
        else if (same(id, "TALB") || same(id, "TAL")) id3_text(d, n, t_album, sizeof t_album);
        else if ((same(id, "APIC") || same(id, "PIC")) && !art_len && n > 32) {   /* encoding, type, kind, description, picture */
            const u8 *a = peek(d, n < 400 ? n : 400); u32 m = n < 400 ? n : 400, i = 1; if (a) {
                int enc = a[0]; if (v == 2) i = 4; else { while (i < m && a[i]) i++; i++; } i++;                    /* the kind */
                if (enc == 1 || enc == 2) { while (i + 1 < m && (a[i] || a[i + 1])) i += 2; i += 2; } else { while (i < m && a[i]) i++; i++; }
                if (i < m) { art_off = d + i; art_len = n - i; art_unsync = (v < 4 && (fl & 0x80)) || (v == 4 && (f2 & 2)); if (v == 4 && (f2 & 1)) { art_off += 0; } } } }
        p = d + n;
    }
    return end + (fl & 0x10 ? 10 : 0);
}

/* ---- MP4 (M4A): boxes, and the tables that say where each piece of sound is, read as needed ---- */
static struct { u32 stsz, fixed, n, stco, nchunk, off, chunk, left, i, first_i; int co64; struct { u32 first, per; } sc[256]; int nsc, sfi, chn; } m4;
static int m4_box(u32 at, u32 end, u32 *body, u32 *next, u32 *type) {
    const u8 *b = peek(at, 16); u32 sz; if (!b) { b = peek(at, 8); if (!b) return 0; sz = be32(b); *type = be32(b + 4); *body = at + 8; }
    else { sz = be32(b); *type = be32(b + 4); *body = at + 8; if (sz == 1) { if (be32(b + 8)) return 0; sz = be32(b + 12); *body = at + 16; } }
    if (!sz) sz = end - at; if (sz < 8 || at + sz > end || at + sz < at) return 0; *next = at + sz; return 1;
}
#define FCC(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))
static int m4_find(u32 at, u32 end, u32 want, u32 *b, u32 *e) { u32 body, nx, ty; for (int g = 0; g < 400 && at + 8 <= end && m4_box(at, end, &body, &nx, &ty); g++, at = nx) if (ty == want) { *b = body; *e = nx; return 1; } return 0; }
static u32 m4_size(u32 i) { if (m4.fixed) return m4.fixed; const u8 *p = peek(m4.stsz + 12 + i * 4, 4); return p ? be32(p) : 0; }
static u32 m4_chunk_off(u32 c) { const u8 *p = peek(m4.stco + 8 + c * (m4.co64 ? 8 : 4) + (m4.co64 ? 4 : 0), 4); return p ? be32(p) : 0; }
static u32 m4_per(u32 c) { u32 per = 1; for (int k = 0; k < m4.nsc && m4.sc[k].first <= c + 1; k++) per = m4.sc[k].per; return per; }
static int m4_seek(u32 want) {                               /* to sample number want */
    if (want >= m4.n) want = 0; u32 c = 0, s = 0;
    for (int k = 0; k < m4.nsc; k++) { u32 last = k + 1 < m4.nsc ? m4.sc[k + 1].first - 1 : m4.nchunk, cnt = last + 1 > m4.sc[k].first ? last + 1 - m4.sc[k].first : 0, per = m4.sc[k].per ? m4.sc[k].per : 1;
        if (want < s + cnt * per) { c = m4.sc[k].first - 1 + (want - s) / per; s += (want - s) / per * per; break; } s += cnt * per; c = last; }
    if (c >= m4.nchunk) return 0;
    u32 off = m4_chunk_off(c); for (u32 i = s; i < want; i++) off += m4_size(i);
    m4.chunk = c; m4.off = off; m4.i = want; m4.left = m4_per(c) - (want - s); in_n = 0; foff = 0; return off != 0;
}
static int m4_open(void) {
    u32 mb, me, b, e; if (!m4_find(0, fsize, FCC('m','o','o','v'), &mb, &me)) return 0;
    u32 at = mb, nx, ty, body; int ok = 0;
    for (int g = 0; g < 40 && !ok && at + 8 <= me && m4_box(at, me, &body, &nx, &ty); g++, at = nx) {      /* the first track with AAC in it */
        if (ty != FCC('t','r','a','k')) continue; u32 sb, se;
        if (!m4_find(body, nx, FCC('m','d','i','a'), &b, &e) || !m4_find(b, e, FCC('m','i','n','f'), &b, &e) || !m4_find(b, e, FCC('s','t','b','l'), &sb, &se)) continue;
        if (!m4_find(sb, se, FCC('s','t','s','d'), &b, &e)) continue; u32 db, de; if (!m4_find(b + 8, e, FCC('m','p','4','a'), &db, &de)) continue;
        const u8 *v = peek(db, 28); u32 skip = 28; if (v && v[9] == 1) skip += 16; else if (v && v[9] == 2) skip += 36;
        if (!m4_find(db + skip, de, FCC('e','s','d','s'), &b, &e)) continue;
        u32 L = e - b > 200 ? 200 : e - b; const u8 *d = peek(b, L); if (!d) continue; int got = 0;
        for (u32 k = 4; k + 3 < L && !got; k++) if (d[k] == 5) { u32 q = k + 1; while (q < L && d[q] & 0x80) q++; q++; if (q + 1 >= L) break; int aot = d[q] >> 3; m4.sfi = (d[q] & 7) << 1 | d[q + 1] >> 7; m4.chn = d[q + 1] >> 3 & 15; if ((aot == 2 || aot == 5 || aot == 29) && m4.sfi < 13 && m4.chn >= 1 && m4.chn <= 2) got = 1; }
        if (!got || !m4_find(sb, se, FCC('s','t','s','z'), &m4.stsz, &e)) continue;
        const u8 *z = peek(m4.stsz, 12); if (!z) continue; m4.fixed = be32(z + 4); m4.n = be32(z + 8);
        m4.co64 = 0; if (!m4_find(sb, se, FCC('s','t','c','o'), &m4.stco, &e)) { m4.co64 = 1; if (!m4_find(sb, se, FCC('c','o','6','4'), &m4.stco, &e)) continue; }
        z = peek(m4.stco, 8); if (!z) continue; m4.nchunk = be32(z + 4);
        if (!m4_find(sb, se, FCC('s','t','s','c'), &b, &e)) continue; z = peek(b, 8); if (!z) continue; u32 ns = be32(z + 4); m4.nsc = 0;
        for (u32 k = 0; k < ns && m4.nsc < 256; k++) { z = peek(b + 8 + k * 12, 12); if (!z) break; m4.sc[m4.nsc].first = be32(z); m4.sc[m4.nsc++].per = be32(z + 4); }
        ok = m4.n && m4.nchunk && m4.nsc;
    }
    if (!ok) return 0;
    if (m4_find(mb, me, FCC('u','d','t','a'), &b, &e) && m4_find(b, e, FCC('m','e','t','a'), &b, &e) && m4_find(b + 4, e, FCC('i','l','s','t'), &b, &e)) {   /* names and the picture */
        at = b; for (int g = 0; g < 100 && at + 8 <= e && m4_box(at, e, &body, &nx, &ty); g++, at = nx) {
            u32 db, de; if (!m4_find(body, nx, FCC('d','a','t','a'), &db, &de) || de < db + 9) continue; u32 n = de - db - 8;
            char *o = ty == FCC(0xA9,'n','a','m') ? t_title : ty == FCC(0xA9,'A','R','T') ? t_artist : ty == FCC(0xA9,'a','l','b') ? t_album : 0;
            if (o) { char s[260]; if (n > 250) n = 250; const u8 *p = peek(db + 8, n); if (p) { memcpy(s, p, n); s[text_to_font(s, n)] = 0; s[n] = 0; copy(o, s, o == t_title ? (int)sizeof t_title : 64); } }
            else if (ty == FCC('c','o','v','r')) { art_off = db + 8; art_len = n; art_unsync = 0; }
        }
    }
    static const int rates[13] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };
    hz = rates[m4.sfi]; ch = m4.chn; total_ms = (u32)((unsigned long long)m4.n * 1024000 / (u32)hz); return 1;
}
static int m4_next(void) {                                   /* the next piece, as an ADTS frame for the decoder */
    static u8 fr[7 + 8192];
    for (int tries = 0; tries < 6; tries++) {
        if (m4.i >= m4.n) return 0;
        while (!m4.left) { if (++m4.chunk >= m4.nchunk) return 0; m4.off = m4_chunk_off(m4.chunk); m4.left = m4_per(m4.chunk); if (!m4.off) return 0; }
        u32 n = m4_size(m4.i), off = m4.off; m4.i++; m4.left--; m4.off += n;
        if (!n || n > 8192 || off + n > fsize) continue;
        if (off < foff || off + n > foff + in_n) { u32 size; foff = off; in_n = 0; if (!fat_read_at(now, off, in, sizeof in, &in_n, &size) || in_n < n) return 0; }
        u32 L = n + 7; fr[0] = 0xFF; fr[1] = 0xF1; fr[2] = (u8)(1 << 6 | m4.sfi << 2 | m4.chn >> 2); fr[3] = (u8)((m4.chn & 3) << 6 | L >> 11); fr[4] = (u8)(L >> 3); fr[5] = (u8)((L & 7) << 5 | 0x1F); fr[6] = 0xFC;
        memcpy(fr + 7, in + (off - foff), n); int c = 0, h = 0, k = aac_decode(fr, L, pcm, &c, &h);
        if (k > 0) { if (c != ch) { if (c == 2) for (int i = 0; i < k; i++) pcm[i] = pcm[i * 2]; else for (int i = k - 1; i >= 0; i--) pcm[i * 2] = pcm[i * 2 + 1] = pcm[i]; } return k; }
    }
    return 0;
}

static int open_track(void) {                          /* the header: where the sound starts, its format */
    u32 got = 0; fsize = 0; win_n = 0; kbps = 0; hz = 0; total_ms = 0; art_len = 0; t_title[0] = t_artist[0] = t_album[0] = 0;
    kind = ext(now, "WAV") ? K_WAV : ext(now, "AAC") ? K_AAC : ext(now, "MP3") ? K_MP3 : K_M4A;
    if (!fat_read_at(now, 0, in, sizeof in, &got, &fsize) || got < 16) return 0;
    if (kind != K_WAV && !mem_cmp(in + 4, "ftyp", 4)) kind = K_M4A;
    data_start = 0; data_end = fsize; int r = 1;
    if (kind == K_M4A) r = m4_open();
    else if (kind == K_WAV) {
        if (rd32(in) != 0x46464952 || rd32(in + 8) != 0x45564157) return 0;
        u32 off = 12; int fmt = 0;
        while (off + 8 <= got) {
            u32 id = rd32(in + off), sz = rd32(in + off + 4); if (sz > 0x7FFFFFFFu - off && id != 0x61746164) break;      /* damaged */
            if (id == 0x20746d66) { u16 tag = rd16(in + off + 8); wav_ch = rd16(in + off + 10); hz = (int)rd32(in + off + 12); wav_align = rd16(in + off + 20); wav_bits = rd16(in + off + 22);
                if (tag == 0xFFFE && sz >= 26) tag = rd16(in + off + 32);
                if (tag != 1 || wav_ch < 1 || wav_ch > 2 || (wav_bits != 8 && wav_bits != 16) || wav_align < wav_ch * wav_bits / 8 || hz < 1000) return 0; fmt = 1; }
            else if (id == 0x61746164 && fmt) { data_start = off + 8; data_end = data_start + sz > fsize || data_start + sz < data_start ? fsize : data_start + sz; break; }
            off += 8 + ((sz + 1) & ~1u);
        }
        if (!data_start) return 0;
        ch = wav_ch; kbps = (u32)hz * (u32)wav_align * 8 / 1000;
    } else {
        data_start = id3();
        for (u32 k = 0; kind == K_MP3 && k < 4096; k++) {     /* a variable bitrate file says how many frames it has */
            const u8 *p = peek(data_start + k, 4); if (!p) break; if (p[0] != 0xFF || (p[1] & 0xE6) != 0xE2) continue;
            int v1 = (p[1] >> 3 & 3) == 3, mono = (p[3] >> 6) == 3; static const u16 r1[3] = { 44100, 48000, 32000 }; int sr = p[2] >> 2 & 3; if (sr == 3) continue; int f = r1[sr] >> (v1 ? 0 : (p[1] >> 3 & 3) == 2 ? 1 : 2);
            const u8 *x = peek(data_start + k + 4 + (v1 ? (mono ? 17 : 32) : (mono ? 9 : 17)), 12);
            if (x && (!mem_cmp(x, "Xing", 4) || !mem_cmp(x, "Info", 4)) && (x[7] & 1)) total_ms = (u32)((unsigned long long)be32(x + 8) * (v1 ? 1152 : 576) * 1000 / (u32)f);
            break;
        }
    }
    if (r && data_start >= data_end) r = 0;
    if (!t_title[0]) name_of(now, t_title, sizeof t_title);
    return r;
}
/* the album's picture: from the file, or cover.jpg / folder.jpg next to it */
static u16 art_px[172 * 172]; static ImageInfo art_i; static char art_path[160]; static int art_ok;
static void load_art(void) {
    if (same(art_path, now)) return; copy(art_path, now, 160); art_ok = 0; u32 hs, got = 0, size; u8 *h = plat_heap(&hs); if (!h) return; h += 50u << 20;
    if (art_len > 64 && art_len < (3u << 20) && fat_read_at(now, art_off, h, art_len, &got, &size) && got == art_len) { if (art_unsync) { u32 o = 0; for (u32 i = 0; i < got; i++) { h[o++] = h[i]; if (h[i] == 0xFF && i + 1 < got && !h[i + 1]) i++; } got = o; } }
    else {
        static const char *const nm[6] = { "cover.jpg", "folder.jpg", "cover.png", "folder.png", "front.jpg", "album.jpg" }; char p[176]; got = 0;
        for (int i = 0; i < 6 && !got; i++) { copy(p, now, 160); int k = strlen_(p); while (k > 0 && p[k - 1] != '/') k--; p[k] = 0; cat_(p, nm[i]); FatEnt e; if (fat_stat(p, &e) && !e.dir && e.size < (3u << 20)) fat_read(p, h, 3u << 20, &got); }
    }
    if (got > 64) art_ok = image_decode(h, got, art_px, 172, 172, &art_i) && art_i.w > 0 && art_i.h > 0;
}
static u32 length_ms(void) { return total_ms ? total_ms : kbps ? (u32)((unsigned long long)(data_end - data_start) * 8 / kbps) : 0; }
/* the next block of sound: frames per channel in pcm, or 0 at the end */
static int decode_more(void) {
    if (kind == K_M4A) return m4_next();
    for (int tries = 0; tries < 8; tries++) {
        if (in_n - in_pos < (kind == K_MP3 ? 2048u : 8192u) && foff < data_end) { if (!refill()) return 0; }
        if (in_pos >= in_n) return 0;
        if (kind == K_WAV) {
            u32 frames = (in_n - in_pos) / (u32)wav_align; if (frames > 1152) frames = 1152;
            if (!frames) return 0;
            const u8 *p = in + in_pos;
            for (u32 f = 0; f < frames; f++, p += wav_align)
                for (int c = 0; c < wav_ch; c++) pcm[f * wav_ch + c] = wav_bits == 16 ? (s16)rd16(p + c * 2) : (s16)(((int)p[c] - 128) << 8);
            in_pos += frames * (u32)wav_align;
            return (int)frames;
        }
        int used = 0, c = 0, h = 0, kb = 0, n;
        if (kind == K_AAC) {
            u32 av = in_n - in_pos, skip = 0; const u8 *q = in + in_pos; while (skip + 7 <= av && !aac_frame_length(q + skip, av - skip)) skip++;
            if (skip) { in_pos += skip; continue; } int fl = aac_frame_length(q, av); if (!fl || (u32)fl > av) return 0;
            n = aac_decode(q, (u32)fl, pcm, &c, &h); used = fl; static u32 bytes, cnt; if (!hz) bytes = cnt = 0; if (n > 0 && !kbps) { bytes += (u32)fl; if (++cnt == 16) kbps = (u32)((unsigned long long)bytes * 8 * (u32)h / (16 * 1024) / 1000); }
        } else
        n = mp3_decode_one(in + in_pos, in_n - in_pos, pcm, &c, &h, &used, &kb);
        if (!used) { if (foff >= data_end) return 0; in_pos = in_n; continue; }   /* no frame here: read on */
        in_pos += (u32)used;
        if (n > 0) {
            if (!hz) { hz = h; ch = c; }
            if (kb && !kbps) kbps = (u32)kb;
            if (c != ch) { for (int i = 0; i < n; i++) pcm[i] = c == 2 ? pcm[i * 2] : pcm[i]; if (ch == 2) for (int i = n - 1; i >= 0; i--) pcm[i * 2] = pcm[i * 2 + 1] = pcm[i]; }
            return n;
        }
    }
    return 0;
}
static void ring_put(int n) {
    eq_apply(pcm, n, ch, hz);
    for (int i = 0; i < n; i++) {
        u32 at = (aw + (u32)i) % RING;
        if (ch == 2) { ring[at] = pcm[i * 2]; ring[RING + at] = pcm[i * 2 + 1]; } else ring[at] = pcm[i];
    }
    aw += (u32)n;
}
static void stop_stream(void) { if (ring) { viz_source(0, 0, 0, 0); plat_stream_stop(); ring = 0; } }
static u32 pos_ms(void) {
    if (!playing || !hz || !ring) return base_ms;
    u32 p = plat_stream_pos(); if (p > aw) p = aw;
    return base_ms + (u32)((unsigned long long)p * 1000 / (u32)hz);
}
static int long_one(void) { return length_ms() > 10 * 60000u || !mem_cmp(now, "/Podcasts/", 10); }
static void keep_place(void) {                               /* long files: remember where */
    if (!playing || !now[0] || !long_one()) return; u32 p = pos_ms(), L = length_ms(); mpos_set(now, p < 15000 || (L && p + 20000 > L) ? 0 : p);
}
/* start playing `now` from at_ms */
static int bad(const char *why) { msg[0] = 0; cat_(msg, why); char b[44]; name_of(now, b, 40); cat_(msg, b); playing = 0; return 0; }
static int start_at(u32 at_ms) {
    stop_stream(); ended = 0; msg[0] = 0;
    if (!now[0] || !sd_ok()) return 0;
    if (!open_track()) return bad("Can't play ");
    mp3_reset(); aac_reset(); in_n = in_pos = 0;
    foff = data_start; u32 L = length_ms();
    if (kind == K_M4A) { u32 s = at_ms ? (u32)((unsigned long long)at_ms * (u32)hz / 1024000) : 0; if (!m4_seek(s)) return bad("Can't play "); if (s > 2) { } }
    else if (at_ms) {
        if (!L) { decode_more(); L = length_ms(); in_n = in_pos = 0; foff = data_start; mp3_reset(); }        /* the first frame tells the bitrate */
        if (L && at_ms < L) { u32 o = (u32)((unsigned long long)(data_end - data_start) * at_ms / L); if (kind == K_WAV) o -= o % (u32)wav_align; foff = data_start + o; } else at_ms = 0;
    }
    int n = decode_more(); if (kind != K_WAV && n > 0 && at_ms) n = decode_more();    /* after a jump, the first frame may be partial */
    if (n <= 0 || hz < 4000) return bad("Can't play ");
    void video_yield(void); video_yield();                   /* Video lets go of the sound */
    void netaudio_yield(void); netaudio_yield();             /* and Radio / Podcasts */
    load_art(); viz_line1[0] = 0; cat_(viz_line1, t_title); viz_line2[0] = 0; cat_(viz_line2, t_artist); if (t_album[0] && strlen_(viz_line2) + strlen_(t_album) < 60) { if (viz_line2[0]) cat_(viz_line2, "  -  "); cat_(viz_line2, t_album); }
    viz_art = art_ok ? art_px : 0; viz_art_w = art_i.w; viz_art_h = art_i.h;
    ring = plat_stream_start((u32)hz, ch == 2, RING, volume);
    if (!ring) { cat_(msg, "No sound"); playing = 0; return 0; }
    aw = az = 0; base_ms = at_ms; playing = 1; paused = 0;
    ring_put(n); viz_source(ring, RING, ch == 2, hz);
    return 1;
}
static void fmt(char *o, u32 ms) { u32 s = ms / 1000; char t[8]; if (s >= 3600) { itoa_((int)(s / 3600), t); cat_(o, t); cat_(o, ":"); if (s % 3600 < 600) cat_(o, "0"); s %= 3600; } itoa_((int)(s / 60), t); cat_(o, t); cat_(o, ":"); if (s % 60 < 10) cat_(o, "0"); itoa_((int)(s % 60), t); cat_(o, t); }
static int play_index(int i) {                               /* a song of the list; long ones from where they were left */
    if (i < 0 || i >= ntr) return 0;
    keep_place(); cur = sel = i; copy(now, tr[i].path, 160); u32 at = mpos_get(now);
    int ok = start_at(at); if (ok && at && base_ms) { cat_(msg, "From "); fmt(msg, base_ms); }
    return ok;
}
static void next(int dir, int user) {
    if (!ntr) { if (!user) { playing = 0; stop_stream(); base_ms = 0; } return; }
    if (repeat == 2 && !user) { start_at(0); return; }
    int i = cur;
    if (shuffle) { u8 r[2]; plat_random(r, 2); int k = ntr > 1 ? (r[0] | r[1] << 8) % (ntr - 1) + 1 : 0; i = ((i < 0 ? 0 : i) + k) % ntr; }
    else { i += dir; if (i >= ntr) { if (repeat == 0 && !user) { playing = 0; stop_stream(); base_ms = 0; return; } i = 0; } if (i < 0) i = ntr - 1; }
    play_index(i);
    for (int t = 0; !playing && t < ntr && t < 5 && !user; t++) { i = (i + 1) % ntr; play_index(i); }     /* skip ones that can't play */
}
/* every frame (from the UI): keep the sound ring filled */
static int tab;
static void music_step(void) {
    if (!playing || paused || !ring) return;
    u32 pos = plat_stream_pos();
    int guard = 0;
    while (!ended && aw < pos + LEAD && guard++ < 16) {
        int n = decode_more();
        if (n <= 0) { ended = 1; break; }
        if (aw < pos) aw = pos;                                   /* fell behind: skip ahead */
        ring_put(n);
    }
    if (az < aw) az = aw;
    while (az < aw + RING / 4) { u32 at = az % RING; ring[at] = 0; if (ch == 2) ring[RING + at] = 0; az++; }
    plat_stream_commit();
    if (ended && pos >= aw) { if (long_one()) mpos_set(now, 0); playing = 0; next(1, 0); return; }
    static u32 last, last_k, last_f; u32 s = pos_ms() / 1000, t = plat_ms(); if (s != last) { last = s; ui_dirty(); }
    if (t - last_f > 120 && same(ui_front_name(), "Media Player")) { last_f = t; ui_dirty(); }        /* its little spectrum moves */
    if (t - last_k > 60000) { last_k = t; keep_place(); }
}
void music_yield(void) { if (playing && ring) { keep_place(); base_ms = pos_ms(); stop_stream(); paused = 1; ui_dirty(); } }   /* Video wants the sound */
static void play_pause(void) {
    if (playing && !paused) { keep_place(); base_ms = pos_ms(); stop_stream(); paused = 1; }
    else if (playing && paused) start_at(base_ms);
    else if (sel >= 0) play_index(sel); else if (now[0]) start_at(0); else if (ntr) play_index(0);
}
static void stop_all(void) { keep_place(); stop_stream(); playing = 0; paused = 0; base_ms = 0; }
int music_open_file(const char *path) {                       /* Files, Podcasts: play this one */
    if (!scanned) rescan();
    int i = 0; for (; i < ntr; i++) if (same(tr[i].path, path)) break;
    keep_place(); copy(now, path, 160); cur = i < ntr ? i : -1; if (cur >= 0) { sel = cur; if (sel < top_row || sel >= top_row + 6) top_row = sel > 2 ? sel - 2 : 0; }
    ui_open(APP_MUSIC, -1); tab = 0;
    u32 at = mpos_get(now); int ok = start_at(at); if (ok && at && base_ms) { cat_(msg, "From "); fmt(msg, base_ms); }
    return ok;
}
int music_playing(void) { return playing && !paused; }

/* ---- settings: MEDIA.CFG ---- */
static int skin; static char skin_name[32];
static void cfg_save(void) {
    char t[300] = "", n[8]; cat_(t, "volume="); itoa_(volume, n); cat_(t, n); cat_(t, "\nshuffle="); cat_(t, shuffle ? "1" : "0"); cat_(t, "\nrepeat="); itoa_(repeat, n); cat_(t, n); cat_(t, "\nviz="); itoa_(viz_kind, n); cat_(t, n);
    cat_(t, "\nskin="); cat_(t, skin_name); cat_(t, "\neqon="); cat_(t, eq_on ? "1" : "0"); cat_(t, "\neq="); for (int i = 0; i < EQ_BANDS; i++) { if (i) cat_(t, ","); itoa_(eq_gain[i], n); cat_(t, n); } cat_(t, "\n");
    u16 fd, ft; fat_now(&fd, &ft); if (sd_ok()) fat_save(apps_cfg_dir(), "MEDIA.CFG", t, (u32)strlen_(t), fd, ft);
}
static int num(const char *p, const char **e) { int v = 0, neg = *p == '-'; if (neg) p++; while (*p >= '0' && *p <= '9' && v < 10000) v = v * 10 + *p++ - '0'; if (e) *e = p; return neg ? -v : v; }
void music_settings(void) {                                 /* at start-up: Radio uses the equalizer and the pictures too */
    static int done; if (done || !apps_sd_soon()) return; done = 1; char t[400]; u32 got = 0; char p[40] = ""; cat_(p, apps_cfg_dir()); if (p[1]) cat_(p, "/"); cat_(p, "MEDIA.CFG");
    if (!sd_ok() || !fat_read(p, t, sizeof t - 1, &got)) return; t[got] = 0;
    for (char *l = t; *l;) { char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; if (e > l && e[-1] == '\r') e[-1] = 0;
        if (!mem_cmp(l, "volume=", 7)) { volume = num(l + 7, 0); if (volume < 0 || volume > 100) volume = 80; } else if (!mem_cmp(l, "shuffle=", 8)) shuffle = l[8] == '1'; else if (!mem_cmp(l, "repeat=", 7)) repeat = (num(l + 7, 0) & 3) % 3;
        else if (!mem_cmp(l, "viz=", 4)) { viz_kind = num(l + 4, 0); if (viz_kind < 0 || viz_kind >= VIZ_KINDS) viz_kind = 1; } else if (!mem_cmp(l, "skin=", 5)) copy(skin_name, l + 5, 32); else if (!mem_cmp(l, "eqon=", 5)) eq_on = l[5] == '1';
        else if (!mem_cmp(l, "eq=", 3)) { const char *q = l + 3; for (int i = 0; i < EQ_BANDS && *q; i++) { int g = num(q, &q); eq_gain[i] = (s8)(g < -12 ? -12 : g > 12 ? 12 : g); while (*q && *q != ',') q++; if (*q) q++; } }
        *e = sv; l = *e ? e + 1 : e; }
}

/* ---- skins: body (top, bottom), edge, display, its text and dim text, buttons (top, bottom), their marks, the accent ---- */
typedef struct { char name[32]; u16 c[10]; } Skin;
#define NSKIN 16
static Skin sk[NSKIN] = {
    { "Halcyon", { RGB(70,76,104), RGB(34,38,60), RGB(16,18,32), RGB(14,20,34), RGB(130,236,160), RGB(80,150,110), RGB(116,124,158), RGB(64,70,98), RGB(236,240,250), RGB(246,170,70) } },
    { "Brushed steel", { RGB(214,216,222), RGB(146,150,160), RGB(84,88,98), RGB(206,220,196), RGB(28,42,30), RGB(92,110,88), RGB(246,247,250), RGB(178,182,192), RGB(40,44,54), RGB(50,110,210) } },
    { "Night drive", { RGB(30,30,34), RGB(8,8,10), RGB(90,20,24), RGB(20,4,6), RGB(255,90,70), RGB(150,50,46), RGB(62,62,70), RGB(26,26,30), RGB(255,120,96), RGB(255,60,50) } },
    { "Walnut", { RGB(150,96,54), RGB(92,54,28), RGB(52,28,14), RGB(250,226,160), RGB(70,40,10), RGB(150,110,60), RGB(236,216,176), RGB(190,160,112), RGB(70,44,22), RGB(200,60,40) } },
    { "Seaside", { RGB(120,206,222), RGB(40,134,170), RGB(14,78,108), RGB(8,50,76), RGB(190,250,255), RGB(96,176,196), RGB(250,250,240), RGB(206,226,226), RGB(16,84,112), RGB(255,190,70) } } };
static int nskin = 5;
static void skins_scan(void) {
    nskin = 5; static FatEnt e[32]; int n = sd_ok() ? fat_list("/halcyon/skins", e, 32) : 0;
    for (int i = 0; i < n && nskin < NSKIN; i++) {
        if (e[i].dir || !ext(e[i].name, "TXT")) continue; char p[100] = "/halcyon/skins/", t[600]; cat_(p, e[i].name); u32 got = 0; if (!fat_read(p, t, sizeof t - 1, &got)) continue; t[got] = 0;
        Skin *s = &sk[nskin]; name_of(p, s->name, 32); u16 m = 0; for (int k = 0; k < 10; k++) s->c[k] = sk[0].c[k];
        for (char *l = t; *l;) { char *q = l; while (*q && *q != '\n') q++; char sv = *q; *q = 0; if (q > l && q[-1] == '\r') q[-1] = 0; if (!mem_cmp(l, "name=", 5) && l[5]) copy(s->name, l + 5, 32); else if (!mem_cmp(l, "colors=", 7)) theme_colors_read(l + 7, &m, s->c); *q = sv; l = *q ? q + 1 : q; }
        if (m) nskin++;
    }
    skin = 0; for (int i = 0; i < nskin; i++) if (same(sk[i].name, skin_name)) skin = i;
}

/* ---- the window ---- */
#define MW 304
#define MH 196
#define ROWS 6
#define FACE 84
#define PY 102                                              /* the page under the tabs */
static int adding;                                          /* Songs: choosing a playlist for the chosen song */
static char newlist[40];
static const struct { const char *n; s8 g[EQ_BANDS]; } pre[7] = { { "Flat", { 0 } }, { "Rock", { 5, 3, -2, -3, 0, 3, 5, 5 } }, { "Pop", { -1, 2, 4, 4, 1, -1, -1, -1 } }, { "Bass", { 8, 6, 3, 0, 0, 0, 0, 0 } }, { "Treble", { 0, 0, 0, 0, 2, 5, 7, 8 } }, { "Voice", { -6, -3, 1, 4, 5, 3, 0, -2 } }, { "Loud", { 6, 4, 0, -1, 0, 1, 4, 6 } } };
static const char *const tabs[4] = { "Songs", "Equalizer", "Visuals", "Skins" };
static const char *const viz_say[VIZ_KINDS] = { "The desktop stays on the top screen", "The spectrum: low notes left, high ones right", "The sound's shape, with glowing trails", "A ring of sound you fly through", "Stars that speed up with the bass", "The album's picture (or a turning record)" };
static int in_(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
static const struct { int x, w; } bt[6] = { { 6, 24 }, { 32, 32 }, { 66, 24 }, { 92, 24 }, { 122, 30 }, { 154, 30 } };
static void face_btn(int cx, int cy, int i, int on) {
    const u16 *c = sk[skin].c; int x = cx + bt[i].x, y = cy + 64, w = bt[i].w, h = 16, mx = x + w / 2, my = y + 8, p = hot == i; u16 m = on ? c[9] : c[8];
    gfx_vgrad(x + 1, y + 1, w - 2, h - 2, p ? c[7] : c[6], p ? c[6] : c[7]); gfx_hline(x + 1, y, w - 2, c[2]); gfx_hline(x + 1, y + h - 1, w - 2, c[2]); gfx_vline(x, y + 1, h - 2, c[2]); gfx_vline(x + w - 1, y + 1, h - 2, c[2]);
    if (i == 0 || i == 3) for (int k = 0; k < 6; k++) { int s = i ? 1 : -1; gfx_vline(mx + s * (k - 3) - 0, my - (6 - k) + 1, 2 * (6 - k) - 1, m); if (k == 5) gfx_fill(mx + s * 4 - (i ? 0 : 1), my - 5, 2, 11, m); }
    if (i == 1 && playing && !paused) { gfx_fill(mx - 4, my - 4, 3, 9, m); gfx_fill(mx + 2, my - 4, 3, 9, m); } else if (i == 1) for (int k = 0; k < 7; k++) gfx_vline(mx - 3 + k, my - (6 - k), 2 * (6 - k) + 1, m);
    if (i == 2) gfx_fill(mx - 4, my - 4, 8, 8, m);
    if (i == 4) { gfx_line(mx - 7, my - 3, mx - 3, my - 3, m); gfx_line(mx - 3, my - 3, mx + 2, my + 3, m); gfx_line(mx + 2, my + 3, mx + 7, my + 3, m); gfx_line(mx - 7, my + 3, mx - 3, my + 3, m); gfx_line(mx - 3, my + 3, mx + 2, my - 3, m); gfx_line(mx + 2, my - 3, mx + 7, my - 3, m); }   /* shuffle */
    if (i == 5) { gfx_rect(mx - 7, my - 3, 14, 7, m); gfx_fill(mx - 1, my - 5, 2, 4, m); gfx_fill(mx - 2, my - 4, 1, 2, m); if (repeat == 2) gfx_text(mx - 2, my - 3, "1", m); }
}
static void draw_face(int cx, int cy) {
    const u16 *c = sk[skin].c; gfx_vgrad(cx, cy, MW, FACE, c[0], c[1]); if (skin == 1) for (int y = 2; y < FACE; y += 3) gfx_tint(cx, cy + y, MW, 1, C_WHITE, 4); if (skin == 3) for (int i = 0; i < 26; i++) gfx_tint(cx, cy + (i * 37) % FACE, MW, 1, i & 1 ? C_BLACK : C_WHITE, 3);
    gfx_hline(cx, cy, MW, gfx_mix(c[0], C_WHITE, 14)); gfx_hline(cx, cy + FACE - 1, MW, c[2]);
    gfx_fill(cx + 5, cy + 5, MW - 10, 46, c[2]); gfx_fill(cx + 6, cy + 6, MW - 12, 44, c[3]); gfx_tint(cx + 6, cy + 6, MW - 12, 12, C_WHITE, 2);
    int tx = cx + 12, sw = 62, tw = MW - 24 - sw;
    if (art_ok && (playing || now[0])) { int m = art_i.w > art_i.h ? art_i.w : art_i.h, w = art_i.w * 40 / m, h = art_i.h * 40 / m, x0 = cx + 8 + (40 - w) / 2, y0 = cy + 8 + (40 - h) / 2;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) gfx_pixel(x0 + x, y0 + y, art_px[(y * art_i.h / h) * art_i.w + x * art_i.w / w]); tx += 42; tw -= 42; }
    const char *t1 = now[0] ? t_title : ntr ? "Pick a song" : "No music yet"; int L1 = gfx_textw(t1), off = 0; if (L1 > tw && playing && !paused) { int span = L1 - tw + 60; off = (int)(plat_ms() / 40) % (span * 2); if (off > span) off = 2 * span - off; off -= 30; if (off < 0) off = 0; if (off > L1 - tw) off = L1 - tw; }
    gfx_clip(tx, cy + 7, tw, 42); gfx_text(tx - off, cy + 11, t1, c[4]);
    char b[140] = ""; cat_(b, t_artist); if (t_album[0]) { if (b[0]) cat_(b, " - "); cat_(b, t_album); } if (now[0]) gfx_text(tx, cy + 23, b, c[5]);
    u32 p = pos_ms(), L = now[0] ? length_ms() : 0; char tm[40] = ""; fmt(tm, p); if (L) { cat_(tm, " / "); fmt(tm, L); } if (paused) cat_(tm, "  Paused"); gfx_text(tx, cy + 38, tm, c[4]); gfx_noclip();
    u8 bd[15]; viz_bands(bd, 15); for (int i = 0; i < 15; i++) { int h = bd[i] * 34 / 255; for (int y = 0; y < 34; y += 3) gfx_fill(cx + MW - 10 - sw + i * 4, cy + 44 - y, 3, 2, y < h ? (y > 24 ? c[9] : c[4]) : gfx_mix(c[3], c[5], 5)); }
    int bw = MW - 12; gfx_fill(cx + 6, cy + 54, bw, 6, c[2]); if (L) { int f = p >= L ? bw : (int)((unsigned long long)p * (u32)bw / L); gfx_fill(cx + 7, cy + 55, f > 2 ? f - 2 : 0, 4, c[9]); int k = cx + 6 + f; if (k > cx + bw - 2) k = cx + bw - 2; gfx_fill(k, cy + 53, 6, 8, c[6]); gfx_rect(k, cy + 53, 6, 8, c[2]); }
    for (int i = 0; i < 6; i++) face_btn(cx, cy, i, (i == 4 && shuffle) || (i == 5 && repeat));
    int vx = cx + 204, vw = 92; for (int k = 0; k < 4; k++) gfx_vline(vx - 12 + k, cy + 72 - (k > 1 ? k : 1), k > 1 ? 2 * k + 1 : 3, c[8]); gfx_line(vx - 6, cy + 70, vx - 6, cy + 74, c[8]);
    for (int i = 0; i < 18; i++) { int h = 3 + i * 9 / 17; gfx_fill(vx + i * vw / 18, cy + 78 - h, 3, h, i * 100 / 18 < volume ? c[9] : c[2]); }
}
static void arrows(int sx, int y, int h) { gfx_button(sx, y, 12, h / 2, 0, 0); gfx_button(sx, y + h / 2, 12, h - h / 2, 0, 0); for (int k = 0; k < 4; k++) { gfx_hline(sx + 6 - k, y + h / 4 - 2 + k, 2 * k + 1, C_TEXT); gfx_hline(sx + 6 - k, y + h * 3 / 4 + 2 - k, 2 * k + 1, C_TEXT); } }
static void page_songs(int cx, int cy) {
    char nm[64]; int y0 = cy + PY; gfx_button(cx + 4, y0, 16, 14, hot == 20, "<"); field(cx + 22, y0, 122, 14, C_PAPER); gfx_clip(cx + 24, y0, 118, 14); gfx_textc(cx + 22, y0 + 3, 122, adding ? "Add to which list?" : source_name(source, nm, 40), C_TEXT); gfx_noclip(); gfx_button(cx + 146, y0, 16, 14, hot == 21, ">");
    gfx_button(cx + 168, y0, 66, 14, hot == 22 || adding, adding ? "Cancel" : "Add to..."); gfx_button(cx + 238, y0, 62, 14, hot == 23, source >= 2 ? "Take out" : "Rescan");
    int ly = y0 + 17, lh = ROWS * 12 + 4, lw = MW - 20; field(cx + 4, ly, lw, lh, C_PAPER); int n = adding ? npl + 1 : ntr;
    for (int r = 0; r < ROWS && top_row + r < n; r++) {
        int i = top_row + r, y = ly + 3 + r * 12, on = !adding && i == sel; u16 k = on ? C_WHITE : C_TEXT; if (on) gfx_fill(cx + 6, y - 1, lw - 4, 12, C_SEL);
        if (adding) { if (i == npl) copy(nm, "+ A new playlist...", 60); else name_of(pl_path[i], nm, 60); } else name_of(tr[i].path, nm, 62);
        gfx_clip(cx + 6, y - 1, lw - 6, 12); if (!adding && i == cur && playing) for (int q = 0; q < 4; q++) gfx_vline(cx + 9 + q, y + 1 + q, 7 - 2 * q, on ? C_WHITE : RGB(40,150,70)); gfx_text(cx + 16, y + 1, nm, k); gfx_noclip();
    }
    if (!n) { gfx_text(cx + 10, ly + 8, source < 2 ? "Put MP3, M4A, AAC or WAV files in /Music on" : "This playlist is empty. Choose All music, tap a", C_SHADOW); gfx_text(cx + 10, ly + 20, source < 2 ? "the SD card (folders are fine), then Rescan." : "song, then Add to...", C_SHADOW); }
    arrows(cx + MW - 14, ly, lh);
}
static void page_eq(int cx, int cy) {
    int y0 = cy + PY; gfx_button(cx + 4, y0, 70, 13, eq_on, eq_on ? "On" : "Off");
    for (int i = 0; i < 7; i++) gfx_button(cx + 4 + (i & 1) * 36, y0 + 17 + (i >> 1) * 15, i == 6 ? 70 : 34, 13, hot == 30 + i, i == 4 ? "Treb" : pre[i].n);
    static const char *const hz_[EQ_BANDS] = { "60", "150", "400", "1k", "2.4k", "5k", "9k", "14k" };
    for (int i = 0; i < EQ_BANDS; i++) { int x = cx + 84 + i * 27, y = y0 + 1, g = eq_gain[i]; gfx_fill(x + 11, y, 4, 73, C_SHADOW); gfx_hline(x + 5, y + 36, 16, C_SHADOW); int ky = y + 36 - g * 3; if (eq_on) gfx_fill(x + 11, g > 0 ? ky : y + 36, 4, g > 0 ? g * 3 : -g * 3, C_SEL); gfx_button(x + 4, ky - 4, 18, 9, hot == 40 + i, 0); gfx_hline(x + 7, ky, 12, C_TEXT); gfx_textc(x, y + 80, 27, hz_[i], C_TEXT); }
}
static void page_viz(int cx, int cy) {
    int y0 = cy + PY; for (int i = 0; i < VIZ_KINDS; i++) gfx_button(cx + 6 + i % 3 * 98, y0 + 2 + i / 3 * 24, 94, 20, viz_kind == i, viz_names[i]);
    gfx_text(cx + 8, y0 + 56, viz_say[viz_kind], C_TEXT); gfx_text(cx + 8, y0 + 70, "Shown on the top screen while something plays,", C_SHADOW); gfx_text(cx + 8, y0 + 80, "in Radio and Podcasts too.", C_SHADOW);
}
static void page_skins(int cx, int cy) {
    int y0 = cy + PY, lh = 5 * 15 + 4; static int have; if (!have) { have = 1; } field(cx + 4, y0, 160, lh, C_PAPER); int t = skin > 4 ? skin - 4 : 0;
    for (int r = 0; r < 5 && t + r < nskin; r++) { int i = t + r, y = y0 + 2 + r * 15; if (i == skin) gfx_fill(cx + 6, y, 156, 15, C_SEL); for (int k = 0; k < 4; k++) { static const u8 w[4] = { 0, 3, 6, 9 }; gfx_fill(cx + 9 + k * 7, y + 4, 7, 7, sk[i].c[w[k]]); } gfx_rect(cx + 9, y + 4, 28, 7, C_TEXT); gfx_clip(cx + 40, y, 120, 15); gfx_text(cx + 42, y + 4, sk[i].name, i == skin ? C_WHITE : C_TEXT); gfx_noclip(); }
    static const char *const l[6] = { "Your own skins:", "text files in", "/halcyon/skins", "with a colors=", "line. See Help >", "Media Player." }; for (int i = 0; i < 6; i++) gfx_text(cx + 174, y0 + 4 + i * 11, l[i], C_SHADOW);
    gfx_text(cx + 6, y0 + lh + 4, "Tap one to use it", C_SHADOW);
}
static void mu_draw(int cx, int cy) {
    if (!scanned) rescan();
    gfx_fill(cx, cy + FACE, MW, MH - FACE, C_FACE); gfx_clip(cx, cy, MW, FACE); draw_face(cx, cy); gfx_noclip();
    for (int i = 0; i < 4; i++) gfx_button(cx + 4 + i * 48 + (i > 1 ? 12 : 0), cy + FACE + 2, i == 1 ? 58 : 46, 13, tab == i, 0), gfx_textc(cx + 4 + i * 48 + (i > 1 ? 12 : 0), cy + FACE + 5, i == 1 ? 58 : 46, tabs[i], C_TEXT);
    char n[72] = ""; if (msg[0]) cat_(n, msg); else if (tab == 0) { itoa_(ntr, n); cat_(n, ntr == 1 ? " song" : " songs"); }
    gfx_clip(cx + 210, cy + FACE + 2, MW - 212, 14); gfx_text(cx + 212, cy + FACE + 5, n, C_SHADOW); gfx_noclip();
    if (tab == 0) page_songs(cx, cy); else if (tab == 1) page_eq(cx, cy); else if (tab == 2) page_viz(cx, cy); else page_skins(cx, cy);
}
static void add_to(int li) {                                /* the chosen song into a playlist */
    if (sel < 0 || sel >= ntr) return; static char song[160]; copy(song, tr[sel].path, 160); int keep_src = source, keep_sel = sel, keep_top = top_row;
    source = li + 2; list_read = 0; rescan(); int ok = list_read && ntr < MU_MAX; if (ok) { copy(tr[ntr++].path, song, 160); ok = write_list(pl_path[li]); }      /* (never over a list that could not be read) */ char ln[24]; name_of(pl_path[li], ln, 20);
    source = keep_src; rescan(); sel = keep_sel < ntr ? keep_sel : -1; top_row = keep_top; msg[0] = 0; cat_(msg, ok ? "Added to " : "Not saved: "); cat_(msg, ok ? ln : fat_write_error()); sound_play(ok ? SND_DING : SND_ERROR);
}
static void new_list(int ok) {
    if (!ok || !newlist[0]) return; FatEnt e; u16 fd, ft; fat_now(&fd, &ft); if (!fat_stat("/Playlists", &e)) fat_mkdir("/", "Playlists", fd, ft);
    char nm[48]; int k = 0; for (const char *p = newlist; *p && k < 40; p++) nm[k++] = *p == '/' || *p == '\\' || *p == ':' || *p == '*' || *p == '?' || *p == '"' || *p == '<' || *p == '>' || *p == '|' ? '-' : *p; nm[k] = 0; cat_(nm, ".m3u");
    char p[100] = "/Playlists/"; cat_(p, nm); if (!fat_stat(p, &e) && !fat_save("/Playlists", nm, "#EXTM3U\r\n", 9, fd, ft)) { msg[0] = 0; cat_(msg, "Not saved"); sound_play(SND_ERROR); return; }
    find_lists(); for (int i = 0; i < npl; i++) if (same(pl_path[i], p)) { add_to(i); break; } ui_dirty();
}
static int drag_what;                                       /* 1 volume, 2.. an equalizer slider */
static void set_vol(int x) { volume = (x - 204) * 100 / 92; volume = volume < 0 ? 0 : volume > 100 ? 100 : volume; plat_stream_volume(volume); }
static void set_eq(int i, int y) { int g = (PY + 37 - y); g = (g + (g > 0 ? 1 : -1)) / 3; eq_gain[i] = (s8)(g > 12 ? 12 : g < -12 ? -12 : g); eq_on = 1; }
static void mu_press(int x, int y, int btn, int dbl) {
    (void)btn; drag_what = 0;
    if (y >= 51 && y < 63 && x >= 6 && x < MW - 6 && now[0] && length_ms()) { u32 L = length_ms(); start_at((u32)((unsigned long long)(x - 6) * L / (u32)(MW - 12))); return; }   /* jump */
    if (y >= 63 && y < 82) {
        if (x >= 198) { drag_what = 1; set_vol(x); return; }
        for (int i = 0; i < 6; i++) if (x >= bt[i].x && x < bt[i].x + bt[i].w) {
            hot = i;
            if (i == 0) { if (pos_ms() > 3000 && playing) start_at(0); else next(-1, 1); } else if (i == 1) play_pause(); else if (i == 2) stop_all(); else if (i == 3) next(1, 1);
            else { if (i == 4) shuffle = !shuffle; else repeat = (repeat + 1) % 3; msg[0] = 0; cat_(msg, i == 4 ? shuffle ? "Shuffle on" : "Shuffle off" : repeat == 0 ? "Repeat off" : repeat == 1 ? "Repeat all" : "Repeat one"); cfg_save(); }
        }
        return;
    }
    if (y >= FACE && y < FACE + 16) { for (int i = 0; i < 4; i++) if (x >= 4 + i * 48 + (i > 1 ? 12 : 0) && x < 4 + (i + 1) * 48 + (i > 0 ? 12 : 0)) { tab = i; adding = 0; msg[0] = 0; if (i == 3) skins_scan(); sound_play(SND_CLICK); } return; }
    y -= PY;
    if (tab == 0) {
        int ly = 17, lh = ROWS * 12 + 4, n = adding ? npl + 1 : ntr;
        if (y >= 0 && y < 15) {
            if (in_(x, y, 4, 0, 16, 15) || in_(x, y, 146, 0, 16, 15)) { hot = x < 100 ? 20 : 21; adding = 0; int m = npl + 2; source = (source + (x < 100 ? m - 1 : 1)) % m; rescan(); }
            else if (in_(x, y, 168, 0, 66, 15)) { hot = 22; if (adding) adding = 0; else if (sel < 0) { msg[0] = 0; cat_(msg, "Tap a song first"); } else { adding = 1; top_row = 0; } }
            else if (in_(x, y, 238, 0, 62, 15)) { hot = 23; adding = 0;
                if (source < 2) rescan(); else if (sel >= 0 && sel < ntr) { for (int i = sel; i + 1 < ntr; i++) tr[i] = tr[i + 1]; ntr--; int s = sel, t = top_row; if (!write_list(pl_path[source - 2])) sound_play(SND_ERROR); rescan(); sel = s < ntr ? s : ntr - 1; top_row = t; } }
            return;
        }
        if (x >= MW - 14 && y >= ly && y < ly + lh) { if (y < ly + lh / 2) top_row -= ROWS - 1; else if (top_row + ROWS < n) top_row += ROWS - 1; if (top_row < 0) top_row = 0; return; }
        if (y >= ly + 3 && y < ly + 3 + ROWS * 12 && x < MW - 16) {
            int i = top_row + (y - ly - 3) / 12; if (i >= n) return;
            if (adding) { adding = 0; top_row = 0; if (i == npl) { newlist[0] = 0; ui_keyboard("Name the playlist", newlist, 36, 0, new_list); } else add_to(i); return; }
            if (i == sel || dbl) play_index(i); else sel = i;      /* tap: pick, tap again: play */
        }
    } else if (tab == 1) {
        if (in_(x, y, 4, 0, 70, 14)) { eq_on = !eq_on; cfg_save(); sound_play(SND_CLICK); return; }
        for (int i = 0; i < 7; i++) if (in_(x, y, 4 + (i & 1) * 36, 17 + (i >> 1) * 15, i == 6 ? 70 : 34, 13)) { hot = 30 + i; for (int k = 0; k < EQ_BANDS; k++) eq_gain[k] = pre[i].g[k]; eq_on = 1; cfg_save(); return; }
        if (x >= 84 && x < 84 + EQ_BANDS * 27 && y >= -2 && y < 80) { int i = (x - 84) / 27; hot = 40 + i; drag_what = 2 + i; set_eq(i, y + PY); }
    } else if (tab == 2) { for (int i = 0; i < VIZ_KINDS; i++) if (in_(x, y, 6 + i % 3 * 98, 2 + i / 3 * 24, 94, 20)) { viz_kind = i; cfg_save(); sound_play(SND_CLICK); } }
    else if (x < 164 && y >= 2 && y < 2 + 75) { int i = (skin > 4 ? skin - 4 : 0) + (y - 2) / 15; if (i < nskin) { skin = i; copy(skin_name, sk[i].name, 32); cfg_save(); sound_play(SND_CLICK); } }
}
static void mu_drag(int x, int y) { if (drag_what == 1) set_vol(x); else if (drag_what > 1) set_eq(drag_what - 2, y); if (drag_what) ui_dirty(); }
static void mu_release(void) { hot = -1; if (drag_what) { drag_what = 0; cfg_save(); } }
static void mu_scroll(int dx, int dy) { (void)dx; static int acc; int n = adding ? npl + 1 : ntr; acc += dy; while (acc >= 12) { acc -= 12; if (top_row + ROWS < n) top_row++; } while (acc <= -12) { acc += 12; if (top_row > 0) top_row--; } ui_dirty(); }
static void mu_open(int arg) { (void)arg; ui_music = music_step; music_settings(); skins_scan(); if (!scanned) rescan(); }
static void mu_close(void) { stop_all(); ui_music = 0; }
const App app_music = { "Media Player", icon_music, MW, MH, mu_open, mu_draw, mu_press, mu_drag, mu_release, 0, 0, mu_close, mu_scroll };
