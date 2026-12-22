/* The equalizer (8 bands, a peaking filter each) and the visualizations on the top screen.
 * On the 3DS this file is built for the ARM11's VFP floating-point unit (see the Makefile).
 * The pictures are drawn from the sound that is being heard at that moment: the samples around
 * the play position in the sound ring. All original. */
#include "platform.h"
#include "ui.h"
#include "dsp.h"

/* ---- a little maths ---- */
#define PI 3.14159265f
static float sn[1024]; static int sn_ok;                       /* one turn */
static void sn_init(void) {
    if (sn_ok) return; sn_ok = 1;
    for (int i = 0; i < 1024; i++) { float x = (float)(i < 512 ? i : i - 1024) * (2 * PI / 1024), y = x * x; if (x > PI / 2) { x = PI - x; y = x * x; } else if (x < -PI / 2) { x = -PI - x; y = x * x; }
        sn[i] = x * (1 - y / 6 * (1 - y / 20 * (1 - y / 42 * (1 - y / 72)))); }
}
static float fsin(float turns) { float t = turns - (float)(int)turns; if (t < 0) t += 1; float p = t * 1024; int i = (int)p; float f = p - (float)i; float a = sn[i & 1023], b = sn[(i + 1) & 1023]; return a + (b - a) * f; }
static float fcos(float turns) { return fsin(turns + 0.25f); }
static float fsq(float x) { if (x <= 0) return 0; float r = x > 1 ? x : 1; for (int i = 0; i < 24; i++) { float q = 0.5f * (r + x / r); if (q >= r && i) break; r = q; } return r; }
static float db40(int db) { float x = (float)db * 0.05756463f, s = 1, t = 1; for (int i = 1; i < 9; i++) { t *= x / (float)i; s += t; } return s; }   /* 10^(db/40) */

/* ---- equalizer ---- */
s8 eq_gain[EQ_BANDS]; u8 eq_on;
static const u16 eq_hz[EQ_BANDS] = { 60, 150, 400, 1000, 2400, 5000, 9000, 14000 };
static struct { float b0, b1, b2, a1, a2, z1[2], z2[2]; int use; } bq[EQ_BANDS];
static s8 eq_have[EQ_BANDS]; static int eq_rate; static float eq_pre;
static void eq_design(int hz) {
    sn_init(); int most = 0;
    for (int i = 0; i < EQ_BANDS; i++) {
        int g = eq_gain[i]; eq_have[i] = eq_gain[i]; if (g > most) most = g;
        bq[i].use = g && eq_hz[i] * 9 < hz * 4; if (!bq[i].use) { bq[i].z1[0] = bq[i].z1[1] = bq[i].z2[0] = bq[i].z2[1] = 0; continue; }
        float A = db40(g), w = (float)eq_hz[i] / (float)hz, c = fcos(w), al = fsin(w) / 2.0f, d = 1 / (1 + al / A);
        bq[i].b0 = (1 + al * A) * d; bq[i].b1 = -2 * c * d; bq[i].b2 = (1 - al * A) * d; bq[i].a1 = -2 * c * d; bq[i].a2 = (1 - al / A) * d;
    }
    float p = db40(-most); eq_pre = p * fsq(p); eq_rate = hz;           /* lowered by three quarters of the biggest boost: loud music doesn't break up */
}
void eq_apply(s16 *pcm, int n, int ch, int hz) {
    if (!eq_on || n <= 0 || hz < 8000) return;
    int same = eq_rate == hz, any = 0; for (int i = 0; i < EQ_BANDS; i++) { same &= eq_have[i] == eq_gain[i]; any |= eq_gain[i]; }
    if (!any) return; if (!same) eq_design(hz);
    static float x[1152 * 2]; if (n > 1152 * 2) n = 1152 * 2;
    for (int c = 0; c < ch; c++) {
        for (int i = 0; i < n; i++) x[i] = (float)pcm[i * ch + c] * eq_pre;
        for (int b = 0; b < EQ_BANDS; b++) {
            if (!bq[b].use) continue;
            float b0 = bq[b].b0, b1 = bq[b].b1, b2 = bq[b].b2, a1 = bq[b].a1, a2 = bq[b].a2, z1 = bq[b].z1[c], z2 = bq[b].z2[c];
            for (int i = 0; i < n; i++) { float v = x[i], y = b0 * v + z1; z1 = b1 * v - a1 * y + z2; z2 = b2 * v - a2 * y; x[i] = y; }
            bq[b].z1[c] = z1; bq[b].z2[c] = z2;
        }
        for (int i = 0; i < n; i++) { int v = (int)x[i]; pcm[i * ch + c] = (s16)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
    }
}

/* ---- the sound being heard ---- */
static const s16 *src; static u32 src_n; static int src_st, src_hz;
void viz_source(const s16 *ring, u32 frames, int stereo, int hz) { src = ring; src_n = frames; src_st = stereo; src_hz = hz; }
static s16 wav[512]; static float re[512], im[512]; static float band[32], peak[32]; static float level, bass; static u32 wav_ms;
static void listen(void) {                                    /* 512 samples, their spectrum in 32 bands */
    u32 now = plat_ms(); if (now == wav_ms) return; wav_ms = now; sn_init();
    if (!src || !src_n) { for (int i = 0; i < 32; i++) band[i] *= 0.8f; bass *= 0.8f; level *= 0.8f; memset(wav, 0, sizeof wav); return; }
    u32 pos = plat_stream_pos(); u32 a = pos >= 256 ? pos - 256 : 0;
    for (u32 i = 0; i < 512; i++) { u32 k = (a + i) % src_n; int v = src[k]; if (src_st) v = (v + src[src_n + k]) / 2; wav[i] = (s16)v; }
    float sum = 0;
    for (int i = 0; i < 512; i++) { int r = 0; for (int b = 0; b < 9; b++) r |= (i >> b & 1) << (8 - b); float v = (float)wav[i] * (0.5f - 0.5f * sn[(i * 2 + 256) & 1023]); re[r] = v; im[r] = 0; sum += (float)(wav[i] < 0 ? -wav[i] : wav[i]); }
    for (int L = 2; L <= 512; L <<= 1) { int h = L / 2, st = 1024 / L;
        for (int k = 0; k < h; k++) { float wr = sn[(k * st + 256) & 1023], wi = -sn[(k * st) & 1023];
            for (int i = k; i < 512; i += L) { int j = i + h; float tr = re[j] * wr - im[j] * wi, ti = re[j] * wi + im[j] * wr; re[j] = re[i] - tr; im[j] = im[i] - ti; re[i] += tr; im[i] += ti; } } }
    float lo = 0; int bin = 1; float edge = 1;
    for (int b = 0; b < 32; b++) {                             /* bands grow wider upwards */
        edge *= 1.175f; int e = b < 6 ? b + 2 : (int)(edge * 1.4f) + 4; if (e <= bin) e = bin + 1; if (e > 256) e = 256;
        float m = 0; for (int i = bin; i < e; i++) { float p = re[i] * re[i] + im[i] * im[i]; if (p > m) m = p; } bin = e < 255 ? e : 255;
        float a_ = fsq(m) * (0.7f + (float)b * 0.10f) / 65536.0f; float v = 0;       /* 0..about 60: roughly logarithmic from here */
        for (float t = 0.12f; t < 64 && a_ > t; t *= 1.5f) v += (a_ >= t * 1.5f ? 1 : (a_ / t - 1) * 2) / 15.5f;
        if (v > 1) v = 1;
        band[b] = v > band[b] ? band[b] + (v - band[b]) * 0.7f : band[b] - (band[b] - v) * 0.18f - 0.004f; if (band[b] < 0) band[b] = 0;
        if (b < 5) lo += v / 5;
    }
    bass += (lo - bass) * 0.5f; level += (sum / (512.0f * 9000) - level) * 0.3f; if (level > 1) level = 1;
}
void viz_bands(u8 *out, int n) { listen(); for (int i = 0; i < n; i++) { float v = 0; int a = i * 32 / n, b = (i + 1) * 32 / n; for (int k = a; k < b; k++) if (band[k] > v) v = band[k]; out[i] = (u8)(v * 255); } }

/* ---- the pictures ---- */
const char *const viz_names[VIZ_KINDS] = { "Off", "Bars", "Waves", "Tunnel", "Stars", "Cover" };
int viz_kind = 1; char viz_line1[80], viz_line2[80]; const u16 *viz_art; int viz_art_w, viz_art_h;
#define FW 200
#define FH 120
static u8 fb8[2][FW * FH]; static u16 map[FW * FH]; static int cur8, map_kind = -1; static u16 pal[256]; static u32 frame_no;
static void make_pal(float t) {                                /* black, two drifting colours, white */
    float h1 = t * 0.013f, h2 = h1 + 0.28f;
    for (int i = 0; i < 256; i++) {
        float k = (float)i / 255, a = k < 0.6f ? k / 0.6f : 1, w = k > 0.75f ? (k - 0.75f) * 3.2f : 0, m = k;
        float c[3]; for (int j = 0; j < 3; j++) { float p = 0.5f + 0.5f * fcos(h1 + (float)j / 3), q = 0.5f + 0.5f * fcos(h2 + (float)j / 3); float v = (p * (1 - m) + q * m) * a; v += (1 - v) * (w > 1 ? 1 : w); c[j] = v > 1 ? 1 : v; }
        pal[i] = RGB((int)(c[0] * 255), (int)(c[1] * 255), (int)(c[2] * 255));
    }
}
static void make_map(int kind) {                               /* where each point comes from in the last picture */
    map_kind = kind;
    for (int y = 0; y < FH; y++) for (int x = 0; x < FW; x++) {
        float dx = (float)(x - FW / 2), dy = (float)(y - FH / 2), r2 = dx * dx + dy * dy, z, a;
        switch (kind) {
        case 0: z = 0.965f; a = 0.004f; break;
        case 1: z = 0.94f + r2 * 0.0000035f; a = -0.008f; break;
        case 2: z = 0.975f - 0.03f * fsin(r2 * 0.00035f); a = 0.006f; break;
        case 3: z = 1.022f; a = 0.007f; break;                 /* inwards */
        default: z = 0.955f; a = 0.012f * fsin(r2 * 0.00012f); break;
        }
        float c = fcos(a), s = fsin(a), sx = (dx * c - dy * s) * z + FW / 2 + 0.5f, sy = (dx * s + dy * c) * z + FH / 2 + 0.5f;
        int ix = (int)sx, iy = (int)sy; if (ix < 1) ix = 1; if (iy < 1) iy = 1; if (ix > FW - 2) ix = FW - 2; if (iy > FH - 2) iy = FH - 2;
        map[y * FW + x] = (u16)(iy * FW + ix);
    }
}
static void dot(u8 *b, int x, int y, int v) { if (x < 1 || y < 1 || x >= FW - 1 || y >= FH - 1) return; u8 *p = b + y * FW + x; if (*p < v) *p = (u8)v; }
static void line8(u8 *b, int x0, int y0, int x1, int y1, int v) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y1 - y0 : y0 - y1, n = dx > dy ? dx : dy; if (n > 200) n = 200; if (!n) { dot(b, x0, y0, v); return; }
    int fx = x0 << 8, fy = y0 << 8, ax = ((x1 - x0) << 8) / n, ay = ((y1 - y0) << 8) / n; for (int i = 0; i <= n; i++, fx += ax, fy += ay) dot(b, fx >> 8, fy >> 8, v);
}
static void show8(const u8 *b) {                               /* doubled onto the top screen */
    for (int y = 0; y < FH; y++) { u32 *d = (u32 *)(gfx_fb + y * 2 * VW), *d2 = d + VW / 2; const u8 *s = b + y * FW; for (int x = 0; x < FW; x++) { u32 c = pal[s[x]]; c |= c << 16; d[x] = c; d2[x] = c; } }
}
static void caption(void) {
    if (viz_line1[0]) { gfx_text(9, 219, viz_line1, C_BLACK); gfx_text(8, 218, viz_line1, RGB(240, 240, 248)); }
    if (viz_line2[0]) { gfx_text(9, 230, viz_line2, C_BLACK); gfx_text(8, 229, viz_line2, RGB(170, 176, 196)); }
}
static void bars(int x0, int base, int w, int hmax, int bw, int n) {
    for (int i = 0; i < n; i++) {
        float v = band[i * 32 / n]; int h = (int)(v * (float)hmax) / 4 * 4, x = x0 + i * w / n;
        for (int y = 0; y < h; y += 4) { int k = y * 32 / hmax; u16 c = k < 16 ? gfx_mix(RGB(30,190,110), RGB(240,220,70), k * 2) : gfx_mix(RGB(240,220,70), RGB(240,70,60), (k - 16) * 2); gfx_fill(x, base - y - 3, bw, 3, c); }
        for (int y = 0; y < h / 3; y += 4) gfx_tint(x, base + 3 + y, bw, 3, gfx_mix(RGB(30,190,110), RGB(240,220,70), y * 96 / hmax), 9 - y * 24 / hmax);     /* on the floor */
        if (v > peak[i]) peak[i] = v; else peak[i] -= 0.012f; if (peak[i] < 0) peak[i] = 0;
        gfx_fill(x, base - (int)(peak[i] * (float)hmax) - 5, bw, 2, RGB(210,226,255));
    }
}
static void v_bars(void) { gfx_vgrad(0, 0, VW, 176, RGB(6,8,20), RGB(22,28,58)); gfx_vgrad(0, 176, VW, 64, RGB(16,20,40), RGB(4,5,12)); bars(12, 174, 380, 156, 9, 32); }
static void v_feedback(int tunnel) {
    u8 *o = fb8[cur8], *n = fb8[cur8 ^= 1]; static u32 change; static int kind;
    if (tunnel && ((s32)(plat_ms() - change) > 0 || map_kind < 0)) { change = plat_ms() + 11000; kind = (kind + 1) % 5; make_map(kind); }
    if (tunnel) for (int i = 0; i < FW * FH; i++) { const u8 *p = o + map[i]; int v = (p[0] * 2 + p[1] + p[FW]) >> 2; n[i] = (u8)(v - (v >> 5) - (v > 0)); }
    else { memset(n, 0, FW); memset(n + FW * (FH - 1), 0, FW); for (int i = FW; i < FW * (FH - 1); i++) { int v = (o[i - 1] + o[i + 1] + o[i - FW] + o[i + FW]) >> 2; n[i] = (u8)(v - (v >> 4) - (v > 1)); } }
    float t = (float)frame_no / 60;
    if (tunnel) {                                              /* the sound bent into a ring */
        int px = 0, py = 0; for (int i = 0; i <= 128; i++) { float r = 24 + bass * 16 + (float)wav[(i & 127) * 4] * (1.0f / 1300) * (i < 116 ? 1 : (float)(128 - i) / 12); float a = (float)i / 128 + t * 0.05f; int x = FW / 2 + (int)(fcos(a) * r), y = FH / 2 + (int)(fsin(a) * r); if (i) line8(n, px, py, x, y, 255); px = x; py = y; }
    } else for (int k = 0; k < 3; k++) {
        int px = 0, py = 0; for (int x = 0; x < FW; x += 2) { float y = (float)(FH / 2) + fsin((float)x / 260 + t * (0.11f + 0.05f * (float)k) + (float)k * 0.3f) * (10 + (float)k * 7) + (float)wav[(x * 2 + k * 37) & 511] * (1.0f / 620); int iy = (int)y; if (x) line8(n, px, py, x, iy, 255 - k * 60); px = x; py = iy; }
    }
    if (!(frame_no & 7) || !pal[200]) make_pal(t); show8(n);
}
static struct { s16 x, y; float z; } st[220];
static void v_stars(void) {
    gfx_vgrad(0, 0, VW, 240, RGB(4,4,14), RGB(20,10,40));
    int g = 8 + (int)(bass * 46); for (int r = g; r > 0; r -= 4) gfx_disc(200, 114, r, gfx_mix(RGB(16,8,34), RGB(255,214,150), (g - r) * 30 / g));
    float sp = 0.006f + bass * 0.05f + level * 0.01f;
    for (int i = 0; i < 220; i++) {
        if (st[i].z <= 0.05f || !st[i].z) { u8 r[4]; static u32 seed = 7; seed = seed * 1103515245u + 12345u; r[0] = (u8)(seed >> 16); r[1] = (u8)(seed >> 24); seed = seed * 1103515245u + 12345u; r[2] = (u8)(seed >> 16); st[i].x = (s16)((r[0] - 128) * 2); st[i].y = (s16)((r[1] - 128) * 5 / 4); st[i].z = 0.35f + (float)r[2] / 260; }
        float z0 = st[i].z; st[i].z -= sp; float z = st[i].z; if (z < 0.05f) continue;
        int x = 200 + (int)((float)st[i].x / z * 0.5f), y = 114 + (int)((float)st[i].y / z * 0.5f), x2 = 200 + (int)((float)st[i].x / (z0 + sp) * 0.5f), y2 = 114 + (int)((float)st[i].y / (z0 + sp) * 0.5f);
        if (x < 0 || x >= VW || y < 0 || y >= 240) { st[i].z = 0; continue; }
        int k = (int)((1 - z) * 32); if (k < 4) k = 4; if (k > 32) k = 32; u16 c = gfx_mix(RGB(20,20,50), i % 5 == 0 ? RGB(255,190,140) : i % 5 == 1 ? RGB(150,200,255) : C_WHITE, k);
        gfx_line(x2, y2, x, y, c); if (z < 0.35f) gfx_fill(x, y, 2, 2, c);
    }
}
static void v_cover(void) {
    int s = 172, x0 = 114, y0 = 14; gfx_vgrad(0, 0, VW, 240, RGB(30,32,44), RGB(8,8,14));
    if (viz_art) {
        int m = viz_art_w > viz_art_h ? viz_art_w : viz_art_h, w = viz_art_w * s / m, h = viz_art_h * s / m; x0 += (s - w) / 2; y0 += (s - h) / 2;
        gfx_fill(x0 + 4, y0 + 5, w, h, C_BLACK);
        for (int y = 0; y < h; y++) { const u16 *r = viz_art + (y * viz_art_h / h) * viz_art_w; u16 *d = gfx_fb + (y0 + y) * VW + x0; for (int x = 0; x < w; x++) d[x] = r[x * viz_art_w / w]; }
    } else {                                                    /* no picture in the file: a record, turning */
        float t = (float)frame_no / 100; gfx_disc(200, 100, 84, RGB(16,16,20)); for (int r = 80; r > 34; r -= 5) { gfx_disc(200, 100, r, RGB(30,30,36)); gfx_disc(200, 100, r - 1, RGB(18,18,22)); }
        gfx_disc(200, 100, 30, RGB(214,120,50)); gfx_disc(200, 100, 27, RGB(246,196,96)); gfx_disc(200, 100, 3, RGB(16,16,20));
        for (int k = 0; k < 2; k++) for (int d = -3; d <= 3; d++) { float a = t + (float)k / 2 + (float)d * 0.006f; gfx_line(200 + (int)(fcos(a) * 36), 100 + (int)(fsin(a) * 36), 200 + (int)(fcos(a) * 80), 100 + (int)(fsin(a) * 80), RGB(58,58,68)); }
    }
    bars(10, 188, 96, 80, 9, 8); for (int i = 0; i < 8; i++) { int h = (int)(band[31 - i * 2] * 80) / 4 * 4; for (int y = 0; y < h; y += 4) gfx_fill(298 + i * 12, 185 - y, 9, 3, gfx_mix(RGB(60,120,220), RGB(190,120,240), y * 32 / 80)); }
}
static void viz_top(void) {
    gfx_clip(0, 0, VW, 240); listen(); frame_no++;
    switch (viz_kind) { case 1: v_bars(); break; case 2: v_feedback(0); break; case 3: v_feedback(1); break; case 4: v_stars(); break; default: v_cover(); break; }
    caption(); gfx_noclip();
}
void viz_test_draw(void) { viz_top(); }
void viz_step(void) {                                         /* takes the top screen while there's sound; gives it back after */
    static u32 last; u32 now = plat_ms(); int want = src && viz_kind > 0 && viz_kind < VIZ_KINDS;
    if (!want) { if (ui_top_draw == viz_top) { ui_top_draw = 0; if (ui_top_plain == viz_top) ui_top_plain = 0; ui_dirty(); } return; }
    if (ui_top_draw && ui_top_draw != viz_top) return;         /* Video or Pictures has it */
    if (!ui_top_draw) { ui_top_draw = viz_top; ui_top_plain = viz_top; ui_dirty(); return; }
    if (now - last >= 32) { last = now; ui_dirty_top(); }
}
