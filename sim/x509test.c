/* Drives x509.c: x509test HOST YYYYMMDD [-t ROOT.der]... CERT.der...   (leaf first)
 * Prints "1 <root label>" or "0 <reason>". */
#include <stdio.h>
#include "../src/common/x509.h"
extern int strcmp(const char *, const char *); extern unsigned long strtoul(const char *, char **, int);
static u8 store[4][8192], msg[65536];
static u32 rd(const char *path, u8 *b, u32 max) { FILE *f = fopen(path, "rb"); if (!f) return 0; u32 n = (u32)fread(b, 1, max, f); fclose(f); return n; }
int main(int argc, char **argv) {
    u32 now[2] = { (u32)strtoul(argv[2], 0, 10), 120000 }, off = 3; int nt = 0;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-t")) { u32 n = rd(argv[++i], store[nt], 8192); if (!x509_trust_der(store[nt++], n)) { printf("0 bad trust root\n"); return 0; } continue; }
        u32 n = rd(argv[i], msg + off + 3, sizeof msg - off - 3);
        msg[off] = (u8)(n >> 16); msg[off + 1] = (u8)(n >> 8); msg[off + 2] = (u8)n; off += 3 + n;
    }
    u32 t = off - 3; msg[0] = (u8)(t >> 16); msg[1] = (u8)(t >> 8); msg[2] = (u8)t;
    static Cert leaf;
    int ok = x509_check_chain(msg, off, argv[1], now[0] ? now : 0, &leaf);
    printf("%d %s\n", ok, ok ? x509_root() : x509_error());
    return 0;
}
