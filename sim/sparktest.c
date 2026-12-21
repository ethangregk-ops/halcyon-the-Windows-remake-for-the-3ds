/* Decodes the video of an .flv with Halcyon's Sorenson decoder; writes raw yuv420p frames
 * (picture size) for comparison with ffmpeg. usage: sparktest in.flv out.yuv [out.pcm] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "flv.h"
#include "spark.h"
#include "mp3.h"
int main(int argc, char **argv) {
    if (argc < 3) return 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) return 2;
    static u8 d[64 << 20]; u32 n = (u32)fread(d, 1, sizeof d, f); fclose(f);
    FILE *o = fopen(argv[2], "wb");
    u32 pos; if (flv_header(d, n, &pos) != 1) { printf("not flv\n"); return 1; }
    u32 need = spark_mem_need(1024, 1024); u8 *mem = malloc(need); spark_init(mem, need);
    FlvTag t; int frames = 0, errs = 0, a = 0;
    while (flv_next(d, n, &pos, &t) == 1) {
        if (t.type == 18) { FlvMeta m = {0}; flv_meta(d + t.off, t.size, &m); printf("meta: %u ms %ux%u\n", m.duration_ms, m.width, m.height); continue; }
        if (t.type == 8) {
            a++;
            if (argc > 3 && (t.first >> 4) == FLV_AF_MP3) {
                static FILE *pf; if (!pf) pf = fopen(argv[3], "wb");
                static s16 pcm[1152 * 2 * 8]; int ch = 1, hz = 0;
                int k = mp3_decode(d + t.off + 1, t.size - 1, pcm, 1152 * 8, &ch, &hz);
                fwrite(pcm, 2, (size_t)k * ch, pf);
                if (a == 1) printf("audio: %d Hz, %d ch\n", hz, ch);
            }
            continue;
        }
        if ((t.first & 15) != 2) { printf("codec %d\n", t.first & 15); continue; }
        SparkFrame fr;
        int key = spark_is_key(d + t.off + 1, t.size - 1);
        if ((key != 0) != ((t.first >> 4) == 1)) printf("frame %d: key mismatch %d vs %d\n", frames, key, t.first >> 4);
        if (!spark_decode(d + t.off + 1, t.size - 1, &fr)) { printf("frame %d: %s\n", frames, spark_error()); errs++; }
        for (int y = 0; y < fr.h; y++) fwrite(fr.y + y * fr.ystride, 1, fr.w, o);
        for (int y = 0; y < fr.h / 2; y++) fwrite(fr.u + y * fr.cstride, 1, fr.w / 2, o);
        for (int y = 0; y < fr.h / 2; y++) fwrite(fr.v + y * fr.cstride, 1, fr.w / 2, o);
        frames++;
    }
    printf("%d frames, %d errors, %d audio tags\n", frames, errs, a);
    fclose(o); return errs != 0;
}
