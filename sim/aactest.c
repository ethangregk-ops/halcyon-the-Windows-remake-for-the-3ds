/* aactest IN.aac OUT.raw : decodes ADTS AAC with aac.c into 16-bit PCM */
#include <stdio.h>
#include "../src/common/aac.h"
int main(int c, char **v) {
    (void)c; FILE *f = fopen(v[1], "rb"); static u8 d[16 << 20]; u32 n = (u32)fread(d, 1, sizeof d, f); fclose(f);
    FILE *o = fopen(v[2], "wb"); u32 pos = 0; int frames = 0, bad = 0, ch = 0, hz = 0; static s16 pcm[2048];
    while (pos + 7 <= n) {
        int len = aac_frame_length(d + pos, n - pos);
        if (!len) { pos++; continue; }
        if (pos + (u32)len > n) break;
        int k = aac_decode(d + pos, (u32)len, pcm, &ch, &hz);
        if (k) { fwrite(pcm, 2, (size_t)(k * ch), o); frames++; } else { bad++; static s16 z[2048]; fwrite(z, 2, (size_t)(1024 * (ch ? ch : 2)), o); }
        pos += (u32)len;
    }
    fclose(o); printf("%d frames, %d bad, %d ch, %d Hz\n", frames, bad, ch, hz); return 0;
}
