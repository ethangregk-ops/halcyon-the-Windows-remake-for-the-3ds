/* The app edition's SD card: fat.h on the system's own file calls, so Halcyon never touches the card's structure here.
 * - Halcyon's folder is /halcyon-app on the card: programs still call it /halcyon. The one the .firm edition keeps its
 *   settings in is left alone (and isn't listed).
 * - The Recycle Bin hides things by renaming them (HIDE in front): the system can't change the hidden mark. */
#include "ctr.h"
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#define HIDE ".halcyon-bin."
#define OWN "halcyon-app"
#define PMAX 700
static int mounted; static const char *werr = "";
#define WFAIL(m) do { werr = (m); return 0; } while (0)
int plat_sd_init(SdInfo *i) { i->ok = 1; i->sdhc = 1; i->sectors = 0; i->err[0] = 0; return 1; }
int plat_sd_read(h_u32 l, h_u32 n, void *b) { (void)l; (void)n; (void)b; return -1; }
int plat_sd_write(h_u32 l, h_u32 n, const void *b) { (void)l; (void)n; (void)b; return -1; }
const char *plat_sd_error(void) { return "the app edition reads files only"; }
int fat_mounted(void) { return mounted; }
int fat_table_was_odd(void) { return 0; }
const char *fat_label(void) { return "SD card"; }
const char *fat_kind(void) { return ""; }
h_u32 fat_size_mb(void) { FS_ArchiveResource r; return R_SUCCEEDED(FSUSER_GetSdmcArchiveResource(&r)) ? (h_u32)((u64)r.clusterSize * r.totalClusters >> 20) : 0; }
const char *fat_write_error(void) { return werr; }
int fat_mount(h_u32 s, char *e, int n) {
    (void)s; struct stat st; mounted = stat("sdmc:/", &st) == 0; if (!mounted) { snprintf(e, (size_t)n, "The SD card can't be read"); return 0; }
    if (stat("sdmc:/" OWN, &st)) mkdir("sdmc:/" OWN, 0777); return 1;
}
/* names: Halcyon's font form <-> UTF-8 */
static int to_font(const char *s, char *o, int max) {            /* 0: too long to be shown whole */
    const char *e = s + strlen(s); int n = 0;
    while (s < e) { h_u32 c = utf8_get(&s, e); char f = c < 127 ? (char)c : font_ch(c); if (n >= max - 1) return 0; o[n++] = f ? f : '?'; } o[n] = 0; return 1;
}
static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int same(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if (!a[i] || low((u8)a[i]) != low((u8)b[i])) return 0; return !a[n]; }
static int put(char *o, const char *s, int n) { int l = (int)strlen(o); if (l + n >= PMAX) return 0; memcpy(o + l, s, (size_t)n); o[l + n] = 0; return 1; }
/* one part of a path -> its name on the card. Plain names need no look: the card ignores case itself */
static int part(const char *dir, const char *s, int n, char *o) {
    int plain = 1; for (int i = 0; i < n; i++) if ((u8)s[i] >= 127 || s[i] == '?') plain = 0;
    if (plain) return put(o, s, n);
    DIR *d = opendir(dir); struct dirent *x; int hit = 0; char f[256];
    if (d) { while (!hit && (x = readdir(d))) if (to_font(x->d_name, f, sizeof f) && same(f, s, n)) hit = put(o, x->d_name, (int)strlen(x->d_name)); closedir(d); }
    if (hit) return 1;
    for (int i = 0; i < n; i++) { char t[4]; int k = (u8)s[i] < 127 ? (t[0] = s[i], 1) : font_utf8((u8)s[i], t); if (!put(o, t, k)) return 0; }   /* a new name */
    return 1;
}
static int real(const char *p, char *o, int hidden) {            /* Halcyon's path -> the card's */
    char d[PMAX]; strcpy(o, "sdmc:"); int first = 1;
    for (;;) {
        while (*p == '/' || *p == '\\') p++; if (!*p) break;
        const char *s = p; while (*p && *p != '/' && *p != '\\') p++; int n = (int)(p - s);
        const char *q = p; while (*q == '/' || *q == '\\') q++;
        if ((n == 1 && s[0] == '.') || (n == 2 && s[0] == '.' && s[1] == '.')) return 0;
        strcpy(d, o); if (first) strcat(d, "/"); if (!put(o, "/", 1)) return 0;
        if (hidden && !*q && !put(o, HIDE, sizeof HIDE - 1)) return 0;
        if (first && n == 7 && same("halcyon", s, 7)) { if (!put(o, OWN, sizeof OWN - 1)) return 0; } else if (!part(d, s, n, o)) return 0;
        first = 0;
    }
    if (first) strcat(o, "/"); return 1;
}
/* one file stays open between reads: Video and Music read a little at a time */
static FILE *kf; static char kp[PMAX]; static u32 ksz;
static void let_go(void) { if (kf) fclose(kf); kf = 0; kp[0] = 0; }
static int info(const char *r, FatEnt *e) {
    struct stat st; if (stat(r, &st)) return 0;
    e->dir = S_ISDIR(st.st_mode); e->size = e->dir ? 0 : (h_u32)st.st_size; e->attr = e->dir ? 0x10 : 0x20; e->cluster = 0; return 1;
}
int fat_stat(const char *path, FatEnt *e) {
    char r[PMAX]; if (!mounted || !real(path, r, 0) || !info(r, e)) return 0;
    const char *n = path; for (const char *q = path; *q; q++) if ((*q == '/' || *q == '\\') && q[1]) n = q + 1;
    int k = 0; while (n[k] && n[k] != '/' && k < 63) { e->name[k] = n[k]; k++; } e->name[k] = 0; return 1;
}
int fat_list(const char *path, FatEnt *out, int max) {
    char r[PMAX]; if (!mounted || !real(path, r, 0)) return -1; int root = !strcmp(r, "sdmc:/"), n = 0;
    DIR *d = opendir(r); if (!d) return -1; struct dirent *x;
    while (n < max && (x = readdir(d))) {
        const char *s = x->d_name; if (!strncmp(s, HIDE, sizeof HIDE - 1) || !strcmp(s, ".") || !strcmp(s, "..")) continue;
        if (root && !strcasecmp(s, "halcyon")) continue;                              /* the .firm edition's */
        if (root && !strcasecmp(s, OWN)) s = "halcyon";
        FatEnt *e = &out[n]; if (!to_font(s, e->name, 64)) continue;
        /* the system's own listing has the size and kind already: no second look at each file */
        archive_dir_t *sd = (archive_dir_t *)d->dirData->dirStruct; FS_DirectoryEntry *fe = &sd->entry_data[sd->index];
        if (fe->attributes & FS_ATTRIBUTE_HIDDEN) continue;
        e->dir = (fe->attributes & FS_ATTRIBUTE_DIRECTORY) != 0; e->size = e->dir ? 0 : fe->fileSize > 0xFFFFFFFFu ? 0xFFFFFFFFu : (h_u32)fe->fileSize; e->attr = e->dir ? 0x10 : 0x20; e->cluster = 0; n++;
    }
    closedir(d);
    for (int i = 1; i < n; i++) {                                 /* folders first, then by name */
        FatEnt t = out[i]; int j = i - 1;
        while (j >= 0) { int less = t.dir != out[j].dir ? t.dir : strcasecmp(t.name, out[j].name) < 0; if (!less) break; out[j + 1] = out[j]; j--; }
        out[j + 1] = t;
    }
    return n;
}
int fat_read_at(const char *path, h_u32 off, void *buf, h_u32 max, h_u32 *got, h_u32 *size) {
    *got = 0; char r[PMAX]; if (!mounted || !real(path, r, 0)) return 0;
    if (!kf || strcmp(r, kp)) { let_go(); FatEnt e; if (!info(r, &e) || e.dir) return 0; kf = fopen(r, "rb"); if (!kf) return 0; setvbuf(kf, 0, _IONBF, 0); strcpy(kp, r); ksz = e.size; }
    if (size) *size = ksz; if (off >= ksz) return 1; if (max > ksz - off) max = ksz - off;
    if (fseek(kf, (long)off, SEEK_SET)) { let_go(); return 0; }
    *got = (h_u32)fread(buf, 1, max, kf); if (*got != max) { let_go(); return 0; } return 1;
}
int fat_read(const char *path, void *buf, h_u32 max, h_u32 *got) { h_u32 z; int r = fat_read_at(path, 0, buf, max, got, &z); let_go(); return r; }
static int name_ok(const char *n) {
    int l = (int)strlen(n); if (!l || l > 63 || n[0] == ' ' || n[l - 1] == ' ' || n[l - 1] == '.') return 0;
    for (int i = 0; i < l; i++) if ((u8)n[i] < 32 || strchr("\\/:*?\"<>|", n[i])) return 0; return 1;
}
static int inside(const char *dir, const char *name, char *p) { int l = snprintf(p, PMAX, "%s/%s", dir, name); return l > 0 && l < PMAX; }
/* a file is written beside the old one, which goes only once the new one is whole */
int fat_save(const char *dir, const char *name, const void *data, h_u32 len, h_u16 fd, h_u16 ft) {
    (void)fd; (void)ft; werr = ""; if (!mounted) WFAIL("SD card not mounted"); if (len > (64u << 20)) WFAIL("file too large (64 MB at most)");
    char p[PMAX], r[PMAX], t[PMAX + 8]; FatEnt e; if (!real(dir, r, 0) || !info(r, &e) || !e.dir) WFAIL("folder not found");
    if (!name_ok(name)) WFAIL("that name can't be used"); if (!inside(dir, name, p) || !real(p, r, 0)) WFAIL("the path is too long");
    int have = info(r, &e); if (have && e.dir) WFAIL("a folder already has that name");
    let_go(); snprintf(t, sizeof t, "%s.new~", r); FILE *f = fopen(t, "wb"); if (!f) WFAIL("the file can't be made"); setvbuf(f, 0, _IONBF, 0);
    int ok = !len || fwrite(data, 1, len, f) == len; if (fclose(f)) ok = 0;
    if (!ok) { remove(t); WFAIL("write failed (is the SD card full?)"); }
    if (have && remove(r)) { remove(t); WFAIL("the old file can't be replaced"); }
    if (rename(t, r)) WFAIL("write failed"); return 1;
}
int fat_append(const char *path, const void *data, h_u32 len) {
    werr = ""; char r[PMAX]; FatEnt e; if (!mounted) WFAIL("SD card not mounted"); if (!real(path, r, 0) || !info(r, &e) || e.dir) WFAIL("file not found");
    if (e.size + len < e.size) WFAIL("file too large"); let_go(); FILE *f = fopen(r, "ab"); if (!f) WFAIL("the file can't be opened"); setvbuf(f, 0, _IONBF, 0);
    int ok = !len || fwrite(data, 1, len, f) == len; if (fclose(f)) ok = 0; if (!ok) WFAIL("write failed (is the SD card full?)"); return 1;
}
int fat_mkdir(const char *parent, const char *name, h_u16 fd, h_u16 ft) {
    (void)fd; (void)ft; werr = ""; char p[PMAX], r[PMAX]; FatEnt e; if (!mounted) WFAIL("SD card not mounted"); if (!real(parent, r, 0) || !info(r, &e) || !e.dir) WFAIL("folder not found");
    if (!name_ok(name)) WFAIL("that name can't be used"); if (!inside(parent, name, p) || !real(p, r, 0)) WFAIL("the path is too long");
    if (info(r, &e)) WFAIL("something already has that name"); if (mkdir(r, 0777)) WFAIL("the folder can't be made"); return 1;
}
static int is_own(const char *r) { return !strcmp(r, "sdmc:/") || !strcasecmp(r, "sdmc:/" OWN); }
int fat_rename(const char *path, const char *nn) {
    werr = ""; char r[PMAX], p[PMAX], r2[PMAX]; FatEnt e; if (!mounted) WFAIL("SD card not mounted"); if (!real(path, r, 0) || !info(r, &e)) WFAIL("not found"); if (is_own(r)) WFAIL("Halcyon needs this one");
    if (!name_ok(nn)) WFAIL("that name can't be used (no \\ / : * ? \" < > |, 63 letters at most)");
    int l = (int)strlen(path); while (l && path[l - 1] == '/') l--; while (l && path[l - 1] != '/') l--;
    if (snprintf(p, sizeof p, "%.*s%s", l, path, nn) >= PMAX || !real(p, r2, 0)) WFAIL("the path is too long");
    if (strcasecmp(r, r2) && info(r2, &e)) WFAIL("something already has that name");
    let_go(); if (rename(r, r2)) WFAIL("it can't be renamed"); return 1;
}
int fat_hide(const char *path, int hide) {
    werr = ""; char a[PMAX], b[PMAX]; FatEnt e; if (!mounted) WFAIL("SD card not mounted"); if (!real(path, a, 0) || !real(path, b, 1)) WFAIL("not found"); if (is_own(a)) WFAIL("Halcyon needs this one");
    const char *from = hide ? a : b, *to = hide ? b : a; if (!info(from, &e)) WFAIL(hide ? "not found" : "not in the Recycle Bin");
    if (info(to, &e)) WFAIL(hide ? "one with that name is in the Recycle Bin already" : "something with that name is already there");
    let_go(); if (rename(from, to)) WFAIL("the card couldn't be written"); return 1;
}
static int wipe(char *r, int depth) {                             /* a folder with everything in it */
    FatEnt e; if (!info(r, &e)) return 0; if (!e.dir) return !remove(r); if (depth > 24) return 0;
    for (;;) {                                                    /* the first thing in it goes, until there's none */
        DIR *d = opendir(r); if (!d) return 0; struct dirent *x = readdir(d); int l = (int)strlen(r), ok = 1;
        if (x) ok = put(r, "/", 1) && put(r, x->d_name, (int)strlen(x->d_name)); closedir(d); if (!x) break;
        if (ok) ok = wipe(r, depth + 1); r[l] = 0; if (!ok) return 0;
    }
    return !rmdir(r);
}
int fat_erase(const char *path, int hidden) {
    werr = ""; char r[PMAX]; FatEnt e; if (!mounted) WFAIL("SD card not mounted"); if (!real(path, r, hidden) || !info(r, &e)) WFAIL("not found"); if (is_own(r)) WFAIL("Halcyon needs this one");
    let_go(); if (!wipe(r, 0)) WFAIL("it couldn't all be erased"); return 1;
}
