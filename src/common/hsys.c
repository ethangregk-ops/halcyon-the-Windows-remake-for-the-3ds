#include "hsys.h"
#ifdef HSYS_ADDR
#define hsys_image ((const u8 *)HSYS_ADDR)     /* 3DS: loaded into FCRAM as its own FIRM section */
#else
extern const u8 hsys_image[];                  /* simulator: linked in */
#endif
typedef struct { char name[24]; u32 off, size; } Ent;
static const Ent *ents; static int count;

int hsys_mount(void) {
    const u32 *h = (const u32 *)hsys_image;
    if (hsys_image[0] != 'H' || hsys_image[1] != 'S' || hsys_image[2] != 'Y' || hsys_image[3] != 'S') return 0;
    if (h[1] != 1) return 0;
    count = (int)h[2]; ents = (const Ent *)(hsys_image + 16);
    return 1;
}
int hsys_count(void) { return count; }
const char *hsys_name(int i) { return ents[i].name; }
const char *hsys_data(int i, u32 *size) { if (size) *size = ents[i].size; return (const char *)hsys_image + ents[i].off; }
int hsys_find(const char *n) {
    for (int i = 0; i < count; i++) {
        const char *a = ents[i].name, *b = n;
        while (*a && *a == *b) a++, b++;
        if (!*a && !*b) return i;
    }
    return -1;
}
const char *ini_get(const char *key, const char *def, char *buf, int bufsz) {
    int i = hsys_find("HALCYON.INI"); u32 sz; if (i < 0) return def;
    const char *p = hsys_data(i, &sz), *end = p + sz;
    int kl = strlen_(key);
    while (p < end) {
        const char *ls = p; while (p < end && *p != '\n') p++;
        const char *le = p; if (p < end) p++;
        while (ls < le && (*ls == ' ' || *ls == '\t')) ls++;
        if (ls >= le || *ls == ';' || *ls == '#' || *ls == '[') continue;
        if (le - ls > kl && ls[kl] == '=') {
            int m = 1; for (int k = 0; k < kl; k++) if (ls[k] != key[k]) { m = 0; break; }
            if (!m) continue;
            const char *v = ls + kl + 1; int n = 0;
            while (v < le && *v != '\r' && n < bufsz - 1) buf[n++] = *v++;
            while (n && buf[n - 1] == ' ') n--;
            buf[n] = 0; return buf;
        }
    }
    return def;
}
int ini_int(const char *key, int def) {
    char b[16]; const char *v = ini_get(key, 0, b, sizeof b); if (!v || !*v) return def;
    int r = 0, neg = 0; if (*v == '-') { neg = 1; v++; }
    while (*v >= '0' && *v <= '9') r = r * 10 + (*v++ - '0');
    return neg ? -r : r;
}
