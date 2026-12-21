/* inflatetest MODE IN OUT : MODE z (zlib) / g (gzip) / r (raw). Writes the decoded bytes. */
#include <stdio.h>
#include <stdlib.h>
#include "../src/common/inflate.h"
int main(int c, char **v) {
    static u8 in[1 << 24], out[1 << 25]; FILE *f = fopen(v[2], "rb"); u32 n = (u32)fread(in, 1, sizeof in, f); fclose(f);
    u32 max = c > 4 ? (u32)atoi(v[4]) : sizeof out;
    int r = v[1][0] == 'z' ? zlib_decode(in, n, out, max) : v[1][0] == 'g' ? gzip_decode(in, n, out, max) : inflate_raw(in, n, out, max, 0);
    printf("%d\n", r); if (r > 0) { f = fopen(v[3], "wb"); fwrite(out, 1, (size_t)r, f); fclose(f); }
    return 0;
}
