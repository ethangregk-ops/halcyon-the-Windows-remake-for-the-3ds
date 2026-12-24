/* Runs a program from the Store. See hjs.h. */
#include "hjs.h"
#include "webjs.h"
#include "platform.h"
#include "bsod.h"
#include "fat.h"
#include "sound.h"
#include "text.h"
#include "ui.h"
#include "net.h"
#include "tls.h"
#include "hpiano.h"
#include "../../third_party/quickjs/quickjs.h"
#define HEAP_MAX (14u << 20)
static u8 *area; static JSRuntime *rt; static JSContext *cx;
#include "jsheap.h"
const char *apps_cfg_dir(void); int apps_sd(void); void fat_now(u16 *fd, u16 *ft);
void sound_play_pcm(int slot, const s16 *pcm, u32 n, u32 rate, int vol);
u8 *hjs_mem(u32 kb) { u32 n; u8 *a = webjs_apps(&n); return a ? a + (kb << 10) : 0; }

enum { OFF, RUN, PAUSE, BROKEN, KEY, MAY };             /* KEY: Claude's key is wanted; MAY: may this program use it? */
static int state, in_run, late, leave; static u32 t_end, t_frame;
static char g_id[24], g_name[24], g_ver[12], err1[200], logt[66]; static u32 log_ms;
static u16 *canvas(void) { return (u16 *)(void *)hjs_mem(0); }

static void hnote(const char *m) { logt[0] = 0; cat_(logt, m); log_ms = plat_ms(); }        /* (balloons don't show in full screen) */
/* ---- its file: kept in memory, written a moment later and when it ends ---- */
#define SAVE_MAX (64u << 10)
static char *sv; static u32 sv_n, sv_ms; static int sv_dirty, sv_bad;
static void save_path(char *p, u32 max) { (void)max; p[0] = 0; cat_n(p, 64, "/halcyon/appdata/"); cat_n(p, 64, g_id); cat_n(p, 64, ".SAV"); }
static void save_flush(int now_) {
    if (!sv_dirty || (!now_ && plat_ms() - sv_ms < 3000)) return; sv_dirty = 0; sv_ms = plat_ms(); u16 fd, ft; fat_now(&fd, &ft); FatEnt x; char f[32] = ""; cat_(f, g_id); cat_(f, ".SAV");
    int ok = apps_sd() && (fat_stat("/halcyon", &x) || fat_mkdir("/", "halcyon", fd, ft)) && (fat_stat("/halcyon/appdata", &x) || fat_mkdir("/halcyon", "appdata", fd, ft)) && fat_save("/halcyon/appdata", f, sv, sv_n, fd, ft);
    if (!ok && !sv_bad) { sv_bad = 1; hnote("This program's save couldn't be written to the SD card"); }
}

/* ---- what programs call ---- */
#define FN(n_) static JSValue n_(JSContext *c, JSValueConst t, int n, JSValueConst *a, int m)
#define UNUSED (void)t; (void)n; (void)a; (void)m; (void)c
static int num(JSContext *c, int n, JSValueConst *a, int i, int def, int lo, int hi) {
    double d; if (i >= n || JS_IsUndefined(a[i]) || JS_ToFloat64(c, &d, a[i]) < 0) return def; if (!(d == d)) return def; if (d <= lo) return lo; if (d >= hi) return hi; int v = (int)d; return d < v ? v - 1 : v;
}
static int coord(JSContext *c, int n, JSValueConst *a, int i, int def) { return num(c, n, a, i, def, -2000, 2000); }
/* 0xRRGGBB, "#rrggbb" or "#rgb" */
static u16 colour(JSContext *c, int n, JSValueConst *a, int i, u16 def) {
    if (i >= n || JS_IsUndefined(a[i])) return def; u32 v = 0;
    if (JS_IsString(a[i])) {
        const char *s = JS_ToCString(c, a[i]); if (!s) return def; int k = 0; const char *p = s; if (*p == '#') p++;
        for (; *p && k < 7; p++, k++) { int d = *p >= '0' && *p <= '9' ? *p - '0' : (*p | 32) >= 'a' && (*p | 32) <= 'f' ? (*p | 32) - 'a' + 10 : 0; v = v << 4 | (u32)d; }
        JS_FreeCString(c, s); if (k == 3) v = (v & 0xF00) * 0x1100 | (v & 0xF0) * 0x110 | (v & 15) * 0x11; else if (k != 6) return def;
    } else v = (u32)num(c, n, a, i, 0, 0, 0xFFFFFF);
    return RGB(v >> 16 & 255, v >> 8 & 255, v & 255);
}
/* the drawing goes to a picture of the program's own, never to Halcyon's screens */
static u16 *was_fb; static int ox, oy;
static void begin(int scr) { was_fb = gfx_fb; gfx_fb = canvas(); ox = scr ? BOT_X0 : 0; oy = scr ? BOT_Y0 : 0; gfx_clip(ox, oy, scr ? 320 : 400, 240); }
static void end(void) { gfx_noclip(); gfx_fb = was_fb; }
enum { D_CLEAR, D_FILL, D_BOX, D_LINE, D_DISC, D_CIRCLE, D_ROUND, D_DOT, D_FADE };
FN(c_draw) {
    (void)t; int op = m & 15, scr = m >> 4, v[5]; static const u8 nc[] = { 0, 4, 4, 4, 3, 3, 4, 2, 4 }; int k = nc[op];
    for (int i = 0; i < k; i++) v[i] = coord(c, n, a, i, 0); u16 col = colour(c, n, a, k, op == D_CLEAR ? C_BLACK : C_WHITE), c2 = colour(c, n, a, op == D_ROUND ? 6 : k + 1, col); int x = num(c, n, a, k + 1, op == D_ROUND ? 6 : 16, 0, op == D_FADE ? 32 : 64);
    if (JS_HasException(c)) return JS_EXCEPTION; begin(scr); int X = v[0] + ox, Y = v[1] + oy;
    switch (op) {
        case D_CLEAR: gfx_fill(ox, oy, 400, 240, col); break;
        case D_FILL: if (c2 != col) { int h = v[3] > 480 ? 480 : v[3]; gfx_vgrad(X, Y, v[2], h, col, c2); } else gfx_fill(X, Y, v[2], v[3], col); break;
        case D_BOX: if (v[2] > 0 && v[3] > 0) gfx_rect(X, Y, v[2], v[3], col); break;
        case D_LINE: gfx_line(X, Y, v[2] + ox, v[3] + oy, col); break;
        case D_DISC: { int r = v[2] > 500 ? 500 : v[2], dx = r; if (r < 0) break; for (int dy = 0; dy <= r; dy++) { while (dx * dx + dy * dy > r * r + r) dx--; gfx_hline(X - dx, Y + dy, 2 * dx + 1, col); if (dy) gfx_hline(X - dx, Y - dy, 2 * dx + 1, col); } break; }
        case D_CIRCLE: { int r = v[2] > 500 ? 500 : v[2], q = r, w = 0, e = 1 - r; if (r < 0) break; while (q >= w) { gfx_pixel(X + q, Y + w, col); gfx_pixel(X - q, Y + w, col); gfx_pixel(X + q, Y - w, col); gfx_pixel(X - q, Y - w, col); gfx_pixel(X + w, Y + q, col); gfx_pixel(X - w, Y + q, col); gfx_pixel(X + w, Y - q, col); gfx_pixel(X - w, Y - q, col); w++; if (e < 0) e += 2 * w + 1; else { q--; e += 2 * (w - q) + 1; } } break; }
        case D_ROUND: gfx_round(X, Y, v[2] > 480 ? 480 : v[2], v[3] > 480 ? 480 : v[3], x, col, c2, 0); break;
        case D_DOT: gfx_pixel(X, Y, col); break;
        case D_FADE: gfx_tint(X, Y, v[2], v[3], col, x); break;
    }
    end(); return JS_UNDEFINED;
}
static u32 words(JSContext *c, JSValueConst v, char *o, u32 max) {             /* as the font has it */
    size_t L; const char *s = JS_ToCStringLen(c, &L, v); o[0] = 0; if (!s) return 0; if (L > max - 1) L = max - 1; memcpy(o, s, L); JS_FreeCString(c, s); u32 k = text_to_font(o, (u32)L); o[k] = 0; return k;
}
/* text(words, x, y, colour, size 0-4, align -1 left, 0 middle, 1 right); each \n starts a line; gives the width */
FN(c_text) {
    static char s[1024]; (void)t; if (n < 1) return JS_UNDEFINED; words(c, a[0], s, sizeof s); int z = num(c, n, a, m & 1 ? 1 : 4, 1, 0, 4), widest = 0; u16 col = 0; int x = 0, y = 0, al = -1; if (!(m & 1)) { x = coord(c, n, a, 1, 0); y = coord(c, n, a, 2, 0); col = colour(c, n, a, 3, C_WHITE); al = num(c, n, a, 5, -1, -1, 1); }
    if (JS_HasException(c)) return JS_EXCEPTION; static const u8 gap[5] = { 8, 10, 15, 20, 24 }; if (!(m & 1)) begin(m >> 4);
    for (char *l = s; ; ) { char *e = l; while (*e && *e != '\n') e++; char k = *e; *e = 0; int w = (int)(e - l) * gfx_tw[z]; if (w > widest) widest = w; if (!(m & 1)) gfx_textz(x + ox - (al < 0 ? 0 : al ? w : w / 2), y + oy, l, col, z); *e = k; y += gap[z]; if (!k) break; l = e + 1; }
    if (!(m & 1)) end(); return JS_NewInt32(c, widest);
}
u16 gfx_icon_colour(char ch);
/* sprite(["..rr..", ...], {r: 0xff0000}): the letters are Halcyon's icon colours unless they are given; "." and " " are see-through */
FN(c_sprite) {
    UNUSED; if (n < 1 || !JS_IsObject(a[0])) return JS_ThrowTypeError(c, "sprite() wants a list of rows"); JSValue lv = JS_GetPropertyStr(c, a[0], "length"); int32_t h = 0, w = 0; JS_ToInt32(c, &h, lv); JS_FreeValue(c, lv); if (h < 1 || h > 240) return JS_ThrowRangeError(c, "a sprite has 1 to 240 rows");
    u16 pal[128]; for (int i = 0; i < 128; i++) { pal[i] = gfx_icon_colour((char)i); if (i == '.' || i == ' ') pal[i] = ICON_CLEAR; } if (n > 1 && JS_IsObject(a[1])) for (int i = 33; i < 127; i++) { char k[2] = { (char)i, 0 }; JSValue v = JS_GetPropertyStr(c, a[1], k); if (!JS_IsUndefined(v)) { JSValueConst q[1] = { v }; pal[i] = colour(c, 1, q, 0, 0); if (pal[i] == ICON_CLEAR) pal[i] ^= 1; } JS_FreeValue(c, v); }
    u16 *px = 0; for (int y = 0; y < h; y++) {
        JSValue r = JS_GetPropertyUint32(c, a[0], (u32)y); size_t L; const char *s = JS_ToCStringLen(c, &L, r); JS_FreeValue(c, r); if (!s) { js_free(c, px); return JS_EXCEPTION; }
        if (!y) { w = L > 400 ? 400 : (int)L; if (w) px = js_malloc(c, (size_t)(w * h) * 2); if (!px) { JS_FreeCString(c, s); return w ? JS_EXCEPTION : JS_ThrowRangeError(c, "a sprite's rows are empty"); } }
        for (int x = 0; x < w; x++) px[y * w + x] = x < (int)L && !((u8)s[x] & 128) ? pal[(u8)s[x]] : ICON_CLEAR; JS_FreeCString(c, s);
    }
    JSValue o = JS_NewObject(c); JS_SetPropertyStr(c, o, "w", JS_NewInt32(c, w)); JS_SetPropertyStr(c, o, "h", JS_NewInt32(c, h)); JS_SetPropertyStr(c, o, "px", JS_NewArrayBufferCopy(c, (const u8 *)px, (size_t)(w * h) * 2)); js_free(c, px); return o;
}
static int prop(JSContext *c, JSValueConst o, const char *k) { JSValue v = JS_GetPropertyStr(c, o, k); int32_t i = 0; JS_ToInt32(c, &i, v); JS_FreeValue(c, v); return (int)i; }
/* put(sprite, x, y, scale, flip: 1 across, 2 upside down) */
FN(c_put) {
    (void)t; if (n < 1 || !JS_IsObject(a[0])) return JS_ThrowTypeError(c, "put() wants a sprite"); int x = coord(c, n, a, 1, 0), y = coord(c, n, a, 2, 0), z = num(c, n, a, 3, 1, 1, 32), fl = num(c, n, a, 4, 0, 0, 3), w = prop(c, a[0], "w"), h = prop(c, a[0], "h");
    JSValue b = JS_GetPropertyStr(c, a[0], "px"); size_t L = 0; const u16 *p = JS_IsObject(b) ? (const u16 *)(const void *)JS_GetArrayBuffer(c, &L, b) : 0; if (!p || w < 1 || h < 1 || w > 400 || h > 240 || L < (size_t)(w * h) * 2) { JS_FreeValue(c, b); return JS_HasException(c) ? JS_EXCEPTION : JS_ThrowTypeError(c, "put() wants a sprite"); }
    int W = m ? 320 : 400; begin(m); for (int j = 0; j < h; j++) { int Y = y + j * z; if (Y >= 240 || Y + z <= 0) continue; const u16 *r = p + (fl & 2 ? h - 1 - j : j) * w; for (int i = 0; i < w; i++) { int X = x + i * z; if (X >= W || X + z <= 0) continue; u16 v = r[fl & 1 ? w - 1 - i : i]; if (v == ICON_CLEAR) continue; if (z == 1) gfx_fb[(Y + oy) * VW + X + ox] = v; else gfx_fill(X + ox, Y + oy, z, z, v); } }
    end(); JS_FreeValue(c, b); return JS_UNDEFINED;
}

/* ---- buttons ---- */
static u32 b_held, b_down, b_rep; static int tch, tch_was, tx, ty, pad_x, pad_y; static u32 rep_ms;
static u32 key_of(JSContext *c, int n, JSValueConst *a) {
    static const struct { const char *n; u32 b; } k[] = { { "a", BTN_A }, { "b", BTN_B }, { "x", BTN_X }, { "y", BTN_Y }, { "l", BTN_L }, { "r", BTN_R }, { "up", BTN_UP }, { "down", BTN_DOWN }, { "left", BTN_LEFT }, { "right", BTN_RIGHT }, { "select", BTN_SELECT } };
    if (n < 1) return ~0u; const char *s = JS_ToCString(c, a[0]); if (!s) return 0; u32 r = 0; int L = strlen_(s); for (int i = 0; i < 11; i++) if (strlen_(k[i].n) == L && !mem_cmp(k[i].n, s, L)) r = k[i].b; JS_FreeCString(c, s); return r;
}
FN(c_key) { (void)t; u32 k = key_of(c, n, a); if (JS_HasException(c)) return JS_EXCEPTION; return JS_NewBool(c, ((m == 0 ? b_held : m == 1 ? b_down : b_rep) & k) != 0); }

/* ---- sounds: tone(hertz, ms, loudness 0-100, shape 0 square 1 triangle 2 sine-like 3 noise); tune("C4 E4 G4:2 -", ms a step) ---- */
#define RATE 16000
static s16 tone_buf[RATE]; static int slot;
static void tone(double hz, int ms, int vol, int shape) {
    if (ms < 5) ms = 5; if (ms > 1000) ms = 1000; if (hz < 20) hz = 20; if (hz > 7000) hz = 7000; int k = RATE * ms / 1000, amp = vol * 110; u32 ph = 0, st = (u32)(hz * (4294967296.0 / RATE)), r = 0x1234567; int nv = 0;
    for (int i = 0; i < k; i++) {
        int v, p = (int)(ph >> 16); if (shape == 1) v = p < 32768 ? p * 2 - 32768 : 98303 - p * 2; else if (shape == 2) { int q = p < 32768 ? p - 16384 : 49152 - p; q = q * 2; v = (int)((long long)q * (49152 - (int)((long long)q * q >> 16)) >> 15); if (v > 32767) v = 32767; if (v < -32767) v = -32767; } else if (shape == 3) { if (ph + st < ph) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; nv = (int)(r & 0xFFFF) - 32768; } v = nv; } else v = p < 32768 ? 22000 : -22000;
        int e = i < 32 ? i * 32 : 1024, f = k - i; if (f < k / 2) { int g = (int)((long long)f * 2048 / k); if (g < e) e = g; } tone_buf[i] = (s16)((v * e >> 10) * amp / 11000); ph += st;
    }
    sound_play_pcm(slot, tone_buf, (u32)k, RATE, 100); slot = (slot + 1) & 3;
}
FN(c_tone) { UNUSED; double hz = 440; if (n > 0 && JS_ToFloat64(c, &hz, a[0]) < 0) return JS_EXCEPTION; if (!(hz == hz)) hz = 440; int ms = num(c, n, a, 1, 120, 5, 1000), v = num(c, n, a, 2, 60, 0, 100), s = num(c, n, a, 3, 0, 0, 3); if (JS_HasException(c)) return JS_EXCEPTION; tone(hz, ms, v, s); return JS_UNDEFINED; }
static char tn[2048]; static const char *tn_p; static u32 tn_ms; static int tn_step, tn_vol, tn_shape;
FN(c_tune) { UNUSED; tn_p = 0; if (!m && n > 0) { words(c, a[0], tn, sizeof tn); tn_step = num(c, n, a, 1, 150, 30, 2000); tn_vol = num(c, n, a, 2, 50, 0, 100); tn_shape = num(c, n, a, 3, 1, 0, 3); if (JS_HasException(c)) return JS_EXCEPTION; tn_p = tn; tn_ms = plat_ms(); } return JS_UNDEFINED; }
static void tune_step(void) {
    static const s8 semi[7] = { 9, 11, 0, 2, 4, 5, 7 }; for (int guard = 0; tn_p && (s32)(plat_ms() - tn_ms) >= 0 && guard < 8; guard++) {
        const char *p = tn_p; while (*p == ' ' || *p == '\n') p++; if (!*p) { tn_p = 0; return; } int note = -1, len = 1; char ch = (char)(*p | 32);
        if (ch >= 'a' && ch <= 'g') { note = semi[ch - 'a']; p++; if (*p == '#') { note++; p++; } else if (*p == 'b') { note--; p++; } int o = 4; if (*p >= '0' && *p <= '8') o = *p++ - '0'; note += (o + 1) * 12; } else p++;
        if (*p == ':') { p++; len = 0; while (*p >= '0' && *p <= '9' && len < 64) len = len * 10 + *p++ - '0'; if (len < 1) len = 1; } while (*p && *p != ' ' && *p != '\n') p++; tn_p = p; tn_ms += (u32)(tn_step * len);
        if (note >= 0) { double hz = 8.1757989156; for (int i = 0; i < note; i++) hz *= 1.0594630943592953; int ms = tn_step * len; tone(hz, ms > 1000 ? 1000 : ms, tn_vol, tn_shape); }
    }
}

/* piano.on(key, loud), .off(key), .song(text, from ms), .at(), .hush(), .ready() (0 to 1: call it until it's 1) */
static const char *pn_s;                                     /* the song, while it plays */
FN(c_piano) {
    (void)t; int k = num(c, n, a, 0, -1, -1, 88); switch (m) {
        case 0: hp_on(k, num(c, n, a, 1, 80, 1, 127)); break; case 1: hp_off(k); break; case 3: return JS_NewInt32(c, hp_at()); case 4: hp_hush(); break; case 5: return JS_NewFloat64(c, hp_ready() / 100.0);
        case 2: { if (n < 1) break; size_t L; const char *s = JS_ToCStringLen(c, &L, a[0]); if (!s) return JS_EXCEPTION; int from = num(c, n, a, 1, 0, 0, 3600000); hp_hush(); if (pn_s) JS_FreeCString(c, pn_s); pn_s = s; hp_song(s, (u32)L, (u32)from); }
    } return JS_HasException(c) ? JS_EXCEPTION : JS_UNDEFINED;
}

/* ---- the rest ---- */
FN(c_load) {
    UNUSED; if (!sv_n && !sv_dirty) { char p[64]; save_path(p, sizeof p); u32 got = 0; if (apps_sd() && fat_read(p, sv, SAVE_MAX, &got)) sv_n = got; } if (!sv_n) return JS_NewObject(c); sv[sv_n] = 0;
    JSValue v = JS_ParseJSON(c, sv, sv_n, "save"); if (JS_IsException(v)) { JS_FreeValue(c, JS_GetException(c)); return JS_NewObject(c); } return v;
}
FN(c_save) {
    UNUSED; if (n < 1) return JS_UNDEFINED; JSValue j = JS_JSONStringify(c, a[0], JS_UNDEFINED, JS_UNDEFINED); if (JS_IsException(j)) return j; if (JS_IsUndefined(j)) return j; size_t L; const char *s = JS_ToCStringLen(c, &L, j); JS_FreeValue(c, j); if (!s) return JS_EXCEPTION;
    if (L > SAVE_MAX) { JS_FreeCString(c, s); return JS_ThrowRangeError(c, "save() has room for 64 KB"); } if (L != sv_n || mem_cmp(s, sv, (int)L)) { memcpy(sv, s, L); sv_n = (u32)L; sv_dirty = 1; } JS_FreeCString(c, s); return JS_UNDEFINED;
}
static u32 rnd;
FN(c_random) { UNUSED; int k = num(c, n, a, 0, 2, 1, 1 << 30); static u32 r; if (!r || !(++rnd & 1023)) { u32 q; plat_random((u8 *)&q, 4); r ^= q; if (!r) r = 1; } r ^= r << 13; r ^= r >> 17; r ^= r << 5; return JS_NewInt32(c, (int32_t)((r >> 1) % (u32)k)); }
FN(c_exit) { UNUSED; leave = 1; return JS_UNDEFINED; }
FN(c_log) { UNUSED; if (n > 0) words(c, a[0], logt, sizeof logt); log_ms = plat_ms(); return JS_UNDEFINED; }
/* plain(words): as the font can show them (one column a letter), for breaking lines */
FN(c_plain) { UNUSED; if (n < 1) return JS_NewString(c, ""); size_t L; const char *s = JS_ToCStringLen(c, &L, a[0]); if (!s) return JS_EXCEPTION; char *t2 = js_malloc(c, L * 4 + 8); if (!t2) { JS_FreeCString(c, s); return JS_EXCEPTION; } memcpy(t2 + L * 3 + 4, s, L); JS_FreeCString(c, s); u32 k = text_to_font(t2 + L * 3 + 4, (u32)L), o = 0; for (u32 i = 0; i < k; i++) o += (u32)font_utf8((u8)t2[L * 3 + 4 + i], t2 + o); JSValue v = JS_NewStringLen(c, t2, o); js_free(c, t2); return v; }
static int want_key, cl_no; static char cl_say[120];
/* ---- Claude, for programs with "uses: claude" ----
 * The program makes the request's body and gets the answer's events; Halcyon keeps the key (CLAUDE.CFG), asks you before a program
 * may use it, and makes the connection: always to the one address below. The program never sees the key. */
#define CL_HOST "api.anthropic.com"
#define CL_LINE (60u << 10)
enum { C_NONE, C_WANT, C_GO, C_ON };
static int uses, cl_st, cl_wait, cl_code, cl_loaded; static char cl_key[200], cl_beta[80], cl_ok[200], cl_typed[200]; static u8 *cl_req; static u32 cl_len, cl_ln, cl_t; static JSValue cl_fn; static u8 cl_done, cl_skip;
static char *cl_line(void) { return (char *)hjs_mem(450); }
static int key_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; }
/* a key somewhere in a text (pasted from a mail, say) */
static int find_key(const char *t, char *o) {
    for (const char *p = t; *p; p++) if (!mem_cmp(p, "sk-ant-", 7) && (p == t || !key_char(p[-1]))) { int k = 0; for (; k < 190 && key_char(p[k]); k++) o[k] = p[k]; o[k] = 0; if (k >= 40 && mem_cmp(o, "sk-ant-admin", 12)) return 1; } o[0] = 0; return 0;
}
static void cl_path(char *p) { const char *d = apps_cfg_dir(); p[0] = 0; cat_n(p, 48, d); if (d[1]) cat_n(p, 48, "/"); cat_n(p, 48, "CLAUDE.CFG"); }
static void cl_load(void) {
    if (cl_loaded || !apps_sd()) return; cl_loaded = 1; char p[48]; static char t[600]; u32 n = 0; cl_path(p); if (!fat_read(p, t, sizeof t - 1, &n)) return; t[n] = 0; find_key(t, cl_key);
    for (char *l = t; *l;) { char *e = l; while (*e && *e != '\n') e++; if (!mem_cmp(l, "allow=", 6)) { int k = 0; for (l += 6; l < e && *l != '\r' && k < 198; l++) cl_ok[k++] = *l; cl_ok[k] = 0; } l = *e ? e + 1 : e; } memset(t, 0, sizeof t);
}
static int cl_store(void) { static char t[600]; t[0] = 0; cat_(t, "# The key to your Claude account, for programs you allowed: keep this file private\nkey="); cat_(t, cl_key); cat_(t, "\nallow="); cat_(t, cl_ok); cat_(t, "\n"); u16 fd, ft; fat_now(&fd, &ft); int ok = apps_sd() && fat_save(apps_cfg_dir(), "CLAUDE.CFG", t, (u32)strlen_(t), fd, ft); memset(t, 0, sizeof t); return ok; }
static int cl_allowed(void) { int L = strlen_(g_id); for (const char *p = cl_ok; *p; ) { const char *e = p; while (*e && *e != ',') e++; if (e - p == L && !mem_cmp(p, g_id, L)) return 1; p = *e ? e + 1 : e; } return 0; }
static void cl_drop(void) { if (cl_st == C_ON) http_stream_close(); cl_st = C_NONE; cl_ln = 0; }
/* claude.send(body, then, beta): body is what the Messages API takes; then(event) gets each event of the answer, or {type: "error", status, error} */
FN(c_claude) {
    (void)t; if (m == 1) { cl_drop(); return JS_UNDEFINED; } if (m == 2) { cl_load(); return JS_NewBool(c, cl_key[0] != 0); } if (m == 3) { want_key = 1; return JS_UNDEFINED; }
    if (n < 2 || !JS_IsObject(a[0]) || !JS_IsFunction(c, a[1])) return JS_ThrowTypeError(c, "claude.send(body, function) wants both"); if (cl_st) return JS_ThrowTypeError(c, "claude is still answering: claude.stop() first");
    cl_beta[0] = 0; if (n > 2 && JS_IsString(a[2])) { const char *s = JS_ToCString(c, a[2]); if (!s) return JS_EXCEPTION; int k = 0; for (; s[k] && k < 78 && (key_char(s[k]) || s[k] == ','); k++) cl_beta[k] = s[k]; cl_beta[k] = 0; JS_FreeCString(c, s); }
    JSValue j = JS_JSONStringify(c, a[0], JS_UNDEFINED, JS_UNDEFINED); if (JS_IsException(j)) return j; size_t L; const char *s = JS_ToCStringLen(c, &L, j); JS_FreeValue(c, j); if (!s) return JS_EXCEPTION; if (cl_req) js_free(c, cl_req); cl_req = js_malloc(c, L + 1); if (!cl_req) { JS_FreeCString(c, s); return JS_EXCEPTION; }
    memcpy(cl_req, s, L); cl_len = (u32)L; JS_FreeCString(c, s); JS_FreeValue(c, cl_fn); cl_fn = JS_DupValue(c, a[1]); cl_st = C_WANT; cl_wait = 2; cl_ln = 0; cl_done = cl_skip = 0; return JS_UNDEFINED;
}
/* ask(title, text, then, longest): the keyboard; then(text), or then(null) after Cancel */
static char kb[420], kb_t[40]; static int kb_max; static int kb_state; static JSValue kb_fn;
static void kb_done(int ok) { kb_state = ok ? 2 : 3; }
FN(c_ask) { UNUSED; if (n < 3 || !JS_IsFunction(c, a[2])) return JS_ThrowTypeError(c, "ask(title, text, function) wants a function"); if (kb_state) return JS_UNDEFINED; words(c, a[0], kb_t, sizeof kb_t); kb_max = num(c, n, a, 3, 100, 1, 400); words(c, a[1], kb, (u32)kb_max + 1); if (JS_HasException(c)) return JS_EXCEPTION; kb_fn = JS_DupValue(c, a[2]); kb_state = 1; return JS_UNDEFINED; }

/* ---- running ---- */
static int on_tick(JSRuntime *r, void *o) { (void)r; (void)o; plat_heartbeat++; if ((s32)(plat_ms() - t_end) > 0) late = 1; return late; }
static void broken(void) {
    JSValue e = JS_GetException(cx); err1[0] = 0;
    if (late) cat_(err1, "It stopped answering: one step took more than 5 seconds.");
    else if (JS_IsNull(e) && msz && msz->malloc_size > (HEAP_MAX >> 1)) cat_(err1, "It ran out of memory: a program has 14 MB.");
    else {
        const char *s = JS_ToCString(cx, e); if (s) { int k = 0; for (; s[k] && k < 140; k++) err1[k] = (u8)s[k] < 32 || (u8)s[k] > 126 ? ' ' : s[k]; err1[k] = 0; JS_FreeCString(cx, s); } else { JS_FreeValue(cx, JS_GetException(cx)); cat_(err1, "Something went wrong"); }
        JSValue st = JS_IsObject(e) ? JS_GetPropertyStr(cx, e, "stack") : JS_UNDEFINED; if (JS_IsString(st)) { s = JS_ToCString(cx, st); if (s) { const char *p = s; while (*p && mem_cmp(p, "app.js:", 7)) p++; if (*p) { char l[12]; int k = 0; for (p += 7; *p >= '0' && *p <= '9' && k < 8; p++) l[k++] = *p; l[k] = 0; cat_(err1, " (line "); cat_(err1, l); cat_(err1, ")"); } JS_FreeCString(cx, s); } } JS_FreeValue(cx, st);
    }
    JS_FreeValue(cx, e); state = BROKEN; tn_p = 0; hp_hush(); hp_pause();
}
static int jobs(void) { JSContext *c; for (int k = 0; k < 100000; k++) { int r = JS_ExecutePendingJob(rt, &c); if (!r) return 1; if (r < 0) { broken(); return 0; } } return 1; }
static JSValue g_touch, g_pad;
static void run_call(JSValueConst f, int n, JSValueConst *a) { JSValue r = JS_Call(cx, f, JS_UNDEFINED, n, a); if (JS_IsException(r)) { broken(); return; } JS_FreeValue(cx, r); jobs(); }
/* an event for the program: its JSON */
static void cl_tell(const char *s, u32 n) { JSValue v = JS_ParseJSON(cx, s, n, "claude"); if (JS_IsException(v)) { JS_FreeValue(cx, JS_GetException(cx)); return; } if (JS_IsObject(v) && cl_code != 200) JS_SetPropertyStr(cx, v, "status", JS_NewInt32(cx, cl_code)); JSValue f = JS_DupValue(cx, cl_fn); JSValueConst q[1] = { v }; run_call(f, 1, q); JS_FreeValue(cx, f); JS_FreeValue(cx, v); }
static void cl_fail(int code, const char *kind, const char *m) { static char t[400]; cl_drop(); cl_code = code; t[0] = 0; cat_(t, "{\"type\":\"error\",\"error\":{\"type\":\""); cat_(t, kind); cat_(t, "\",\"message\":\""); int k = strlen_(t); for (; *m && k < 380; m++) if (*m != '"' && *m != '\\' && (u8)*m >= 32 && (u8)*m < 127) t[k++] = *m; t[k] = 0; cat_(t, "\"}}"); cl_tell(t, (u32)strlen_(t)); }
static void cl_step(void) {                                   /* (in the engine: from do_frame) */
    if (cl_no) { cl_no = 0; if (cl_st) cl_fail(0, "not_allowed", "You didn't allow it"); return; }
    if (cl_say[0]) { static char m[120]; memcpy(m, cl_say, sizeof m); cl_say[0] = 0; cl_fail(0, "connection", m); return; }
    if (cl_st != C_ON) return; static char b[4096]; char *l = cl_line();
    for (int g = 0; g < 4 && cl_st == C_ON && state == RUN; g++) {
        int r = http_stream_read((u8 *)b, sizeof b, 1); if (r == -2) { if (plat_ms() - cl_t > 120000) cl_fail(0, "connection", "No answer for two minutes"); break; }
        if (r <= 0) { if (cl_code != 200) { u32 n = cl_ln; int c = cl_code; l[n] = 0; cl_drop(); cl_code = c; u32 i = 0; while (i < n && l[i] != '{') i++; if (i < n) { JSValue v = JS_ParseJSON(cx, l + i, n - i, "claude"); int ok = !JS_IsException(v); if (ok) JS_FreeValue(cx, v); else JS_FreeValue(cx, JS_GetException(cx)); if (ok) { cl_tell(l + i, n - i); break; } } cl_fail(c, "http", "The service answered with an error"); break; }
            int d = cl_done; cl_drop(); if (!d) cl_fail(0, "connection", "The connection was lost in the middle of the answer"); break; }
        cl_t = plat_ms();
        for (int i = 0; i < r && cl_st == C_ON && state == RUN; i++) {
            if (cl_code != 200) { if (cl_ln < CL_LINE - 2) l[cl_ln++] = b[i]; continue; }
            if (b[i] != '\n') { if (cl_ln < CL_LINE - 2) l[cl_ln++] = b[i]; else cl_skip = 1; continue; }
            if (cl_ln && l[cl_ln - 1] == '\r') cl_ln--; u32 n = cl_ln; l[n] = 0; cl_ln = 0; if (cl_skip) { cl_skip = 0; continue; }
            if (n > 6 && !mem_cmp(l, "data:", 5)) { if (!mem_cmp(l + 5, " {\"type\":\"message_stop\"", 23)) cl_done = 1; cl_tell(l + 5, n - 5); if (cl_done) cl_drop(); }
        }
    }
}
static void cl_connect(void) {                                /* (outside the engine: this can take a few seconds) */
    static char h[420]; h[0] = 0; cat_(h, "x-api-key: "); cat_(h, cl_key); cat_(h, "\r\nanthropic-version: 2026-10-21\r\n"); if (cl_beta[0]) { cat_(h, "anthropic-beta: "); cat_(h, cl_beta); cat_(h, "\r\n"); }
    if (!net_cfg.up) { cat_(cl_say, "Not online: join Wi-Fi first"); return; }
    http_stream_take(); static char ref[256]; memcpy(ref, http_stream_referer, 256); http_stream_referer[0] = 0; http_stream_to = 0; http_stream_keep = 0; http_agent = 0; const char *ac = http_accept; http_accept = "text/event-stream, application/json"; int nc = http_no_cookies; http_no_cookies = 1;
    http_stream_body = cl_req; http_stream_blen = cl_len; http_stream_head = h; int st = http_stream_open2(CL_HOST, 443, "/v1/messages", 0, 1, 0);
    memset(h, 0, sizeof h); http_accept = ac; http_no_cookies = nc; memcpy(http_stream_referer, ref, 256); cl_code = st; cl_t = plat_ms(); cl_ln = 0;
    if (st <= 0) { http_stream_close(); cat_(cl_say, tls_cert_failed() ? "The service's certificate isn't trusted (is the clock right?)" : "Can't reach Claude: is the Wi-Fi all right?"); } else cl_st = C_ON;
}
static void set(JSValueConst o, const char *k, JSValue v) { JS_SetPropertyStr(cx, o, k, v); }
static void add(JSValueConst o, const char *name, JSCFunctionMagic *f, int n, int m) { JS_SetPropertyStr(cx, o, name, JS_NewCFunctionMagic(cx, f, name, n, JS_CFUNC_generic_magic, m)); }
static struct { const char *s; u32 n; int ok; u32 dt; } arg;
static void do_open(void *x) {
    (void)x; static const JSMallocFunctions mf = { m_malloc, m_free, m_realloc, h_size }; h_init(); rt = JS_NewRuntime2(&mf, 0); if (!rt) return; JS_SetMaxStackSize(rt, 700 << 10); JS_SetGCThreshold(rt, 1 << 20); JS_SetInterruptHandler(rt, on_tick, 0); cx = JS_NewContext(rt); if (!cx) return;
    JSValue g = JS_GetGlobalObject(cx);
    for (int s = 0; s < 2; s++) {
        JSValue o = JS_NewObject(cx); static const char *const nm[] = { "clear", "fill", "box", "line", "disc", "circle", "round", "dot", "fade" }; for (int i = 0; i < 9; i++) add(o, nm[i], c_draw, 5, s << 4 | i); add(o, "text", c_text, 6, s << 4); add(o, "put", c_put, 5, s);
        set(o, "w", JS_NewInt32(cx, s ? 320 : 400)); set(o, "h", JS_NewInt32(cx, 240)); set(g, s ? "bottom" : "top", o);
    }
    add(g, "sprite", c_sprite, 2, 0); add(g, "textWidth", c_text, 2, 1); add(g, "held", c_key, 1, 0); add(g, "pressed", c_key, 1, 1); add(g, "repeated", c_key, 1, 2); add(g, "tone", c_tone, 4, 0); add(g, "tune", c_tune, 4, 0); add(g, "hush", c_tune, 0, 1);
    add(g, "load", c_load, 0, 0); add(g, "save", c_save, 1, 0); add(g, "random", c_random, 1, 0); add(g, "exit", c_exit, 0, 0); add(g, "log", c_log, 1, 0); add(g, "ask", c_ask, 3, 0); add(g, "plain", c_plain, 1, 0);
    { JSValue o = JS_NewObject(cx); static const char *const nm[] = { "on", "off", "song", "at", "hush", "ready" }; for (int i = 0; i < 6; i++) add(o, nm[i], c_piano, 2, i); set(g, "piano", o); }
    if (uses & USES_CLAUDE) { JSValue o = JS_NewObject(cx); add(o, "send", c_claude, 3, 0); add(o, "stop", c_claude, 0, 1); add(o, "hasKey", c_claude, 0, 2); add(o, "setKey", c_claude, 0, 3); set(g, "claude", o); }
    g_touch = JS_NewObject(cx); g_pad = JS_NewObject(cx); set(g, "touch", JS_DupValue(cx, g_touch)); set(g, "pad", JS_DupValue(cx, g_pad)); set(g_touch, "on", JS_NewBool(cx, 0)); set(g_touch, "start", JS_NewBool(cx, 0)); set(g_touch, "end", JS_NewBool(cx, 0)); set(g_touch, "x", JS_NewInt32(cx, 0)); set(g_touch, "y", JS_NewInt32(cx, 0)); set(g_pad, "x", JS_NewInt32(cx, 0)); set(g_pad, "y", JS_NewInt32(cx, 0));
    { JSValue o = JS_NewObject(cx); set(o, "name", JS_NewString(cx, g_name)); set(o, "version", JS_NewString(cx, g_ver)); set(o, "halcyon", JS_NewString(cx, HALCYON_VER)); set(o, "api", JS_NewInt32(cx, HJS_API)); set(g, "app", o); }
    JS_FreeValue(cx, g); JSValue v = JS_Eval(cx, arg.s, arg.n, "app.js", JS_EVAL_TYPE_GLOBAL); arg.ok = 1; if (JS_IsException(v)) { broken(); return; } JS_FreeValue(cx, v); jobs();
}
static void do_frame(void *x) {
    (void)x; JS_UpdateStackTop(rt); JSValue g = JS_GetGlobalObject(cx), f = JS_GetPropertyStr(cx, g, "frame"); JS_FreeValue(cx, g);
    if (kb_state >= 2) { JSValue fn = kb_fn, s = JS_NULL; if (kb_state == 2) { static char u[1300]; int k = 0; for (int i = 0; kb[i] && k < 1290; i++) k += font_utf8((u8)kb[i], u + k); u[k] = 0; s = JS_NewString(cx, u); } kb_state = 0; kb_fn = JS_UNDEFINED; JSValueConst q[1] = { s }; run_call(fn, 1, q); JS_FreeValue(cx, fn); JS_FreeValue(cx, s); }
    set(g_touch, "on", JS_NewBool(cx, tch)); set(g_touch, "start", JS_NewBool(cx, tch && !tch_was)); set(g_touch, "end", JS_NewBool(cx, !tch && tch_was)); set(g_touch, "x", JS_NewInt32(cx, tx)); set(g_touch, "y", JS_NewInt32(cx, ty)); tch_was = tch;
    set(g_pad, "x", JS_NewFloat64(cx, pad_x / 1024.0)); set(g_pad, "y", JS_NewFloat64(cx, pad_y / 1024.0));
    if (state == RUN) cl_step();
    if (state == RUN) { if (JS_IsFunction(cx, f)) { JSValue d = JS_NewInt32(cx, (int32_t)arg.dt); JSValueConst q[1] = { d }; run_call(f, 1, q); } else if (!JS_IsException(f) && !tn_p && !kb_state) { state = BROKEN; err1[0] = 0; cat_(err1, "This program has no frame() function, so there is nothing to show."); } }
    JS_FreeValue(cx, f);
}
static void enter(void (*fn)(void *)) { t_end = plat_ms() + 5000; late = 0; in_run = 1; plat_js_call(fn, 0); in_run = 0; }

/* ---- on the screens ---- */
static int hot = -1, menu_on;
static const char *copied(void) { u32 n; return ui_clip_get(&n); }
static const char *b2(void) { static char k[200]; int ok = state == KEY && find_key(copied(), k); memset(k, 0, sizeof k); return ok ? "Use the key I copied" : 0; }
static void words_at(const char *s, int lines) { for (int l = 0; l < lines && *s; l++) { char t[38]; int k = 0, sp = 0; while (s[k] && k < 36) { if (s[k] == ' ') sp = k; k++; } if (s[k] && sp) k = sp; memcpy(t, s, (u32)k); t[k] = 0; gfx_text(BOT_X0 + 52, BOT_Y0 + 62 + l * 11, t, C_TEXT); s += k; while (*s == ' ') s++; } }
static void button(int i, const char *t) { gfx_button(BOT_X0 + 70, BOT_Y0 + 92 + i * 34, 180, 26, hot == i, t); }
static void draw(void) {
    gfx_noclip(); const u16 *p = canvas(); for (int y = 0; y < 240; y++) memcpy(gfx_fb + y * VW, p + y * VW, 800); gfx_fill(0, 240, VW, 240, C_BLACK); for (int y = 240; y < 480; y++) memcpy(gfx_fb + y * VW + BOT_X0, p + y * VW + BOT_X0, 640);
    if (logt[0] && plat_ms() - log_ms < 5000) { gfx_fill(0, 228, 400, 12, C_BLACK); gfx_text(4, 230, logt, RGB(255,230,90)); }
    if (state == RUN) return; gfx_tint(BOT_X0, BOT_Y0, 320, 240, C_BLACK, 18); int h = 170; gfx_fill(BOT_X0 + 40, BOT_Y0 + 34, 240, h, C_FACE); gfx_bevel(BOT_X0 + 40, BOT_Y0 + 34, 240, h, 0); gfx_textc(BOT_X0 + 40, BOT_Y0 + 44, 240, g_name, C_TEXT);
    if (state == PAUSE) { gfx_textc(BOT_X0 + 40, BOT_Y0 + 62, 240, "Paused", C_SHADOW); button(0, "Carry on"); button(1, "Start again"); button(2, "Close"); return; }
    if (state == KEY) { words_at(b2() ? "This needs your own Claude key." : "This needs your own Claude key (Help > Store says how to get one).", 2); if (b2()) button(0, b2()); button(1, "Type the key"); button(2, "Not now"); return; }
    if (state == MAY) { words_at("May this app talk to Claude with your key? What you ask is paid by your Claude account.", 3); button(1, "Yes, it may"); button(2, "No"); return; }
    words_at(err1, 6);
    button(1, "Start again"); button(2, "Close");
}
static const char *g_src; static u32 g_n;
static void stop(void) { cl_drop(); hp_hush(); hp_pause(); save_flush(1); state = OFF; tn_p = 0; kb_state = 0; ui_fullscreen(0); ui_dirty(); }
static int boot(void) {
    err1[0] = logt[0] = 0; b_held = b_down = b_rep = 0; tch = tch_was = 0; kb_state = 0; kb_fn = JS_UNDEFINED; cl_drop(); cl_fn = JS_UNDEFINED; cl_req = 0; cl_say[0] = 0; cl_no = want_key = 0; hp_hush(); hp_pause(); pn_s = 0; tn_p = 0; leave = 0; hot = -1; sv_bad = 0; memset(canvas(), 0, 400 * 480 * 2);
    state = RUN; arg.s = g_src; arg.n = g_n; arg.ok = 0; enter(do_open); if (!arg.ok) { state = OFF; return 0; } t_frame = plat_ms(); return 1;
}
static void got_key(const char *k) { cl_key[0] = 0; cat_(cl_key, k); memset(cl_typed, 0, sizeof cl_typed); if (!cl_store()) hnote("The key couldn't be saved on the SD card"); state = RUN; b_held = ~0u; t_frame = plat_ms(); sound_play(SND_DING); ui_dirty(); }
static void typed_key(int ok) { static char k[200]; if (ok && find_key(cl_typed, k)) got_key(k); else if (ok) { hnote("Not a whole key: it starts with sk-ant- and has about 100 letters"); sound_play(SND_ERROR); } ui_dirty(); }
static void pick(int i) {
    sound_play(SND_CLICK); ui_dirty();
    if (state == KEY) { static char k[200]; if (!i && find_key(copied(), k)) got_key(k); else if (i == 1) { cl_typed[0] = 0; ui_keyboard("Claude key (sk-ant-...)", cl_typed, 190, 0, typed_key); } else if (i == 2) { cl_no = 1; state = RUN; b_held = ~0u; } return; }
    if (state == MAY) { if (i == 1) { if (strlen_(cl_ok) + strlen_(g_id) < 196) { if (cl_ok[0]) cat_(cl_ok, ","); cat_(cl_ok, g_id); } cl_store(); } else cl_no = 1; state = RUN; b_held = ~0u; t_frame = plat_ms(); return; }
    if (i == 2) stop(); else if (i == 1) { save_flush(1); if (!boot()) stop(); } else if (!i && state == PAUSE) { state = RUN; t_frame = plat_ms(); b_held = ~0u; } ui_dirty(); }
static int at_button(int x, int y) { x -= BOT_X0 + 70; y -= BOT_Y0 + 92; if (x < 0 || x >= 180 || y < 0 || y % 34 >= 26 || y / 34 > 2) return -1; return (state == BROKEN || state == MAY || (state == KEY && !b2())) && y < 34 ? -1 : y / 34; }
static void pause(void) { if (state == RUN) { state = PAUSE; hp_pause(); hot = -1; menu_on = 0; tn_p = 0; save_flush(1); sound_play(SND_CLICK); ui_dirty(); } else if (state == PAUSE) pick(0); else stop(); }
static void place(int x, int y) { tx = x - BOT_X0; ty = y - BOT_Y0; if (tx < 0) tx = 0; if (tx > 319) tx = 319; if (ty < 0) ty = 0; if (ty > 239) ty = 239; }
static void f_press(int x, int y) { if (!ui_full_touch) return; if (state == RUN) { tch = 1; tch_was = 0; place(x, y); } else { menu_on = 1; hot = at_button(x, y); } }
static void f_drag(int x, int y) { if (state == RUN) { if (tch) place(x, y); } else if (menu_on) hot = at_button(x, y); }
static void f_release(int x, int y) { (void)x; (void)y; tch = 0; if (state != RUN && menu_on) { int h = hot; menu_on = 0; hot = -1; if (h >= 0) pick(h); } }
static void f_keys(u32 d, u32 held, int cx_, int cy_) {
    if (state != RUN) { if (d & BTN_START) pause(); else if (!ui_full_touch && (d & BTN_A)) pick(state == PAUSE ? 0 : 1); else if (d & BTN_B) { if (state == PAUSE) pick(0); else if (state == BROKEN) stop(); else pick(2); } return; }
    if (d & BTN_START) { pause(); return; }
    if (ui_full_touch) held &= ~BTN_A; held &= ~BTN_START; u32 fresh = held & ~b_held; b_down = fresh; u32 ms = plat_ms(); b_rep = fresh; if (fresh) rep_ms = ms + 350; else if (held && (s32)(ms - rep_ms) >= 0) { b_rep = held; rep_ms = ms + 80; } b_held = held;
    pad_x = cx_ < -1024 ? -1024 : cx_ > 1024 ? 1024 : cx_; pad_y = cy_ < -1024 ? -1024 : cy_ > 1024 ? 1024 : cy_; arg.dt = ms - t_frame; if (arg.dt > 100) arg.dt = 100; t_frame = ms;
    enter(do_frame); hp_step(); tune_step(); save_flush(0); if (leave) { stop(); return; } if (kb_state == 1 && state == RUN) { kb_state = 4; ui_keyboard(kb_t, kb, kb_max, 0, kb_done); }
    if (state == RUN && want_key) { want_key = 0; cl_load(); state = KEY; }
    if (state == RUN && cl_st == C_WANT && !--cl_wait) { cl_load(); cl_wait = 1; if (!cl_key[0]) state = KEY; else if (!cl_allowed()) state = MAY; else { cl_st = C_GO; cl_connect(); } if (state != RUN) { hot = -1; menu_on = 0; tch = 0; } }
    ui_dirty();
}
static const UiFull full = { draw, f_press, f_drag, f_release, f_keys, pause };
int hjs_start(const char *src, u32 n, const char *id, const char *name, const char *version, int uses_) {
    if (!webjs_ok() || !hjs_mem(0)) return 0; area = hjs_mem(2048); sv = (char *)hjs_mem(384); sv_n = 0; sv_dirty = 0; g_src = src; g_n = n; uses = uses_;
    g_id[0] = g_name[0] = g_ver[0] = 0; cat_(g_id, id); cat_(g_name, name); cat_(g_ver, version); if (!boot()) return 0; ui_fullscreen(&full); ui_hold = 1; return 1;
}
