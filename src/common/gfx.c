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
void gfx_bevel(int x, int y, int w, int h, int sunken) {
    u16 tl = sunken ? C_SHADOW : C_LIGHT, br = sunken ? C_LIGHT : C_DARK;
    gfx_hline(x, y, w, tl); gfx_vline(x, y, h, tl);
    gfx_hline(x, y + h - 1, w, br); gfx_vline(x + w - 1, y, h, br);
    if (!sunken) { gfx_hline(x + 1, y + h - 2, w - 2, C_SHADOW); gfx_vline(x + w - 2, y + 1, h - 2, C_SHADOW); }
    else { gfx_hline(x + 1, y + 1, w - 2, C_DARK); gfx_vline(x + 1, y + 1, h - 2, C_DARK); }
}
void gfx_button(int x, int y, int w, int h, int pressed, const char *label) {
    gfx_fill(x, y, w, h, C_FACE);
    gfx_bevel(x, y, w, h, pressed);
    if (label) gfx_textc(x + pressed, y + (h - 8) / 2 + pressed, w, label, C_TEXT);
}
static int glyph(int x, int y, char ch, u16 c, int s) {
    if (ch < 32 || ch > 127) ch = '?';
    const u8 *g = font5x8[ch - 32];
    for (int r = 0; r < 8; r++)
        for (int b = 0; b < 5; b++)
            if (g[r] & (0x10 >> b)) {
                if (s == 1) gfx_pixel(x + b, y + r, c);
                else gfx_fill(x + b * s, y + r * s, s, s, c);
            }
    return 6 * s;
}
int gfx_text(int x, int y, const char *s, u16 c) {
    int x0 = x;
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
void gfx_icon(int x, int y, const char *const *art) {
    for (int j = 0; j < 16; j++)
        for (int i = 0; i < 16 && art[j][i]; i++)
            if (art[j][i] != '.') gfx_pixel(x + i, y + j, icon_col(art[j][i]));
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
void cat_(char *d, const char *s) { while (*d) d++; while ((*d++ = *s++)); }
void gfx_icon_scaled(int x, int y, const char *const *art, int s) {
    if (s < 1) { gfx_icon(x, y, art); return; }
    for (int j = 0; j < 16; j++)
        for (int i = 0; i < 16 && art[j][i]; i++)
            if (art[j][i] != '.') gfx_fill(x + i * s, y + j * s, s, s, icon_col(art[j][i]));
}
int mem_cmp(const void *a, const void *b, int n) { const u8 *p = a, *q = b; for (int i = 0; i < n; i++) if (p[i] != q[i]) return p[i] - q[i]; return 0; }
int memcmp(const void *a, const void *b, __SIZE_TYPE__ n) {
    const u8 *p = a, *q = b;
    for (; n; n--, p++, q++) if (*p != *q) return *p - *q;
    return 0;
}
