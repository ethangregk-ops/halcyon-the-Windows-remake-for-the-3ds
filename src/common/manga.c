/* Books' other half: manga and comics. A .cbz (or .zip) of pictures, an EPUB that is nothing but pictures, or a folder of them
 * (one folder a chapter, if need be). The top screen shows a page close up; the bottom one shows all of it, to move around in.
 * Memory (plat_heap): the picture's file at 0-10 MB, two decoded pages (this one and the next) at 10 and 12.6, lists at 15.2-16. */
#include "text.h"
#include "platform.h"
#include "ui.h"
#include "fat.h"
#include "image.h"
#include "inflate.h"
#include "sound.h"
#include "manga.h"
#include "bsod.h"

#define PW 840                                              /* a page is kept no larger than this */
#define PH 1290
#define SLOT (2662u << 10)
#define NPAGE 2500
#define NSUB 200
typedef struct { u32 off, cs, us, name; u16 meth, sub; } Pg;    /* in a ZIP: where, sizes, its name in the directory; else: which entry, of which folder */
typedef struct { int page, w, h, hw, hh, tw, th; const char *err; } Shown;      /* the page, its half size, the small one */
static Shown sh[2]; static int cur_s;                       /* which of the two is on the screen */
static char base[224]; static int folder, np, cur, vx, vy, vw, msg_t; static u32 calm;
int manga_zoom, manga_rtl = 1; static void (*on_close)(int page, int pages);
static const s16 widths[3] = { 400, 580, 800 };             /* how wide the page is on the top screen */
static u8 *at(u32 kb) { u32 n; return (u8 *)plat_heap(&n) + (kb << 10); }
static u16 *px(int s) { return (u16 *)(void *)(at(10240) + (u32)s * SLOT); }
static u16 *small(int s) { return (u16 *)(void *)at(15565 + (u32)s * 110); }
static Pg *pgs(void) { return (Pg *)(void *)at(15785); }           /* 2500 x 20 bytes; then the folders' names */
static char *subs(void) { return (char *)at(15835); }
static FatEnt *ents(void) { return (FatEnt *)(void *)at(15850); }
#define NENT 5000
static int lo(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int is_pic(const char *n, int l) {
    while (l && n[l - 1] == ' ') l--; int s = l; while (s && n[s - 1] != '/') s--; if (n[s] == '.' || (l > 9 && !mem_cmp(n, "__MACOSX/", 9))) return 0;
    static const char *const e[] = { ".jpg", ".jpeg", ".png", ".webp", ".gif" };
    for (int i = 0; i < 5; i++) { int k = strlen_(e[i]); if (l <= k) continue; int j = 0; while (j < k && lo(n[l - k + j]) == e[i][j]) j++; if (j == k) return 1; } return 0;
}
/* names in the order people mean: page2 before page10 */
static int before(const char *a, int an, const char *b, int bn) {
    int i = 0, j = 0;
    while (i < an && j < bn) {
        if (a[i] >= '0' && a[i] <= '9' && b[j] >= '0' && b[j] <= '9') {
            while (i < an && a[i] == '0') i++; while (j < bn && b[j] == '0') j++; int p = i, q = j;
            while (p < an && a[p] >= '0' && a[p] <= '9') p++; while (q < bn && b[q] >= '0' && b[q] <= '9') q++;
            if (p - i != q - j) return p - i < q - j; for (; i < p; i++, j++) if (a[i] != b[j]) return a[i] < b[j]; continue;
        }
        int x = (u8)lo(a[i]), y = (u8)lo(b[j]); if (x != y) return x < y; i++; j++;
    }
    return an - i < bn - j;
}
static const u8 *cdir; 
static void name_of(const Pg *p, const char **s, int *n) { if (folder) { *s = ents()[p->off].name; *n = strlen_(*s); } else { *s = (const char *)cdir + p->name + 46; *n = cdir[p->name + 28] | cdir[p->name + 29] << 8; } }
static int pg_before(const Pg *a, const Pg *b) {
    const char *s, *t; int n, m; if (folder && a->sub != b->sub) { s = subs() + a->sub * 64; t = subs() + b->sub * 64; return before(s, strlen_(s), t, strlen_(t)); }
    name_of(a, &s, &n); name_of(b, &t, &m); return before(s, n, t, m);
}
static void sort(void) { Pg *p = pgs(); for (int gap = np / 2; gap; gap /= 2) { plat_heartbeat++; for (int i = gap; i < np; i++) { Pg k = p[i]; int j = i; for (; j >= gap && pg_before(&k, &p[j - gap]); j -= gap) p[j] = p[j - gap]; p[j] = k; } } }
static u32 g16(const u8 *p) { return p[0] | (u32)p[1] << 8; }
static u32 g32(const u8 *p) { return g16(p) | g16(p + 2) << 16; }
static void from_zip(const u8 *cd, u32 n, int files) {
    const u8 *p = cd, *e = cd + n; cdir = cd;
    for (int i = 0; i < files && e - p >= 46 && g32(p) == 0x02014b50 && np < NPAGE; i++) {
        u32 nl = g16(p + 28), all = 46 + nl + g16(p + 30) + g16(p + 32); if (all > (u32)(e - p)) break;
        if (is_pic((const char *)p + 46, (int)nl) && !(g16(p + 8) & 1)) { Pg *q = &pgs()[np++]; q->name = (u32)(p - cd); q->meth = (u16)g16(p + 10); q->cs = g32(p + 20); q->us = g32(p + 24); q->off = g32(p + 42); q->sub = 0; }
        p += all;
    }
}
static int add_folder(const char *path, int sub, int *used, int dirs) {       /* its pictures; with dirs, the folders in it are taken too */
    FatEnt *e = ents() + *used; int n = fat_list(path, e, NENT - *used); if (n < 0) return 0; int kept = 0, got = 0, ns = 0;
    for (int i = 0; i < n; i++) {
        if (e[i].dir) { if (dirs && e[i].name[0] != '.' && ns < NSUB - 1) { ns++; char *s = subs() + ns * 64; int k = 0; for (; e[i].name[k] && k < 63; k++) s[k] = e[i].name[k]; s[k] = 0; } continue; }
        if (np >= NPAGE || !is_pic(e[i].name, strlen_(e[i].name))) continue; if (kept != i) e[kept] = e[i]; Pg *q = &pgs()[np++]; q->off = (u32)(*used + kept); q->sub = (u16)sub; q->cs = q->us = e[kept].size; q->name = 0; q->meth = 0; kept++; got++;
    }
    *used += kept; if (dirs) for (int i = 1; i <= ns; i++) { static char p[224]; p[0] = 0; cat_(p, path); if (strlen_(p) > 155) break; cat_(p, "/"); cat_(p, subs() + i * 64); add_folder(p, i, used, 0); }
    return got;
}
int manga_is_folder(const char *path) {                     /* does it hold pictures, or folders? */
    FatEnt *e = (FatEnt *)(void *)at(17u << 10); int n = fat_list(path, e, 24); for (int i = 0; i < n; i++) if ((e[i].dir && e[i].name[0] != '.') || is_pic(e[i].name, strlen_(e[i].name))) return 1; return 0;
}
/* the page's file to 0 MB; its length */
static u32 fetch(int n, const char **why) {
    const Pg *p = &pgs()[n]; u8 *out = at(0); u32 got = 0, size, room = 10u << 20; *why = "This page's picture is too big";
    if (p->us > room || p->cs > room) return 0; *why = "This page can't be read (is it damaged?)";
    if (folder) { static char f[300]; f[0] = 0; cat_(f, base); cat_(f, "/"); if (p->sub) { cat_(f, subs() + p->sub * 64); cat_(f, "/"); } cat_(f, ents()[p->off].name); return fat_read(f, out, room, &got) ? got : 0; }
    u8 h[30]; if (!fat_read_at(base, p->off, h, 30, &got, &size) || got != 30 || g32(h) != 0x04034b50) return 0;
    u32 from = p->off + 30 + g16(h + 26) + g16(h + 28); u8 *in = p->meth ? at(52u << 10) : out;
    if (!fat_read_at(base, from, in, p->cs, &got, &size) || got != p->cs) return 0;
    if (!p->meth) return got; if (p->meth != 8) return 0; int r = inflate_raw(in, p->cs, out, room, 0); return r > 0 ? (u32)r : 0;
}
static void shrink(const u16 *s, int w, int h, u16 *d, int dw, int dh) {       /* smaller, each point the mean of those it covers */
    for (int y = 0; y < dh; y++) { int a = y * h / dh, b = (y + 1) * h / dh; if (b <= a) b = a + 1;
        for (int x = 0; x < dw; x++) { int c = x * w / dw, e = (x + 1) * w / dw; if (e <= c) e = c + 1; u32 r = 0, g = 0, l = 0, k = 0; for (int j = a; j < b; j++) for (int i = c; i < e; i++) { u16 v = s[j * w + i]; r += v >> 11; g += v >> 5 & 63; l += v & 31; k++; } d[y * dw + x] = (u16)(r / k << 11 | g / k << 5 | l / k); } }
}
static void load(int s, int n) {
    Shown *z = &sh[s]; z->page = n; z->w = z->h = z->tw = 0; z->err = 0; const char *why; u32 len = fetch(n, &why); if (!len) { z->err = why; return; }
    ImageInfo inf; image_set_background(0xFFFFFF); if (!image_decode(at(0), len, px(s), PW, PH, &inf) || inf.w < 1 || inf.h < 1) { z->err = "This page's picture can't be shown"; return; }
    if (inf.h > inf.w * 2 && inf.src_w > inf.w) { int w = inf.w; while ((w + 8) * (long long)(w + 8) * inf.src_h / inf.src_w < 1050000 && w + 8 <= PW) w += 8;      /* a long strip: as wide as there's room for */
        if (!image_decode(at(0), len, px(s), w, (int)((long long)w * inf.src_h / inf.src_w) + 1, &inf) || inf.w < 1 || inf.h < 1) { z->err = "This page's picture can't be shown"; return; } }
    z->w = inf.w; z->h = inf.h; z->hw = (inf.w + 1) / 2; z->hh = (inf.h + 1) / 2; shrink(px(s), z->w, z->h, px(s) + z->w * z->h, z->hw, z->hh);
    z->th = 232; z->tw = z->w * 232 / z->h; if (z->tw > 206) { z->tw = 206; z->th = z->h * 206 / z->w; } if (z->tw < 1) z->tw = 1; if (z->th < 1) z->th = 1; shrink(px(s) + z->w * z->h, z->hw, z->hh, small(s), z->tw, z->th);
}
static int vh(void) { const Shown *z = &sh[cur_s]; int h = z->w ? (int)((long long)z->h * vw / z->w) : 1; return h > 0 ? h : 1; }
static void keep_in(void) { int h = vh(), mx = vw - 400, my = h - 240; if (vx > mx) vx = mx; if (vx < 0) vx = 0; if (vy > my) vy = my; if (vy < 0) vy = 0; }
static void zoomed(void) { const Shown *z = &sh[cur_s]; vw = widths[manga_zoom]; if (z->w > z->h) vw = vw * 3 / 2; }     /* a spread is two pages wide */
static void start_at(int end) { zoomed(); int right = manga_rtl != end; vx = right ? vw : 0; vy = end ? vh() : 0; keep_in(); }
static void turn(int n, int end) {
    if (n < 0 || n >= np) { msg_t = n < 0 ? 1 : 2; sound_play(SND_DING); ui_dirty(); return; }
    msg_t = 0; int o = cur_s ^ 1; if (sh[o].page != n) { if (ui_is_fullscreen()) { msg_t = 3; ui_draw_now(); msg_t = 0; } load(o, n); } cur_s = o; cur = n; start_at(end); calm = plat_ms(); ui_dirty();
}
/* reading on: across the page in the reading direction, then down, then the next page */
static int spots(int all, int see, int step) { return all <= see + 8 ? 1 : 1 + (all - see + step - 1) / step; }
static void step(int d) {
    if (sh[cur_s].err) { turn(cur + d, d < 0); return; }
    int h = vh(), nx = spots(vw, 400, 340), ny = spots(h, 240, 205), mx = vw - 400, my = h - 240; if (mx < 0) mx = 0; if (my < 0) my = 0;
    int cx = nx > 1 ? (vx * (nx - 1) + mx / 2) / mx : 0, cy = ny > 1 ? (vy * (ny - 1) + my / 2) / my : 0; if (manga_rtl) cx = nx - 1 - cx;
    int k = cy * nx + cx + d; if (k < 0 || k >= nx * ny) { turn(cur + d, d < 0); return; }
    cx = k % nx; cy = k / nx; if (manga_rtl) cx = nx - 1 - cx; vx = nx > 1 ? mx * cx / (nx - 1) : 0; vy = ny > 1 ? my * cy / (ny - 1) : 0; calm = plat_ms(); ui_dirty();
}
static void draw_top(void) {
    const Shown *z = &sh[cur_s]; gfx_fill(0, 0, 400, 240, RGB(18,18,20)); if (z->err) { gfx_text(200 - gfx_textw(z->err) / 2, 116, z->err, C_WHITE); return; } if (!z->w) return;
    int h = vh(), half = vw <= z->hw * 5 / 4, sw = half ? z->hw : z->w, shh = half ? z->hh : z->h; const u16 *s = px(cur_s) + (half ? z->w * z->h : 0);
    u32 fx = ((u32)sw << 16) / (u32)vw, fy = ((u32)shh << 16) / (u32)h; int oy = h < 240 ? (240 - h) / 2 : 0;
    for (int y = 0; y < 240 && y < h; y++) {                   /* each point between the four around it (weights of 8) */
        u32 v = (u32)(y + vy) * fy; int a = (int)(v >> 16), b = a + 1 < shh ? a + 1 : a; u32 wy = v >> 13 & 7; if (a >= shh) a = b = shh - 1; const u16 *p = s + a * sw, *q = s + b * sw; u16 *o = gfx_fb + (y + oy) * VW; u32 u = (u32)vx * fx;
        for (int x = 0; x < 400; x++, u += fx) {
            u32 i = u >> 16, wx = u >> 13 & 7; if (i >= (u32)sw) i = (u32)sw - 1; u32 j = i + 1 < (u32)sw ? i + 1 : i;
            #define SP(c_) (((u32)(c_) | (u32)(c_) << 16) & 0x07E0F81Fu)
            u32 t = (SP(p[i]) * (8 - wx) + SP(p[j]) * wx) >> 3 & 0x07E0F81Fu, l = (SP(q[i]) * (8 - wx) + SP(q[j]) * wx) >> 3 & 0x07E0F81Fu; t = (t * (8 - wy) + l * wy) >> 3 & 0x07E0F81Fu; o[x] = (u16)(t | t >> 16);
        }
    }
}
#define BX 254
#define BWD 102
static int tx_, ty_, grab, bar;
static void draw(void) {
    gfx_noclip(); draw_top(); gfx_fill(0, 240, VW, 240, C_BLACK); gfx_fill(40, 240, 320, 240, C_FACE); const Shown *z = &sh[cur_s]; gfx_fill(42, 242, 208, 236, RGB(60,60,66));
    if (z->tw) {
        tx_ = 146 - z->tw / 2; ty_ = 360 - z->th / 2; const u16 *s = small(cur_s); for (int y = 0; y < z->th; y++) memcpy(gfx_fb + (ty_ + y) * VW + tx_, s + y * z->tw, (u32)z->tw * 2);
        int h = vh(), x0 = vx * z->tw / vw, y0 = vy * z->th / h, w = 400 * z->tw / vw, hh = 240 * z->th / h; if (w > z->tw) w = z->tw; if (hh > z->th) hh = z->th;
        gfx_rect(tx_ + x0, ty_ + y0, w, hh, RGB(220,40,40)); gfx_rect(tx_ + x0 + 1, ty_ + y0 + 1, w - 2, hh - 2, RGB(220,40,40));
    }
    char t[24], n[8]; t[0] = 0; itoa_(cur + 1, n); cat_(t, n); cat_(t, " / "); itoa_(np, n); cat_(t, n); gfx_text(BX + BWD / 2 - gfx_textw(t) / 2, 248, t, C_TEXT);
    gfx_fill(BX + 3, 266, BWD - 6, 4, C_SHADOW); { int k = np > 1 ? cur * (BWD - 14) / (np - 1) : 0; if (manga_rtl) k = BWD - 14 - k; gfx_button(BX + 2 + k, 261, 10, 14, bar, 0); }
    gfx_button(BX, 282, 50, 46, 0, manga_rtl ? "Next" : "Back"); gfx_button(BX + 52, 282, 50, 46, 0, manga_rtl ? "Back" : "Next");
    gfx_button(BX, 332, BWD, 26, 0, "Read on"); static const char *const zn[3] = { "Zoom: page", "Zoom: large", "Zoom: larger" }; gfx_button(BX, 364, BWD, 22, 0, zn[manga_zoom]);
    gfx_button(BX, 390, BWD, 22, 0, manga_rtl ? "Right to left" : "Left to right"); gfx_button(BX, 454, BWD, 22, 0, "Close");
    gfx_text(BX + 4, 420, msg_t == 1 ? "The first page" : msg_t == 2 ? "The end" : msg_t == 3 ? "Opening..." : "A: read on", C_SHADOW); if (!msg_t) gfx_text(BX + 4, 434, "Y: back  X: zoom", C_SHADOW);
}
static void shut(void) { ui_fullscreen(0); if (on_close) on_close(cur + 1, np); ui_dirty(); }
static void look_at(int x, int y) { const Shown *z = &sh[cur_s]; if (!z->tw) return; vx = (x - tx_) * vw / z->tw - 200; vy = (y - ty_) * vh() / z->th - 120; keep_in(); calm = plat_ms(); ui_dirty(); }
static int bar_page(int x) { int k = x - BX - 7; k = k < 0 ? 0 : k > BWD - 14 ? BWD - 14 : k; if (manga_rtl) k = BWD - 14 - k; return (k * (np - 1) + (BWD - 14) / 2) / (BWD - 14); }
static void set_zoom(int zm) { int h = vh(); int mx = (vx + 200) * 1000 / vw, my = h ? (vy + 120) * 1000 / h : 0; manga_zoom = zm; zoomed(); vx = mx * vw / 1000 - 200; vy = my * vh() / 1000 - 120; keep_in(); ui_dirty(); }
static void press(int x, int y) {
    grab = bar = 0; if (y < 240 || !ui_full_touch) return;           /* the A button reads on (below) */
    if (x < BX - 3) { grab = 1; look_at(x, y); return; }
    if (y < 279) { if (np > 1) { bar = 1; cur = bar_page(x); ui_dirty(); } return; }
    if (y >= 282 && y < 328) turn(cur + ((x < BX + 51) == manga_rtl ? 1 : -1), 0); else if (y >= 332 && y < 358) step(1); else if (y >= 364 && y < 386) set_zoom((manga_zoom + 1) % 3);
    else if (y >= 390 && y < 412) { manga_rtl = !manga_rtl; msg_t = 0; ui_dirty(); } else if (y >= 454) shut();
}
static void drag(int x, int y) { if (grab) look_at(x, y); else if (bar && bar_page(x) != cur) { cur = bar_page(x); ui_dirty(); } }
static void release(int x, int y) { (void)x; (void)y; if (bar) { bar = 0; turn(cur, 0); } grab = 0; }
static void keys(u32 d, u32 held, int cx, int cy) {
    if (d & BTN_B) { shut(); return; } if (bar) return;
    if (d & BTN_A) step(1); else if (d & BTN_Y) step(-1); else if (d & BTN_X) set_zoom((manga_zoom + 1) % 3);
    else if (d & (BTN_LEFT | BTN_L)) turn(cur + (manga_rtl ? 1 : -1), 0); else if (d & (BTN_RIGHT | BTN_R)) turn(cur + (manga_rtl ? -1 : 1), 0);
    int mx = cx / 12, my = -cy / 12; if (held & BTN_DOWN) my += 8; if (held & BTN_UP) my -= 8;
    if (mx || my) { int a = vx, b = vy; vx += mx; vy += my; keep_in(); calm = plat_ms(); if (a != vx || b != vy) ui_dirty(); }
    else if (!held && !grab && plat_ms() - calm > 250 && cur + 1 < np && sh[cur_s ^ 1].page != cur + 1) load(cur_s ^ 1, cur + 1);      /* the next one, while this one is read */
}
static const UiFull full = { draw, press, drag, release, keys };
const char *manga_open(const char *path, int is_dir, const u8 *cd, u32 cd_n, int files, int page, void (*closed)(int, int)) {
    void pictures_hide(void); pictures_hide(); ui_close(APP_VIDEO); np = 0; folder = is_dir; base[0] = 0; if (strlen_(path) > 220) return "Its name is too long"; cat_(base, path);
    if (is_dir) { int used = 0; subs()[0] = 0; add_folder(path, 0, &used, 1); } else from_zip(cd, cd_n, files);
    if (!np) return "There are no pictures in it"; sort();
    on_close = closed; sh[0].page = sh[1].page = -1; cur_s = 0; bar = grab = msg_t = 0; if (page < 0 || page >= np) page = 0; ui_hold = 1; turn(page, 0); ui_fullscreen(&full); return 0;
}
