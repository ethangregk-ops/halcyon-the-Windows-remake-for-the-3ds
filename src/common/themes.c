/* Themes (Start > Accessories; System > Look > Themes): a whole look in one tap - window style,
 * colours, wallpaper, icons, sounds and screen saver.
 * Seven are built in. More live in /halcyon/themes, one folder each:
 *   THEME.TXT   name=, by=, style=classic|silver|glass, wall=, desk=, accent=, face=, text=,
 *               label= (numbers, as in LOOK.CFG), colors= (ten RRGGBB, "-" for the usual one),
 *               picture=file (a wallpaper in the same folder), saver=stars|sun
 *   icons/      PNG or ICO files, named as for /halcyon/icons
 *   sounds/     WAV files, named as for /halcyon/sounds
 * "Save mine" writes such a folder from the look in use, so it can be copied to another card. */
#include "ui.h"
#include "fat.h"
#include "sound.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
int apps_sd(void); void fat_now(u16 *fd, u16 *ft); void apps_save_look(void); void apps_theme_files(void); void *plat_heap(u32 *size);

typedef struct { char name[28], dir[32], by[28]; u8 style, wall, desk, accent, face, text, label, sun, bad; u16 mask, col[10]; char pic[40]; } Theme;
#define NBUILT 7
#define TH_MAX 24
static Theme th[TH_MAX] = {
    { "Halcyon", "", "Halcyon", 0, 0, 0, 0, 0, 0, 0 },
    { "Violet Silver", "", "Halcyon", 1, 4, 0, 6, 5, 1, 0 },
    { "Daylight Glass", "", "Halcyon", 2, 5, 0, 3, 6, 1, 0, 1 },
    { "Classic Teal", "", "Halcyon", 0, 1, 1, 7, 1, 1, 0 },
    { "Midnight Glass", "", "Halcyon", 2, 4, 0, 2, 4, 4, 0 },
    { "Dark Silver", "", "Halcyon", 1, 5, 0, 6, 4, 4, 0, 1 },
    { "Meadow", "", "Halcyon", 1, 0, 3, 1, 3, 3, 0, 1 },
};
static int n_th = NBUILT, sel, top, hot = -1; static char msg[64], cname[28];

/* ---- reading and writing THEME.TXT ---- */
static int starts(const char *l, const char *k) { int n = strlen_(k); return mem_cmp(l, k, n) ? 0 : n; }
static void copy(char *o, const char *s, int max) { int k = 0; for (; s[k] && k < max - 1; k++) o[k] = s[k]; o[k] = 0; }
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
void theme_colors_read(const char *p, u16 *mask, u16 *col) {        /* ten RRGGBB with commas; "-": not set */
    *mask = 0;
    for (int i = 0; i < 10 && *p; i++) {
        u32 v = 0; int n = 0; for (; hexv(*p) >= 0; p++, n++) v = v << 4 | (u32)hexv(*p);
        if (n == 6) { *mask |= (u16)(1 << i); col[i] = RGB(v >> 16 & 255, v >> 8 & 255, v & 255); }
        while (*p && *p != ',') p++; if (*p) p++;
    }
}
void theme_colors_write(char *o, u16 mask, const u16 *col) {
    static const char hx[] = "0123456789ABCDEF"; o += strlen_(o);
    for (int i = 0; i < 10; i++) {
        if (i) *o++ = ','; if (!(mask >> i & 1)) { *o++ = '-'; continue; }
        int c[3] = { (col[i] >> 11) * 255 / 31, (col[i] >> 5 & 63) * 255 / 63, (col[i] & 31) * 255 / 31 };
        for (int k = 0; k < 3; k++) { *o++ = hx[c[k] >> 4]; *o++ = hx[c[k] & 15]; }
    }
    *o = 0;
}
static int safe(const char *s) { if (!s[0] || s[0] == '.') return 0; for (; *s; s++) if (*s == '/' || *s == '\\' || (u8)*s < 32) return 0; return 1; }   /* a plain file name */
static int parse(Theme *t, char *s) {
    int seen = 0;
    for (char *l = s; *l;) {
        char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; if (e > l && e[-1] == '\r') e[-1] = 0;
        int k, v = 0; for (const char *q = l; *q; q++) if (*q == '=') { for (q++; *q >= '0' && *q <= '9' && v < 200; q++) v = v * 10 + *q - '0'; break; }
        if ((k = starts(l, "name="))) copy(t->name, l + k, sizeof t->name);
        else if ((k = starts(l, "by="))) copy(t->by, l + k, sizeof t->by);
        else if ((k = starts(l, "style="))) { seen = 1; t->style = l[k] == 's' ? 1 : l[k] == 'g' ? 2 : v <= 2 ? (u8)v : 0; }
        else if (starts(l, "wall=")) t->wall = v < LOOK_WALLS ? (u8)v : 0; else if (starts(l, "desk=")) t->desk = v < LOOK_DESKS ? (u8)v : 0;
        else if (starts(l, "accent=")) t->accent = v < LOOK_ACCENTS ? (u8)v : 0; else if (starts(l, "face=")) t->face = v < LOOK_FACES ? (u8)v : 0;
        else if (starts(l, "text=")) t->text = v < LOOK_TEXTS ? (u8)v : 0; else if (starts(l, "label=")) t->label = v < LOOK_LABELS ? (u8)v : 0;
        else if ((k = starts(l, "colors="))) theme_colors_read(l + k, &t->mask, t->col);
        else if ((k = starts(l, "picture="))) { if (safe(l + k)) { copy(t->pic, l + k, sizeof t->pic); t->wall = 3; } }
        else if ((k = starts(l, "saver="))) t->sun = l[k] == 's' && l[k + 1] == 'u';
        *e = sv; l = *e ? e + 1 : e;
    }
    return seen;
}
static void scan(void) {
    n_th = NBUILT; if (!apps_sd()) return;
    static FatEnt e[64]; int n = fat_list("/halcyon/themes", e, 64); static char b[2048];
    for (int i = 0; i < n && n_th < TH_MAX; i++) {
        if (!e[i].dir || e[i].name[0] == '.' || strlen_(e[i].name) > 31) continue;
        Theme *t = &th[n_th]; memset(t, 0, sizeof *t); copy(t->dir, e[i].name, sizeof t->dir); copy(t->name, e[i].name, sizeof t->name); copy(t->by, "someone", sizeof t->by);
        char p[96] = "/halcyon/themes/"; cat_(p, t->dir); cat_(p, "/THEME.TXT"); u32 got = 0;
        if (!fat_read(p, b, sizeof b - 1, &got)) continue;
        b[got] = 0; t->bad = !parse(t, b); n_th++;
    }
}
static int current(void) {                                       /* which one is in use: -1 a look of your own */
    const UiLook *L = &ui_look;
    for (int i = 0; i < n_th; i++) {
        const Theme *t = &th[i]; int k = 0; while (t->dir[k] && t->dir[k] == L->theme[k]) k++;
        if (t->dir[k] || L->theme[k]) continue;
        if (t->style == L->style && t->wall == L->wall && t->desk == L->desk && t->accent == L->accent && t->face == L->face && t->text == L->text && t->label == L->label && t->mask == L->col_on) return i;
    }
    return -1;
}

/* ---- sounds of their own for the silver and glass looks: a few soft bells, made here ---- */
static void put32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
#define SR 16384
static void bell(s16 *o, int len, int at, int hz, int vol, int decay) {   /* a sine that fades, with a fainter one above it */
    for (int h = 1; h <= 3; h += 2) {
        int w = hz * h * 65536 / SR * 4, ph = 0; s32 env = (vol / (h * h)) << 12;     /* phase: 18 bits a turn */
        for (int i = at; i < len; i++) {
            ph = (ph + w) & 0x3FFFF; int a = ph & 0x1FFFF, s = (int)(((long long)a * (0x20000 - a)) >> 17);   /* 0..32768: half a turn */
            if (ph & 0x20000) s = -s;
            int e = env >> 12, k = i - at; if (k < 48) e = e * k / 48;
            int v = o[i] + ((s * e) >> 15); o[i] = (s16)(v > 32000 ? 32000 : v < -32000 ? -32000 : v);
            env -= (env >> decay) + 1; if (env < 4096) break;
        }
    }
}
typedef struct { u16 at_ms, hz, vol; u8 decay; } Note;
void theme_sounds(void) {                                        /* before your own files, which win */
    static const Note silver[NSND][5] = {
        [SND_STARTUP] = { { 0, 185, 5200, 14 }, { 0, 277, 4200, 14 }, { 20, 370, 4200, 14 }, { 40, 466, 3600, 14 }, { 60, 740, 1800, 13 } },
        [SND_SHUTDOWN] = { { 0, 466, 4200, 12 }, { 180, 370, 4200, 12 }, { 360, 277, 5000, 13 } },
        [SND_DING] = { { 0, 880, 6500, 11 }, { 6, 1320, 2400, 10 } }, [SND_ERROR] = { { 0, 196, 9000, 10 }, { 110, 165, 9000, 10 } },
        [SND_CLICK] = { { 0, 1500, 2600, 7 } }, [SND_OPEN] = { { 0, 587, 3200, 9 }, { 45, 880, 2800, 9 } },
        [SND_CLOSE] = { { 0, 880, 2800, 9 }, { 45, 587, 3200, 9 } }, [SND_MINIMIZE] = { { 0, 784, 2600, 8 }, { 35, 523, 2600, 8 }, { 70, 349, 2600, 9 } },
        [SND_TADA] = { { 0, 523, 4500, 12 }, { 90, 659, 4500, 12 }, { 180, 784, 4500, 12 }, { 270, 1047, 5000, 13 } } };
    static const Note glass[NSND][5] = {
        [SND_STARTUP] = { { 0, 622, 4200, 12 }, { 260, 784, 4200, 12 }, { 520, 1175, 4200, 13 }, { 780, 932, 4600, 13 }, { 780, 311, 3800, 14 } },
        [SND_SHUTDOWN] = { { 0, 932, 4200, 12 }, { 220, 784, 4200, 12 }, { 440, 466, 4600, 13 } },
        [SND_DING] = { { 0, 1047, 5000, 11 }, { 80, 1397, 5000, 11 } }, [SND_ERROR] = { { 0, 440, 7000, 10 }, { 130, 330, 7000, 11 } },
        [SND_CLICK] = { { 0, 2100, 1900, 6 } }, [SND_OPEN] = { { 0, 1175, 2200, 9 }, { 30, 1568, 2000, 9 } },
        [SND_CLOSE] = { { 0, 1568, 2000, 9 }, { 30, 1175, 2200, 9 } }, [SND_MINIMIZE] = { { 0, 1397, 2000, 8 }, { 30, 1047, 2200, 9 } },
        [SND_TADA] = { { 0, 784, 4000, 12 }, { 80, 988, 4000, 12 }, { 160, 1175, 4000, 12 }, { 240, 1568, 5000, 13 } } };
    static const u16 ms[NSND] = { 2600, 1700, 700, 500, 40, 260, 260, 260, 1500 };
    if (!ui_look.style) return;
    u32 hs; u8 *h = plat_heap(&hs); if (!h) return; h += 60u << 20;
    for (int s = 0; s < NSND; s++) {
        const Note *nt = ui_look.style == 1 ? silver[s] : glass[s]; int n = SR * ms[s] / 1000 & ~1; s16 *o = (s16 *)(h + 44);
        memset(h, 0, 44 + (u32)n * 2);
        for (int i = 0; i < 5 && nt[i].vol; i++) bell(o, n, nt[i].at_ms * SR / 1000, nt[i].hz, nt[i].vol, nt[i].decay);
        for (int i = 0; i < 400 && i < n; i++) o[n - 1 - i] = (s16)(o[n - 1 - i] * i / 400);            /* no click at the end */
        memcpy(h, "RIFF", 4); put32(h + 4, 36 + (u32)n * 2); memcpy(h + 8, "WAVEfmt ", 8); put32(h + 16, 16); h[20] = 1; h[22] = 1;
        put32(h + 24, SR); put32(h + 28, SR * 2); h[32] = 2; h[34] = 16; memcpy(h + 36, "data", 4); put32(h + 40, (u32)n * 2);
        sound_set_custom(s, h, 44 + (u32)n * 2);
    }
}

/* ---- putting one on ---- */
static void apply(int i) {
    const Theme *t = &th[i]; UiLook *L = &ui_look;
    if (t->bad) { copy(msg, "Its THEME.TXT has no style= line", sizeof msg); sound_play(SND_ERROR); return; }
    copy(msg, "One moment...", sizeof msg); ui_draw_now();
    L->style = t->style; L->wall = t->wall; L->desk = t->desk; L->accent = t->accent; L->face = t->face; L->text = t->text; L->label = t->label;
    L->col_on = t->mask; for (int k = 0; k < 10; k++) L->col[k] = t->col[k];
    copy(L->theme, t->dir, sizeof L->theme);
    if (t->pic[0]) { L->pic[0] = 0; cat_(L->pic, "/halcyon/themes/"); cat_(L->pic, t->dir); cat_(L->pic, "/"); cat_(L->pic, t->pic); }
    if (!L->saver[0] || L->saver[0] == '*') { L->saver[0] = 0; cat_(L->saver, t->sun ? "*sun" : "*stars"); }   /* a GIF you chose stays */
    ui_look_apply(); apps_theme_files(); apps_save_look();
    copy(msg, t->name, sizeof msg); cat_(msg, " is on"); sound_play(SND_TADA); ui_dirty();
}
static void save_named(int ok) {
    const char *name = cname;
    if (!ok || !name[0]) return;
    char d[32]; int k = 0; for (const char *p = name; *p && k < 27; p++) d[k++] = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == ' ' || *p == '-' ? *p : '_';
    while (k && d[k - 1] == ' ') k--; d[k] = 0;
    if (!k || d[0] == ' ') { copy(msg, "That name can't be used", sizeof msg); return; }
    if (!apps_sd()) { copy(msg, "There is no SD card", sizeof msg); return; }
    u16 fd, ft; fat_now(&fd, &ft); FatEnt e; const UiLook *L = &ui_look; char p[96] = "/halcyon/themes/";
    if (!fat_stat("/halcyon", &e)) fat_mkdir("/", "halcyon", fd, ft);
    if (!fat_stat("/halcyon/themes", &e)) fat_mkdir("/halcyon", "themes", fd, ft);
    cat_(p, d); if (fat_stat(p, &e)) { copy(msg, "There is one with that name already", sizeof msg); sound_play(SND_ERROR); return; }
    if (!fat_mkdir("/halcyon/themes", d, fd, ft)) { copy(msg, "The SD card couldn't be written", sizeof msg); sound_play(SND_ERROR); return; }
    static char t[1024]; char n[8]; t[0] = 0;
    cat_(t, "# A Halcyon theme. Copy this whole folder into /halcyon/themes on another card.\r\nname="); cat_(t, name); cat_(t, "\r\nby="); cat_(t, L->user);
    cat_(t, "\r\nstyle="); cat_(t, L->style == 1 ? "silver" : L->style == 2 ? "glass" : "classic");
    const char *kn[6] = { "wall", "desk", "accent", "face", "text", "label" }; const u8 kv[6] = { L->wall, L->desk, L->accent, L->face, L->text, L->label };
    for (int i = 0; i < 6; i++) { cat_(t, "\r\n"); cat_(t, kn[i]); cat_(t, "="); itoa_(kv[i], n); cat_(t, n); }
    if (L->col_on) { cat_(t, "\r\ncolors="); theme_colors_write(t, L->col_on, L->col); }
    if (L->wall == 3 && L->pic[0]) {                               /* its wallpaper goes along */
        const char *x = L->pic; for (const char *q = L->pic; *q; q++) if (*q == '.') x = q;
        char pn[16] = "WALL"; if (strlen_(x) <= 5) cat_(pn, x);
        u32 hs, got = 0; u8 *h = plat_heap(&hs);
        if (h && fat_read(L->pic, h + (16u << 20), 32u << 20, &got) && got && fat_save(p, pn, h + (16u << 20), got, fd, ft)) { cat_(t, "\r\npicture="); cat_(t, pn); }
    }
    cat_(t, "\r\nsaver="); cat_(t, L->saver[0] == '*' && L->saver[2] == 'u' ? "sun" : "stars"); cat_(t, "\r\n");
    if (!fat_save(p, "THEME.TXT", t, (u32)strlen_(t), fd, ft)) { copy(msg, "The SD card couldn't be written", sizeof msg); sound_play(SND_ERROR); return; }
    scan(); for (int i = NBUILT; i < n_th; i++) { int q = 0; while (d[q] && d[q] == th[i].dir[q]) q++; if (!d[q] && !th[i].dir[q]) sel = i; }
    if (sel >= top + 8) top = sel - 7;
    copy(msg, "Saved in /halcyon/themes", sizeof msg); sound_play(SND_DING); ui_dirty();
}

/* ---- the window: the list, and a small picture of the chosen one ---- */
#define TW 288
#define TH_ 190
#define LW 112
#define ROWS 8
static void preview(int x, int y, int w, int h, const Theme *t) {
    u16 pal[10]; ui_look_palette(t->desk, t->accent, t->face, t->text, pal); for (int i = 0; i < 10; i++) if (t->mask >> i & 1) pal[i] = t->col[i];
    u16 d1 = pal[0], t1 = pal[2], t2 = pal[3], face = pal[4], sh = pal[6], paper = pal[8], text = pal[9];
    if (t->style == 1 && t->accent == 6 && !(t->mask & 12)) { t1 = RGB(74,120,196); t2 = RGB(120,168,232); }
    if (t->wall == 0) { gfx_vgrad(x, y, w, h * 5 / 8, RGB(24,30,64), RGB(238,156,96)); gfx_vgrad(x, y + h * 5 / 8, w, h - h * 5 / 8, RGB(44,58,96), RGB(20,26,48)); }
    else if (t->wall == 4) { gfx_vgrad(x, y, w, h, RGB(30,14,70), RGB(170,70,170)); for (int i = 0; i < w; i++) gfx_tint(x + i, y + h / 2 - (i * i) / 500, 1, 16, RGB(230,150,255), 10); }
    else if (t->wall == 5) { gfx_vgrad(x, y, w, h, RGB(30,90,170), RGB(110,196,240)); for (int i = 0; i < w; i++) gfx_tint(x + i, y + h - 8 - i / 2, 1, 14, RGB(210,250,200), 9); }
    else gfx_fill(x, y, w, h, d1);
    for (int i = 0; i < 3; i++) { gfx_fill(x + 8, y + 12 + i * 20, 10, 9, i == 1 ? t2 : RGB(240,220,150)); gfx_rect(x + 8, y + 12 + i * 20, 10, 9, text == C_WHITE ? C_BLACK : gfx_mix(text, C_BLACK, 16)); }
    int wx = x + 34, wy = y + 14, ww = w - 48, wh = h - 44, night = text > 0xC000;
    if (t->style) for (int k = 0; k < 4; k++) gfx_tint(wx - k, wy + 2, ww + 2 * k, wh + k - 1, C_BLACK, 3);
    if (t->style == 2) { gfx_blur(wx, wy, ww, 12, 3); gfx_tint(wx, wy, ww, wh, gfx_mix(t2, t1, 10), 15); gfx_tint(wx, wy, ww, 6, C_WHITE, 9); gfx_fill(wx + 2, wy + 12, ww - 4, wh - 14, face); gfx_fill(wx + ww - 16, wy + 1, 13, 6, RGB(214,84,64)); gfx_fill(wx + ww - 34, wy + 1, 17, 6, gfx_mix(t2, C_WHITE, 16)); }
    else if (t->style == 1) { gfx_fill(wx, wy, ww, wh, face); gfx_vgrad(wx, wy, ww, 12, night ? RGB(104,106,116) : RGB(222,222,224), night ? RGB(62,64,72) : RGB(170,170,174)); gfx_disc(wx + 6, wy + 5, 2, RGB(236,88,76)); gfx_disc(wx + 13, wy + 5, 2, RGB(242,184,60)); gfx_disc(wx + 20, wy + 5, 2, RGB(98,190,76)); }
    else { gfx_fill(wx, wy, ww, wh, face); gfx_hgrad(wx + 2, wy + 2, ww - 4, 9, t1, t2); gfx_fill(wx + ww - 9, wy + 3, 6, 6, face); }
    gfx_rect(wx, wy, ww, wh, t->style ? gfx_mix(sh, C_BLACK, 12) : sh);
    gfx_fill(wx + 6, wy + 18, ww - 12, wh - 38, paper); gfx_rect(wx + 6, wy + 18, ww - 12, wh - 38, sh); gfx_text(wx + 11, wy + 22, "Aa Bb 123", text);
    u16 b = t->style ? gfx_mix(face, C_WHITE, night ? 5 : 20) : face; gfx_fill(wx + ww - 36, wy + wh - 15, 30, 11, b); gfx_rect(wx + ww - 36, wy + wh - 15, 30, 11, sh); gfx_text(wx + ww - 27, wy + wh - 13, "OK", text);
    if (t->style == 1) { gfx_tint(x, y, w, 7, C_WHITE, 24); int dw = 84, dx = x + (w - dw) / 2; for (int j = 0; j < 7; j++) gfx_tint(dx + 3 - j / 2, y + h - 7 + j, dw - 6 + j / 2 * 2, 1, RGB(226,230,242), 22); for (int i = 0; i < 6; i++) gfx_fill(dx + 6 + i * 12 + (i > 4) * 3, y + h - 13, 9, 9, i & 1 ? t2 : i > 4 ? RGB(120,130,150) : RGB(236,150,70)); }
    else if (t->style == 2) { gfx_tint(x, y + h - 10, w, 10, gfx_mix(t1, C_BLACK, 12), 18); gfx_tint(x, y + h - 10, w, 4, C_WHITE, 5); gfx_disc(x + 7, y + h - 6, 5, gfx_mix(t1, C_BLACK, 10)); gfx_disc(x + 7, y + h - 5, 3, t2); }
    else { gfx_fill(x, y + h - 10, w, 10, face); gfx_fill(x + 2, y + h - 8, 18, 6, sh); }
}
static void t_draw(int cx, int cy) {
    gfx_fill(cx, cy, TW, TH_, C_FACE); int cur = current();
    gfx_fill(cx + 6, cy + 6, LW, ROWS * 15 + 4, C_PAPER); gfx_bevel(cx + 6, cy + 6, LW, ROWS * 15 + 4, 1);
    for (int r = 0; r < ROWS && top + r < n_th; r++) {
        int i = top + r, y = cy + 8 + r * 15; u16 c = C_TEXT;
        if (i == sel) { gfx_fill(cx + 8, y, LW - 4, 15, C_SEL); c = C_WHITE; }
        gfx_clip(cx + 8, y, LW - 6, 15); if (i == cur) gfx_disc(cx + 14, y + 7, 2, c); gfx_text(cx + 20, y + 4, th[i].name, c); gfx_noclip();
    }
    gfx_button(cx + 6, cy + 134, 54, 15, hot == 1, "Up"); gfx_button(cx + 64, cy + 134, 54, 15, hot == 2, "Down");
    const Theme *t = &th[sel]; int px = cx + 126, py = cy + 6, pw = TW - 132, ph = 116;
    gfx_clip(px, py, pw, ph); preview(px, py, pw, ph, t); gfx_noclip(); gfx_rect(px, py, pw, ph, C_SHADOW);
    char b[72] = ""; cat_(b, t->style == 1 ? "Silver" : t->style == 2 ? "Glass" : "Classic"); cat_(b, " style, by "); cat_(b, t->by);
    gfx_clip(px, cy + 124, pw, 26); gfx_text(px, cy + 126, b, C_TEXT); gfx_text(px, cy + 138, sel == cur ? "In use now" : cur < 0 ? "Your own look is in use" : t->dir[0] ? "From the SD card" : "Built in", C_SHADOW); gfx_noclip();
    gfx_button(cx + 6, cy + 156, 92, 17, hot == 3, "Use this theme"); gfx_button(cx + 102, cy + 156, 78, 17, hot == 4, "Save mine..."); gfx_button(cx + 184, cy + 156, 98, 17, hot == 5, "Change colours");
    gfx_clip(cx + 6, cy + 176, TW - 12, 12); gfx_text(cx + 7, cy + 178, msg[0] ? msg : "More themes go in /halcyon/themes on the card", C_SHADOW); gfx_noclip();
}
static void go(int d) { int n = sel + d; if (n < 0 || n >= n_th) return; sel = n; if (sel < top) top = sel; if (sel >= top + ROWS) top = sel - ROWS + 1; msg[0] = 0; }
void ui_open_look(void);
static void t_press(int x, int y, int btn, int dbl) {
    if (btn) return;
    if (in(x, y, 6, 8, LW, ROWS * 15)) { int i = top + (y - 8) / 15; if (i < n_th) { sel = i; msg[0] = 0; sound_play(SND_CLICK); if (dbl) apply(i); } }
    else if (in(x, y, 6, 134, 54, 15)) { hot = 1; go(-1); }
    else if (in(x, y, 64, 134, 54, 15)) { hot = 2; go(1); }
    else if (in(x, y, 6, 156, 92, 17)) { hot = 3; apply(sel); }
    else if (in(x, y, 102, 156, 78, 17)) { hot = 4; ui_keyboard("Name this theme", cname, 26, 0, save_named); }
    else if (in(x, y, 184, 156, 98, 17)) { hot = 5; ui_open_look(); }
}
static void t_release(void) { hot = -1; }
static void t_scroll(int dx, int dy) { (void)dx; static int acc; acc += dy; while (acc >= 15) { acc -= 15; go(1); } while (acc <= -15) { acc += 15; go(-1); } }
static void t_open(int arg) { (void)arg; msg[0] = 0; scan(); int c = current(); sel = c < 0 ? 0 : c; top = sel >= ROWS ? sel - ROWS + 1 : 0; }
const char *const icon_themes[] = {                               /* a palette of colours and a brush */
"................","....kkkkkk......","..kkhhhhhhkk....",".khhrrhhhhhhk...",".khrrrhhgghhkk..","khhrrhhggghhkok.","khhhhhhgghhkook.","khbbhhhhhhkook..",
"khbbbhhhhkook...","khhbbhhhkook....","khhhhhhknnk.....",".khyyhhknkh.....",".khyyyhkkhhk....","..kkhhhhhkk.....","....kkkkk.......","................"};
const App app_themes = { "Themes", icon_themes, TW, TH_, t_open, t_draw, t_press, 0, t_release, 0, .scroll = t_scroll };
