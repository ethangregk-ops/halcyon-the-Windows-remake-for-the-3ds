/* Halcyon FAT16/FAT32: reading with long file names; writing limited to small files (fat_save). No exFAT. */
#include "text.h"
#include "fat.h"
#include "platform.h"

static int mounted, fat32;
static u32 part_lba, fat_lba, data_lba, root_lba, root_secs, root_clus, spc, clusters, total_secs, nfats_, fatsz_, fsinfo_lba;
static char label[12] = "";
static u8 sec[512] __attribute__((aligned(4)));
static u32 sec_lba = 0xFFFFFFFF;
static u8 fatsec[512] __attribute__((aligned(4)));
static u32 fatsec_lba = 0xFFFFFFFF;

static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static void copy_err(char *e, int n, const char *s) { int i = 0; while (s[i] && i < n - 1) { e[i] = s[i]; i++; } e[i] = 0; }
static void read_err(char *e, int n, const char *s) {        /* message + driver detail on the next lines */
    copy_err(e, n, s); int i = 0; while (e[i]) i++;
    const char *d = plat_sd_error();
    if (d && d[0] && i < n - 2) { e[i++] = '\n'; while (*d && i < n - 1) e[i++] = *d++; e[i] = 0; }
}
static int load(u32 lba) {
    if (lba == sec_lba) return 1;
    if (plat_sd_read(lba, 1, sec)) { sec_lba = 0xFFFFFFFF; return 0; }
    sec_lba = lba; return 1;
}
static int is_fat_vbr(const u8 *s) {
    return (s[0] == 0xEB || s[0] == 0xE9) && le16(s + 11) == 512 && s[13] && s[510] == 0x55 && s[511] == 0xAA;
}

int fat_mounted(void) { return mounted; }
const char *fat_label(void) { return label; }
const char *fat_kind(void) { return fat32 ? "FAT32" : "FAT16"; }
u32 fat_size_mb(void) { return total_secs / 2048; }

static int odd_table;
int fat_table_was_odd(void) { return odd_table; }
static void hexb(char *o, u32 v, int digits) { while (*o) o++; for (int i = digits - 1; i >= 0; i--) *o++ = "0123456789ABCDEF"[(v >> (i * 4)) & 15]; *o = 0; }
static void app(char *o, const char *s) { while (*o) o++; while ((*o++ = *s++)); }

int fat_mount(u32 card_sectors, char *e, int en) {
    mounted = 0; odd_table = 0; sec_lba = fatsec_lba = 0xFFFFFFFF;
    if (!card_sectors) card_sectors = 0xFFFFFFFF;
    if (!load(0)) { read_err(e, en, "Can't read sector 0"); return 0; }
    part_lba = 0;
    if (!is_fat_vbr(sec)) {
        if (sec[510] != 0x55 || sec[511] != 0xAA) { copy_err(e, en, "No partition table"); return 0; }
        u8 ent[16]; int have_ent = 0;
        for (int i = 0; i < 4; i++) {
            const u8 *p = sec + 446 + i * 16; u8 t = p[4];
            if (t == 0x07) { copy_err(e, en, "exFAT/NTFS: reformat as FAT32"); return 0; }
            if (t == 0xEE) { copy_err(e, en, "GPT disk: use an MBR (DOS) partition"); return 0; }
            if (t == 0x0B || t == 0x0C || t == 0x04 || t == 0x06 || t == 0x0E) {
                if (!have_ent) { memcpy(ent, p, 16); have_ent = 1; }
                u32 st = le32(p + 8);
                if (st && st < card_sectors) { part_lba = st; break; }
            }
        }
        /* Validate: the partition must start inside the card and hold a FAT boot sector. */
        u32 probe_lba = part_lba; int probe_read = -1; u8 probe[16];
        if (part_lba) {
            probe_read = load(part_lba);
            if (probe_read) { memcpy(probe, sec, 3); probe[3] = sec[11]; probe[4] = sec[12]; probe[5] = sec[13]; probe[6] = sec[510]; probe[7] = sec[511];
                              probe[8] = sec[0x52]; probe[9] = sec[0x53]; probe[10] = sec[0x36]; }
            if (!probe_read || !is_fat_vbr(sec)) part_lba = 0;
        }
        if (!part_lba) {
            /* Table missing or implausible: look for the boot sector where formatters put it. */
            static const u32 cand[] = { 2048, 8192, 32768, 65536, 16384, 4096, 63, 128, 0x40000 };
            for (unsigned k = 0; k < sizeof cand / sizeof *cand && !part_lba; k++)
                if (cand[k] < card_sectors && load(cand[k]) && is_fat_vbr(sec)) part_lba = cand[k];
            if (part_lba) odd_table = 1;
        }
        if (!part_lba && probe_read == 0) {          /* the partition's first sector would not read */
            e[0] = 0; app(e, "Boot sector read failed\n"); app(e, plat_sd_error()); return 0;
        }
        if (!part_lba && probe_read == 1) {          /* it read, but is not a FAT boot sector */
            e[0] = 0; app(e, "Sector "); hexb(e, probe_lba, 8); app(e, " not FAT");
            app(e, "\nJmp "); for (int i = 0; i < 3; i++) hexb(e, probe[i], 2);
            app(e, " BPS "); hexb(e, probe[3] | probe[4] << 8, 4); app(e, " SPC "); hexb(e, probe[5], 2);
            app(e, "\nSig "); hexb(e, probe[6], 2); hexb(e, probe[7], 2); app(e, " ID ");
            for (int i = 8; i < 11; i++) { char ch[2] = { (char)(probe[i] >= 32 && probe[i] < 127 ? probe[i] : '.'), 0 }; app(e, ch); }
            return 0;
        }
        if (!part_lba) {
            e[0] = 0;
            copy_err(e, en, have_ent ? "Partition table looks wrong" : "No FAT partition found");
            if (have_ent && en > 96) {
                app(e, "\nEnt "); for (int i = 4; i < 12; i++) { hexb(e, ent[i], 2); if (i == 4 || i == 7) app(e, " "); }
                app(e, "\nCard "); hexb(e, card_sectors, 8); app(e, " sec");
            }
            return 0;
        }
        if (!load(part_lba)) { read_err(e, en, "Can't read boot sector"); return 0; }
        if (!is_fat_vbr(sec)) {
            if (sec[3] == 'E' && sec[4] == 'X') copy_err(e, en, "exFAT: reformat as FAT32");
            else copy_err(e, en, "Bad FAT boot sector");
            return 0;
        }
    }
    spc = sec[13];
    u32 rsv = le16(sec + 14), nfats = sec[16], rootents = le16(sec + 17);
    total_secs = le16(sec + 19) ? le16(sec + 19) : le32(sec + 32);
    u32 fatsz = le16(sec + 22) ? le16(sec + 22) : le32(sec + 36);
    root_secs = (rootents * 32 + 511) / 512;
    fat_lba = part_lba + rsv;
    root_lba = fat_lba + nfats * fatsz;
    data_lba = root_lba + root_secs;
    if (total_secs <= data_lba - part_lba) { copy_err(e, en, "Bad FAT boot sector"); return 0; }
    clusters = (total_secs - (data_lba - part_lba)) / spc;
    if (clusters < 4085) { copy_err(e, en, "FAT12 not supported"); return 0; }
    fat32 = clusters >= 65525 || le16(sec + 22) == 0;        /* FAT32 has no 16-bit FAT size */
    root_clus = fat32 ? le32(sec + 44) : 0;
    nfats_ = nfats; fatsz_ = fatsz; fsinfo_lba = fat32 && le16(sec + 48) && le16(sec + 48) < rsv ? part_lba + le16(sec + 48) : 0;
    const u8 *lb = sec + (fat32 ? 71 : 43);
    int n = 11; while (n && lb[n - 1] == ' ') n--;
    for (int i = 0; i < n; i++) label[i] = (char)lb[i]; label[n] = 0;
    if (!n || (n == 7 && label[0] == 'N' && label[2] == ' ')) { label[0] = 'S'; label[1] = 'D'; label[2] = 0; }   /* "NO NAME" */
    mounted = 1;
    return 1;
}

static u32 next_cluster(u32 c) {
    u32 off = fat32 ? c * 4 : c * 2, lba = fat_lba + off / 512;
    if (lba != fatsec_lba) { fatsec_lba = 0xFFFFFFFF; if (plat_sd_read(lba, 1, fatsec)) return 0x0FFFFFFF; fatsec_lba = lba; }
    if (fat32) return le32(fatsec + off % 512) & 0x0FFFFFFF;
    u32 v = le16(fatsec + off % 512); return v >= 0xFFF8 ? 0x0FFFFFFF : v;
}
static int eoc(u32 c) { return c < 2 || c >= 0x0FFFFFF8 || c >= clusters + 2; }
static u32 clus_lba(u32 c) { return data_lba + (c - 2) * spc; }

/* Iterate the entries of a directory (cluster 0 = FAT16 fixed root). */
typedef int (*EntFn)(const FatEnt *e, void *ctx);
/* where the entry handed to a walk_dir callback lives: its short entry and long-name pieces */
typedef struct { u32 lba[21]; u8 k[21]; int n; } Slots;
static Slots cur_slots;
/* A name the font can't show whole (letters it hasn't got, or more than 63) gets a "~" and four digits made from the
 * full name, before its ending: two such files in one folder keep names of their own, and the names can be used
 * for a copy. cur_old is what such a name used to be here: things in the Recycle Bin are written down that way. */
static char cur_old[64];
static int short_lfn(const u16 *lfn, char *o) {
    int L = 0, n = 0, cut = 0, dot = -1; u32 h = 2166136261u;
    for (; L < 260 && lfn[L] && lfn[L] != 0xFFFF; L++) { h = (h ^ lfn[L]) * 16777619u; if (lfn[L] == '.') dot = L; }
    for (int i = 0; i < L; i++) {
        char f = lfn[i] < 127 ? (char)lfn[i] : font_ch(lfn[i]); if (!f) f = '?'; if (i < 63) cur_old[n++] = f;
        if (lfn[i] >= 127 && (f == '?' || f == '/' || f == '"' || f == '<' || f == '>')) { cut = 1; f = '_'; }
        if (i < 63) o[i] = f;
    }
    cur_old[n] = 0; if (L <= 63 && !cut) return L;
    char tail[16]; int t = 0; h ^= h >> 16; tail[t++] = '~'; for (int i = 12; i >= 0; i -= 4) tail[t++] = "0123456789ABCDEF"[h >> i & 15];
    if (dot > 0 && L - dot <= 9) for (int i = dot; i < L; i++) { char f = lfn[i] < 127 ? (char)lfn[i] : font_ch(lfn[i]); tail[t++] = !f || (lfn[i] >= 127 && (f == '?' || f == '/' || f == '"' || f == '<' || f == '>')) ? '_' : f; }
    else dot = L;
    n = dot < 63 - t ? dot : 63 - t; for (int i = 0; i < t; i++) o[n++] = tail[i];
    return n;
}
static int walk_dir(u32 clus, EntFn fn, void *ctx) {
    Slots lfs; lfs.n = 0;
    u16 lfn[260]; int lfn_ok = 0; u8 lfn_sum = 0;
    u32 c = clus;
    if (!clus && fat32) c = root_clus;
    for (int guard = 0; guard < 8192; guard++) {           /* (a damaged card can have a folder that goes round in a circle) */
        u32 lba, nsec;
        if (!clus && !fat32) { lba = root_lba; nsec = root_secs; }
        else { if (eoc(c)) return 1; lba = clus_lba(c); nsec = spc; }
        for (u32 s = 0; s < nsec; s++) {
            if (!load(lba + s)) return 0;
            for (int k = 0; k < 16; k++) {
                const u8 *d = sec + k * 32;
                if (d[0] == 0) return 1;
                if (d[0] == 0xE5) { lfn_ok = 0; continue; }
                if (d[11] == 0x0F) {                       /* long-name fragment */
                    int ord = d[0] & 0x3F; if (ord < 1 || ord > 20) { lfn_ok = 0; continue; }
                    if (d[0] & 0x40) { lfn_ok = 1; lfn_sum = d[13]; lfs.n = 0; for (int i = 0; i < 260; i++) lfn[i] = 0xFFFF; }
                    if (!lfn_ok || d[13] != lfn_sum) { lfn_ok = 0; continue; }
                    if (lfs.n < 20) { lfs.lba[lfs.n] = lba + s; lfs.k[lfs.n++] = (u8)k; }
                    static const u8 pos[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
                    for (int i = 0; i < 13; i++) lfn[(ord - 1) * 13 + i] = le16(d + pos[i]);
                    continue;
                }
                if (d[11] & 0x08) { lfn_ok = 0; continue; }  /* volume label */
                FatEnt e; int n = 0;
                u8 sum = 0; for (int i = 0; i < 11; i++) sum = (u8)(((sum & 1) << 7) + (sum >> 1) + d[i]);
                int has_lfn = lfn_ok && sum == lfn_sum;
                if (has_lfn) {
                    n = short_lfn(lfn, e.name);
                } else {
                    cur_old[0] = 0;
                    /* byte 12 case flags (bit 3: lowercase name, bit 4: lowercase extension) */
                    int lb = d[12] & 0x08, le = d[12] & 0x10;
                    for (int i = 0; i < 8 && d[i] != ' '; i++) { char ch = (char)(i == 0 && d[0] == 0x05 ? 0xE5 : d[i]); e.name[n++] = (lb && ch >= 'A' && ch <= 'Z') ? ch + 32 : ch; }
                    if (d[8] != ' ') { e.name[n++] = '.'; for (int i = 8; i < 11 && d[i] != ' '; i++) { char ch = (char)d[i]; e.name[n++] = (le && ch >= 'A' && ch <= 'Z') ? ch + 32 : ch; } }
                }
                e.name[n] = 0; lfn_ok = 0;
                if (e.name[0] == '.' && (e.name[1] == 0 || (e.name[1] == '.' && e.name[2] == 0))) continue;
                e.dir = (d[11] & 0x10) != 0; e.attr = d[11];
                cur_slots = lfs; if (!has_lfn) cur_slots.n = 0;
                cur_slots.lba[cur_slots.n] = lba + s; cur_slots.k[cur_slots.n] = (u8)k; lfs.n = 0;
                e.cluster = (fat32 ? (u32)le16(d + 20) << 16 : 0) | le16(d + 26);
                e.size = le32(d + 28);
                u32 save = sec_lba;
                if (!fn(&e, ctx)) return 1;
                if (!load(save)) return 0;                 /* callback may have moved the cache */
            }
        }
        if (!clus && !fat32) return 1;
        c = next_cluster(c);
    }
    return 1;
}

static int ieq(const char *a, const char *b, int bn) {
    int i = 0;
    for (; i < bn; i++) {
        char x = a[i], y = b[i];
        if (!x) return 0;
        if (x >= 'a' && x <= 'z') x -= 32; if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y) return 0;
    }
    return a[i] == 0;
}
typedef struct { const char *name; int len; FatEnt found; int hit, hidden; Slots at; } FindCtx;
static int find_cb(const FatEnt *e, void *v) {
    FindCtx *f = v;
    if (((e->attr & 2) != 0) != f->hidden) return 1;
    if (ieq(e->name, f->name, f->len)) { f->found = *e; f->hit = 1; f->at = cur_slots; return 0; }
    if (!f->hit && cur_old[0] && ieq(cur_old, f->name, f->len)) { f->found = *e; f->hit = 2; f->at = cur_slots; }   /* (unless another has that very name) */
    return 1;
}
/* Resolve "/A/B/C" -> entry. The root is a synthetic directory with cluster 0. Hidden entries
 * (things in the Recycle Bin) are skipped, except the last part when want_hidden is set. */
static Slots res_at; static u32 res_parent;
static int resolve2(const char *path, FatEnt *out, int want_hidden);
static int resolve(const char *path, FatEnt *out) { return resolve2(path, out, 0); }
static int resolve2(const char *path, FatEnt *out, int want_hidden) {
    FatEnt cur; cur.dir = 1; cur.attr = 0x10; cur.cluster = 0; cur.size = 0; cur.name[0] = 0;
    const char *p = path;
    for (;;) {
        while (*p == '/' || *p == '\\') p++;
        if (!*p) { *out = cur; return 1; }
        if (!cur.dir) return 0;
        const char *s = p; while (*p && *p != '/' && *p != '\\') p++;
        FindCtx f; f.name = s; f.len = (int)(p - s); f.hit = 0;
        { const char *q = p; while (*q == '/' || *q == '\\') q++; f.hidden = want_hidden && !*q; }
        if (!walk_dir(cur.cluster, find_cb, &f) || !f.hit) return 0;
        res_parent = cur.cluster; res_at = f.at;
        cur = f.found;
    }
}

typedef struct { FatEnt *out; int max, n; } ListCtx;
static int list_cb(const FatEnt *e, void *v) { ListCtx *l = v; if (e->attr & 2) return 1; if (l->n < l->max) l->out[l->n++] = *e; return l->n < l->max; }
int fat_list(const char *path, FatEnt *out, int max) {
    if (!mounted) return -1;
    FatEnt d; if (!resolve(path, &d) || !d.dir) return -1;
    ListCtx l; l.out = out; l.max = max; l.n = 0;
    if (!walk_dir(d.cluster, list_cb, &l)) return -1;
    /* folders first, then case-insensitive name order (Shell sort: a camera folder can have a thousand pictures) */
    for (int gap = l.n > 700 ? 701 : l.n > 130 ? 132 : l.n > 20 ? 23 : 1; gap; gap = gap == 701 ? 132 : gap == 132 ? 23 : gap == 23 ? 4 : gap == 4 ? 1 : 0)
    for (int i = gap; i < l.n; i++) {
        FatEnt t = out[i]; int j = i - gap;
        while (j >= 0) {
            int less;
            if (t.dir != out[j].dir) less = t.dir;
            else { const char *a = t.name, *b = out[j].name; while (*a && (*a | 32) == (*b | 32)) a++, b++; less = (*a | 32) < (*b | 32); }
            if (!less) break;
            out[j + gap] = out[j]; j -= gap;
        }
        out[j + gap] = t;
    }
    return l.n;
}

int fat_read(const char *path, void *buf, u32 max, u32 *got) {
    *got = 0;
    if (!mounted) return 0;
    FatEnt f; if (!resolve(path, &f) || f.dir) return 0;
    u32 left = f.size < max ? f.size : max, c = f.cluster, csize = spc * 512;
    u8 *o = buf;
    while (left && !eoc(c)) {
        /* read whole sectors straight into the caller's buffer; the tail via the cache */
        u32 n = left < csize ? left : csize, whole = n / 512;
        if (whole && plat_sd_read(clus_lba(c), whole, o)) return 0;
        if (n % 512) { if (!load(clus_lba(c) + whole)) return 0; memcpy(o + whole * 512, sec, n % 512); }
        o += n; left -= n; *got += n;
        c = next_cluster(c);
    }
    return 1;
}

/* Part of a file: up to max bytes from byte offset `off` (for files too big to read whole).
 * Remembers where it was in the cluster chain, so reading a file front to back stays quick. */
int fat_read_at(const char *path, u32 off, void *buf, u32 max, u32 *got, u32 *size) {
    *got = 0;
    if (!mounted) return 0;
    FatEnt f; if (!resolve(path, &f) || f.dir) return 0;
    if (size) *size = f.size;
    if (off >= f.size) return 1;
    u32 left = f.size - off; if (left > max) left = max;
    u32 csize = spc * 512, ci = off / csize, within = off % csize;
    static u32 k_first = 0xFFFFFFFF, k_idx, k_clus;                  /* the chain position of the last call */
    u32 c, idx;
    if (k_first == f.cluster && k_idx <= ci) { c = k_clus; idx = k_idx; } else { c = f.cluster; idx = 0; }
    while (idx < ci && !eoc(c)) { c = next_cluster(c); idx++; }
    u8 *o = buf;
    while (left && !eoc(c)) {
        k_first = f.cluster; k_idx = idx; k_clus = c;
        u32 n = csize - within; if (n > left) n = left;
        u32 lba = clus_lba(c) + within / 512, so = within % 512, done = 0;
        if (so) { if (!load(lba)) return 0; u32 k = 512 - so; if (k > n) k = n; memcpy(o, sec + so, k); done = k; lba++; }
        u32 whole = (n - done) / 512;
        if (whole && plat_sd_read(lba, whole, o + done)) return 0;
        done += whole * 512;
        if (done < n) { if (!load(lba + whole)) return 0; memcpy(o + done, sec, n - done); done = n; }
        o += n; left -= n; *got += n; within = 0;
        c = next_cluster(c); idx++;
    }
    return 1;
}

/* ---------------- writing: one small file, short (8.3) name ----------------
 * Order: file data, then the cluster's FAT entries, then the directory entry, so an
 * interruption at worst leaves one unused cluster marked in use. Nothing else changes. */
static void put16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static int wr(u32 lba, const u8 *b) {
    if (lba < part_lba || lba >= part_lba + total_secs) return 0;          /* never outside the partition */
    if (lba == part_lba) return 0;                                         /* never the boot sector */
    if (plat_sd_write(lba, 1, b)) return 0;
    if (lba == sec_lba) memcpy(sec, b, 512);
    if (lba == fatsec_lba) fatsec_lba = 0xFFFFFFFF;
    return 1;
}
static int set_fat(u32 c, u32 v) {
    u32 off = fat32 ? c * 4 : c * 2;
    for (u32 f = 0; f < nfats_; f++) {
        u32 lba = fat_lba + f * fatsz_ + off / 512;
        if (!load(lba)) return 0;
        static u8 b[512]; memcpy(b, sec, 512);
        if (fat32) put32(b + off % 512, (le32(b + off % 512) & 0xF0000000u) | (v & 0x0FFFFFFF)); else put16(b + off % 512, v);
        if (!wr(lba, b)) return 0;
    }
    return 1;
}
static u32 find_free_cluster(void) {
    u32 start = 2;
    if (fsinfo_lba && load(fsinfo_lba) && le32(sec) == 0x41615252 && le32(sec + 484) == 0x61417272) {
        u32 h = le32(sec + 492); if (h >= 2 && h < clusters + 2) start = h;
    }
    for (u32 n = 0; n < clusters; n++) {
        u32 c = start + n; if (c >= clusters + 2) c -= clusters;
        u32 v = next_cluster(c); if (v == 0) return c;
        if (v == 0x0FFFFFFF && fatsec_lba == 0xFFFFFFFF) return 0;          /* read error */
    }
    return 0;
}
static void fsinfo_used(u32 c) {
    if (!fsinfo_lba || !load(fsinfo_lba) || le32(sec) != 0x41615252 || le32(sec + 484) != 0x61417272) return;
    static u8 b[512]; memcpy(b, sec, 512);
    u32 fr = le32(b + 488); if (fr != 0xFFFFFFFF && fr) put32(b + 488, fr - 1);
    put32(b + 492, c + 1 < clusters + 2 ? c + 1 : 2);
    wr(fsinfo_lba, b);
}
static void fsinfo_freed(u32 n) {
    if (!n || !fsinfo_lba || !load(fsinfo_lba) || le32(sec) != 0x41615252 || le32(sec + 484) != 0x61417272) return;
    static u8 b[512]; memcpy(b, sec, 512);
    u32 fr = le32(b + 488); if (fr == 0xFFFFFFFF) return;
    put32(b + 488, fr + n); wr(fsinfo_lba, b);
}
static const char *werr = "";
const char *fat_write_error(void) { return werr; }
#define WFAIL(m) do { werr = (m); return 0; } while (0)
/* ---- Recycle Bin support: hide / unhide an entry, erase it for good ---- */
static int set_attr_hidden(const Slots *at, int hide) {
    static u8 b[512]; u32 lba = at->lba[at->n]; int k = at->k[at->n];
    if (!load(lba)) WFAIL("directory read error");
    memcpy(b, sec, 512);
    if (hide) b[k * 32 + 11] |= 2; else b[k * 32 + 11] &= (u8)~2;
    if (!wr(lba, b)) WFAIL("directory write failed");
    return 1;
}
int fat_hide(const char *path, int hide) {
    werr = "";
    if (!mounted) WFAIL("SD card not mounted");
    FatEnt e; if (!resolve2(path, &e, !hide)) WFAIL(hide ? "not found" : "not in the Recycle Bin");
    if (!e.cluster && e.dir && !e.name[0]) WFAIL("can't hide the card's top folder");
    if (!hide) {                                         /* a visible thing with the same name is in the way */
        Slots keep = res_at; FatEnt v; if (resolve(path, &v)) WFAIL("something with that name is already there");
        res_at = keep;
    }
    return set_attr_hidden(&res_at, hide);
}
static u32 free_chain(u32 c) {
    u32 n = 0;
    for (int guard = 0; c >= 2 && c < clusters + 2 && guard < 4 * 1024 * 1024; guard++) {
        u32 nx = next_cluster(c);
        if (!set_fat(c, 0)) break;
        n++; if (eoc(nx) || nx < 2) break; c = nx;
    }
    return n;
}
static u32 erased; static int erase_depth;
static int erase_cb(const FatEnt *e, void *v) {
    (void)v;
    if (e->dir && e->cluster) { if (erase_depth < 24) { erase_depth++; walk_dir(e->cluster, erase_cb, 0); erase_depth--; } }
    if (e->cluster) erased += free_chain(e->cluster);
    return 1;
}
int fat_erase(const char *path, int hidden) {
    werr = "";
    if (!mounted) WFAIL("SD card not mounted");
    FatEnt e; if (!resolve2(path, &e, hidden)) WFAIL("not found");
    if (!e.name[0]) WFAIL("can't erase the card's top folder");
    Slots at = res_at;
    erased = 0; erase_depth = 0;
    if (e.dir && e.cluster) walk_dir(e.cluster, erase_cb, 0);
    static u8 b[512];
    for (int i = 0; i <= at.n; i++) {                 /* the long-name pieces and the entry: free slots */
        if (!load(at.lba[i])) WFAIL("directory read error");
        memcpy(b, sec, 512); b[at.k[i] * 32] = 0xE5;
        if (!wr(at.lba[i], b)) WFAIL("directory write failed");
    }
    if (e.cluster) erased += free_chain(e.cluster);
    fsinfo_freed(erased);
    return 1;
}

/* ---------------- writing: files and folders, with long names ----------------
 * Order: file data, then the clusters' FAT entries, then the directory entry, so an
 * interruption at worst leaves unused clusters marked in use. */
static int wr_n(u32 lba, u32 n, const u8 *b) {               /* several whole sectors at once */
    if (lba < part_lba || lba + n > part_lba + total_secs || lba <= part_lba) return 0;
    if (plat_sd_write(lba, n, b)) return 0;
    if (sec_lba >= lba && sec_lba < lba + n) sec_lba = 0xFFFFFFFF;
    if (fatsec_lba >= lba && fatsec_lba < lba + n) fatsec_lba = 0xFFFFFFFF;
    return 1;
}
static int c83(char c) {                                     /* allowed in an 8.3 name (upper case) */
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return 1;
    for (const char *q = "!#$%&'()-@^_`{}~"; *q; q++) if (*q == c) return 1;
    return 0;
}
/* "notes.txt" -> "NOTES   TXT" with the lower-case flags, when the name fits 8.3 as it is */
static int name_83(const char *n, u8 out[11], u8 *flags) {
    memset(out, ' ', 11); *flags = 0;
    int i = 0, k = 0, lo[2] = { 0, 0 }, up[2] = { 0, 0 }, part = 0;
    if (n[0] == '.' || !n[0]) return 0;
    for (; n[i]; i++) {
        char c = n[i];
        if (c == '.') { if (part) return 0; part = 1; k = 8; if (!n[i + 1]) return 0; continue; }
        if (c >= 'a' && c <= 'z') { lo[part] = 1; c -= 32; } else if (c >= 'A' && c <= 'Z') up[part] = 1;
        if (!c83(c)) return 0;
        if (part == 0 ? k >= 8 : k >= 11) return 0;
        out[k++] = (u8)c;
    }
    if (out[0] == ' ' || (lo[0] && up[0]) || (lo[1] && up[1])) return 0;
    *flags = (u8)((lo[0] ? 0x08 : 0) | (lo[1] ? 0x10 : 0));
    return 1;
}
static int lfn_ok(const char *n) {
    int L = strlen_(n); if (!L || L > 63 || n[L - 1] == '.' || n[L - 1] == ' ') return 0;
    for (int i = 0; n[i]; i++) { unsigned char c = (unsigned char)n[i]; if (c < 32 || c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') return 0; }
    return 1;
}
static void make_alias(const char *n, int num, u8 out[11]) {        /* "My notes.txt", 1 -> "MYNOTE~1TXT" */
    memset(out, ' ', 11);
    const char *dot = 0; for (const char *p = n; *p; p++) if (*p == '.') dot = p;
    if (dot == n) dot = 0;
    char tail[8]; int tl = 0; { char t[8]; int m = 0, v = num; do { t[m++] = (char)('0' + v % 10); v /= 10; } while (v); tail[tl++] = '~'; while (m) tail[tl++] = t[--m]; }
    int k = 0, maxb = 8 - tl;
    for (const char *p = n; *p && p != dot && k < maxb; p++) { char c = *p; if (c >= 'a' && c <= 'z') c -= 32; if (c == ' ' || c == '.') continue; if (!c83(c)) c = '_'; out[k++] = (u8)c; }
    if (!k) out[k++] = '_';
    for (int i = 0; i < tl; i++) out[k++] = (u8)tail[i];
    if (dot) { int e = 8; for (const char *p = dot + 1; *p && e < 11; p++) { char c = *p; if (c >= 'a' && c <= 'z') c -= 32; if (c == ' ') continue; if (!c83(c)) c = '_'; out[e++] = (u8)c; } }
}
static u32 dir_first(u32 dclus) { return dclus ? dclus : (fat32 ? root_clus : 0); }
static int short_exists(u32 dclus, const u8 nm[11]) {
    u32 c = dir_first(dclus);
    for (int guard = 0; guard < 65536; guard++) {
        u32 lba, nsec;
        if (!c && !fat32) { lba = root_lba; nsec = root_secs; } else { if (eoc(c)) return 0; lba = clus_lba(c); nsec = spc; }
        for (u32 s = 0; s < nsec; s++) {
            if (!load(lba + s)) return 1;                          /* can't tell: say yes, try another */
            for (int k = 0; k < 16; k++) { const u8 *e = sec + k * 32; if (e[0] == 0) return 0; if (e[0] != 0xE5 && e[11] != 0x0F && !mem_cmp(e, nm, 11)) return 1; }
        }
        if (!c && !fat32) return 0;
        c = next_cluster(c);
    }
    return 0;
}
static u8 lfn_sum(const u8 *nm) { u8 s = 0; for (int i = 0; i < 11; i++) s = (u8)(((s & 1) << 7) + (s >> 1) + nm[i]); return s; }
static int zero_cluster(u32 c) {
    static u8 z[512]; memset(z, 0, 512);
    for (u32 s = 0; s < spc; s++) if (!wr(clus_lba(c) + s, z)) return 0;
    return 1;
}
/* Add an entry called name to a folder: long-name pieces when it needs them, then the 8.3 entry,
 * made from tmpl (attributes and times) with the given first cluster and size. */
static int dir_add(u32 dclus, const char *name, const u8 *tmpl, u32 clus, u32 size) {
    u8 nm[11], flags; int nl = 0, L = strlen_(name);
    if (!name_83(name, nm, &flags)) {
        if (!lfn_ok(name)) WFAIL("that name can't be used (no \\ / : * ? \" < > |, 63 letters at most)");
        char up[64]; int k = 0; for (; name[k] && k < 63; k++) up[k] = (char)(name[k] >= 'a' && name[k] <= 'z' ? name[k] - 32 : name[k]); up[k] = 0;
        u8 fl2;                                                   /* "Notes": short name NOTES, long name for the case */
        if (!(name_83(up, nm, &fl2) && !short_exists(dclus, nm))) {
            int num = 1; for (; num < 1000; num++) { make_alias(name, num, nm); if (!short_exists(dclus, nm)) break; }
            if (num == 1000) WFAIL("too many similar names in this folder");
        }
        flags = 0; nl = (L + 12) / 13;
    }
    int need = nl + 1;
    /* a run of free slots, growing the folder when it has none */
    u32 pl[24]; u8 pk[24]; int got = 0, at_end = 0;
    u32 c = dir_first(dclus), prev = 0;
    for (int guard = 0; got < need && guard < 65536; guard++) {
        u32 lba, nsec;
        if (!c && !fat32) { lba = root_lba; nsec = root_secs; }
        else if (eoc(c)) {                                      /* no room: one more cluster for the folder */
            u32 nc = find_free_cluster(); if (!nc) WFAIL("SD card is full");
            if (!set_fat(nc, 0x0FFFFFFF) || !zero_cluster(nc) || !set_fat(prev, nc)) WFAIL("couldn't make the folder bigger");
            fsinfo_used(nc); c = nc; at_end = 1; continue;
        } else { lba = clus_lba(c); nsec = spc; }
        for (u32 s = 0; s < nsec && got < need; s++) {
            if (!load(lba + s)) WFAIL("directory read error");
            for (int k = 0; k < 16 && got < need; k++) {
                const u8 *e = sec + k * 32;
                if (e[0] == 0) at_end = 1;
                if (at_end || e[0] == 0xE5) { pl[got] = lba + s; pk[got++] = (u8)k; }
                else got = 0;
            }
        }
        if (got >= need) break;
        if (!c && !fat32) WFAIL("the top folder is full");
        prev = c; c = next_cluster(c);
    }
    if (got < need) WFAIL("folder is full");
    /* write: long-name pieces (last piece first), then the entry */
    static u8 b[512]; u8 sum = lfn_sum(nm);
    static const u8 pos[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    for (int i = 0; i < need; i++) {
        if (!load(pl[i])) WFAIL("directory read error");
        memcpy(b, sec, 512); u8 *e = b + pk[i] * 32;
        if (i < nl) {
            int ord = nl - i; memset(e, 0, 32);
            e[0] = (u8)(ord | (i == 0 ? 0x40 : 0)); e[11] = 0x0F; e[13] = sum;
            for (int j = 0; j < 13; j++) { int ci = (ord - 1) * 13 + j; u16 ch = ci < L ? (u16)font_cp((u8)name[ci]) : ci == L ? 0 : 0xFFFF; e[pos[j]] = (u8)ch; e[pos[j] + 1] = (u8)(ch >> 8); }
        } else {
            memcpy(e, tmpl, 32); memcpy(e, nm, 11); e[12] = flags;
            put16(e + 20, fat32 ? clus >> 16 : 0); put16(e + 26, clus & 0xFFFF); put32(e + 28, size);
        }
        if (!wr(pl[i], b)) WFAIL("directory write failed");
    }
    return 1;
}
static void stamp(u8 *t, u8 attr, u16 fd, u16 ft) { memset(t, 0, 32); t[11] = attr; put16(t + 14, ft); put16(t + 16, fd); put16(t + 18, fd); put16(t + 22, ft); put16(t + 24, fd); }
static int find_in(u32 dclus, const char *name, FatEnt *out, Slots *at) {
    FindCtx f; f.name = name; f.len = strlen_(name); f.hit = 0; f.hidden = 0;
    if (!walk_dir(dclus, find_cb, &f) || !f.hit) return 0;
    *out = f.found; *at = f.at; return 1;
}
#define SAVE_MAX (64u << 20)
int fat_save(const char *dir, const char *name, const void *data, u32 len, u16 fdate, u16 ftime) {
    werr = "";
    if (!mounted) WFAIL("SD card not mounted");
    if (len > SAVE_MAX) WFAIL("file too large (64 MB at most)");
    FatEnt d; if (!resolve(dir, &d) || !d.dir) WFAIL("folder not found");
    { u8 nm[11], fl; if (!name_83(name, nm, &fl) && !lfn_ok(name)) WFAIL("that name can't be used"); }
    FatEnt old; Slots at; int have = find_in(d.cluster, name, &old, &at);
    if (have && old.dir) WFAIL("a folder already has that name");
    u32 csize = spc * 512, need = len ? (len + csize - 1) / csize : 1;
    u32 first = 0, prev = 0, c = have ? old.cluster : 0;
    static u8 b[512] __attribute__((aligned(4)));
    for (u32 i = 0; i < need; i++) {
        u32 nxt = 0;
        if (c >= 2 && c < clusters + 2) { u32 n = next_cluster(c); nxt = eoc(n) ? 0 : n; }
        else {
            c = find_free_cluster(); if (!c) WFAIL("SD card is full");
            if (!set_fat(c, 0x0FFFFFFF)) WFAIL("FAT write failed");
            fsinfo_used(c);
            if (prev && !set_fat(prev, c)) WFAIL("FAT write failed");
        }
        if (!first) first = c;
        u32 o = i * csize, n = len > o ? (len - o < csize ? len - o : csize) : 0, lba = clus_lba(c), whole = n / 512;
        const u8 *src = (const u8 *)data + o;
        if (whole && !((unsigned long)src & 3)) { if (!wr_n(lba, whole, src)) WFAIL("write failed"); }
        else for (u32 s = 0; s < whole; s++) { memcpy(b, src + s * 512, 512); if (!wr(lba + s, b)) WFAIL("write failed"); }
        if (n % 512 || !n) { memset(b, 0, 512); memcpy(b, src + whole * 512, n % 512); if (!wr(lba + whole, b)) WFAIL("write failed"); }
        prev = c; c = nxt;
    }
    if (c) { if (!set_fat(prev, 0x0FFFFFFF)) WFAIL("FAT write failed"); fsinfo_freed(free_chain(c)); }   /* the file got shorter */
    if (have) {
        u32 lba = at.lba[at.n]; int k = at.k[at.n];
        if (!load(lba)) WFAIL("directory read error");
        memcpy(b, sec, 512); u8 *e = b + k * 32;
        put16(e + 18, fdate); put16(e + 22, ftime); put16(e + 24, fdate);
        put16(e + 20, fat32 ? first >> 16 : 0); put16(e + 26, first & 0xFFFF); put32(e + 28, len);
        if (!wr(lba, b)) WFAIL("directory write failed");
        return 1;
    }
    u8 t[32]; stamp(t, 0x20, fdate, ftime);
    return dir_add(d.cluster, name, t, first, len);
}
/* Add to the end of a file (made empty by fat_save first). For downloads written a piece at a time. */
static u32 ap_first, ap_last, ap_size;                      /* where the last append ended: no walk next time */
static int ap_new_cluster(u32 prev, u32 *c) {
    *c = find_free_cluster(); if (!*c) { werr = "SD card is full"; return 0; }
    if (!set_fat(*c, 0x0FFFFFFF)) { werr = "FAT write failed"; return 0; }
    fsinfo_used(*c);
    if (prev && !set_fat(prev, *c)) { werr = "FAT write failed"; return 0; }
    return 1;
}
int fat_append(const char *path, const void *data, u32 len) {
    werr = "";
    if (!mounted) WFAIL("SD card not mounted");
    FatEnt e; if (!resolve(path, &e) || e.dir || !e.name[0]) WFAIL("file not found");
    Slots at = res_at;
    if (e.size + len < e.size) WFAIL("file too large");
    u32 csize = spc * 512, first = e.cluster, last = 0, size = e.size;
    if (first >= 2 && first == ap_first && size == ap_size) last = ap_last;
    else if (first >= 2) { last = first; for (u32 guard = 0; guard < clusters; guard++) { u32 n = next_cluster(last); if (eoc(n)) break; last = n; } }
    const u8 *src = (const u8 *)data; u32 left = len;
    static u8 b[512] __attribute__((aligned(4)));
    if (!first) { if (!ap_new_cluster(0, &first)) return 0; last = first; size = 0; }
    u32 off = size % csize;
    if (size && !off) off = csize;                              /* the last cluster is full */
    while (left) {
        if (off == csize) { u32 c; if (!ap_new_cluster(last, &c)) return 0; last = c; off = 0; }
        u32 lba = clus_lba(last) + off / 512, so = off % 512;
        if (so) {                                               /* finish a part-written sector */
            if (!load(lba)) WFAIL("read failed");
            memcpy(b, sec, 512); u32 n = 512 - so; if (n > left) n = left;
            memcpy(b + so, src, n); if (!wr(lba, b)) WFAIL("write failed");
            src += n; left -= n; off += n; continue;
        }
        u32 room = csize - off, n = left < room ? left : room, whole = n / 512;
        if (whole) {
            if (!((unsigned long)src & 3)) { if (!wr_n(lba, whole, src)) WFAIL("write failed"); }
            else for (u32 k = 0; k < whole; k++) { memcpy(b, src + k * 512, 512); if (!wr(lba + k, b)) WFAIL("write failed"); }
            src += whole * 512; left -= whole * 512; off += whole * 512;
        } else {                                                /* the start of a last, short sector */
            memset(b, 0, 512); memcpy(b, src, left); if (!wr(lba, b)) WFAIL("write failed");
            off += left; src += left; left = 0;
        }
    }
    size += len;
    u32 dl = at.lba[at.n]; int k = at.k[at.n];
    if (!load(dl)) WFAIL("directory read error");
    memcpy(b, sec, 512); u8 *d = b + k * 32;
    put16(d + 20, fat32 ? first >> 16 : 0); put16(d + 26, first & 0xFFFF); put32(d + 28, size);
    if (!wr(dl, b)) WFAIL("directory write failed");
    ap_first = first; ap_last = last; ap_size = size;
    return 1;
}
int fat_mkdir(const char *parent, const char *name, u16 fdate, u16 ftime) {
    werr = "";
    if (!mounted) WFAIL("SD card not mounted");
    FatEnt d; if (!resolve(parent, &d) || !d.dir) WFAIL("folder not found");
    FatEnt old; Slots at; if (find_in(d.cluster, name, &old, &at)) WFAIL("something already has that name");
    { u8 nm[11], fl; if (!name_83(name, nm, &fl) && !lfn_ok(name)) WFAIL("that name can't be used"); }
    u32 nc = find_free_cluster(); if (!nc) WFAIL("SD card is full");
    if (!set_fat(nc, 0x0FFFFFFF)) WFAIL("FAT write failed");
    fsinfo_used(nc);
    if (!zero_cluster(nc)) WFAIL("write failed");
    static u8 b[512]; memset(b, 0, 512);
    u8 t[32]; stamp(t, 0x10, fdate, ftime);
    memcpy(b, t, 32); memset(b, ' ', 11); b[0] = '.'; put16(b + 20, fat32 ? nc >> 16 : 0); put16(b + 26, nc & 0xFFFF);
    u32 pc = d.cluster == (fat32 ? root_clus : 0) ? 0 : d.cluster;
    memcpy(b + 32, t, 32); memset(b + 32, ' ', 11); b[32] = '.'; b[33] = '.'; put16(b + 52, fat32 ? pc >> 16 : 0); put16(b + 58, pc & 0xFFFF);
    if (!wr(clus_lba(nc), b)) WFAIL("write failed");
    return dir_add(d.cluster, name, t, nc, 0);
}
int fat_rename(const char *path, const char *newname) {
    werr = "";
    if (!mounted) WFAIL("SD card not mounted");
    FatEnt e; if (!resolve(path, &e) || !e.name[0]) WFAIL("not found");
    Slots at = res_at; u32 parent = res_parent;
    { u8 nm[11], fl; if (!name_83(newname, nm, &fl) && !lfn_ok(newname)) WFAIL("that name can't be used (no \\ / : * ? \" < > |, 63 letters at most)"); }
    FatEnt o; Slots oat;
    if (find_in(parent, newname, &o, &oat) && (oat.lba[oat.n] != at.lba[at.n] || oat.k[oat.n] != at.k[at.n])) WFAIL("something already has that name");
    u8 t[32]; if (!load(at.lba[at.n])) WFAIL("directory read error");
    memcpy(t, sec + at.k[at.n] * 32, 32);
    static u8 b[512];
    for (int i = 0; i <= at.n; i++) {                       /* the old name goes first, so the new one can use its slots */
        if (!load(at.lba[i])) WFAIL("directory read error");
        memcpy(b, sec, 512); b[at.k[i] * 32] = 0xE5;
        if (!wr(at.lba[i], b)) WFAIL("directory write failed");
    }
    if (!dir_add(parent, newname, t, e.cluster, e.size)) {       /* put the old name back */
        const char *why = werr; dir_add(parent, e.name, t, e.cluster, e.size); werr = why; return 0;
    }
    return 1;
}
int fat_stat(const char *path, FatEnt *out) { return mounted && resolve(path, out); }
