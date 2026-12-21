/* Music: plays MP3 and WAV files from /Music on the SD card (and anything opened from Files),
 * streamed from the card a piece at a time, so a long album plays in little memory. It keeps
 * playing while you use other programs (minimised or behind them); closing it stops it. */
#include "platform.h"
#include "ui.h"
#include "fat.h"
#include "mp3.h"
#include "sound.h"
#include "music.h"

#define MU_MAX 200
#define RING 65536u                                   /* sound ring, frames */
#define LEAD 22050u                                   /* keep about half a second ahead */
typedef struct { char path[160]; } Track;
static Track tr[MU_MAX]; static int ntr, cur = -1, sel = -1, top_row;
static int playing, paused, shuffle, repeat;          /* repeat: 0 off, 1 all, 2 one */
static int volume = 80, hot = -1, scanned;
static char msg[64];
/* the stream */
static u8 in[32768]; static u32 in_n, in_pos;         /* file bytes waiting to be decoded */
static u32 foff, fsize, data_start, data_end;         /* where in the file */
static int is_wav, wav_ch, wav_bits, wav_align, hz, ch;
static u32 kbps;                                      /* MP3: bitrate, for the length and for jumping */
static s16 *ring; static u32 aw, az, played0, base_ms;
static s16 pcm[1152 * 2 * 2];
static int ended;

static const char *base(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/') b = p + 1; return b; }
static int ext(const char *n, const char *e) {        /* e in capitals, e.g. "MP3" */
    const char *d = 0; for (const char *p = n; *p; p++) if (*p == '.') d = p;
    if (!d) return 0; d++;
    for (; *d && *e; d++, e++) { char c = *d; if (c >= 'a' && c <= 'z') c -= 32; if (c != *e) return 0; }
    return !*d && !*e;
}
static void title_of(int i, char *o, int max) {       /* "Song.mp3" -> "Song" */
    const char *b = base(tr[i].path); int k = 0;
    for (; b[k] && k < max - 1; k++) o[k] = b[k]; o[k] = 0;
    for (int j = k - 1; j > 0; j--) if (o[j] == '.') { o[j] = 0; break; }
}
static void scan_dir(const char *dir, int depth) {
    static FatEnt ents[3][96];
    if (depth > 2) return;
    int n = fat_list(dir, ents[depth], 96);
    for (int i = 0; i < n && ntr < MU_MAX; i++) {
        FatEnt *e = &ents[depth][i];
        char p[160] = ""; if (strlen_(dir) + strlen_(e->name) + 2 >= 160) continue;
        cat_(p, dir); if (dir[1]) cat_(p, "/"); cat_(p, e->name);
        if (e->dir) { scan_dir(p, depth + 1); continue; }
        if (!ext(e->name, "MP3") && !ext(e->name, "WAV")) continue;
        int k = 0; for (; p[k]; k++) tr[ntr].path[k] = p[k]; tr[ntr].path[k] = 0; ntr++;
    }
}
static int sd_ok(void) {
    if (fat_mounted()) return 1;
    SdInfo info; char e[96];
    return plat_sd_init(&info) && fat_mount(info.sectors, e, sizeof e);
}
static void rescan(void) {
    char keep[160] = ""; if (cur >= 0) cat_(keep, tr[cur].path);
    ntr = 0; scanned = 1; msg[0] = 0;
    if (!sd_ok()) { cat_(msg, "No SD card"); return; }
    scan_dir("/Music", 0);
    cur = -1; if (keep[0]) for (int i = 0; i < ntr; i++) if (!mem_cmp(tr[i].path, keep, strlen_(keep) + 1)) cur = i;
    if (keep[0] && cur < 0 && ntr < MU_MAX) { int k = 0; for (; keep[k]; k++) tr[ntr].path[k] = keep[k]; tr[ntr].path[k] = 0; cur = ntr++; }
}

/* ---- reading the file ---- */
static int refill(void) {
    if (in_pos) { memmove(in, in + in_pos, in_n - in_pos); in_n -= in_pos; in_pos = 0; }
    if (foff >= data_end || in_n >= sizeof in) return 1;
    u32 want = sizeof in - in_n, got = 0, size = 0; if (foff + want > data_end) want = data_end - foff;
    if (!fat_read_at(tr[cur].path, foff, in + in_n, want, &got, &size)) return 0;
    foff += got; in_n += got; return 1;
}
static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static int open_track(void) {                          /* the header: where the sound starts, its format */
    u32 got = 0; fsize = 0; is_wav = ext(tr[cur].path, "WAV"); kbps = 0; hz = 0;
    if (!fat_read_at(tr[cur].path, 0, in, sizeof in, &got, &fsize) || got < 16) return 0;
    data_start = 0; data_end = fsize;
    if (is_wav) {
        if (rd32(in) != 0x46464952 || rd32(in + 8) != 0x45564157) return 0;
        u32 off = 12; int fmt = 0;
        while (off + 8 <= got) {
            u32 id = rd32(in + off), sz = rd32(in + off + 4);
            if (id == 0x20746d66) { u16 tag = rd16(in + off + 8); wav_ch = rd16(in + off + 10); hz = (int)rd32(in + off + 12); wav_align = rd16(in + off + 20); wav_bits = rd16(in + off + 22);
                if (tag == 0xFFFE && sz >= 26) tag = rd16(in + off + 32);
                if (tag != 1 || wav_ch < 1 || wav_ch > 2 || (wav_bits != 8 && wav_bits != 16) || wav_align < 1) return 0; fmt = 1; }
            else if (id == 0x61746164 && fmt) { data_start = off + 8; data_end = data_start + sz > fsize ? fsize : data_start + sz; break; }
            off += 8 + ((sz + 1) & ~1u);
        }
        if (!data_start) return 0;
        ch = wav_ch; kbps = (u32)hz * (u32)wav_align * 8 / 1000;
    } else if (got >= 10 && in[0] == 'I' && in[1] == 'D' && in[2] == '3') {   /* skip the ID3 tag (titles, cover pictures) */
        data_start = 10 + ((u32)(in[6] & 0x7F) << 21 | (u32)(in[7] & 0x7F) << 14 | (u32)(in[8] & 0x7F) << 7 | (in[9] & 0x7F));
        if (in[5] & 0x10) data_start += 10;
    }
    if (data_start >= data_end) return 0;
    return 1;
}
static u32 length_ms(void) { return kbps ? (u32)((unsigned long long)(data_end - data_start) * 8 / kbps) : 0; }
/* the next block of sound: frames per channel in pcm, or 0 at the end */
static int decode_more(void) {
    for (int tries = 0; tries < 8; tries++) {
        if (in_n - in_pos < (is_wav ? 4096u : 2048u) && foff < data_end) { if (!refill()) return 0; }
        if (in_pos >= in_n) return 0;
        if (is_wav) {
            u32 frames = (in_n - in_pos) / (u32)wav_align; if (frames > 1152) frames = 1152;
            if (!frames) return 0;
            const u8 *p = in + in_pos;
            for (u32 f = 0; f < frames; f++, p += wav_align)
                for (int c = 0; c < wav_ch; c++) pcm[f * wav_ch + c] = wav_bits == 16 ? (s16)rd16(p + c * 2) : (s16)(((int)p[c] - 128) << 8);
            in_pos += frames * (u32)wav_align;
            return (int)frames;
        }
        int used = 0, c = 0, h = 0, kb = 0;
        int n = mp3_decode_one(in + in_pos, in_n - in_pos, pcm, &c, &h, &used, &kb);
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
    for (int i = 0; i < n; i++) {
        u32 at = (aw + (u32)i) % RING;
        if (ch == 2) { ring[at] = pcm[i * 2]; ring[RING + at] = pcm[i * 2 + 1]; } else ring[at] = pcm[i];
    }
    aw += (u32)n;
}
static void stop_stream(void) { if (ring) { plat_stream_stop(); ring = 0; } }
static u32 pos_ms(void) {
    if (!playing || !hz) return base_ms;
    u32 p = ring ? plat_stream_pos() : played0; if (p > aw) p = aw;
    return base_ms + (u32)((unsigned long long)p * 1000 / (u32)hz);
}
/* start playing track cur from at_ms */
static int start_at(u32 at_ms) {
    stop_stream(); ended = 0; msg[0] = 0;
    if (cur < 0 || cur >= ntr || !sd_ok()) return 0;
    if (!open_track()) { cat_(msg, "Can't play "); cat_(msg, base(tr[cur].path)); playing = 0; return 0; }
    mp3_reset(); in_n = in_pos = 0;
    foff = data_start;
    if (at_ms && kbps) {                                     /* jump: by the bitrate (exact for WAV and constant-rate MP3) */
        u32 o = (u32)((unsigned long long)at_ms * kbps / 8);
        if (is_wav) o -= o % (u32)wav_align;
        if (o < data_end - data_start) foff = data_start + o; else at_ms = 0;
    }
    int n = decode_more(); if (!is_wav && n > 0 && at_ms) n = decode_more();    /* after a jump, the first frame may be partial */
    if (n <= 0 || hz < 4000) { cat_(msg, "Can't play "); cat_(msg, base(tr[cur].path)); playing = 0; return 0; }
    void video_yield(void); video_yield();                   /* Video lets go of the sound */
    void netaudio_yield(void); netaudio_yield();             /* and Radio / Podcasts */
    ring = plat_stream_start((u32)hz, ch == 2, RING, volume);
    if (!ring) { cat_(msg, "No sound"); playing = 0; return 0; }
    aw = az = 0; base_ms = at_ms; playing = 1; paused = 0;
    ring_put(n);
    return 1;
}
static void next(int dir, int user) {
    if (!ntr) return;
    if (repeat == 2 && !user) { start_at(0); return; }
    if (shuffle) { u8 r[2]; plat_random(r, 2); int k = ntr > 1 ? (r[0] | r[1] << 8) % (ntr - 1) + 1 : 0; cur = (cur + k) % ntr; }
    else { cur += dir; if (cur >= ntr) { if (repeat == 0 && !user) { cur = 0; playing = 0; stop_stream(); base_ms = 0; return; } cur = 0; } if (cur < 0) cur = ntr - 1; }
    sel = cur; start_at(0);
}
/* every frame (from the UI): keep the sound ring filled */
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
    if (ended && pos >= aw) next(1, 0);
    static u32 last; u32 s = pos_ms() / 1000; if (s != last) { last = s; ui_dirty(); }
}
void music_yield(void) { if (playing && ring) { base_ms = pos_ms(); stop_stream(); paused = 1; ui_dirty(); } }   /* Video wants the sound */
static void play_pause(void) {
    if (!ntr) return;
    if (cur < 0) { cur = sel >= 0 ? sel : 0; start_at(0); return; }
    if (playing && !paused) { base_ms = pos_ms(); stop_stream(); paused = 1; }
    else if (playing && paused) start_at(base_ms);
    else start_at(0);
}
static void stop_all(void) { stop_stream(); playing = 0; paused = 0; base_ms = 0; }
int music_open_file(const char *path) {                       /* Files: play this one */
    if (!scanned) rescan();
    int i = 0; for (; i < ntr; i++) if (!mem_cmp(tr[i].path, path, strlen_(path) + 1)) break;
    if (i == ntr) { if (ntr >= MU_MAX) return 0; int k = 0; for (; path[k] && k < 159; k++) tr[ntr].path[k] = path[k]; tr[ntr].path[k] = 0; ntr++; }
    cur = sel = i;
    ui_open(APP_MUSIC, -1);
    return start_at(0);
}
int music_playing(void) { return playing && !paused; }

/* ---- the window ---- */
#define MW 260
#define MH 176
#define ROWS 7
static void fmt(char *o, u32 ms) { u32 s = ms / 1000; char t[8]; itoa_((int)(s / 60), t); cat_(o, t); cat_(o, ":"); if (s % 60 < 10) cat_(o, "0"); itoa_((int)(s % 60), t); cat_(o, t); }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
static void mu_draw(int cx, int cy) {
    if (!scanned) rescan();
    gfx_fill(cx, cy, MW, MH, C_FACE);
    /* now playing */
    field(cx + 2, cy + 2, MW - 4, 40, RGB(20, 24, 40));
    char t[64] = "";
    if (cur >= 0) title_of(cur, t, 40); else cat_(t, ntr ? "Pick a song" : "No music yet");
    gfx_clip(cx + 6, cy + 4, MW - 12, 12); gfx_text(cx + 8, cy + 6, t, RGB(130, 230, 150)); gfx_noclip(); gfx_clip(cx, cy, MW, MH);
    u32 p = pos_ms(), L = cur >= 0 && playing ? length_ms() : 0;
    char tm[24] = ""; fmt(tm, p); if (L) { cat_(tm, " / "); fmt(tm, L); }
    gfx_text(cx + 8, cy + 18, tm, RGB(130, 230, 150));
    gfx_text(cx + MW - 10 - gfx_textw(paused ? "Paused" : playing ? "Playing" : "Stopped"), cy + 18, paused ? "Paused" : playing ? "Playing" : "Stopped", RGB(90, 160, 110));
    int bx = cx + 8, bw = MW - 20;                             /* the progress bar: tap to jump */
    gfx_fill(bx, cy + 30, bw, 6, RGB(50, 60, 80));
    if (L) { u32 f = p >= L ? (u32)bw : (u32)((unsigned long long)p * (u32)bw / L); gfx_fill(bx, cy + 30, (int)f, 6, RGB(90, 200, 120)); }
    /* buttons */
    static const char *const lab[8] = { "|<", 0, ">|", "Stop", "Shuf", 0, "-", "+" };
    static const int bxs[8] = { 2, 28, 70, 96, 130, 164, 214, 236 }, bws[8] = { 24, 40, 24, 32, 32, 48, 20, 20 };
    for (int i = 0; i < 8; i++) {
        const char *l = lab[i];
        if (i == 1) l = playing && !paused ? "Pause" : "Play";
        if (i == 5) l = repeat == 0 ? "Rep off" : repeat == 1 ? "Rep all" : "Rep one";
        gfx_button(cx + bxs[i], cy + 46, bws[i], 15, hot == i || (i == 4 && shuffle) || (i == 5 && repeat), l);
    }
    { char v[16] = "Vol "; char n[6]; itoa_(volume, n); cat_(v, n); cat_(v, "%"); gfx_text(cx + 196 - gfx_textw(v) + 16, cy + 65, v, C_SHADOW); }
    /* the list */
    int ly = cy + 76, lh = ROWS * 12 + 4, lw = MW - 18;
    field(cx + 2, ly, lw, lh, C_PAPER);
    for (int r = 0; r < ROWS && top_row + r < ntr; r++) {
        int i = top_row + r, y = ly + 3 + r * 12; u16 c = i == sel ? C_WHITE : C_TEXT;
        if (i == sel) gfx_fill(cx + 4, y - 1, lw - 4, 12, C_SEL);
        char nm[64]; title_of(i, nm, 60);
        gfx_clip(cx + 4, y - 1, lw - 6, 12);
        gfx_text(cx + 6, y + 1, i == cur && playing ? ">" : " ", i == sel ? C_WHITE : RGB(40, 140, 60));
        gfx_text(cx + 14, y + 1, nm, c);
        gfx_noclip(); gfx_clip(cx, cy, MW, MH);
    }
    if (!ntr) { gfx_text(cx + 8, ly + 6, "Put MP3 or WAV files in /Music on the", C_SHADOW); gfx_text(cx + 8, ly + 18, "SD card (folders are fine), then Rescan.", C_SHADOW); gfx_text(cx + 8, ly + 30, "Or open one from Files.", C_SHADOW); }
    int sx = cx + MW - 14;
    gfx_button(sx, ly, 12, lh / 2, 0, 0); gfx_button(sx, ly + lh / 2, 12, lh - lh / 2, 0, 0);
    for (int k = 0; k < 4; k++) { gfx_hline(sx + 6 - k, ly + lh / 4 - 2 + k, 2 * k + 1, C_TEXT); gfx_hline(sx + 6 - k, ly + lh * 3 / 4 + 2 - k, 2 * k + 1, C_TEXT); }
    gfx_button(cx + 2, cy + MH - 14, 50, 13, hot == 9, "Rescan");
    { char n[48]; itoa_(ntr, n); cat_(n, ntr == 1 ? " song" : " songs"); if (msg[0]) { n[0] = 0; cat_(n, msg); }
      gfx_clip(cx + 56, cy + MH - 14, MW - 58, 13); gfx_text(cx + 58, cy + MH - 11, n, msg[0] ? RGB(170, 40, 30) : C_SHADOW); gfx_noclip(); }
}
static void mu_press(int x, int y, int btn, int dbl) {
    (void)btn;
    if (y >= 28 && y < 40 && x >= 8 && x < MW - 12 && playing && length_ms()) {        /* jump */
        u32 L = length_ms(); start_at((u32)((unsigned long long)(x - 8) * L / (u32)(MW - 20))); return;
    }
    static const int bxs[8] = { 2, 28, 70, 96, 130, 164, 214, 236 }, bws[8] = { 24, 40, 24, 32, 32, 48, 20, 20 };
    if (y >= 46 && y < 61) for (int i = 0; i < 8; i++) if (x >= bxs[i] && x < bxs[i] + bws[i]) {
        hot = i; sound_play(SND_CLICK);
        if (i == 0) { if (pos_ms() > 3000 && playing) start_at(0); else next(-1, 1); }
        else if (i == 1) play_pause();
        else if (i == 2) next(1, 1);
        else if (i == 3) stop_all();
        else if (i == 4) shuffle = !shuffle;
        else if (i == 5) repeat = (repeat + 1) % 3;
        else if (i == 6) { volume = volume > 10 ? volume - 10 : 0; plat_stream_volume(volume); }
        else { volume = volume < 100 ? volume + 10 : 100; plat_stream_volume(volume); }
        return;
    }
    int ly = 76, lh = ROWS * 12 + 4;
    if (x >= MW - 14 && y >= ly && y < ly + lh) { if (y < ly + lh / 2) top_row -= ROWS - 1; else if (top_row + ROWS < ntr) top_row += ROWS - 1; if (top_row < 0) top_row = 0; return; }
    if (y >= ly + 3 && y < ly + 3 + ROWS * 12 && x < MW - 16) {
        int i = top_row + (y - ly - 3) / 12; if (i >= ntr) return;
        if (i == sel || dbl) { cur = i; start_at(0); } else sel = i;      /* tap: pick, tap again: play */
        return;
    }
    if (y >= MH - 14 && x < 52) { hot = 9; rescan(); }
}
static void mu_release(void) { hot = -1; }
static void mu_scroll(int dx, int dy) { (void)dx; static int acc; acc += dy; while (acc >= 12) { acc -= 12; if (top_row + ROWS < ntr) top_row++; } while (acc <= -12) { acc += 12; if (top_row > 0) top_row--; } ui_dirty(); }
static void mu_open(int arg) { (void)arg; ui_music = music_step; if (!scanned) rescan(); }
static void mu_close(void) { stop_all(); ui_music = 0; }
const App app_music = { "Music", icon_music, MW, MH, mu_open, mu_draw, mu_press, 0, mu_release, 0, 0, mu_close, mu_scroll };
