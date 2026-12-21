/* imagetest FILE MAXW MAXH OUT.ppm : decode with image.c and write the result */
#include <stdio.h>
#include <stdlib.h>
#include "../src/common/image.h"
void *plat_heap(u32 *size) { static u8 *h; if (!h) h = malloc(96u << 20); *size = 96u << 20; return h; }
int main(int c, char **v) {
    (void)c; static u8 in[1 << 25]; static u16 out[4096 * 4096];
    FILE *f = fopen(v[1], "rb"); u32 n = (u32)fread(in, 1, sizeof in, f); fclose(f);
    ImageInfo inf; int ok = image_decode(in, n, out, atoi(v[2]), atoi(v[3]), &inf);
    if (!ok) { printf("0 %s\n", image_error()); return 0; }
    printf("1 %d %d %d %d %s\n", inf.w, inf.h, inf.src_w, inf.src_h, inf.format);
    f = fopen(v[4], "wb"); fprintf(f, "P6\n%d %d\n255\n", inf.w, inf.h);
    for (int i = 0; i < inf.w * inf.h; i++) { u16 p = out[i]; unsigned char b[3] = { (u8)((p >> 11) << 3 | (p >> 13)), (u8)(((p >> 5) & 63) << 2 | ((p >> 9) & 3)), (u8)((p & 31) << 3 | ((p >> 2) & 7)) }; fwrite(b, 1, 3, f); }
    fclose(f); return 0;
}
