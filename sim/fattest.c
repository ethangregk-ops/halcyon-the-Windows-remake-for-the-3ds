/* fattest IMAGE DIR NAME TEXT : save TEXT as DIR/NAME with fat.c, on a disk image file */
#include <stdio.h>
#include "../src/common/fat.h"
#include "../src/common/platform.h"
static FILE *img;
int plat_sd_read(u32 lba, u32 n, void *b) { return fseek(img, (long)lba * 512, SEEK_SET) || fread(b, 512, n, img) != n ? -1 : 0; }
int plat_sd_write(u32 lba, u32 n, const void *b) { if (fseek(img, (long)lba * 512, SEEK_SET) || fwrite(b, 512, n, img) != n) return -1; fflush(img); return 0; }
const char *plat_sd_error(void) { return ""; }
extern __SIZE_TYPE__ strlen(const char *); extern int strcmp(const char *, const char *); extern int memcmp(const void *, const void *, __SIZE_TYPE__);
int main(int c, char **v) {
    (void)c; img = fopen(v[1], "r+b"); fseek(img, 0, SEEK_END); u32 secs = (u32)(ftell(img) / 512);
    char e[200]; if (!fat_mount(secs, e, sizeof e)) { printf("0 mount: %s\n", e); return 0; }
    if (!strcmp(v[2], "mkdir")) { int ok = fat_mkdir(v[3], v[4], 0, 0); printf("%d %s\n", ok, ok ? "" : fat_write_error()); return 0; }
    if (!strcmp(v[2], "rename")) { int ok = fat_rename(v[3], v[4]); printf("%d %s\n", ok, ok ? "" : fat_write_error()); return 0; }
    if (!strcmp(v[2], "hide")) { int ok = fat_hide(v[3], v[4][0] == '1'); printf("%d %s\n", ok, ok ? "" : fat_write_error()); return 0; }
    if (!strcmp(v[2], "erase")) { int ok = fat_erase(v[3], v[4][0] == '1'); printf("%d %s\n", ok, ok ? "" : fat_write_error()); return 0; }
    if (!strcmp(v[2], "names")) {                                   /* every name in DIR, and how the file by that name begins */
        static FatEnt l[400]; int n = fat_list(v[3], l, 400);
        for (int i = 0; i < n; i++) { char p[300], b[64] = ""; u32 g = 0, z; snprintf(p, sizeof p, "%s/%s", v[3][1] ? v[3] : "", l[i].name); int ok = fat_read_at(p, 0, b, 63, &g, &z); b[ok ? g : 0] = 0; printf("%s|%s\n", l[i].name, b); }
        return 0;
    }
    if (!strcmp(v[2], "append")) {                                  /* append DIR NAME @file : empty file, then the data in uneven pieces */
        static char d[12 << 20]; FILE *df = fopen(v[5] + 1, "rb"); u32 n = (u32)fread(d, 1, sizeof d, df); fclose(df);
        if (!fat_save(v[3], v[4], "", 0, 0, 0)) { printf("0 %s\n", fat_write_error()); return 0; }
        char path[200]; snprintf(path, sizeof path, "%s/%s", v[3][1] ? v[3] : "", v[4]);
        u32 o = 0, step = 1; while (o < n) { u32 k = n - o < step ? n - o : step; if (!fat_append(path, d + o, k)) { printf("0 %s\n", fat_write_error()); return 0; } o += k; step = step * 3 + 7; if (step > 300000) step = 511; }
        static char b[12 << 20]; u32 got; if (!fat_read(path, b, sizeof b, &got)) { printf("0 read back failed\n"); return 0; }
        printf("1 %u %s\n", got, got == n && !memcmp(b, d, n) ? "same" : "DIFFERENT"); return 0;
    }
    static char data[12 << 20]; const char *src = v[4]; u32 dl = (u32)strlen(v[4]);
    if (v[4][0] == '@') { FILE *df = fopen(v[4] + 1, "rb"); dl = (u32)fread(data, 1, sizeof data, df); fclose(df); src = data; }   /* @file: data from a file */
    int ok = fat_save(v[2], v[3], src, dl, (u16)((46 << 9) | (12 << 5) | 17), (u16)((10 << 11) | (30 << 5)));
    if (!ok) { printf("0 %s\n", fat_write_error()); return 0; }
    static char buf[12 << 20]; u32 got; char path[200]; snprintf(path, sizeof path, "%s/%s", v[2][1] ? v[2] : "", v[3]);
    if (!fat_read(path, buf, sizeof buf, &got)) { printf("0 read back failed\n"); return 0; }
    if (v[4][0] == '@') {                                          /* and in parts, at awkward offsets */
        int bad = 0; static const u32 offs[] = { 0, 1, 511, 512, 513, 4095, 4096, 33333, 65537, 200000 };
        for (int i = 0; i < 10; i++) for (u32 len = 1; len < 300000; len = len * 7 + 3) {
            static char part[300000]; u32 g = 0, size = 0, o = offs[i] % (dl ? dl : 1);
            if (!fat_read_at(path, o, part, len, &g, &size)) { bad = 1; break; }
            u32 want = dl - o < len ? dl - o : len;
            if (size != dl || g != want || memcmp(part, data + o, g)) bad = 1;
        }
        for (u32 o = 0, g = 1; o < dl && g; o += g) {                /* front to back, in uneven steps */
            static char part[70000]; u32 size; if (!fat_read_at(path, o, part, 65000 + o % 3000, &g, &size) || memcmp(part, data + o, g)) { bad = 1; break; }
        }
        printf("1 %u %s\n", got, memcmp(buf, data, got) || got != dl || bad ? "DIFFERENT" : "same"); return 0;
    }
    buf[got] = 0;
    printf("1 %s\n", buf); return 0;
}
