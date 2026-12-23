/* mp4test FILE OUT.yuv - reads an MP4 the way Video does (mp4.c, h264.c) and writes its pictures in showing order.
 * mp4test fuzz FILE SEED N - the same on N damaged copies: nothing may be read or written outside the memory given. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mp4.h"
#include "h264.h"
static u8 *d; static u32 n; static Mp4 m; static Mp4Sample *sm[2]; static u32 ns[2]; static u32 maxs;
static void put(int t, const Mp4Sample *s) { if (ns[t] < maxs) sm[t][ns[t]++] = *s; }
static int walk(void) {                                       /* both tracks' samples, from any layout */
    u32 at = 0, ty, h, z; int moov = 0, plain = 0; memset(&m, 0, sizeof m); ns[0] = ns[1] = 0;
    while (at < n && mp4_box(d + at, n - at, &ty, &h, &z) > 0) {
        if (!z || z > n - at) z = n - at;
        if (h > z) break;
        if (ty == MP4_FCC('m','o','o','v')) { if (!mp4_moov(&m, d + at + h, z - h)) return 0; moov = 1; plain = !m.parts; }
        if (ty == MP4_FCC('m','o','o','f') && moov) mp4_part(&m, d + at + h, z - h, at, -1, put);
        if (ty == MP4_FCC('s','i','d','x')) { static Mp4Part p[4096]; u32 du; int k = mp4_sidx(d + at + h, z - h, at + z, p, 4096, &du); if (k < 0 || k > 4096) abort(); }
        at += z;
    }
    if (plain) for (int t = 0; t < 2; t++) { Mp4Sample s; u32 k = 0; while (k++ < maxs && mp4_next(&m, t, &s)) put(t, &s); }
    return moov;
}
static int up(const void *a, const void *b) { u32 x = *(const u32 *)a, y = *(const u32 *)b; return x < y ? -1 : x > y; }
int main(int c, char **v) {
    int fuzz = c > 2 && !strcmp(v[1], "fuzz"); FILE *f = fopen(v[fuzz ? 2 : 1], "rb"); if (!f) return 1;
    fseek(f, 0, 2); u32 size = (u32)ftell(f); rewind(f); u8 *file = malloc(size); if (fread(file, 1, size, f) != size) return 1; fclose(f);
    maxs = 40000; sm[0] = malloc(maxs * sizeof(Mp4Sample)); sm[1] = malloc(maxs * sizeof(Mp4Sample)); u8 fr[16];
    u32 M = 10u << 20; u8 *mem = malloc(M);
    if (fuzz) {
        srand((unsigned)atoi(v[3])); u32 idx[400], ni = 0;    /* damage the indexes, where it matters */
        for (u32 i = 4; i + 4 < size && ni < 400; i++) if (!memcmp(file + i, "moov", 4) || !memcmp(file + i, "moof", 4) || !memcmp(file + i, "sidx", 4)) idx[ni++] = i - 4;
        for (int r = 0; r < atoi(v[4]); r++) {
            n = rand() % 8 ? size : 64 + (u32)rand() % size; if (n > size) n = size; d = malloc(n); memcpy(d, file, n);
            for (int k = 1 + rand() % 12; k; k--) { u32 at = (ni ? idx[rand() % ni] : 0) + (u32)rand() % 1500, val = rand() % 3 ? (u32)rand() : (u32)(rand() % 2 ? 0xFFFFFFFFu : 0); if (at + 4 <= n) { if (rand() % 2) d[at] = (u8)val; else memcpy(d + at, &val, 4); } }
            if (walk()) for (int t = 0; t < 2; t++) for (u32 i = 0; i < ns[t] && i < 60; i++) { if (sm[t][i].size <= n && sm[t][i].off <= n - sm[t][i].size && sm[t][i].size) { volatile u8 q = d[sm[t][i].off]; (void)q; } if (t) mp4_adts(&m.t[1], sm[1][i].size, fr); }
            if (m.t[0].kind == 1) { h264_init(mem, M); h264_config(m.t[0].cfg, m.t[0].cfgn); }
            free(d);
        }
        printf("%s damaged files, no trouble\n", v[4]); return 0;
    }
    d = file; n = size; if (!walk()) { printf("FAIL: no index\n"); return 1; }
    h264_init(mem, M); if (!h264_config(m.t[0].cfg, m.t[0].cfgn)) { printf("FAIL: settings: %s\n", h264_error()); return 1; }
    FILE *o = fopen(v[2], "wb"); u32 N = ns[0], *pts = malloc(N * 4 + 4), shown = 0, bad = 0; for (u32 i = 0; i < N; i++) pts[i] = sm[0][i].pts;
    qsort(pts, N, 4, up);
    for (u32 i = 0; i < N; i++) {
        const Mp4Sample *s = &sm[0][i]; if (s->off + s->size > n || h264_decode(d + s->off, s->size, s->pts, 0) != 1) bad++;
        for (;; shown++) {                                    /* in showing order, each as soon as it is there */
            u32 k = 0; while (shown < N && k <= i && sm[0][k].pts != pts[shown]) k++;
            if (shown >= N || k > i) break;
            SparkFrame p; u32 at; if (!h264_show(pts[shown], &p, &at)) { bad++; continue; } if (at != pts[shown]) bad++;
            for (int y = 0; y < p.h; y++) fwrite(p.y + y * p.ystride, 1, (size_t)p.w, o);
            for (int y = 0; y < p.h / 2; y++) fwrite(p.u + y * p.cstride, 1, (size_t)p.w / 2, o);
            for (int y = 0; y < p.h / 2; y++) fwrite(p.v + y * p.cstride, 1, (size_t)p.w / 2, o); }
    }
    fclose(o); u32 sb = 0, k = 0; for (; k < ns[1]; k++) { sb += sm[1][k].size; if (!mp4_adts(&m.t[1], sm[1][k].size, fr)) bad++; }
    printf("%u pictures, %u sound frames, %u sound bytes, %u bad; last picture %u ms, last sound %u ms\n", N, ns[1], sb, bad, N ? pts[N - 1] : 0, ns[1] ? sm[1][ns[1] - 1].pts : 0); return bad != 0;
}
