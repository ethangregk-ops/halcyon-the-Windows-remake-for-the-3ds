#include "gfx.h"
u16 g_face = RGB(216,203,176), g_light = RGB(246,238,220), g_shadow = RGB(134,118,92), g_dark = RGB(54,44,32),
    g_paper = RGB(255,252,244), g_text = RGB(30,24,18), g_sel = RGB(196,92,36);

u16 *gfx_fb;
static Rect clip = {0, 0, VW, VH};

void gfx_clip(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; } if (y < 0) { h += y; y = 0; }
    if (x + w > VW) w = VW - x; if (y + h > VH) h = VH - y;
    if (w < 0) w = 0; if (h < 0) h = 0;
    clip.x0 = x; clip.y0 = y; clip.x1 = x + w; clip.y1 = y + h;
}
void gfx_noclip(void) { clip.x0 = 0; clip.y0 = 0; clip.x1 = VW; clip.y1 = VH; }

void gfx_pixel(int x, int y, u16 c) {
    if (x >= clip.x0 && x < clip.x1 && y >= clip.y0 && y < clip.y1) gfx_fb[y * VW + x] = c;
}

void gfx_fill(int x, int y, int w, int h, u16 c) {
    int x1 = x + w, y1 = y + h;
    if (x < clip.x0) x = clip.x0; if (y < clip.y0) y = clip.y0;
    if (x1 > clip.x1) x1 = clip.x1; if (y1 > clip.y1) y1 = clip.y1;
    if (x >= x1 || y >= y1) return;
    u32 cc = c | ((u32)c << 16);
    for (int j = y; j < y1; j++) {
        u16 *p = gfx_fb + j * VW + x; int n = x1 - x;
        if (((__UINTPTR_TYPE__)p & 2) && n) { *p++ = c; n--; }
        u32 *q = (u32 *)p;
        while (n >= 2) { *q++ = cc; n -= 2; }
        if (n) *(u16 *)q = c;
    }
}
void gfx_hline(int x, int y, int w, u16 c) { gfx_fill(x, y, w, 1, c); }
void gfx_vline(int x, int y, int h, u16 c) { gfx_fill(x, y, 1, h, c); }
void gfx_rect(int x, int y, int w, int h, u16 c) {
    gfx_hline(x, y, w, c); gfx_hline(x, y + h - 1, w, c);
    gfx_vline(x, y, h, c); gfx_vline(x + w - 1, y, h, c);
}
void gfx_line(int x0, int y0, int x1, int y1, u16 c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int e = dx + dy;
    for (;;) {
        gfx_pixel(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}
static u16 mix(u16 a, u16 b, int t, int n) {
    int ra = a >> 11, ga = (a >> 5) & 63, ba = a & 31;
    int rb = b >> 11, gb = (b >> 5) & 63, bb = b & 31;
    return (u16)(((ra + (rb - ra) * t / n) << 11) | ((ga + (gb - ga) * t / n) << 5) | (ba + (bb - ba) * t / n));
}
void gfx_vgrad(int x, int y, int w, int h, u16 a, u16 b) {
    for (int j = 0; j < h; j++) gfx_hline(x, y + j, w, mix(a, b, j, h > 1 ? h - 1 : 1));
}
void gfx_hgrad(int x, int y, int w, int h, u16 a, u16 b) {
    for (int i = 0; i < w; i++) gfx_vline(x + i, y, h, mix(a, b, i, w > 1 ? w - 1 : 1));
}
/* ---- the themes' effects: blending, blur, rounded buttons ---- */
int g_style;                                                   /* 0 classic, 1 silver, 2 glass (System > Themes) */
static u16 mk(u16 a, u16 b, int k) { return mix(a, b, k, 32); }
u16 gfx_mix(u16 a, u16 b, int k) { return mix(a, b, k, 32); }  /* k = 0 (a) .. 32 (b) */
void gfx_tint(int x, int y, int w, int h, u16 c, int k) {       /* k/32 of colour c over what's there */
    int x1 = x + w, y1 = y + h;
    if (x < clip.x0) x = clip.x0; if (y < clip.y0) y = clip.y0; if (x1 > clip.x1) x1 = clip.x1; if (y1 > clip.y1) y1 = clip.y1;
    u32 cs = ((c | (u32)c << 16) & 0x07E0F81F) * (u32)k; u32 m = 32 - (u32)k;
    for (; y < y1; y++) { u16 *p = gfx_fb + y * VW; for (int i = x; i < x1; i++) { u32 v = (p[i] | (u32)p[i] << 16) & 0x07E0F81F; v = ((v * m + cs) >> 5) & 0x07E0F81F; p[i] = (u16)(v | v >> 16); } }
}
void gfx_blur(int x, int y, int w, int h, int r) {              /* a box blur across, then down: frosted glass */
    int x1 = x + w, y1 = y + h; static u16 ln[VH];
    if (x < clip.x0) x = clip.x0; if (y < clip.y0) y = clip.y0; if (x1 > clip.x1) x1 = clip.x1; if (y1 > clip.y1) y1 = clip.y1;
    w = x1 - x; h = y1 - y; if (w < 2 || h < 2) return;
    for (int pass = 0; pass < 2; pass++) {
        int n = pass ? h : w, m = pass ? w : h, st = pass ? VW : 1, q = 65536 / (2 * r + 1);
        for (int j = 0; j < m; j++) {
            u16 *p = gfx_fb + (pass ? y * VW + x + j : (y + j) * VW + x); int R = 0, G = 0, B = 0;
            for (int i = 0; i < n; i++) ln[i] = p[i * st];
            for (int i = -r; i <= r; i++) { u16 c = ln[i < 0 ? 0 : i >= n ? n - 1 : i]; R += c >> 11; G += c >> 5 & 63; B += c & 31; }
            for (int i = 0; i < n; i++) {
                p[i * st] = (u16)((R * q >> 16) << 11 | (G * q >> 16) << 5 | (B * q >> 16));
                u16 a = ln[i - r < 0 ? 0 : i - r], b = ln[i + r + 1 >= n ? n - 1 : i + r + 1];
                R += (b >> 11) - (a >> 11); G += (b >> 5 & 63) - (a >> 5 & 63); B += (b & 31) - (a & 31);
            }
        }
    }
}
void gfx_bevel(int x, int y, int w, int h, int sunken) {
    if (g_style) {                                             /* flat, thin lines */
        gfx_rect(x, y, w, h, sunken ? mk(C_SHADOW, C_FACE, 8) : C_SHADOW);
        if (!sunken) { gfx_hline(x + 1, y + 1, w - 2, C_LIGHT); gfx_vline(x + 1, y + 1, h - 2, C_LIGHT); }
        return;
    }
    u16 tl = sunken ? C_SHADOW : C_LIGHT, br = sunken ? C_LIGHT : C_DARK;
    gfx_hline(x, y, w, tl); gfx_vline(x, y, h, tl);
    gfx_hline(x, y + h - 1, w, br); gfx_vline(x + w - 1, y, h, br);
    if (!sunken) { gfx_hline(x + 1, y + h - 2, w - 2, C_SHADOW); gfx_vline(x + w - 2, y + 1, h - 2, C_SHADOW); }
    else { gfx_hline(x + 1, y + 1, w - 2, C_DARK); gfx_vline(x + 1, y + 1, h - 2, C_DARK); }
}
void gfx_button(int x, int y, int w, int h, int pressed, const char *label) {
    if (g_style) {                                             /* rounded and glossy */
        int half = h / 2; u16 f = C_FACE, hi = mk(f, C_WHITE, g_text > 0xC000 ? 5 : 26), edge = mk(C_SHADOW, C_DARK, 8);
        u16 a = hi, b = mk(f, C_WHITE, 6), c = mk(f, C_SHADOW, g_style == 1 ? 3 : 7), d = g_style == 1 ? mk(f, C_WHITE, 14) : mk(f, C_SHADOW, 4);
        if (pressed) { a = mk(a, g_sel, 12); b = mk(b, g_sel, 14); c = mk(c, g_sel, 20); d = mk(d, g_sel, 12); edge = mk(g_sel, C_DARK, 12); }
        gfx_vgrad(x + 1, y + 1, w - 2, half, a, b); gfx_vgrad(x + 1, y + 1 + half, w - 2, h - 2 - half, c, d);
        gfx_hline(x + 2, y, w - 4, edge); gfx_hline(x + 2, y + h - 1, w - 4, edge); gfx_vline(x, y + 2, h - 4, edge); gfx_vline(x + w - 1, y + 2, h - 4, edge);
        gfx_pixel(x + 1, y + 1, edge); gfx_pixel(x + w - 2, y + 1, edge); gfx_pixel(x + 1, y + h - 2, edge); gfx_pixel(x + w - 2, y + h - 2, edge);
        if (label) gfx_textc(x, y + (h - 8) / 2, w, label, C_TEXT);
        return;
    }
    gfx_fill(x, y, w, h, C_FACE);
    gfx_bevel(x, y, w, h, pressed);
    if (label) gfx_textc(x + pressed, y + (h - 8) / 2 + pressed, w, label, C_TEXT);
}
static int glyph(int x, int y, char ch, u16 c, int s) {
    u8 k = (u8)ch; if (k < 32) k = '?';
    const u8 *g = k < 128 ? font5x8[k - 32] : font_ext[k - 128]; int n = k < 128 ? 8 : 10;
    if (k >= 128) y -= 2 * s;                                 /* room for the accents */
    for (int r = 0; r < n; r++)
        for (int b = 0; b < 5; b++)
            if (g[r] & (0x10 >> b)) {
                if (s == 1) gfx_pixel(x + b, y + r, c);
                else gfx_fill(x + b * s, y + r * s, s, s, c);
            }
    return 6 * s;
}
const u8 *gfx_glyph(u8 k, int *rows, int *up) { if (k < 32) k = '?'; *rows = k < 128 ? 8 : 10; *up = k < 128 ? 0 : 2; return k < 128 ? font5x8[k - 32] : font_ext[k - 128]; }      /* for Books' larger letters */
int gfx_text(int x, int y, const char *s, u16 c) {
    int x0 = x;
    if (c == g_shadow && g_text > 0xC000) c = mix(g_light, g_text, 14, 32);      /* dim text on dark windows */
    for (; *s; s++) { if (*s == '\n') { y += 10; x = x0; continue; } x += glyph(x, y, *s, c, 1); }
    return x;
}
int gfx_text2x(int x, int y, const char *s, u16 c) { for (; *s; s++) x += glyph(x, y, *s, c, 2); return x; }
int gfx_textw(const char *s) { return strlen_(s) * 6 - 1; }
void gfx_textc(int x, int y, int w, const char *s, u16 c) { gfx_text(x + (w - gfx_textw(s)) / 2, y, s, c); }

/* 16x16 icons: chars map to palette entries */
static u16 icon_col(char ch) {
    switch (ch) {
    case 'k': return C_BLACK;   case 'w': return C_WHITE;  case 'f': return C_FACE;
    case 's': return C_SHADOW;  case 'd': return C_DARK;   case 'l': return C_LIGHT;
    case 'r': return RGB(200, 50, 40);   case 'o': return RGB(236, 140, 40);
    case 'y': return RGB(246, 210, 70);  case 'g': return RGB(70, 160, 80);
    case 'b': return RGB(60, 110, 200);  case 'c': return RGB(110, 200, 220);
    case 'p': return RGB(150, 80, 170);  case 'n': return RGB(130, 90, 50);
    case 'e': return RGB(160, 160, 160);
    case 't': return RGB(0, 128, 128);   case 'h': return RGB(222, 214, 190);
    case 'u': return RGB(176, 140, 20);  case 'v': return RGB(20, 30, 120);
    }
    return 0;
}
u16 gfx_icon_colour(char ch) { return icon_col(ch); }
void gfx_icon(int x, int y, const char *const *art) {
    for (int j = 0; j < 16; j++)
        for (int i = 0; i < 16 && art[j][i]; i++)
            if (art[j][i] != '.') gfx_pixel(x + i, y + j, icon_col(art[j][i]));
}
/* 16x16 art at 32x32 with its edges smoothed (Scale2x), a soft shadow and a shine: the themes' desktop icons */
void gfx_icon_smooth(int x, int y, const char *const *art) {
    #define AT(i, j) ((i) < 0 || (j) < 0 || (i) > 15 || (j) > 15 ? '.' : art[j][i])
    for (int sh = 1; sh >= 0; sh--) for (int j = 0; j < 16; j++) for (int i = 0; i < 16; i++) {
        char E = AT(i, j), B = AT(i, j - 1), D = AT(i - 1, j), F = AT(i + 1, j), H = AT(i, j + 1), o[4] = { E, E, E, E };
        if (B != H && D != F) { if (D == B) o[0] = D; if (B == F) o[1] = F; if (D == H) o[2] = D; if (H == F) o[3] = F; }
        for (int q = 0; q < 4; q++) if (o[q] != '.') {
            int px = x + 2 * i + (q & 1), py = y + 2 * j + (q >> 1);
            if (sh) { gfx_tint(px + 1, py + 2, 1, 1, C_BLACK, 10); continue; }
            u16 c = icon_col(o[q]); int yy = 2 * j + (q >> 1); gfx_pixel(px, py, yy < 16 ? mix(c, C_WHITE, 9 - yy / 2, 32) : mix(c, C_BLACK, (yy - 16) / 4, 32));
        }
    }
    #undef AT
}
void gfx_disc(int cx, int cy, int r, u16 c) {
    for (int dy = -r; dy <= r; dy++) {
        int dx = 0; while ((dx + 1) * (dx + 1) + dy * dy <= r * r) dx++;
        gfx_hline(cx - dx, cy + dy, 2 * dx + 1, c);
    }
}

/* word-at-a-time when both sides are aligned (video frames and sound buffers are copied a lot) */
#define NO_PATTERNS __attribute__((optimize("no-tree-loop-distribute-patterns")))
NO_PATTERNS void *memset(void *d, int v, __SIZE_TYPE__ n) {
    u8 *p = d;
    if (n >= 16 && !((unsigned long)p & 3)) {
        u32 w = (u8)v * 0x01010101u, *q = (u32 *)p;
        while (n >= 16) { q[0] = w; q[1] = w; q[2] = w; q[3] = w; q += 4; n -= 16; }
        p = (u8 *)q;
    }
    while (n--) *p++ = (u8)v;
    return d;
}
NO_PATTERNS void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) {
    u8 *p = d; const u8 *q = s;
    if (n >= 16 && !(((unsigned long)p | (unsigned long)q) & 3)) {
        u32 *a = (u32 *)p; const u32 *b = (const u32 *)q;
        while (n >= 16) { u32 x0 = b[0], x1 = b[1], x2 = b[2], x3 = b[3]; a[0] = x0; a[1] = x1; a[2] = x2; a[3] = x3; a += 4; b += 4; n -= 16; }
        p = (u8 *)a; q = (const u8 *)b;
    }
    while (n--) *p++ = *q++;
    return d;
}
NO_PATTERNS void *memmove(void *d, const void *s, __SIZE_TYPE__ n) {
    u8 *p = d; const u8 *q = s;
    if (p <= q || p >= q + n) return memcpy(d, s, n);
    while (n--) p[n] = q[n];
    return d;
}
int strlen_(const char *s) { int n = 0; while (s[n]) n++; return n; }
void itoa_(int v, char *o) {
    char t[12]; int n = 0, neg = v < 0; unsigned u = neg ? -(unsigned)v : (unsigned)v;
    do { t[n++] = '0' + u % 10; u /= 10; } while (u);
    if (neg) *o++ = '-';
    while (n) *o++ = t[--n];
    *o = 0;
}
void cat_n(char *d, __SIZE_TYPE__ room, const char *s) {      /* room: the whole buffer's size, or the largest number when it isn't known */
    while (room && *d) { d++; room--; }
    if (!room) return;
    while (*s && room > 1) { *d++ = *s++; room--; }
    *d = 0;
}
void gfx_icon_scaled(int x, int y, const char *const *art, int s) {
    if (s < 1) { gfx_icon(x, y, art); return; }
    for (int j = 0; j < 16; j++)
        for (int i = 0; i < 16 && art[j][i]; i++)
            if (art[j][i] != '.') gfx_fill(x + i * s, y + j * s, s, s, icon_col(art[j][i]));
}
int mem_cmp(const void *a, const void *b, int n) { const u8 *p = a, *q = b; for (int i = 0; i < n; i++) if (p[i] != q[i]) return p[i] - q[i]; return 0; }
#ifndef HALCYON_APP                              /* (the app edition has a C library) */
int memcmp(const void *a, const void *b, __SIZE_TYPE__ n) {
    const u8 *p = a, *q = b;
    for (; n; n--, p++, q++) if (*p != *q) return *p - *q;
    return 0;
}
#endif

/* ---- web pages: letters in five sizes, and boxes with round corners ---- */
static const u32 font4[95] = {   /* a narrow 4x8 set (original), one hexadecimal digit a row; capitals sit on rows 0-5 */
    0x00000000,0x44440400,0xAA000000,0x0AFAFA00,0x4EC6E400,0x91248900,0x4A4AA500,0x44000000,0x24444200,0x42222400,0x0A4A0000,0x04E40000,0x00000448,0x000E0000,0x00000400,0x11224400,
    0x69BD9600,0x4C444E00,0x69124F00,0xE1611E00,0x26AF2200,0xF8E11E00,0x68E99600,0xF1224400,0x69699600,0x69971600,0x00400400,0x00400448,0x02484200,0x00E0E000,0x08424800,0x69120200,
    0x69BB8600,0x699F9900,0xE9E99E00,0x69889600,0xE9999E00,0xF8E88F00,0xF8E88800,0x698B9700,0x99F99900,0xE4444E00,0x11199600,0x9ACA9900,0x88888F00,0x9FF99900,0x9DDBB900,0x69999600,
    0xE99E8800,0x6999A500,0xE99EA900,0x78611E00,0xE4444400,0x99999600,0xAAAAA400,0x999FF900,0x99669900,0xAAA44400,0xF1248F00,0x64444600,0x44221100,0x62222600,0x4A000000,0x000000F0,
    0x42000000,0x00799700,0x88E99E00,0x00788700,0x11799700,0x006F8700,0x34E44400,0x00799716,0x88E99900,0x40444400,0x20222224,0x88ACA900,0x44444600,0x00FF9900,0x00E99900,0x00699600,
    0x00E99E88,0x00799711,0x00BC8800,0x007C3E00,0x44E44300,0x00999700,0x00AAA400,0x0099F600,0x00966900,0x00999716,0x00F24F00,0x24844200,0x44444400,0x42122400,0x05A00000 };
const u8 gfx_tw[5] = { 5, 6, 9, 12, 15 }, gfx_th[5] = { 9, 10, 15, 20, 25 };   /* how wide a letter and how tall a line is */
static void blend(int x, int y, u16 c, int k) { if (x >= clip.x0 && x < clip.x1 && y >= clip.y0 && y < clip.y1) { u16 *p = gfx_fb + y * VW + x; *p = k >= 32 ? c : mix(*p, c, k, 32); } }
static void letter_half(int x, int y, const u8 *g, int rows, u16 c, int z) {   /* z/2 times as big (1.5 or 2.5), with soft edges */
    if (x + 5 * z / 2 + 1 <= clip.x0 || x >= clip.x1 || y + rows * z / 2 + 1 <= clip.y0 || y >= clip.y1) return;
    for (int j = 0; j * 2 < rows * z; j++) for (int i = 0; i * 2 < 5 * z; i++) {   /* each point covers 2 of z halves across, and down */
        int a = 0; for (int v = 0; v < 2; v++) { int r = (2 * j + v) / z; if (r >= rows) break; for (int u = 0; u < 2; u++) { int b = (2 * i + u) / z; if (b < 5) a += g[r] >> (4 - b) & 1; } }
        if (a) blend(x + i, y + j, c, a * 8);
    }
}
int gfx_textz(int x, int y, const char *s, u16 c, int z) {
    if (z == 1) return gfx_text(x, y, s, c); if (z == 3) return gfx_text2x(x, y, s, c);
    for (; *s; s++, x += gfx_tw[z]) {
        int rows, up; if (*s == ' ' || (u8)*s == 0xA0) continue; const u8 *g = gfx_glyph((u8)*s, &rows, &up);
        if (z > 1) { letter_half(x, y - up * (z + 1) / 2, g, rows, c, z + 1); continue; }
        u8 k = (u8)*s; if (k < 32) k = '?';
        for (int r = 0; r < 8 + up; r++) {
            u32 b; if (k < 127) b = font4[k - 32] >> (28 - 4 * r) & 15; else { b = g[r < 4 ? r : r + 1 < rows ? r + 1 : rows - 1]; if (r == 7 + up) b = g[rows - 1]; b = (b >> 1 & 14 & ~2u) | (b >> 1 & 2) | (b & 1) | ((b >> 2 & 1) << 1); }   /* accented: the middle columns together */
            for (int i = 0; i < 4; i++) if (b >> (3 - i) & 1) gfx_pixel(x + i, y - up + r, c);
        }
    }
    return x;
}
/* ---- smooth letters for web pages: system/WEBFONT.BIN (tools/genwebfont.py says how it is laid out). z as for gfx_textz ---- */
static const u8 *wf[10]; static const u8 *wf_file; u8 wf_lh[5], wf_base[5];
int wf_ready(const u8 *file, u32 n) {
    wf_file = 0; if (!file || n < 4 + 10 * (2 + 224 * 8) || mem_cmp(file, "HFN1", 4)) return 0; const u8 *p = file + 4;
    for (int i = 0; i < 10; i++, p += 2 + 224 * 8) { wf[i] = p + 2; if (!(i & 1)) { wf_lh[i / 2] = p[0]; wf_base[i / 2] = p[1]; } } wf_file = file; return 1;
}
#define WF_G(z_, b_, k_) (wf[(z_) * 2 + !!(b_)] + ((k_) < 32 ? '?' - 32 : (k_) - 32) * 8)
int wf_width(u8 k, int z, int bold) { return WF_G(z, bold, k)[3]; }
void wf_text(int x, int y, const char *s, int n, u16 c, int z, int bold) {      /* y: the line's top */
    int base = y + wf_base[z]; u32 cs = (c | (u32)c << 16) & 0x07E0F81F;
    for (; n > 0; n--, s++) {
        const u8 *g = WF_G(z, bold, (u8)*s); int gx = x + (s8)g[4], gy = base - (s8)g[5], w = g[6], h = g[7]; x += g[3];
        if (!w || gx >= clip.x1 || gx + w <= clip.x0 || gy >= clip.y1 || gy + h <= clip.y0) continue; const u8 *b = wf_file + (g[0] | g[1] << 8 | g[2] << 16); u32 at = 0;
        for (int j = 0; j < h; j++) {
            if (gy + j < clip.y0 || gy + j >= clip.y1) { at += (u32)w; continue; } u16 *d = gfx_fb + (gy + j) * VW + gx;
            for (int i = 0; i < w; i++, at++) {
                u32 a = at & 1 ? b[at >> 1] & 15 : b[at >> 1] >> 4; if (!a || gx + i < clip.x0 || gx + i >= clip.x1) continue; if (a == 15) { d[i] = c; continue; }
                a = (a * 34) >> 4; u32 v = (d[i] | (u32)d[i] << 16) & 0x07E0F81F; v = ((v * (32 - a) + cs * a) >> 5) & 0x07E0F81F; d[i] = (u16)(v | v >> 16);
            }
        }
    }
}
static u32 isqrt(u32 v) { u32 r = 0, b = 1u << 30; while (b > v) b >>= 2; while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; } return r; }
static int corner(int i, int j, int rad) { int a = 2 * (rad - i) - 1, b = 2 * (rad - j) - 1, k = (int)(rad * 32 + 16) - (int)isqrt((u32)(a * a + b * b) << 8) ; return k < 0 ? 0 : k > 32 ? 32 : k; }   /* how much of a corner's point is inside: 0..32 */
void gfx_round(int x, int y, int w, int h, int rad, u16 a, u16 b, int across) {   /* filled, one colour going into another (across, or down) */
    if (w <= 0 || h <= 0) return; if (rad > w / 2) rad = w / 2; if (rad > h / 2) rad = h / 2;
    if (rad <= 0 && a == b) { gfx_fill(x, y, w, h, a); return; }
    int y0 = y < clip.y0 ? clip.y0 - y : 0, y1 = y + h > clip.y1 ? clip.y1 - y : h;
    for (int j = y0; j < y1; j++) {
        int e = j < rad ? j : j >= h - rad ? h - 1 - j : -1, in = e >= 0 ? rad : 0; u16 c = a == b || across ? a : mix(a, b, j, h > 1 ? h - 1 : 1);
        if (across && a != b) { int x0 = x + in < clip.x0 ? clip.x0 - x : in, x1 = x + w - in > clip.x1 ? clip.x1 - x : w - in; for (int i = x0; i < x1; i++) gfx_fb[(y + j) * VW + x + i] = mix(a, b, i, w > 1 ? w - 1 : 1); }
        else gfx_hline(x + in, y + j, w - 2 * in, c);
        for (int i = 0; i < in; i++) { int k = corner(i, e, rad); if (k) { blend(x + i, y + j, c, k); blend(x + w - 1 - i, y + j, across ? b : c, k); } }
    }
}
void gfx_round_line(int x, int y, int w, int h, int rad, u16 c) {
    if (w <= 1 || h <= 1) return; if (rad > w / 2) rad = w / 2; if (rad > h / 2) rad = h / 2; if (rad < 0) rad = 0;
    gfx_hline(x + rad, y, w - 2 * rad, c); gfx_hline(x + rad, y + h - 1, w - 2 * rad, c); gfx_vline(x, y + rad, h - 2 * rad, c); gfx_vline(x + w - 1, y + rad, h - 2 * rad, c);
    for (int j = 0; j < rad; j++) for (int i = 0; i < rad; i++) { int k = corner(i, j, rad) - (i && j ? corner(i - 1, j - 1, rad - 1) : 0); if (k > 0) { blend(x + i, y + j, c, k); blend(x + w - 1 - i, y + j, c, k); blend(x + i, y + h - 1 - j, c, k); blend(x + w - 1 - i, y + h - 1 - j, c, k); } }
}
void gfx_corners(int x, int y, int w, int h, int rad, u16 c) {   /* colour c over what is outside the round corners (a picture's) */
    if (rad > w / 2) rad = w / 2; if (rad > h / 2) rad = h / 2;
    for (int j = 0; j < rad; j++) for (int i = 0; i < rad; i++) { int k = 32 - corner(i, j, rad); if (k > 0) { blend(x + i, y + j, c, k); blend(x + w - 1 - i, y + j, c, k); blend(x + i, y + h - 1 - j, c, k); blend(x + w - 1 - i, y + h - 1 - j, c, k); } }
}
