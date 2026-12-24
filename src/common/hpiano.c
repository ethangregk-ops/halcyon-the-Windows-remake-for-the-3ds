/* The piano. See hpiano.h. */
#include "hpiano.h"
#include "hjs.h"
#include "platform.h"
#include "bsod.h"
#include "sound.h"
#define R 22050
#define RING 16384
#define NS 30                                               /* every third key has a string; the others borrow its neighbour's, a little faster or slower */
#define NV 40
#define BLK 64
extern double sin(double), cos(double), exp(double); int sound_level(void);
static s16 *mem(void) { return (s16 *)(void *)hjs_mem(16384); }          /* 6 MB */
static u32 off[NS + 1]; static int made, on_; static s16 *ring; static u32 wr, zeroed;
typedef struct { const s16 *p; u32 pos, len, step; s32 l, r, lp, a, env; int key, going, left; } Voice; static Voice v[NV];
static const char *sg, *sg_e, *sg_p; static u32 sg_at, sg_next; static int sg_on;

static u32 length(int i) { double s = 5.2 * exp(-0.0578 * i); if (s < 1.1) s = 1.1; return (u32)(s * R); }
/* Three strings, a little out of tune with each other, each a row of overtones (stretched, as a stiff wire's are) that ring and die away:
 * the higher, the sooner; and the thud of the hammer. An overtone is a turning point that shrinks: a few multiplications a sample. */
static void make(int i) {
    float *mix = (float *)(void *)(mem() + (5u << 19)); int k = (int)length(i), key = 3 * i + 1; s16 *o = mem() + off[i]; float hz = (float)(27.5 * exp(0.0577622650 * key)), oct = (float)(key - 39) / 12.0f; memset(mix, 0, (u32)k * sizeof(float));
    float bend = (float)(0.00030 * exp(0.60 * (double)oct)), ring_ = (float)(5.5 * exp(-0.50 * (double)oct)), bright = 1.0f - 0.12f * oct; if (bright < 0.5f) bright = 0.5f;
    static const float tune[3] = { 1.0f, 1.0007f, 0.9991f }, much[3] = { 1.0f, 0.6f, 0.45f }, slow[3] = { 1.0f, 2.1f, 0.55f }; int strings = key < 10 ? 1 : key < 24 ? 2 : 3;
    for (int n = 1; n <= 26; n++) {
        float f = hz * (float)n * (1.0f + bend * (float)(n * n) * 0.5f); if (f > R * 0.44f) break;
        double hit = sin(3.14159265 * n / 7.7); float a = (float)((0.06 + (hit < 0 ? -hit : hit)) * exp(-0.30 * (n - 1) / (double)bright)), t60 = ring_ / (1.0f + 0.22f * (float)(n - 1) + f * 0.00015f); if (hz < 130 && n < 3) a *= n == 1 ? 0.35f : 0.7f;
        for (int s = 0; s < strings && (!s || n < 10); s++) {
            double w = 6.283185307 * f * tune[s] / R; float q = (float)exp(-6.9 / ((double)(t60 * slow[s]) * R)), c = (float)cos(w) * q, z = (float)sin(w) * q, x = a * much[s], y = 0;
            for (int at = 0; at < k; at += 512) { int e = at + 512 < k ? at + 512 : k; for (int j = at; j < e; j++) { float g = x * c - y * z; y = x * z + y * c; x = g; mix[j] += y; } if (x * x + y * y < 2e-8f) break; }
        }
        plat_heartbeat++;
    }
    u32 rn = 0x5EED1234; float p = 0, lp = 0, th = 0.5f; for (int j = 0; j < 1400; j++) { rn ^= rn << 13; rn ^= rn >> 17; rn ^= rn << 5; p += ((float)(int)(rn & 0xFFFF) / 32768.0f - 1.0f - p) * 0.14f; lp += (p - lp) * 0.25f; mix[j] += lp * th; th *= 0.9955f; }
    float top = 0.001f; for (int j = 0; j < k; j++) { float m = mix[j] < 0 ? -mix[j] : mix[j]; if (m > top) top = m; } float g = 31000.0f / top; int out = k / 5;
    for (int j = 0; j < k; j++) { float m = mix[j] * g; if (j < 20) m *= (float)j / 20.0f; if (k - j < out) m *= (float)(k - j) / (float)out; o[j] = (s16)m; }
}
int hp_ready(void) { if (made < NS) { if (!made) for (int i = 0; i < NS; i++) off[i + 1] = off[i] + length(i); make(made++); } return made * 100 / NS; }

static void quiet(void) { for (int i = 0; i < NV; i++) v[i].p = 0; }
void hp_hush(void) { sg_on = 0; for (int i = 0; i < NV; i++) if (v[i].p) v[i].going = 1; }
static void hit(int key, int loud, int left) {               /* left: samples until the key comes up; 0: until hp_off */
    if (key < 0 || key > 87) return; if (loud < 1) loud = 1; if (loud > 127) loud = 127; while (made < NS) hp_ready(); int b = -1; u32 far = 0;
    for (int i = 0; i < NV; i++) if (v[i].p && v[i].key == key) v[i].going = 2;            /* the same string again: the old sound goes */
    for (int i = 0; i < NV && b < 0; i++) if (!v[i].p) b = i; if (b < 0) for (int i = 0; i < NV; i++) { u32 w = (v[i].pos >> 8) + (v[i].going ? 1u << 22 : 0); if (w >= far) { far = w; b = i; } }
    int s = key / 3; Voice *q = &v[b]; static const u32 st[3] = { 61858, 65536, 69433 }; q->p = mem() + off[s]; q->len = length(s) - 2; q->pos = 0; q->step = st[key - 3 * s] >> 4; q->key = key; q->going = 0; q->left = left; q->env = 32768; q->lp = 0;
    float f = (float)loud / 127.0f; int g = (int)(f * f * 9000.0f * (key < 30 ? 1.15f : 1.0f)) + 60, pan = (key - 44) * 2; q->l = g * (128 - pan) >> 7; q->r = g * (128 + pan) >> 7; q->a = 70 + loud * 186 / 127 + key / 4; if (q->a > 256) q->a = 256;     /* harder is brighter too */
}
void hp_on(int key, int loud) { hit(key, loud, 0); }
void hp_off(int key) { if (key > 69) return; for (int i = 0; i < NV; i++) if (v[i].p && v[i].key == key && !v[i].left && !v[i].going) v[i].going = 1; }   /* (the highest strings have no dampers) */

/* a song: for each note, the time since the one before (5 ms steps), the key, how loud, how long: one letter each (tools/mksong.py) */
static int val(char c) { int k = (u8)c - 35; if (c > 39) k--; if (c > 92) k--; return k < 0 ? 0 : k > 89 ? 89 : k; }
static int gap(void) { if (sg_p >= sg_e) return -1; int k = val(*sg_p++); if (k == 89) { if (sg_e - sg_p < 2) return -1; k = val(sg_p[0]) * 90 + val(sg_p[1]); sg_p += 2; } return k; }
static int note(int play) {                                  /* the next one, now; 0: there are no more */
    if (sg_e - sg_p < 3) return 0; int key = val(sg_p[0]), loud = val(sg_p[1]) * 127 / 89, d = val(sg_p[2]); sg_p += 3; static u16 len[90]; if (!len[0]) for (int i = 0; i < 90; i++) len[i] = (u16)(30.0 * exp(0.0677 * i)); if (play) hit(key, loud, (int)((u32)len[d] * (R / 50) / 20) + 1); int g = gap(); if (g < 0) { sg_p = sg_e; return 0; } sg_next += (u32)g * 441 / 4; return 1;
}
void hp_song(const char *s, u32 n, u32 from) {
    hp_hush(); sg = sg_p = s; sg_e = s + n; sg_at = (u32)((unsigned long long)from * R / 1000); sg_next = 0; int g = gap(); if (g < 0) return; sg_next = (u32)g * 441 / 4; while (sg_next + 1000 < sg_at) if (!note(0)) return; sg_on = 1;
}
int hp_at(void) { if (!sg_on) return -1; u32 late = on_ ? wr - plat_stream_pos() : 0, a = sg_at > late ? sg_at - late : 0; return (int)((unsigned long long)a * 1000 / R); }

static s32 bl[BLK], br[BLK];
/* Loudness. A piano's chords are many times louder than its single notes, so left alone it has to be quiet all the time. Everything is made louder,
 * and what comes out too loud is turned down again, smoothly: the turning down begins a block (3 ms) before the loud note does. On the
 * speakers the lowest rumble goes first: they can't play it, and it would only take room. */
#define BOOST 8
#define FROM 8000
static s32 pl[BLK], pr[BLK], g_now = 32768; static u32 env; static s32 hl, hr; static int small;
static u32 root(u32 v) { u32 q = 0, b = 1u << 30; while (b > v) b >>= 2; while (b) { if (v >= q + b) { v -= q + b; q = (q >> 1) + b; } else q >>= 1; b >>= 2; } return q; }
static s16 fit(s32 x) { if (x > 28000) x = 28000 + (x - 28000) / 6; else if (x < -28000) x = -28000 + (x + 28000) / 6; return (s16)(x > 32700 ? 32700 : x < -32700 ? -32700 : x); }
static void master(void) {                                   /* bl, br -> the ring, one block late */
    u32 top = 0; for (int j = 0; j < BLK; j++) {
        if (small) { hl += (bl[j] * 256 - hl) >> 5; hr += (br[j] * 256 - hr) >> 5; bl[j] -= hl >> 8; br[j] -= hr >> 8; }        /* below 110 Hz or so */
        bl[j] *= BOOST; br[j] *= BOOST; u32 a = (u32)(bl[j] < 0 ? -bl[j] : bl[j]), b = (u32)(br[j] < 0 ? -br[j] : br[j]); if (a > top) top = a; if (b > top) top = b;
    }
    env -= env >> 7; if (top > env) env = top; s32 g = 32768; if (env > FROM) { g = (s32)root((u32)(((unsigned long long)FROM << 30) / env)); if ((unsigned long long)env * (u32)g >> 15 > 30000) g = (s32)((30000ull << 15) / env); }
    s32 to = g < g_now ? g : g_now + ((g - g_now) >> 3); for (int j = 0; j < BLK; j++, wr++) { s32 k = g_now + (to - g_now) * (j + 1) / BLK; u32 q = wr % RING; ring[q] = fit((s32)((long long)pl[j] * k >> 15)); ring[RING + q] = fit((s32)((long long)pr[j] * k >> 15)); }
    g_now = to; memcpy(pl, bl, sizeof pl); memcpy(pr, br, sizeof pr);
}
static void block(void) {
    if (sg_on) { while (sg_next <= sg_at) if (!note(1)) { sg_next = 0xFFFFFFFFu; break; } sg_at += BLK; }
    memset(bl, 0, sizeof bl); memset(br, 0, sizeof br); int any = 0;
    for (int i = 0; i < NV; i++) {
        Voice *q = &v[i]; if (!q->p) continue; any = 1; if (q->left && (q->left -= BLK) <= 0) { q->left = 0; if (q->key <= 69 && !q->going) q->going = 1; }
        if (q->going) { q->env = q->env * (q->going == 2 ? 25000 : 31300) >> 15; if (q->env < 60) { q->p = 0; continue; } }
        s32 l = q->l * q->env >> 15, r = q->r * q->env >> 15, lp = q->lp, a = q->a; u32 pos = q->pos, st = q->step; const s16 *p = q->p;
        for (int j = 0; j < BLK; j++) { u32 k = pos >> 12; if (k >= q->len) { q->p = 0; break; } s32 x = p[k], y = p[k + 1]; x += (y - x) * (s32)(pos & 4095) >> 12; lp += (x - lp) * a >> 8; bl[j] += lp * l >> 15; br[j] += lp * r >> 15; pos += st; }
        q->pos = pos; q->lp = lp;
    }
    if (sg_on && sg_next == 0xFFFFFFFFu && !any) sg_on = 0;
    master();
}
void hp_pause(void) { if (on_) plat_stream_stop(); on_ = 0; quiet(); }
void hp_step(void) {
    int busy = sg_on; for (int i = 0; i < NV; i++) if (v[i].p) busy = 1; if (!busy) { if (on_ && wr < plat_stream_pos()) { plat_stream_stop(); on_ = 0; } return; } if (made < NS) return;
    if (!on_) { void music_yield(void); void netaudio_yield(void); void video_yield(void); music_yield(); netaudio_yield(); video_yield(); int lv = sound_level() * 5 / 4; ring = plat_stream_start(R, 1, RING, lv > 100 ? 100 : lv); if (!ring) { quiet(); sg_on = 0; return; } on_ = 1; wr = zeroed = 0; env = 0; g_now = 32768; hl = hr = 0; memset(pl, 0, sizeof pl); memset(pr, 0, sizeof pr); small = plat_audio_out(-1) != 2; }
    u32 now = plat_stream_pos(), to = now + (sg_on ? R / 10 : R / 20); if (wr < now) wr = now + 256; for (int g = 0; wr < to && g < 80; g++) block();
    if (zeroed < wr) zeroed = wr; while (zeroed < wr + RING / 2) { ring[zeroed % RING] = ring[RING + zeroed % RING] = 0; zeroed++; }      /* if we come late, silence rather than an echo */
    plat_stream_commit();
}
