/* Halcyon built-in applications */
#include "text.h"
#include "ui.h"
#include "hsys.h"
#include "sound.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }
static void two(char *o, int v) { char t[12]; if (v < 10) cat_(o, "0"); itoa_(v, t); cat_(o, t); }

/* =============================== System =============================== */
#include "net.h"
#include "bsod.h"
static int crash_armed;
/* System > About > Error test (tapped twice): a real crash, to see the blue screen */
/* ... and Freeze test: a loop that never ends, to see "not responding" after 10 seconds */
static void freeze_test(void) {
    if (crash_armed != 2) { crash_armed = 2; return; }
    crash_armed = 0; ui_draw_now();
#if defined(__arm__)
    for (volatile int spin = 1; spin;) {}
#endif
}
static void crash_test(void) {
    if (crash_armed != 1) { crash_armed = 1; return; }
    crash_armed = 0;
#if defined(__arm__)
    { volatile u32 *p; __asm__ volatile("mov %0, #4" : "=r"(p)); *p = 0xDEAD; }   /* writing through an empty pointer */
#endif
    halcyon_fatal(BSOD_TEST, "This was a test: you asked for it in System > About.");
}
static void sys_draw(int cx, int cy) {                          /* System > About */
    gfx_vgrad(cx + 8, cy + 8, 60, 60, RGB(40, 40, 90), RGB(236, 150, 90));
    gfx_disc(cx + 38, cy + 50, 13, RGB(255, 224, 150));
    gfx_fill(cx + 8, cy + 52, 60, 16, RGB(40, 56, 96));
    for (int i = 0; i < 4; i++) gfx_hline(cx + 26 + i * 2, cy + 55 + i * 3, 24 - i * 4, RGB(250, 200, 130));
    gfx_bevel(cx + 7, cy + 7, 62, 62, 1);
    gfx_text2x(cx + 78, cy + 10, "Halcyon", C_TEXT);
    gfx_text(cx + 78, cy + 30, "Version " HALCYON_VER, C_TEXT);
    gfx_text(cx + 78, cy + 42, 
#ifdef HALCYON_APP
             "App edition: a demo"
#else
             "Bare-metal, no host OS"
#endif
             , C_SHADOW);
    { char d[32] = "3D: "; int dp = ui_depth3d(); const char *m = plat_model();
      if (dp) { char t[8]; itoa_(dp * 10, t); cat_(d, t); cat_(d, "% depth"); }
      else cat_(d, m[0] == 'N' ? "not on New 3DS yet" : "off (3D slider)");
      gfx_text(cx + 78, cy + 54, d, C_SHADOW); }
    char b[48]; int y = cy + 80;
    b[0] = 0; cat_(b, "Machine:  "); cat_(b, plat_model()); gfx_text(cx + 10, y, b, C_TEXT); y += 11;
    b[0] = 0; cat_(b, "CPU:      "); cat_(b, plat_cpu()); gfx_text(cx + 10, y, b, C_TEXT); y += 11;
    char t[12]; itoa_(plat_ram_mb(), t);
    b[0] = 0; cat_(b, "Memory:   "); cat_(b, t); cat_(b, " MB FCRAM"); gfx_text(cx + 10, y, b, C_TEXT); y += 11;
    int bat = plat_battery();
    b[0] = 0; cat_(b, "Battery:  "); if (bat < 0) cat_(b, "unknown"); else { itoa_(bat, t); cat_(b, t); cat_(b, "%"); }
    gfx_text(cx + 10, y, b, C_TEXT); y += 11;
    u32 up = ui_uptime_s();
    b[0] = 0; cat_(b, "Uptime:   "); two(b, up / 3600); cat_(b, ":"); two(b, up / 60 % 60); cat_(b, ":"); two(b, up % 60);
    gfx_text(cx + 10, y, b, C_TEXT); y += 11;
    itoa_(hsys_count(), t);
    b[0] = 0; cat_(b, "System:   HSYS, "); cat_(b, t); cat_(b, " files"); gfx_text(cx + 10, y, b, C_TEXT); y += 11;
    if (net_cfg.up) { char ip[16]; ip_str(net_cfg.ip, ip); b[0] = 0; cat_(b, "Network:  "); cat_(b, ip); gfx_text(cx + 10, y, b, C_TEXT); }
#ifndef HALCYON_APP
    gfx_button(cx + 188, cy + 162, 74, 15, crash_armed == 1, crash_armed == 1 ? "Tap again" : "Error test");
    gfx_button(cx + 110, cy + 162, 74, 15, crash_armed == 2, crash_armed == 2 ? "Tap again" : "Freeze test");
    gfx_button(cx + 10, cy + 162, 96, 15, 0, "Updates...");
#endif
}

/* =============================== Files ================================ */
#include "fat.h"
#include "music.h"
#define FROWS 8
#define FMAX 1000
static int files_vol;                       /* 0 = HSYS:, 1 = SD: */
static int files_sel = -1, files_top, files_hot = -1, sd_tried;
static char sd_path[160] = "/";
static FatEnt sd_ents[FMAX]; static int sd_n;
static char files_status[112] = "";
/* Files' and Wi-Fi's 2 MB work buffers live outside the program's fixed memory (plat_big_area) */
#define FILE_BUF_SZ (2u << 20)
#define FW_WORK_SZ (2u << 20)
/* The heap is 94 MB on the bare console; the app edition may get less. What lies at its end counts from there. */
#define HEAP_HIGH(hs) ((hs) - (14u << 20))                                /* 80 MB of 94 */
static u32 copy_max(void) { u32 hs; plat_heap(&hs); hs -= 30u << 20; return hs < (64u << 20) ? hs : 64u << 20; }
static u8 *big_area(void) { static u8 *a; if (!a) { u32 sz; a = plat_big_area(&sz); } return a; }
#define file_buf (big_area())
#define fw_work (big_area() + FILE_BUF_SZ)
void reader_open_text(const char *title, const char *text, u32 len);
int pictures_show(const char *title, const u8 *data, u32 n);
int pictures_load_file(const char *title, const char *path);
int  sound_play_wav(const u8 *wav, u32 len);

static void fstatus(const char *a, const char *b) { files_status[0] = 0; cat_(files_status, a); if (b) cat_(files_status, b); }
static int files_count(void) { return files_vol ? sd_n : hsys_count(); }
static const char *files_name(int i) { return files_vol ? sd_ents[i].name : hsys_name(i); }
static u32 files_size(int i) { u32 sz = 0; if (files_vol) return sd_ents[i].size; hsys_data(i, &sz); return sz; }
static int files_isdir(int i) { return files_vol && sd_ents[i].dir; }

static void sd_refresh(void) {
    files_sel = -1; files_top = 0;
    int n = fat_list(sd_path, sd_ents, FMAX);
    if (n < 0) { sd_n = 0; fstatus("Can't read folder ", sd_path); sound_play(SND_ERROR); return; }
    sd_n = n;
    char t[40]; itoa_(n, t); cat_(t, n == FMAX ? "+ items" : " items");
    fstatus(t, 0);
}
static void sd_mount(void) {
    SdInfo info; char e[110];
    sd_tried = 1; sd_n = 0;
    fstatus("Reading card...", 0); ui_draw_now();
    if (!plat_sd_init(&info)) { fstatus("SD: ", info.err); sound_play(SND_ERROR); return; }
    if (!fat_mount(info.sectors, e, sizeof e)) { fstatus(e, 0); sound_play(SND_ERROR); return; }
    sd_path[0] = '/'; sd_path[1] = 0;
    sd_refresh();
    char t[48] = ""; char n[12];
    cat_(t, fat_label()); cat_(t, " "); cat_(t, fat_kind()); cat_(t, " "); itoa_((int)fat_size_mb(), n); cat_(t, n); cat_(t, " MB");
    cat_(t, info.sdhc ? " SDHC" : " SDSC");
    if (fat_table_was_odd()) cat_(t, " *");
    fstatus(t, 0);
}
static int ext_is(const char *name, const char *const *list) {
    const char *dot = 0; for (const char *p = name; *p; p++) if (*p == '.') dot = p;
    if (!dot) return 0;
    for (int k = 0; list[k]; k++) {
        const char *a = dot + 1, *b = list[k];
        while (*a && *b && ((*a >= 'a' && *a <= 'z') ? *a - 32 : *a) == *b) a++, b++;
        if (!*a && !*b) return 1;
    }
    return 0;
}
static const char *const text_ext[] = { "TXT", "INI", "MD", "LOG", "CFG", "CSV", "JSON", "XML", "HTM", "HTML", "C", "H", "S", "PY", "VER", 0 };
static const char *const wav_ext[] = { "WAV", 0 };
int books_open_file(const char *path); static const char *const epub_ext[] = { "EPUB", "CBZ", "CBR", 0 };
static const char *const mp3_ext[] = { "MP3", "M4A", "M4B", "AAC", 0 };
static const char *const pic_ext[] = { "PNG", "JPG", "JPEG", "GIF", "WEBP", 0 };

static void files_open_sel(void) {
    int i = files_sel; if (i < 0 || i >= files_count()) return;
    if (!files_vol) { ui_open(APP_READER, i); return; }
    char full[224] = ""; cat_(full, sd_path); if (sd_path[1]) cat_(full, "/"); cat_(full, sd_ents[i].name);
    if (sd_ents[i].dir) {
        if (strlen_(full) >= (int)sizeof sd_path) { fstatus("Path too long", 0); return; }
        sd_path[0] = 0; cat_(sd_path, full); sd_refresh(); return;
    }
    if (ext_is(sd_ents[i].name, pic_ext)) {
        fstatus("Loading picture...", 0); ui_draw_now();
        fstatus(pictures_load_file(sd_ents[i].name, full) ? "Opened (also on the top screen)" : "Can't show this picture", 0);
        return;
    }
    { const char *nm = sd_ents[i].name; int L = strlen_(nm);
      if (L > 4 && nm[L - 4] == '.' && (((nm[L - 3] | 32) == 'f' && (nm[L - 2] | 32) == 'l' && (nm[L - 1] | 32) == 'v') || ((nm[L - 3] | 32) == 'm' && ((nm[L - 2] | 32) == 'p' || (nm[L - 2] | 32) == '4') && (nm[L - 1] == '4' || (nm[L - 1] | 32) == 'v')))) {
          extern int video_open_file(const char *name, const char *path);
          fstatus("Loading video...", 0); ui_draw_now();
          fstatus(video_open_file(nm, full) ? "Playing (picture on the top screen)" : "Can't play this video", 0);
          return;
      } }
    int is_text = ext_is(sd_ents[i].name, text_ext), is_wav = ext_is(sd_ents[i].name, wav_ext);
    { int notes_open_file(const char *dir, const char *name);
      if (is_text && notes_open_file(sd_path, sd_ents[i].name)) { fstatus("Opened in Inbox", 0); return; } }
    if (is_wav || ext_is(sd_ents[i].name, mp3_ext)) {
        if (music_open_file(full)) fstatus("Playing in Media Player", 0); else { fstatus("Can't play this file", 0); sound_play(SND_ERROR); }
        return;
    }
    if (!is_text) { fstatus("No program opens this file", 0); sound_play(SND_ERROR); return; }
    u32 got; fstatus("Loading...", 0); ui_draw_now();
    if (!fat_read(full, file_buf, is_text ? 256 * 1024 : FILE_BUF_SZ, &got)) { fstatus("Read error", 0); sound_play(SND_ERROR); return; }
    if (is_text) { got = text_to_font((char *)file_buf, got); reader_open_text(sd_ents[i].name, (const char *)file_buf, got); fstatus(sd_ents[i].size > 256 * 1024 ? "Opened (first 256 KB)" : "Opened", 0); }
    else if (sound_play_wav(file_buf, got)) fstatus(got < sd_ents[i].size ? "Playing (first 2 MB)" : "Playing", 0);
    else { fstatus("WAV must be 16-bit mono PCM", 0); sound_play(SND_ERROR); }
}
/* ---- SD check: one report with every read test ---- */
static char chk[4096]; static u8 chk_a[1024] __attribute__((aligned(4))), chk_b[1024] __attribute__((aligned(4)));
static void chk_hex(u32 v, int d) { char t[12]; for (int i = 0; i < d; i++) t[i] = "0123456789ABCDEF"[(v >> ((d - 1 - i) * 4)) & 15]; t[d] = 0; cat_(chk, t); }
static void chk_bytes(const u8 *p, int n) { for (int i = 0; i < n; i++) { chk_hex(p[i], 2); cat_(chk, " "); } }
static void chk_line(const char *s) { cat_(chk, s); }
static int chk_read(u32 lba, u32 n, u8 *buf) {
    int ok = plat_sd_read(lba, n, buf) == 0;
    if (!ok) { cat_(chk, "  FAILED: "); const char *e = plat_sd_error(); char t[2] = { 0, 0 };
               for (; *e; e++) { t[0] = *e == '\n' ? ' ' : *e; cat_(chk, t); } cat_(chk, "\n"); }
    return ok;
}
static void chk_vbr(const u8 *s) {
    chk_line("  jump "); chk_bytes(s, 3); chk_line(" bps "); chk_hex(s[11] | s[12] << 8, 4);
    chk_line(" spc "); chk_hex(s[13], 2); chk_line("\n  sig "); chk_hex(s[510], 2); chk_hex(s[511], 2);
    chk_line("  id \""); char t[9]; for (int i = 0; i < 8; i++) t[i] = (s[0x52 + i] >= 32 && s[0x52 + i] < 127) ? (char)s[0x52 + i] : '.'; t[8] = 0;
    cat_(chk, t); chk_line("\"\n  first 16: "); chk_bytes(s, 16); chk_line("\n");
}
static void sd_check(void) {
    SdInfo info; char t[16];
    chk[0] = 0;
    fstatus("Checking card...", 0); ui_draw_now();
    chk_line("Halcyon SD check\n\n1. Card init\n");
    if (!plat_sd_init(&info)) { chk_line("  FAILED: "); chk_line(info.err); chk_line("\n"); goto done; }
    chk_line("  ok, sectors "); chk_hex(info.sectors, 8); chk_line(info.sdhc ? " (block addr)\n" : " (byte addr)\n");

    chk_line("\n2. Sector 0 (partition table)\n");
    if (!chk_read(0, 1, chk_a)) goto done;
    chk_line("  sig "); chk_hex(chk_a[510], 2); chk_hex(chk_a[511], 2); chk_line("\n");
    for (int i = 0; i < 4; i++) {
        const u8 *p = chk_a + 446 + i * 16; if (!p[4]) continue;
        chk_line("  part "); itoa_(i, t); cat_(chk, t); chk_line(": type "); chk_hex(p[4], 2);
        chk_line(" start "); chk_hex(p[8] | p[9] << 8 | p[10] << 16 | (u32)p[11] << 24, 8);
        chk_line(" size "); chk_hex(p[12] | p[13] << 8 | p[14] << 16 | (u32)p[15] << 24, 8); chk_line("\n");
    }
    u32 start = chk_a[454] | chk_a[455] << 8 | chk_a[456] << 16 | (u32)chk_a[457] << 24;
    if (!start || start >= info.sectors) start = 2048;

    chk_line("\n3. Sector 0 again (repeatable?)\n");
    if (chk_read(0, 1, chk_b)) { int same = 1; for (int i = 0; i < 512; i++) if (chk_a[i] != chk_b[i]) { same = 0; break; } chk_line(same ? "  identical\n" : "  DIFFERENT\n"); }

    chk_line("\n4. Partition start "); chk_hex(start, 8); chk_line(" (single read)\n");
    if (chk_read(start, 1, chk_a)) chk_vbr(chk_a);

    chk_line("\n5. Same sector, 2-sector read\n");
    if (chk_read(start, 2, chk_b)) { int same = 1; for (int i = 0; i < 512; i++) if (chk_a[i] != chk_b[i]) { same = 0; break; }
        chk_line(same ? "  matches step 4\n" : "  DIFFERS from step 4:\n"); if (!same) chk_vbr(chk_b); }

    chk_line("\n6. Sectors 1, 63, 2047 (reachability)\n");
    static const u32 probe[] = { 1, 63, 2047 };
    for (int k = 0; k < 3; k++) { chk_line("  "); chk_hex(probe[k], 4); chk_line(": "); if (chk_read(probe[k], 1, chk_b)) { chk_line("ok, starts "); chk_bytes(chk_b, 4); chk_line("\n"); } }
done:
    chk_line("\nPlease photograph this page.\n");
    reader_open_text("SD check", chk, (u32)strlen_(chk));
    fstatus("SD check done", 0);
}

static void files_up(void) {
    if (!files_vol || !sd_path[1]) return;
    int n = strlen_(sd_path); while (n > 1 && sd_path[n - 1] != '/') n--;
    sd_path[n > 1 ? n - 1 : 1] = 0;
    sd_refresh();
}
static int recycle_put(const char *path, u32 size, int dir, char *msg);
void fat_now(u16 *fd, u16 *ft) {                       /* now, as FAT dates and times */
    RtcTime r; plat_rtc(&r);
    *fd = r.ok && r.year >= 1980 ? (u16)((r.year - 1980) << 9 | r.month << 5 | r.day) : 0;
    *ft = r.ok ? (u16)(r.hour << 11 | r.min << 5 | r.sec / 2) : 0;
}
/* Rename, New folder, Copy and Paste (SD card only: HSYS can't change) */
static char files_name_buf[64], files_clip[224], files_clip_name[64]; static int files_clip_dir;
/* a folder and everything in it (8 levels at most); the listings live in the heap */
static int copied, copy_fail;
#define COPY_MAX 4096
static int copy_tree(const char *src, const char *dstdir, const char *name, int depth) {
    u16 fd, ft; fat_now(&fd, &ft);
    if (!fat_mkdir(dstdir, name, fd, ft)) return 0;
    char dst[224]; dst[0] = 0; cat_(dst, dstdir); if (dstdir[1]) cat_(dst, "/"); cat_(dst, name);
    u32 hs; u8 *h = plat_heap(&hs); FatEnt *ents = (FatEnt *)(h + HEAP_HIGH(hs) + (u32)depth * COPY_MAX * sizeof(FatEnt));
    int n = fat_list(src, ents, depth >= 8 ? 1 : COPY_MAX);
    if (n < 0 || n == COPY_MAX || (depth >= 8 && n)) copy_fail++;       /* not all of it can be copied: say so */
    if (depth >= 8) return 1;
    for (int i = 0; i < n; i++) {
        char sp[224]; sp[0] = 0; if (strlen_(src) + strlen_(ents[i].name) + 2 >= 224) { copy_fail++; continue; }
        cat_(sp, src); cat_(sp, "/"); cat_(sp, ents[i].name);
        if (ents[i].dir) { if (!copy_tree(sp, dst, ents[i].name, depth + 1)) copy_fail++; continue; }
        u32 got = 0;
        if (ents[i].size > copy_max() || !fat_read(sp, h + (16u << 20), copy_max(), &got) || !fat_save(dst, ents[i].name, h + (16u << 20), got, fd, ft)) copy_fail++;
        else copied++;
        if ((copied & 7) == 0) { char t[40] = "Copying... "; char k[8]; itoa_(copied, k); cat_(t, k); cat_(t, " files"); fstatus(t, 0); ui_draw_now(); }
    }
    return 1;
}
static int files_sd_only(void) { if (files_vol) return 1; fstatus("HSYS: can't be changed - use SD", 0); sound_play(SND_ERROR); return 0; }
static void files_full(char *o, const char *name) { o[0] = 0; cat_(o, sd_path); if (sd_path[1]) cat_(o, "/"); cat_(o, name); }
static void files_reselect(const char *name) {
    for (int i = 0; i < sd_n; i++) if (!mem_cmp(sd_ents[i].name, name, strlen_(name) + 1)) { files_sel = i; if (i < files_top || i >= files_top + FROWS) files_top = i > 2 ? i - 2 : 0; }
}
static void files_rename_done(int ok) {
    if (!ok || !files_name_buf[0] || files_sel < 0 || files_sel >= sd_n) return;
    char full[224]; files_full(full, sd_ents[files_sel].name);
    if (fat_rename(full, files_name_buf)) { char nm[64]; int k = 0; for (; files_name_buf[k]; k++) nm[k] = files_name_buf[k]; nm[k] = 0; sd_refresh(); files_reselect(nm); fstatus("Renamed", 0); sound_play(SND_CLICK); }
    else { fstatus("Can't rename: ", fat_write_error()); sound_play(SND_ERROR); }
}
static void files_rename_sel(void) {
    if (!files_sd_only()) return;
    if (files_sel < 0 || files_sel >= sd_n) { fstatus("Pick something to rename", 0); return; }
    int k = 0; for (; sd_ents[files_sel].name[k] && k < 63; k++) files_name_buf[k] = sd_ents[files_sel].name[k]; files_name_buf[k] = 0;
    ui_keyboard("New name", files_name_buf, 63, 0, files_rename_done);
}
static void files_mkdir_done(int ok) {
    if (!ok || !files_name_buf[0]) return;
    u16 fd, ft; fat_now(&fd, &ft);
    if (fat_mkdir(sd_path, files_name_buf, fd, ft)) { char nm[64]; int k = 0; for (; files_name_buf[k]; k++) nm[k] = files_name_buf[k]; nm[k] = 0; sd_refresh(); files_reselect(nm); fstatus("Folder made", 0); sound_play(SND_CLICK); }
    else { fstatus("Can't make it: ", fat_write_error()); sound_play(SND_ERROR); }
}
static void files_new_folder(void) {
    if (!files_sd_only()) return;
    files_name_buf[0] = 0; cat_(files_name_buf, "New Folder");
    ui_keyboard("Name of the new folder", files_name_buf, 63, 0, files_mkdir_done);
}
static void files_copy_sel(void) {
    if (!files_sd_only()) return;
    if (files_sel < 0 || files_sel >= sd_n) { fstatus("Pick a file to copy", 0); return; }
    if (!sd_ents[files_sel].dir && sd_ents[files_sel].size > copy_max()) { char m[48] = "Too big to copy ("; itoa_((int)(copy_max() >> 20), m + 17); cat_(m, " MB at most)"); fstatus(m, 0); sound_play(SND_ERROR); return; }
    files_clip_dir = sd_ents[files_sel].dir;
    files_full(files_clip, sd_ents[files_sel].name);
    int k = 0; for (; sd_ents[files_sel].name[k]; k++) files_clip_name[k] = sd_ents[files_sel].name[k]; files_clip_name[k] = 0;
    fstatus(files_clip_dir ? "Folder copied - open another folder and tap Paste" : "Copied - open a folder and tap Paste", 0);
}
static void files_paste(void) {
    if (!files_sd_only()) return;
    if (!files_clip[0]) { fstatus("Copy a file first", 0); return; }
    char name[64]; int k = 0; for (; files_clip_name[k]; k++) name[k] = files_clip_name[k]; name[k] = 0;
    char dst[224]; FatEnt e;
    for (int n = 1; n < 100; n++) {                     /* in the same folder: "Copy of ...", "Copy 2 of ..." */
        files_full(dst, name); if (!fat_stat(dst, &e)) break;
        name[0] = 0; cat_(name, "Copy "); if (n > 1) { char t[4]; itoa_(n, t); cat_(name, t); cat_(name, " "); } cat_(name, "of ");
        int L = strlen_(name); for (k = 0; files_clip_name[k] && L < 63; k++) name[L++] = files_clip_name[k]; name[L] = 0;
    }
    u32 hs; u8 *h = plat_heap(&hs); u8 *buf = h + (16u << 20); u32 got = 0;
    fstatus("Copying...", 0); ui_draw_now();
    if (files_clip_dir) {
        int L = strlen_(files_clip);                  /* not into itself */
        if (!mem_cmp(sd_path, files_clip, L) && (sd_path[L] == 0 || sd_path[L] == '/')) { fstatus("Can't copy a folder into itself", 0); sound_play(SND_ERROR); return; }
        if (!fat_stat(files_clip, &e) || !e.dir) { fstatus("The copied folder isn't there any more", 0); sound_play(SND_ERROR); return; }
        copied = 0; copy_fail = 0;
        if (!copy_tree(files_clip, sd_path, name, 0)) { fstatus("Can't paste: ", fat_write_error()); sound_play(SND_ERROR); return; }
        sd_refresh(); files_reselect(name);
        char t[64] = "Pasted the folder: "; char k[8]; itoa_(copied, k); cat_(t, k); cat_(t, " files");
        if (copy_fail) { cat_(t, ", "); itoa_(copy_fail, k); cat_(t, k); cat_(t, " failed"); }
        fstatus(t, 0); sound_play(copy_fail ? SND_ERROR : SND_CLICK); return;
    }
    if (!fat_stat(files_clip, &e) || !fat_read(files_clip, buf, copy_max(), &got)) { fstatus("Can't read the copied file (moved or deleted?)", 0); sound_play(SND_ERROR); return; }
    u16 fd, ft; fat_now(&fd, &ft);
    if (fat_save(sd_path, name, buf, got, fd, ft)) { sd_refresh(); files_reselect(name); fstatus("Pasted ", name); sound_play(SND_CLICK); }
    else { fstatus("Can't paste: ", fat_write_error()); sound_play(SND_ERROR); }
}
static void files_delete_sel(void) {
    int i = files_sel;
    if (!files_vol) { fstatus("HSYS: can't be changed", 0); sound_play(SND_ERROR); return; }
    if (i < 0 || i >= sd_n) { fstatus("Pick something to delete", 0); return; }
    char full[224] = ""; cat_(full, sd_path); if (sd_path[1]) cat_(full, "/"); cat_(full, sd_ents[i].name);
    char msg[100]; int top = files_top;
    if (recycle_put(full, sd_ents[i].size, sd_ents[i].dir, msg)) {
        sd_refresh(); files_top = top; if (files_top >= sd_n) files_top = sd_n > 0 ? sd_n - 1 : 0;
        sound_play(SND_CLICK);
    } else sound_play(SND_ERROR);
    fstatus(msg, 0);
}
static void files_draw(int cx, int cy) {
    gfx_fill(cx, cy, 230, 166, C_FACE);
    gfx_button(cx + 2, cy + 2, 40, 14, files_vol == 0, "HSYS");
    gfx_button(cx + 44, cy + 2, 30, 14, files_vol == 1, "SD");
    gfx_button(cx + 76, cy + 2, 26, 14, files_hot == 2, "Up");
    field(cx + 104, cy + 2, 124, 14, C_PAPER);
    gfx_clip(cx + 106, cy + 2, 120, 14);
    char loc[180] = ""; cat_(loc, files_vol ? "SD:" : "HSYS:\\"); if (files_vol) cat_(loc, sd_path);
    int lw = gfx_textw(loc); gfx_text(lw > 116 ? cx + 222 - lw : cx + 107, cy + 5, loc, C_TEXT);
    gfx_noclip(); gfx_clip(cx, cy, 230, 166);

    int lx = cx + 2, ly = cy + 19, lh = FROWS * 12 + 4;
    field(lx, ly, 212, lh, C_PAPER);
    int n = files_count();
    for (int r = 0; r < FROWS && files_top + r < n; r++) {
        int i = files_top + r, y = ly + 3 + r * 12;
        u16 c = i == files_sel ? C_WHITE : C_TEXT;
        if (i == files_sel) gfx_fill(lx + 2, y - 1, 208, 12, C_SEL);
        gfx_clip(lx + 2, y - 1, 208, 12);
        gfx_icon(lx + 3, y - 3, files_isdir(i) ? icon_files : icon_doc);
        gfx_clip(lx + 2, y - 1, 160, 12);
        gfx_text(lx + 22, y + 1, files_name(i), c);
        gfx_noclip(); gfx_clip(cx, cy, 230, 166);
        if (!files_isdir(i)) {
            char t[16]; u32 sz = files_size(i);
            if (sz >= 10240) { itoa_((int)(sz / 1024), t); cat_(t, "K"); } else itoa_((int)sz, t);
            gfx_text(lx + 206 - gfx_textw(t), y + 1, t, c);
        }
    }
    if (!n) gfx_text(lx + 8, ly + 6, files_vol ? (sd_tried ? "(empty)" : "Click SD to read the card") : "(empty)", C_SHADOW);
    /* scroll arrows */
    int sx = cx + 216;
    gfx_button(sx, ly, 12, lh / 2, 0, 0); gfx_button(sx, ly + lh / 2, 12, lh - lh / 2, 0, 0);
    for (int k = 0; k < 4; k++) { gfx_hline(sx + 6 - k, ly + lh / 4 - 2 + k, 2 * k + 1, C_TEXT); gfx_hline(sx + 6 - k, ly + lh * 3 / 4 + 2 - k, 2 * k + 1, C_TEXT); }
    gfx_button(cx + 2, cy + 122, 34, 14, files_hot == 1, "Open");
    gfx_button(cx + 38, cy + 122, 40, 14, files_hot == 4, "Delete");
    gfx_button(cx + 80, cy + 122, 44, 14, files_hot == 5, "Rename");
    gfx_button(cx + 126, cy + 122, 32, 14, files_hot == 6, "Copy");
    gfx_button(cx + 160, cy + 122, 36, 14, files_hot == 7 || !files_clip[0], "Paste");
    gfx_button(cx + 2, cy + 138, 64, 12, files_hot == 8, "New folder");
#ifndef HALCYON_APP                              /* (it tests the card itself) */
    gfx_button(cx + 68, cy + 138, 52, 12, files_hot == 3, "SD check");
#endif
    { char t[24]; itoa_(n, t); cat_(t, " object(s)"); gfx_text(cx + 226 - gfx_textw(t), cy + 140, t, C_SHADOW); }
    gfx_clip(cx + 2, cy + 152, 226, 13);
    if (files_status[0]) gfx_text(cx + 4, cy + 154, files_status, C_TEXT);
    gfx_noclip();
}
static void files_press(int x, int y, int btn, int dbl) {
    (void)btn;
    int n = files_count(), lh = FROWS * 12 + 4;
    if (in(x, y, 2, 2, 40, 14)) { files_vol = 0; files_sel = -1; files_top = 0; files_status[0] = 0; return; }
    if (in(x, y, 44, 2, 30, 14)) { int was = files_vol; files_vol = 1; if (!sd_tried || was) sd_mount(); else { files_sel = -1; files_top = 0; } return; }
    if (in(x, y, 76, 2, 26, 14)) { files_hot = 2; files_up(); return; }
    if (in(x, y, 216, 19, 12, lh / 2)) { if (files_top > 0) files_top -= FROWS - 1; if (files_top < 0) files_top = 0; return; }
    if (in(x, y, 216, 19 + lh / 2, 12, lh / 2)) { if (files_top + FROWS < n) files_top += FROWS - 1; return; }
    if (in(x, y, 4, 22, 208, FROWS * 12)) {
        int i = files_top + (y - 22) / 12;
        if (i < n) { if (dbl && i == files_sel) files_open_sel(); else files_sel = i; }
        return;
    }
    if (in(x, y, 2, 122, 34, 14)) { files_hot = 1; files_open_sel(); }
    if (in(x, y, 38, 122, 40, 14)) { files_hot = 4; files_delete_sel(); }
    if (in(x, y, 80, 122, 44, 14)) { files_hot = 5; files_rename_sel(); }
    if (in(x, y, 126, 122, 32, 14)) { files_hot = 6; files_copy_sel(); }
    if (in(x, y, 160, 122, 36, 14)) { files_hot = 7; files_paste(); }
    if (in(x, y, 2, 138, 64, 12)) { files_hot = 8; files_new_folder(); }
#ifdef HALCYON_APP
    (void)sd_check;
#else
    if (in(x, y, 68, 138, 52, 12)) { files_hot = 3; sd_check(); }
#endif
}
static void files_release(void) { files_hot = -1; }
static const App app_files = { "Files", icon_files, 230, 166, 0, files_draw, files_press, 0, files_release, 0 };

static int nl_sd(void); static const char *nl_cfg_dir(void);
void fat_now(u16 *fd, u16 *ft);
/* =============================== Notes ================================ */
/* Notes: write and keep notes on the SD card (in /Notes), and read any text (documents, web page
 * source, logs). Its size follows its window (maximised: more lines, wider text). */
#define RD_W0 260
#define RD_H0 186
#define NT_TB 17                                       /* the toolbar */
static int rd_cw = RD_W0, rd_ch = RD_H0;
#define RD_W rd_cw
#define RD_H (rd_ch - NT_TB)                           /* the text area */
#define RD_COLS ((RD_W - 20) / 6)
#define RD_ROWS ((RD_H - 6) / 10)
static const char *rd_text; static u32 rd_len;
#define RD_MAXL 6000
static u32 rd_line[RD_MAXL]; static u16 rd_llen[RD_MAXL]; static s16 rd_pic[RD_MAXL]; static u8 rd_picrow[RD_MAXL]; static int rd_nlines, rd_top;
/* the note being written */
#define NT_MAX (64 * 1024)
static char nt_buf[NT_MAX]; static u32 nt_len, nt_cur; static int nt_dirty, nt_typing, nt_hot = -1, nt_listing;
static char nt_dir[160], nt_name[64];                  /* where it is saved ("" = not yet) */
static char nt_msg[96];
#define NT_EDIT (rd_text == nt_buf)
/* selection (drag across text) and Undo (the last 8 changes to a note) */
static u32 sel_a, sel_b; static int sel_on, rd_dragging; static const char *sel_of;
static int sel_have(void);
#define UNDO_N 8
static char undo_mem[UNDO_N][NT_MAX]; static u32 undo_len[UNDO_N], undo_cur[UNDO_N]; static int undo_n, undo_top, undo_kind; static u32 undo_ms;
/* Pictures shown inside pages: rd_getpic(n) gives the picture for link n, if it has been loaded. */
#include "page.h"
typedef PagePic RdPic;
static const RdPic *(*rd_getpic)(int n);
#define RD_PIC_W (RD_W0 - 14 - 8)
#define RD_PIC_H 170
static int pic_line_link(u32 i) {                     /* "[Picture...][n]" line: n, else 0 */
    if (i + 8 > rd_len || mem_cmp(rd_text + i, "[Picture", 8)) return 0;
    u32 e = i; while (e < rd_len && rd_text[e] != '\n') e++;
    if (e < i + 3 || rd_text[e - 1] != ']') return 0;
    u32 b = e - 1; int v = 0, mul = 1; while (b > i && rd_text[b - 1] >= '0' && rd_text[b - 1] <= '9') { v += (rd_text[b - 1] - '0') * mul; mul *= 10; b--; }
    return b > i && rd_text[b - 1] == '[' ? v : 0;
}
static void rd_wrap(void) {
    rd_nlines = 0; u32 i = 0;
    while (i < rd_len && rd_nlines < RD_MAXL) {
        int pl = rd_getpic ? pic_line_link(i) : 0; const RdPic *pp = pl ? rd_getpic(pl) : 0;
        if (pp) {                                      /* a loaded picture: rows of 10 pixels */
            int rows = (pp->h + 4 + 9) / 10;
            for (int r = 0; r < rows && rd_nlines < RD_MAXL; r++) { rd_line[rd_nlines] = i; rd_llen[rd_nlines] = 0; rd_pic[rd_nlines] = (s16)pl; rd_picrow[rd_nlines++] = (u8)r; }
            while (i < rd_len && rd_text[i] != '\n') i++;
            if (i < rd_len) i++;
            continue;
        }
        u32 s = i, last_sp = 0; int n = 0;
        while (i < rd_len && rd_text[i] != '\n' && n < RD_COLS) { if (rd_text[i] == ' ') last_sp = i; i++; n++; }
        if (i < rd_len && rd_text[i] != '\n' && last_sp > s) { i = last_sp + 1; n = (int)(last_sp - s); }
        rd_line[rd_nlines] = s; rd_pic[rd_nlines] = 0; rd_llen[rd_nlines++] = (u16)n;
        if (i < rd_len && rd_text[i] == '\n') i++;
    }
}
static char rd_title[44];
static void (*rd_link)(int n);                          /* set when showing a web page */
static void nt_title(void) {
    char t[44] = "Inbox - ";
    if (NT_EDIT) { cat_(t, nt_name[0] ? nt_name : "Untitled"); if (nt_dirty) cat_(t, "*"); }
    else cat_(t, rd_title);
    t[27] = 0; ui_set_title(APP_NOTES, t);
}
void reader_open_page(const char *title, const char *text, u32 len, void (*link)(int n));
void reader_open_text(const char *title, const char *text, u32 len) { reader_open_page(title, text, len, 0); }
static const RdPic *(*rd_next_getpic)(int n);
void reader_next_pics(const RdPic *(*get)(int n)) { rd_next_getpic = get; }   /* pictures for the next reader_open_page */
static void nt_keep_unsaved(void);
void reader_open_page(const char *title, const char *text, u32 len, void (*link)(int n)) {
    if (NT_EDIT && nt_dirty) nt_keep_unsaved();
    rd_link = link; rd_getpic = rd_next_getpic; rd_next_getpic = 0;
    rd_text = text; rd_len = len; nt_listing = 0; sel_on = 0;
    rd_title[0] = 0; int k = 0; for (int i = 0; title[i] && k < 40; i++) rd_title[k++] = title[i]; rd_title[k] = 0;
    rd_top = 0; rd_wrap(); nt_title(); ui_dirty();                  /* already open (a link followed): lay it out again */
    ui_open(APP_NOTES, -2);
}
static int nt_lossy;
static void nt_new(void) {
    if (NT_EDIT && nt_dirty) nt_keep_unsaved();
    rd_link = 0; rd_getpic = 0; nt_len = 0; nt_cur = 0; nt_dirty = 0; nt_dir[0] = 0; nt_name[0] = 0; nt_lossy = 0; nt_listing = 0; sel_on = 0; undo_n = 0;
    rd_text = nt_buf; rd_len = 0; rd_top = 0; rd_wrap(); nt_title();
}
/* Files: a text file on the SD card opens here to edit (up to 64 KB; bigger ones only to read) */
static int nt_lossy;                                   /* the file has letters the font hasn't: saving over it would lose them */
int notes_open_file(const char *dir, const char *name) {
    u32 got = 0, size = 0; char full[224] = ""; cat_(full, dir); if (dir[1]) cat_(full, "/"); cat_(full, name);
    char one[4]; if (!fat_read_at(full, 0, one, 1, &got, &size) || size >= NT_MAX) return 0;
    if (NT_EDIT && nt_dirty) nt_keep_unsaved();
    if (!fat_read(full, nt_buf, NT_MAX - 1, &got)) return 0;
    u32 o = 0; for (u32 i = 0; i < got; i++) if (nt_buf[i] != '\r' && nt_buf[i]) nt_buf[o++] = nt_buf[i];   /* Windows line ends */
    if (got >= 3 && !mem_cmp(nt_buf, "\xEF\xBB\xBF", 3)) { memmove(nt_buf, nt_buf + 3, o - 3); o -= 3; }
    nt_lossy = 0; for (const char *p = nt_buf, *e = nt_buf + o; p < e;) { char t[4]; u32 cp = utf8_get(&p, e); if (cp != '?' && font_put(cp, t) && t[0] == '?') { nt_lossy = 1; break; } }
    o = text_to_font(nt_buf, o);
    nt_len = o; nt_cur = 0; nt_dirty = 0; nt_listing = 0; sel_on = 0; undo_n = 0;
    int k = 0; for (; dir[k] && k < 159; k++) nt_dir[k] = dir[k]; nt_dir[k] = 0;
    k = 0; for (; name[k] && k < 63; k++) nt_name[k] = name[k]; nt_name[k] = 0;
    rd_link = 0; rd_getpic = 0; rd_text = nt_buf; rd_len = nt_len; rd_top = 0;
    ui_open(APP_NOTES, -3);
    return 1;
}
static void rd_open(int arg) {
    if (arg == -3) { rd_wrap(); nt_title(); return; }
    if (arg == -2) { rd_top = 0; rd_wrap(); nt_title(); return; }
    if (arg >= 0) {                                       /* a document from HSYS */
        rd_link = 0; rd_getpic = 0; rd_text = hsys_data(arg, &rd_len);
        rd_title[0] = 0; cat_(rd_title, hsys_name(arg)); rd_top = 0; rd_wrap(); nt_title(); return;
    }
    if (!rd_text) nt_new(); else { rd_wrap(); nt_title(); }   /* from the desktop: what was open, or a new note */
}
/* ---- the cursor ---- */
static int nt_row_of(u32 pos, int *col) {
    if (!rd_nlines) { *col = 0; return 0; }
    if (pos == nt_len && nt_len && nt_buf[nt_len - 1] == '\n') { *col = 0; return rd_nlines; }   /* after a final Enter */
    int r = rd_nlines - 1;
    for (int i = 1; i < rd_nlines; i++) if (rd_line[i] > pos) { r = i - 1; break; }
    int c = (int)(pos - rd_line[r]); if (c > rd_llen[r]) c = rd_llen[r];
    *col = c; return r;
}
static u32 nt_pos_at(int row, int col) {
    if (row >= rd_nlines) return nt_len;
    if (row < 0) return 0;
    if (col > rd_llen[row]) col = rd_llen[row];
    if (col < 0) col = 0;
    return rd_line[row] + (u32)col;
}
static void nt_show_cursor(void) {
    int col, r = nt_row_of(nt_cur, &col);
    if (r < rd_top) rd_top = r;
    if (r >= rd_top + RD_ROWS) rd_top = r - RD_ROWS + 1;
    if (rd_top < 0) rd_top = 0;
}
static void nt_changed(void) { nt_dirty = 1; rd_len = nt_len; rd_wrap(); nt_show_cursor(); nt_title(); ui_dirty(); }
static void nt_snap(int kind) {                       /* keep the note as it is now, for Undo (typing in a burst is one step) */
    u32 now = plat_ms();
    if (kind == 1 && undo_kind == 1 && now - undo_ms < 1500 && undo_n) { undo_ms = now; return; }
    if (kind == 2 && undo_kind == 2 && now - undo_ms < 1500 && undo_n) { undo_ms = now; return; }
    undo_top = (undo_top + 1) % UNDO_N; if (undo_n < UNDO_N) undo_n++;
    memcpy(undo_mem[undo_top], nt_buf, nt_len); undo_len[undo_top] = nt_len; undo_cur[undo_top] = nt_cur;
    undo_kind = kind; undo_ms = now;
}
static void nt_del_range(u32 a, u32 b) { memmove(nt_buf + a, nt_buf + b, nt_len - b); nt_len -= b - a; nt_cur = a; sel_on = 0; }
static void nt_changed(void);
static void nt_key(int ch) {
    if (!NT_EDIT) return;
    if (ch == 8 || (ch >= 32 || ch == '\n')) {
        if (sel_have()) {                                 /* typing over a selection replaces it */
            u32 a = sel_a < sel_b ? sel_a : sel_b, b = sel_a < sel_b ? sel_b : sel_a;
            nt_snap(3); nt_del_range(a, b);
            if (ch == 8) { nt_changed(); return; }
        } else nt_snap(ch == 8 ? 2 : 1);
    }
    if (ch == 8) { if (nt_cur) { memmove(nt_buf + nt_cur - 1, nt_buf + nt_cur, nt_len - nt_cur); nt_len--; nt_cur--; nt_changed(); } return; }
    if (ch >= 0x11 && ch <= 0x14) {
        int col, r = nt_row_of(nt_cur, &col);
        if (ch == 0x11 && nt_cur) nt_cur--;
        else if (ch == 0x12 && nt_cur < nt_len) nt_cur++;
        else if (ch == 0x13 && r > 0) nt_cur = nt_pos_at(r - 1, col);
        else if (ch == 0x14) nt_cur = nt_pos_at(r + 1, col);
        nt_show_cursor(); ui_dirty(); return;
    }
    if (nt_len >= NT_MAX - 1) { sound_play(SND_ERROR); nt_msg[0] = 0; cat_(nt_msg, "The note is full (64 KB)"); return; }
    memmove(nt_buf + nt_cur + 1, nt_buf + nt_cur, nt_len - nt_cur); nt_buf[nt_cur++] = (char)ch; nt_len++;
    nt_changed();
}
static const char *nt_line(int *cur) {                 /* for the keyboard: the line being typed */
    static char l[80]; int col, r = nt_row_of(nt_cur, &col);
    int n = r < rd_nlines ? rd_llen[r] : 0; if (n > 79) n = 79;
    for (int i = 0; i < n; i++) l[i] = nt_buf[rd_line[r] + i]; l[n] = 0;
    *cur = col; return l;
}
static void nt_type_done(int ok) { (void)ok; nt_typing = 0; ui_dirty(); }
static void nt_type(void) {
    if (!NT_EDIT) {                                       /* reading something: write on a copy of it */
        u32 n = rd_len < NT_MAX - 1 ? rd_len : NT_MAX - 1, o = 0;
        for (u32 i = 0; i < n; i++) if (rd_text[i] != '\r') nt_buf[o++] = rd_text[i];
        nt_len = o; nt_cur = 0; nt_dirty = 1; nt_dir[0] = 0; nt_name[0] = 0;
        rd_link = 0; rd_getpic = 0; rd_text = nt_buf; rd_len = nt_len; rd_wrap(); nt_title();
    }
    nt_typing = 1; ui_move_to_top(APP_NOTES);
    ui_keyboard_live("Typing in Inbox", nt_key, nt_line, nt_type_done);
}
/* ---- saving ---- */
static int nt_folder(void) {                          /* /Notes, made the first time */
    FatEnt e; if (fat_stat("/Notes", &e)) return e.dir;
    u16 fd, ft; fat_now(&fd, &ft); return fat_mkdir("/", "Notes", fd, ft);
}
static int nt_write(const char *dir, const char *name, const char *text, u32 len) {
    u16 fd, ft; fat_now(&fd, &ft);
    if (text_has_high(text, len)) {                          /* accented letters: UTF-8 in the file */
        u32 hs, k = 0; char *h = plat_heap(&hs); if (!h || len > (4u << 20)) return 0;
        h += 16u << 20; for (u32 i = 0; i < len; i++) k += (u32)font_utf8((u8)text[i], h + k);
        text = h; len = k;
    }
    return nl_sd() && fat_save(dir, name, text, len, fd, ft);
}
static void nt_save(void);
static char nt_newname[64];
static void nt_free_name(char *nm) {                     /* in /Notes: "X.txt", or "X 2.txt", "X 3.txt" when it is taken */
    char base[64], ext[64] = "", p[80]; FatEnt e; int dot = -1; base[0] = 0; cat_(base, nm);
    for (int i = 0; base[i]; i++) if (base[i] == '.') dot = i;
    if (dot > 0) { cat_(ext, base + dot); base[dot] = 0; }
    for (int n = 2; n < 1000; n++) {
        p[0] = 0; cat_(p, "/Notes/"); cat_(p, nm); if (!fat_stat(p, &e)) return;
        char t[16] = " ", d[12]; itoa_(n, d); cat_(t, d); int room = 63 - strlen_(ext) - strlen_(t); if (room < 1) return;
        int k = 0; for (; base[k] && k < room; k++) nm[k] = base[k]; nm[k] = 0; for (int i = 0; t[i]; i++) nm[k++] = t[i]; for (int i = 0; ext[i]; i++) nm[k++] = ext[i]; nm[k] = 0;
    }
}
static int ieq_(const char *a, const char *b);
static void nt_saveas_done(int ok) {
    if (!ok || !nt_newname[0]) return;
    int dot = 0; for (int i = 0; nt_newname[i]; i++) if (nt_newname[i] == '.') dot = 1;
    if (!dot && strlen_(nt_newname) < 59) cat_(nt_newname, ".txt");
    nt_msg[0] = 0;
    if (!nl_sd() || !nt_folder()) { cat_(nt_msg, "Can't make /Notes: "); cat_(nt_msg, fat_write_error()); sound_play(SND_ERROR); return; }
    if (!(NT_EDIT && !nt_lossy && !mem_cmp(nt_dir, "/Notes", 7) && ieq_(nt_name, nt_newname))) nt_free_name(nt_newname);   /* never over another note */
    if (!NT_EDIT) {                                       /* a copy of what is being read */
        if (nt_write("/Notes", nt_newname, rd_text, rd_len)) { cat_(nt_msg, "Saved: /Notes/"); cat_(nt_msg, nt_newname); sound_play(SND_DING); }
        else { cat_(nt_msg, "Not saved: "); cat_(nt_msg, fat_write_error()); sound_play(SND_ERROR); }
        return;
    }
    nt_dir[0] = 0; cat_(nt_dir, "/Notes");
    int k = 0; for (; nt_newname[k] && k < 63; k++) nt_name[k] = nt_newname[k]; nt_name[k] = 0; nt_lossy = 0;
    nt_save(); if (!nt_dirty) { nt_msg[0] = 0; cat_(nt_msg, "Saved: /Notes/"); cat_(nt_msg, nt_name); }
}
static void nt_save_as(void) {
    nt_newname[0] = 0;
    if (NT_EDIT && nt_name[0]) cat_(nt_newname, nt_name);
    else if (NT_EDIT && nt_len) {                         /* the first words make the name */
        int k = 0; for (u32 i = 0; i < nt_len && k < 24 && nt_buf[i] != '\n'; i++) { char c = nt_buf[i]; if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || c == '.') continue; nt_newname[k++] = c; }
        while (k && nt_newname[k - 1] == ' ') k--; nt_newname[k] = 0;
    }
    if (!nt_newname[0]) cat_(nt_newname, NT_EDIT ? "My note" : rd_title);
    ui_keyboard("Save in /Notes as", nt_newname, 58, 0, nt_saveas_done);
}
static void nt_save(void) {
    if (!NT_EDIT || !nt_name[0] || nt_lossy) { nt_save_as(); if (NT_EDIT && nt_lossy) { nt_msg[0] = 0; cat_(nt_msg, "This file has letters Halcyon can't show: save a copy"); } return; }
    nt_msg[0] = 0;
    if (nt_write(nt_dir, nt_name, nt_buf, nt_len)) { nt_dirty = 0; nt_title(); cat_(nt_msg, "Saved"); sound_play(SND_DING); }
    else { cat_(nt_msg, "Not saved: "); cat_(nt_msg, fat_write_error()); sound_play(SND_ERROR); }
}
/* closing (or opening something else) with changes not saved: they are kept, not lost */
static void nt_keep_unsaved(void) {
    if (!nt_len) { nt_dirty = 0; return; }
    if (nt_name[0] && !nt_lossy && nt_write(nt_dir, nt_name, nt_buf, nt_len)) { nt_dirty = 0; ui_notify("Your note was saved", 1, 4000); return; }
    char nm[64] = "Unsaved note.txt"; int sd = nl_sd() && nt_folder(); if (sd) nt_free_name(nm);
    if (sd && nt_write("/Notes", nm, nt_buf, nt_len)) { nt_dirty = 0; char m[96] = "Kept in /Notes/"; cat_(m, nm); ui_notify(m, 1, 6000); return; }
    ui_notify("Your note could not be kept (SD card?)", 0, 6000);
}
static void rd_close(void) { if (NT_EDIT && nt_dirty) nt_keep_unsaved(); }
/* ---- Open: the notes in /Notes ---- */
#define NT_LMAX 400
static FatEnt nt_ents[NT_LMAX]; static int nt_nents, nt_ltop;
static void nt_open_list(void) {
    nt_msg[0] = 0; nt_nents = 0; nt_ltop = 0;
    if (!nl_sd()) { cat_(nt_msg, "No SD card"); return; }
    int n = fat_list("/Notes", nt_ents, NT_LMAX), k = 0;
    for (int i = 0; i < n; i++) if (!nt_ents[i].dir) nt_ents[k++] = nt_ents[i];
    nt_nents = k; nt_listing = 1;
}
/* ---- the toolbar ---- */
#define NT_NB 7
static const char *const nt_tb[NT_NB] = { "New", "Open", "Save", "Save as", "Type", "Find", "Mail" };
static const int nt_tw[NT_NB] = { 26, 30, 30, 44, 30, 28, 28 };
static char ml_text[256 * 1024];
/* a message (saved, not found, ...) shows in a strip at the bottom of the text */
static int tools_shown(void);
#define TB_ROW 15
static void nt_msg_strip(int cx, int cy) {
    if (!nt_msg[0]) return;
    int cols = (RD_W - 24) / 6, n = strlen_(nt_msg), two = n > cols;
    int y = cy + RD_H - (two ? 23 : 13) - (tools_shown() ? TB_ROW : 0); gfx_fill(cx + 2, y, RD_W - 18, two ? 21 : 11, C_FACE); gfx_hline(cx + 2, y - 1, RD_W - 18, C_SHADOW);
    gfx_clip(cx + 2, y, RD_W - 18, two ? 21 : 11);
    if (!two) gfx_text(cx + 5, y + 2, nt_msg, C_TEXT);
    else { int cut = cols; for (int i = cols; i > cols / 2; i--) if (nt_msg[i] == ' ') { cut = i; break; }
           char a[80]; int k = 0; for (; k < cut && k < 79; k++) a[k] = nt_msg[k]; a[k] = 0; gfx_text(cx + 5, y + 2, a, C_TEXT);
           const char *b = nt_msg + cut; while (*b == ' ') b++; gfx_text(cx + 5, y + 12, b, C_TEXT); }
    gfx_noclip(); gfx_clip(cx, cy - NT_TB, RD_W, rd_ch);
}
static void rd_scroll(int d);
/* ---- Find: the next place the words appear, from the top line shown (or after the last one found) ---- */
static char fd_word[48]; static u32 fd_pos, fd_len; static const char *fd_text;
static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static void rd_find_done(int ok) {
    if (!ok || !fd_word[0] || !rd_text) return;
    int n = strlen_(fd_word);
    u32 from = fd_len && fd_text == rd_text ? fd_pos + 1 : (rd_top < rd_nlines ? rd_line[rd_top] : 0);
    nt_listing = 0; nt_msg[0] = 0;
    for (int pass = 0; pass < 2; pass++) {
        u32 a = pass ? 0 : from, b = pass ? from : rd_len;
        for (u32 i = a; i + (u32)n <= rd_len && i < b; i++) {
            int j = 0; while (j < n && lc((u8)rd_text[i + j]) == lc((u8)fd_word[j])) j++;
            if (j < n) continue;
            fd_pos = i; fd_len = (u32)n; fd_text = rd_text;
            int r = 0; for (int k = 0; k < rd_nlines; k++) { if (rd_line[k] <= i) r = k; else break; }
            if (r < rd_top || r >= rd_top + RD_ROWS - 1) { rd_top = r - RD_ROWS / 3; rd_scroll(0); }
            if (NT_EDIT) nt_cur = i;
            if (pass) cat_(nt_msg, "Found again from the top");
            ui_dirty(); return;
        }
    }
    fd_len = 0; cat_(nt_msg, "Not found: "); cat_(nt_msg, fd_word); sound_play(SND_ERROR); ui_dirty();
}
static void rd_find(void) {
    if (nt_listing) { nt_listing = 0; nt_title(); }
    ui_keyboard("Find (OK again: the next one)", fd_word, 40, 0, rd_find_done);
}
/* ---- Mail: an email account read over POP3 with TLS (mail.c). Messages stay on the server. ---- */
#include "mail.h"
static int ml_loaded, ml_top, ml_checked, ml_failed, ml_busy;
static int ml_alerts = 15, ml_new, ml_stale; static u32 ml_last_bg; static char ml_seen[80];   /* new-mail alerts: every N minutes (0 off) */
static char ml_server[72], ml_user[64], ml_pass[64];

static void ml_load_cfg(void);
void apps_mail_cfg(void) { ml_load_cfg(); }          /* Calendar: the Google sign-in in MAIL.CFG */
static void ml_load_cfg(void) {
    if (ml_loaded || !apps_sd_soon()) return; ml_loaded = 1;
    static char t[1536]; u32 got = 0;
    if (!fat_read("/halcyon/MAIL.CFG", t, sizeof t - 1, &got) && !fat_read("/MAIL.CFG", t, sizeof t - 1, &got)) return;
    t[got] = 0; mail_cfg.port = 995;
    for (char *l = t; *l;) {
        char *e = l; while (*e && *e != '\n') e++; char keep = *e; *e = 0;
        int k = strlen_(l); while (k && l[k - 1] == '\r') l[--k] = 0;
        char *dst = 0; int max = 0;
        if (!mem_cmp(l, "server=", 7)) { dst = mail_cfg.server; max = 63; l += 7; }
        else if (!mem_cmp(l, "user=", 5)) { dst = mail_cfg.user; max = 63; l += 5; }
        else if (!mem_cmp(l, "pass=", 5)) { dst = mail_cfg.pass; max = 63; l += 5; }
        else if (!mem_cmp(l, "client_id=", 10)) { dst = mail_cfg.client_id; max = 127; l += 10; }
        else if (!mem_cmp(l, "client_secret=", 14)) { dst = mail_cfg.client_secret; max = 63; l += 14; }
        else if (!mem_cmp(l, "refresh=", 8)) { dst = mail_cfg.refresh; max = 255; l += 8; }
        else if (!mem_cmp(l, "seen=", 5)) { dst = ml_seen; max = 79; l += 5; }
        else if (!mem_cmp(l, "alerts=", 7)) { int v = 0; for (l += 7; *l >= '0' && *l <= '9'; l++) { if (v < 10000) v = v * 10 + (*l - '0'); } ml_alerts = v > 1440 ? 1440 : v; }
        else if (!mem_cmp(l, "port=", 5)) { int v = 0; for (l += 5; *l >= '0' && *l <= '9'; l++) v = v * 10 + (*l - '0'); if (v > 0 && v < 65536) mail_cfg.port = (u16)v; }
        if (dst) { int i = 0; for (; l[i] && i < max; i++) dst[i] = l[i]; dst[i] = 0; }
        if (!keep) break; l = e + 1;
    }
}
static int ml_save_cfg(void) {
    static char t[1536]; t[0] = 0; char pn[8]; itoa_(mail_cfg.port ? mail_cfg.port : 995, pn);
    cat_(t, "# Halcyon Inbox: your email account (POP3 with TLS). The password or Google sign-in is kept here:\n# keep this SD card private.\n");
    cat_(t, "server="); cat_(t, mail_cfg.server); cat_(t, "\nport="); cat_(t, pn); cat_(t, "\nuser="); cat_(t, mail_cfg.user); cat_(t, "\npass="); cat_(t, mail_cfg.pass); cat_(t, "\n");
    { char a[8]; itoa_(ml_alerts, a); cat_(t, "alerts="); cat_(t, a); cat_(t, "\nseen="); cat_(t, ml_seen); cat_(t, "\n"); }
    if (MAIL_GOOGLE) { cat_(t, "client_id="); cat_(t, mail_cfg.client_id); cat_(t, "\nclient_secret="); cat_(t, mail_cfg.client_secret); cat_(t, "\nrefresh="); cat_(t, mail_cfg.refresh); cat_(t, "\n"); }
    u16 fd, ft; fat_now(&fd, &ft);
    return nl_sd() && fat_save(nl_cfg_dir(), "MAIL.CFG", t, (u32)strlen_(t), fd, ft);
}
static void ml_log(int ok, const char *m) { (void)ok; nt_msg[0] = 0; int k = 0; for (; m[k] && k < 94; k++) nt_msg[k] = m[k]; nt_msg[k] = 0; ui_draw_now(); }
static void ml_check(void) {
    ml_checked = 1; ml_top = 0;
    ml_busy = 1; int ok = mail_check(ml_log); ml_failed = !ok; ml_busy = 0;
    if (ok) { ml_new = 0; ml_stale = 0; ml_last_bg = plat_ms();
              int same = 1; for (int i = 0; i < 80; i++) { if (ml_seen[i] != mail_newest_uid[i]) { same = 0; break; } if (!ml_seen[i]) break; }
              if (!same) { memcpy(ml_seen, mail_newest_uid, 80); ml_save_cfg(); } }
    sound_play(ok ? SND_DING : SND_ERROR); ui_dirty();
}
static void ml_title(void) { ui_set_title(APP_NOTES, "Inbox - Mail"); }
static void ml_show(void) {
    ml_load_cfg();
    if (NT_EDIT && nt_dirty) nt_keep_unsaved();
    nt_listing = 2; ml_title(); ui_draw_now();
    if ((!ml_checked || ml_stale || ml_new) && mail_cfg.server[0] && net_cfg.up) ml_check();
}
/* Account: three questions on the keyboard, then saved to MAIL.CFG */
static void ml_pass_done(int ok) {
    if (!ok) return;
    memcpy(mail_cfg.pass, ml_pass, 64);
    nt_msg[0] = 0; cat_(nt_msg, ml_save_cfg() ? "Account saved in MAIL.CFG" : "Not saved (SD card?)");
    ml_checked = 0; mail_n = 0; ui_dirty();
    if (net_cfg.up) { ui_draw_now(); ml_check(); }
}
static void ml_user_done(int ok) {
    if (!ok || !ml_user[0]) return;
    memcpy(mail_cfg.user, ml_user, 64);
    if (MAIL_GOOGLE) { memcpy(ml_pass, mail_cfg.pass, 64); ml_pass_done(1); return; }   /* Google sign-in: no password to ask for */
    memcpy(ml_pass, mail_cfg.pass, 64);
    ui_keyboard("Password (Gmail: an app password)", ml_pass, 60, 1, ml_pass_done);
}
static void ml_server_done(int ok) {
    if (!ok || !ml_server[0]) return;
    int port = 995, k = 0; char *c = 0; for (char *p = ml_server; *p; p++) if (*p == ':') c = p;
    if (c) { int v = 0; for (char *p = c + 1; *p >= '0' && *p <= '9'; p++) v = v * 10 + (*p - '0'); if (v > 0 && v < 65536) port = v; *c = 0; }
    for (; ml_server[k] && k < 63; k++) mail_cfg.server[k] = ml_server[k]; mail_cfg.server[k] = 0; mail_cfg.port = (u16)port;
    memcpy(ml_user, mail_cfg.user, 64);
    ui_keyboard("Your email address (user name)", ml_user, 60, 0, ml_user_done);
}
static void ml_account(void) {
    ml_load_cfg(); ml_server[0] = 0; cat_(ml_server, mail_cfg.server[0] ? mail_cfg.server : "pop.gmail.com");
    if (mail_cfg.port && mail_cfg.port != 995) { char pn[8]; itoa_(mail_cfg.port, pn); cat_(ml_server, ":"); cat_(ml_server, pn); }
    ui_keyboard("Mail server (POP3 over TLS)", ml_server, 70, 0, ml_server_done);
}
/* ---- new-mail alerts: every few minutes, while nothing else is going on ---- */
static char ml_alerted[80]; static int web_busy;
int mail_has_new(void) { return ml_new; }
void mail_open_new(void) { ui_open(APP_NOTES, -3); ml_show(); }
void mail_bg_tick(void) {
    static u32 tried; u32 now = plat_ms();
    if (!ml_loaded) { if (now - tried < 30000 && tried) return; tried = now; if (!nl_sd()) return; ml_load_cfg(); }
    u32 every = (u32)ml_alerts * 60000;
    if (!ml_alerts || !mail_cfg.server[0] || !net_cfg.up || ml_busy) return;
    if (!ml_last_bg) { ml_last_bg = now - every + 90000; return; }          /* the first look: 1.5 minutes after going online */
    if (now - ml_last_bg < every) return;
    extern int video_busy(void); int ui_quiet(u32 ms);
    if (video_busy() || http_stream_state() == 1 || net_line_hook || web_busy || !ui_quiet(20000)) return;   /* not while you're busy, or a download runs */
    ml_last_bg = now;
    MailItem it; memset(&it, 0, sizeof it); char uid[80];
    ml_busy = 1; int t = mail_peek(uid, sizeof uid, &it, 0); ml_busy = 0;
    if (t < 0) { ml_last_bg = now - every + 120000; return; }               /* couldn't: try again in 2 minutes */
    if (!uid[0]) return;
    if (!ml_seen[0]) { memcpy(ml_seen, uid, 80); ml_save_cfg(); return; }   /* the first time: this is where "new" starts */
    int seen = 1, told = 1;
    for (int i = 0; i < 80; i++) { if (uid[i] != ml_seen[i]) seen = 0; if (!uid[i]) break; }
    for (int i = 0; i < 80; i++) { if (uid[i] != ml_alerted[i]) told = 0; if (!uid[i]) break; }
    if (seen || told) return;
    memcpy(ml_alerted, uid, 80); ml_new = 1; ml_stale = 1;
    char m[120] = "New mail from "; cat_(m, it.from[0] ? it.from : "someone"); if (it.subject[0]) { cat_(m, ": "); cat_(m, it.subject); }
    m[90] = 0; ui_notify(m, 1, 10000); sound_play(SND_DING); ui_dirty();
}
#define ML_ROW 22
#define ML_TOP 20
static int ml_rows(void) { return (RD_H - ML_TOP - 4) / ML_ROW; }
static void ml_scroll(int d) { int most = mail_n - ml_rows(); if (most < 0) most = 0; ml_top += d; if (ml_top > most) ml_top = most; if (ml_top < 0) ml_top = 0; }
static void ml_draw(int cx, int cy) {
    gfx_button(cx + 3, cy + 3, 40, 14, nt_hot == 20, "Check");
    gfx_button(cx + 45, cy + 3, 50, 14, nt_hot == 21, "Account");
    { char al[20] = "Alerts "; if (ml_alerts) { char z[6]; itoa_(ml_alerts, z); cat_(al, z); cat_(al, "m"); } else cat_(al, "off");
      gfx_button(cx + 97, cy + 3, 68, 14, nt_hot == 23, al); }
    char t[48] = "";
    if (mail_cfg.server[0]) { if (ml_busy) cat_(t, "Checking..."); else if (MAIL_GOOGLE && !(ml_checked && !ml_failed)) cat_(t, "Google sign-in"); else if (ml_checked && !ml_failed) { char k[8]; itoa_(mail_total, k); cat_(t, k); cat_(t, mail_total == 1 ? " message" : " messages"); } else cat_(t, mail_cfg.user); }
    gfx_clip(cx + 168, cy + 2, RD_W - 184, 16); gfx_text(cx + 170, cy + 6, t, C_SHADOW); gfx_noclip(); gfx_clip(cx, cy - NT_TB, RD_W, rd_ch);
    gfx_hline(cx + 2, cy + ML_TOP - 1, RD_W - 18, C_SHADOW);
    int y0 = cy + ML_TOP;
    if (!mail_cfg.server[0]) {
        static const char *const help[] = { "Read your email here (POP3 over TLS).", "", "Tap Account and enter:", " - the mail server, e.g. pop.gmail.com", " - your email address", " - your password", "", "Gmail without an app password: open", "GMAIL-SETUP.HTML (in /halcyon on the card)", "on a computer. Help > Inbox: Gmail.", "", "The password is kept in /halcyon/MAIL.CFG", "on the SD card: keep the card private." };
        for (int i = 0; i < (int)(sizeof help / sizeof *help) && y0 + 4 + i * 10 < cy + RD_H - 10; i++) gfx_text(cx + 6, y0 + 4 + i * 10, help[i], i == 0 ? C_TEXT : C_SHADOW);
        return;
    }
    if (!mail_n) { gfx_text(cx + 6, y0 + 6, ml_busy ? "Getting your mail..." : !net_cfg.up ? "Not online: join Wi-Fi, then tap Check." : ml_failed ? "Couldn't get your mail (see below)." : ml_checked ? "No messages." : "Tap Check to get your mail.", C_SHADOW); return; }
    for (int r = 0; r < ml_rows() && ml_top + r < mail_n; r++) {
        const MailItem *m = &mail_items[ml_top + r]; int y = y0 + r * ML_ROW;
        gfx_icon(cx + 3, y + 3, icon_inbox);
        gfx_clip(cx + 22, y, RD_W - 40, ML_ROW);
        gfx_text(cx + 22, y + 2, m->from[0] ? m->from : "(unknown)", C_TEXT); gfx_text(cx + 23, y + 2, m->from[0] ? m->from : "(unknown)", C_TEXT);
        gfx_text(cx + 22, y + 12, m->subject, C_SHADOW);
        gfx_noclip(); gfx_clip(cx, cy - NT_TB, RD_W, rd_ch);
        gfx_hline(cx + 20, y + ML_ROW - 1, RD_W - 36, C_FACE);
    }
    int sx = cx + RD_W - 14;                                /* up / down */
    gfx_fill(sx, cy, 14, RD_H, C_LIGHT);
    gfx_button(sx, cy, 14, RD_H / 2, 0, 0); gfx_button(sx, cy + RD_H / 2, 14, RD_H - RD_H / 2, 0, 0);
    for (int i = 0; i < 4; i++) { gfx_hline(sx + 7 - i, cy + RD_H / 4 + i, 2 * i + 1, C_TEXT); gfx_hline(sx + 7 - i, cy + 3 * RD_H / 4 - i, 2 * i + 1, C_TEXT); }
}
/* an attachment: saved in /Mail, then opened by the program for it */
static int mail_folder(void) { FatEnt e; if (fat_stat("/Mail", &e)) return e.dir; u16 fd, ft; fat_now(&fd, &ft); return fat_mkdir("/", "Mail", fd, ft); }
static void ml_att_open(int n) {
    if (n < 1 || n > mail_msg.natt) return;
    const char *name = mail_msg.att[n - 1].name; u32 len = 0;
    nt_msg[0] = 0; cat_(nt_msg, "Getting "); cat_(nt_msg, name); ui_draw_now();
    const u8 *d = mail_att_data(n - 1, &len, ml_log);
    if (!d) { sound_play(SND_ERROR); ui_dirty(); return; }
    u16 fd, ft; fat_now(&fd, &ft);
    if (!nl_sd() || !mail_folder() || !fat_save("/Mail", name, d, len, fd, ft)) { nt_msg[0] = 0; cat_(nt_msg, "Not saved: "); cat_(nt_msg, fat_write_error()); sound_play(SND_ERROR); ui_dirty(); return; }
    char full[96] = "/Mail/"; cat_(full, name);
    nt_msg[0] = 0; cat_(nt_msg, "Saved in /Mail/"); cat_(nt_msg, name);
    if (ext_is(name, pic_ext)) { ui_draw_now(); if (pictures_load_file(name, full)) return; }
    else if (ext_is(name, mp3_ext) || ext_is(name, wav_ext)) { if (music_open_file(full)) return; }
    else if (ext_is(name, epub_ext)) { ui_open(APP_BOOKS, 0); books_open_file(full); return; }
    else if (ext_is(name, text_ext)) { int notes_open_file(const char *dir, const char *name); if (notes_open_file("/Mail", name)) return; }
    else { cat_(nt_msg, " (open it from Files)"); }
    sound_play(SND_DING); ui_dirty();
}
static void ml_open(int i) {
    const MailItem *m = &mail_items[i]; u32 len = 0;
    if (!mail_read(m->num, ml_text, sizeof ml_text, &len, ml_log)) { sound_play(SND_ERROR); return; }
    nt_msg[0] = 0;
    reader_open_page(m->subject, ml_text, len, mail_msg.natt ? ml_att_open : 0);
}
static void ml_press(int x, int y, int btn) {
    if (btn == 1) { nt_listing = 0; nt_title(); return; }
    if (x >= RD_W - 14) { ml_scroll(y < RD_H / 2 ? -ml_rows() : ml_rows()); return; }
    if (in(x, y, 3, 3, 40, 14)) { nt_hot = 20; nt_msg[0] = 0; ui_draw_now(); ml_check(); return; }
    if (in(x, y, 45, 3, 50, 14)) { nt_hot = 21; ml_account(); return; }
    if (in(x, y, 97, 3, 68, 14)) {
        nt_hot = 23; static const int steps[5] = { 0, 5, 15, 30, 60 }; int k = 0; for (int i = 0; i < 5; i++) if (steps[i] == ml_alerts) k = i;
        ml_alerts = steps[(k + 1) % 5]; nt_msg[0] = 0;
        if (ml_alerts) { char z[6]; itoa_(ml_alerts, z); cat_(nt_msg, "New-mail alerts: every "); cat_(nt_msg, z); cat_(nt_msg, " minutes (when idle)"); }
        else cat_(nt_msg, "New-mail alerts: off");
        if (mail_cfg.server[0]) ml_save_cfg(); return;
    }
    int r = (y - ML_TOP) / ML_ROW;
    if (y >= ML_TOP && r < ml_rows() && ml_top + r < mail_n) ml_open(ml_top + r);
}
/* ---- copy, cut, paste, undo: the bar along the bottom (editing, or with text selected) ---- */
static int sel_have(void) { return sel_on && sel_of == rd_text && sel_a != sel_b && rd_text; }
static void sel_range(u32 *a, u32 *b) { *a = sel_a < sel_b ? sel_a : sel_b; *b = sel_a < sel_b ? sel_b : sel_a; if (*b > rd_len) *b = rd_len; }
static int tools_shown(void) { return !nt_listing && (NT_EDIT || sel_have()); }
static void nt_copy(void) {
    if (!sel_have()) { nt_msg[0] = 0; cat_(nt_msg, "Drag across some text to select it first"); return; }
    u32 a, b; sel_range(&a, &b); ui_clip_set(rd_text + a, b - a);
    nt_msg[0] = 0; char n[12]; itoa_((int)(b - a), n); cat_(nt_msg, "Copied "); cat_(nt_msg, n); cat_(nt_msg, b - a == 1 ? " character" : " characters");
    if (b - a > 16383) cat_(nt_msg, " (the first 16 KB)");
}
static void nt_cut(void) { if (!NT_EDIT || !sel_have()) { nt_copy(); return; } u32 a, b; nt_copy(); sel_range(&a, &b); nt_snap(3); nt_del_range(a, b); nt_changed(); }
static void nt_paste(void) {
    u32 n; const char *c = ui_clip_get(&n);
    if (!NT_EDIT) { nt_msg[0] = 0; cat_(nt_msg, "Tap Type to write here, then Paste"); return; }
    if (!n) { nt_msg[0] = 0; cat_(nt_msg, "Nothing copied yet"); return; }
    nt_snap(3);
    if (sel_have()) { u32 a, b; sel_range(&a, &b); nt_del_range(a, b); }
    u32 k = 0; for (u32 i = 0; i < n; i++) if (c[i] != '\r') k++;                /* line ends without CR */
    if (nt_len + k >= NT_MAX) { nt_msg[0] = 0; cat_(nt_msg, "Too much to paste: the note is nearly full"); return; }
    memmove(nt_buf + nt_cur + k, nt_buf + nt_cur, nt_len - nt_cur);
    for (u32 i = 0, j = 0; i < n; i++) if (c[i] != '\r') nt_buf[nt_cur + j++] = c[i];
    nt_len += k; nt_cur += k; nt_changed();
}
static void nt_undo(void) {
    if (!NT_EDIT || !undo_n) { nt_msg[0] = 0; cat_(nt_msg, "Nothing to undo"); return; }
    memcpy(nt_buf, undo_mem[undo_top], undo_len[undo_top]); nt_len = undo_len[undo_top]; nt_cur = undo_cur[undo_top];
    undo_top = (undo_top + UNDO_N - 1) % UNDO_N; undo_n--; undo_kind = 0; sel_on = 0;
    nt_changed();
}
static void nt_all(void) { if (!rd_text || !rd_len) return; sel_of = rd_text; sel_a = 0; sel_b = rd_len; sel_on = 1; }
static void tools_draw(int cx, int cy) {                   /* cx, cy: the text area */
    int y = cy + RD_H - TB_ROW; gfx_fill(cx + 2, y, RD_W - 18, TB_ROW - 1, C_FACE); gfx_hline(cx + 2, y - 1, RD_W - 18, C_SHADOW);
    static const char *const ed[5] = { "Copy", "Cut", "Paste", "Undo", "All" };
    int n = NT_EDIT ? 5 : 2;
    for (int i = 0; i < n; i++) { const char *l = NT_EDIT ? ed[i] : (i ? "All" : "Copy"); gfx_button(cx + 3 + i * 42, y + 1, 40, 12, nt_hot == 30 + i, l); }
}
static int tools_press(int x, int y) {                    /* text-area coordinates; 1 if the bar took it */
    if (!tools_shown() || y < RD_H - TB_ROW || x >= RD_W - 14) return 0;
    int i = (x - 3) / 42; if (x < 3 || i > (NT_EDIT ? 4 : 1)) return 1;
    nt_hot = 30 + i; nt_msg[0] = 0;
    if (!NT_EDIT) { if (i == 0) nt_copy(); else nt_all(); }
    else if (i == 0) nt_copy(); else if (i == 1) nt_cut(); else if (i == 2) nt_paste(); else if (i == 3) nt_undo(); else nt_all();
    ui_dirty(); return 1;
}
static u32 rd_pos(int row, int col) {                     /* a row and column of the text -> its position */
    if (row >= rd_nlines) return rd_len;
    if (row < 0) return 0;
    if (col > rd_llen[row]) col = rd_llen[row];
    if (col < 0) col = 0;
    return rd_line[row] + (u32)col;
}
/* ---- drawing ---- */
static void rd_draw(int cx, int cy) {
    { int w, h; ui_client_size(APP_NOTES, &w, &h); if (w != rd_cw || h != rd_ch) { int wrap = w != rd_cw; rd_cw = w; rd_ch = h; if (wrap) rd_wrap(); rd_scroll(0); } }
    gfx_fill(cx, cy, RD_W, NT_TB, C_FACE);
    for (int i = 0, x = cx + 1; i < NT_NB; x += nt_tw[i] + 2, i++) gfx_button(x, cy + 1, nt_tw[i], 14, nt_hot == i || (i == 4 && nt_typing) || (i == 6 && nt_listing == 2), nt_tb[i]);
    gfx_noclip(); gfx_clip(cx, cy, RD_W, rd_ch);
    cy += NT_TB;
    field(cx, cy, RD_W - 14, RD_H, C_PAPER);
    if (nt_listing == 2) { ml_draw(cx, cy); nt_msg_strip(cx, cy); return; }
    if (nt_listing) {                                     /* Open: the notes in /Notes */
        gfx_text(cx + 4, cy + 4, nt_nents ? "Your notes in /Notes (tap one):" : "No notes in /Notes yet. Write one and Save it.", C_SHADOW);
        for (int r = 0; r < RD_ROWS - 2 && nt_ltop + r < nt_nents; r++) {
            int y = cy + 18 + r * 12; gfx_icon(cx + 4, y - 3, icon_doc);
            gfx_clip(cx + 22, y - 2, RD_W - 40, 12); gfx_text(cx + 24, y, nt_ents[nt_ltop + r].name, C_TEXT); gfx_noclip(); gfx_clip(cx, cy - NT_TB, RD_W, rd_ch);
        }
        gfx_text(cx + 4, cy + RD_H - 12, "Other text files: open them from Files.  B: back", C_SHADOW);
        nt_msg_strip(cx, cy); return;
    }
    for (int r = 0; r < RD_ROWS && rd_top + r < rd_nlines; r++) {
        if (rd_pic[rd_top + r]) {                      /* one 10-pixel band of a picture */
            const RdPic *pp = rd_getpic ? rd_getpic(rd_pic[rd_top + r]) : 0; if (!pp) continue;
            int x0 = cx + 4 + (RD_PIC_W - pp->w) / 2;
            for (int y = 0; y < 10; y++) {
                int sy = rd_picrow[rd_top + r] * 10 + y - 2, dy = cy + 4 + r * 10 + y;
                if (sy < 0 || sy >= pp->h || dy >= cy + RD_H - 2) continue;
                memcpy(gfx_fb + dy * VW + x0, pp->px + sy * pp->w, (u32)pp->w * 2);
            }
            continue;
        }
        char ln[160]; int n = rd_llen[rd_top + r]; const char *p = rd_text + rd_line[rd_top + r];
        if (sel_have()) {                                  /* the selection: a blue band behind it */
            u32 a = rd_line[rd_top + r], b = a + (u32)n, s0, e0; sel_range(&s0, &e0);
            if (s0 < b + 1 && e0 > a) { u32 x0 = s0 > a ? s0 : a, x1 = e0 < b ? e0 : b; int w = (int)(x1 - x0) * 6; if (e0 > b) w += 3;
                                        if (w > 0) gfx_fill(cx + 4 + (int)(x0 - a) * 6, cy + 3 + r * 10, w, 10, RGB(160, 200, 255)); }
        }
        if (fd_len && fd_text == rd_text) {                /* what Find found: a yellow band behind it */
            u32 a = rd_line[rd_top + r], b = a + (u32)n;
            if (fd_pos < b && fd_pos + fd_len > a) { u32 s0 = fd_pos > a ? fd_pos : a, e0 = fd_pos + fd_len < b ? fd_pos + fd_len : b; gfx_fill(cx + 4 + (int)(s0 - a) * 6, cy + 3 + r * 10, (int)(e0 - s0) * 6, 10, RGB(255, 230, 90)); }
        }
        int k = 0; for (int j = 0; j < n && k < 159; j++) if (p[j] != '\r') ln[k++] = (p[j] == '\t') ? ' ' : p[j]; ln[k] = 0;
        gfx_text(cx + 4, cy + 4 + r * 10, ln, C_TEXT);
    }
    if (NT_EDIT) {                                        /* the cursor */
        int col, r = nt_row_of(nt_cur, &col);
        if (r >= rd_top && r < rd_top + RD_ROWS) gfx_vline(cx + 3 + col * 6, cy + 3 + (r - rd_top) * 10, 10, nt_typing ? C_TEXT : C_SHADOW);
        if (!nt_len && !nt_typing) gfx_text(cx + 8, cy + 4, "Tap Type to start writing.", C_SHADOW);
    }
    int sx = cx + RD_W - 14;
    gfx_fill(sx, cy, 14, RD_H, C_LIGHT);
    for (int y = cy + 14; y < cy + RD_H - 14; y++) for (int x = sx + (y & 1); x < sx + 14; x += 2) gfx_pixel(x, y, C_FACE);
    gfx_button(sx, cy, 14, 14, 0, 0); gfx_button(sx, cy + RD_H - 14, 14, 14, 0, 0);
    for (int i = 0; i < 4; i++) { gfx_hline(sx + 7 - i, cy + 5 + i, 2 * i + 1, C_TEXT); gfx_hline(sx + 7 - i, cy + RD_H - 6 - i, 2 * i + 1, C_TEXT); }
    int maxtop = rd_nlines - RD_ROWS; if (maxtop < 1) maxtop = 1;
    int track = RD_H - 28 - 16, ty = cy + 14 + track * (rd_top > maxtop ? maxtop : rd_top) / maxtop;
    gfx_button(sx, ty, 14, 16, 0, 0);
    if (tools_shown()) tools_draw(cx, cy);
    nt_msg_strip(cx, cy);
}
/* Called before a buffer Notes may be showing is overwritten. */
void reader_release(const char *buf) {
    if (rd_text != buf) return;
    static const char wait[] = "Loading...";
    rd_getpic = 0; rd_text = wait; rd_len = sizeof wait - 1; rd_top = 0; rd_wrap();
}
static void rd_scroll(int d) { int most = rd_nlines - RD_ROWS + (NT_EDIT ? 1 : 0) + (tools_shown() ? 2 : 0); rd_top += d; if (rd_top > most) rd_top = most; if (rd_top < 0) rd_top = 0; }
static void rd_press(int x, int y, int btn, int dbl) {
    (void)dbl;
    if (y < NT_TB) {                                       /* the toolbar */
        for (int i = 0, bx = 1; i < NT_NB; bx += nt_tw[i] + 2, i++) if (x >= bx && x < bx + nt_tw[i]) {
            nt_hot = i; nt_msg[0] = 0;
            if (i == 0) nt_new(); else if (i == 1) nt_open_list(); else if (i == 2) nt_save(); else if (i == 3) nt_save_as(); else if (i == 4) nt_type();
            else if (i == 5) rd_find(); else ml_show();
        }
        return;
    }
    y -= NT_TB;
    if (nt_listing == 2) { ml_press(x, y, btn); return; }
    if (btn == 1 && rd_text == ml_text) { ml_show(); return; }        /* reading an email: B goes back to the list */
    if (nt_listing) {
        if (btn == 1) { nt_listing = 0; return; }
        int r = (y - 14) / 12; if (y < 14 || r < 0 || nt_ltop + r >= nt_nents) return;
        if (!notes_open_file("/Notes", nt_ents[nt_ltop + r].name)) { nt_msg[0] = 0; cat_(nt_msg, "Can't open it (too big?)"); sound_play(SND_ERROR); }
        return;
    }
    if (tools_press(x, y)) return;
    if (x < RD_W - 14) {
        int row = rd_top + (y - 4) / 10, col = (x - 4 + 3) / 6;
        sel_on = 0; sel_of = rd_text; sel_a = sel_b = rd_pos(row, col); rd_dragging = 1;   /* a drag from here selects */
        if (NT_EDIT) { nt_cur = nt_pos_at(row, col); if (dbl && !nt_typing) nt_type(); return; }   /* tap: the cursor goes there */
        /* tap on a "[n]" link marker (or the text right before it) on a web page */
        if (!rd_link || y < 4) return;
        col = (x - 4) / 6;
        if (row >= rd_nlines) return;
        if (rd_pic[row]) { rd_link(rd_pic[row]); return; }     /* tap a picture: show it big on the top screen */
        const char *p = rd_text + rd_line[row]; int len = rd_llen[row], best = -1, bestd = 1 << 30;
        for (int i = 0; i < len; i++) {
            if (p[i] != '[') continue;
            int j = i + 1, v = 0; while (j < len && p[j] >= '0' && p[j] <= '9') v = v * 10 + (p[j++] - '0');
            if (j == i + 1 || j >= len || p[j] != ']') continue;
            int s = i; while (s > 0 && p[s - 1] != ']' && i - s < 30) s--;           /* the link text before the marker */
            int d = col < s ? s - col : col > j ? col - j : 0;
            if (d < bestd) { bestd = d; best = v; }
        }
        if (best > 0 && bestd <= 3) rd_link(best);
        return;
    }
    if (y < 14) rd_scroll(-3); else if (y >= RD_H - 14) rd_scroll(3); else rd_scroll(y < RD_H / 2 ? -RD_ROWS : RD_ROWS);
}
static void rd_release(void) { nt_hot = -1; rd_dragging = 0; }
static void rd_drag(int x, int y) {                       /* dragging across text: select it */
    if (!rd_dragging || nt_listing) return;
    y -= NT_TB;
    if (y < 6) rd_scroll(-1); else if (y > RD_H - 8) rd_scroll(1);
    int row = y < 4 ? rd_top : rd_top + (y - 4) / 10, col = (x - 4 + 3) / 6;
    sel_b = rd_pos(row, col); sel_on = sel_b != sel_a;
    if (NT_EDIT) nt_cur = sel_b;
    ui_dirty();
}
static void rd_cstick(int dx, int dy) { static int acc; (void)dx; acc += dy; int l = acc / 10; if (l) { if (nt_listing == 2) ml_scroll(l); else rd_scroll(l); acc -= l * 10; ui_dirty(); } }
static const App app_reader = { "Inbox", icon_inbox, RD_W0, RD_H0, rd_open, rd_draw, rd_press, rd_drag, rd_release, 0, 1, rd_close, rd_cstick };

/* =============================== Sketch =============================== */
#include "image.h"
#define SK_W 176
#define SK_H 110
#define SK_NC 24
static u8 sk_px[SK_W * SK_H];
static int sk_col = 1, sk_lx = -1, sk_ly, sk_size = 1, sk_tool, sk_ax, sk_ay, sk_bx, sk_by, sk_drawing;
static const u16 sk_pal[SK_NC] = {
    RGB(255,255,255), RGB(0,0,0), RGB(128,128,128), RGB(192,192,192), RGB(200,50,40), RGB(128,20,20), RGB(236,140,40), RGB(150,80,20),
    RGB(246,210,70), RGB(160,140,30), RGB(70,160,80), RGB(20,90,40), RGB(110,200,220), RGB(20,120,130), RGB(60,110,200), RGB(20,40,130),
    RGB(150,80,170), RGB(90,30,110), RGB(130,90,50), RGB(80,50,30), RGB(255,180,190), RGB(240,120,160), RGB(180,230,140), RGB(250,240,200) };
enum { SK_PEN, SK_ERASE, SK_LINE, SK_BOX, SK_RING, SK_FILL };
static const char *const sk_tool_name[6] = { "Pen", "Erase", "Line", "Box", "Ring", "Fill" };
/* undo: eight copies of the picture (not in the heap: other programs use that while Sketch is open) */
#define SK_UNDO 8
static int sk_nundo, sk_undo_at;
static u8 sk_undo_px[SK_UNDO][SK_W * SK_H];
static u8 *sk_undo_buf(int i) { return sk_undo_px[i]; }
static void sk_push(void) { memcpy(sk_undo_buf(sk_undo_at), sk_px, sizeof sk_px); sk_undo_at = (sk_undo_at + 1) % SK_UNDO; if (sk_nundo < SK_UNDO) sk_nundo++; }
static void sk_undo(void) { if (!sk_nundo) return; sk_undo_at = (sk_undo_at + SK_UNDO - 1) % SK_UNDO; sk_nundo--; memcpy(sk_px, sk_undo_buf(sk_undo_at), sizeof sk_px); }
static void sk_open(int arg) { (void)arg; static int init; if (!init) { init = 1; memset(sk_px, 0, sizeof sk_px); } }
static void sk_put(int x, int y, int c) {
    for (int j = -sk_size + 1; j < sk_size; j++) for (int i = -sk_size + 1; i < sk_size; i++) {
        int px = x + i, py = y + j; if (px >= 0 && py >= 0 && px < SK_W && py < SK_H) sk_px[py * SK_W + px] = (u8)c;
    }
}
static void sk_dot(int x, int y) { sk_put(x, y, sk_tool == SK_ERASE ? 0 : sk_col); }
static void sk_seg(int x0, int y0, int x1, int y1, int c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y1 - y0 : y0 - y1, n = dx > dy ? dx : dy;
    if (!n) { sk_put(x0, y0, c); return; }
    for (int k = 0; k <= n; k++) sk_put(x0 + (x1 - x0) * k / n, y0 + (y1 - y0) * k / n, c);
}
static void sk_lineto(int x, int y) { sk_seg(sk_lx, sk_ly, x, y, sk_tool == SK_ERASE ? 0 : sk_col); }
/* a shape from (ax,ay) to (bx,by): into the picture, or (preview) onto the screen at ox,oy */
static void sk_shape(int ax, int ay, int bx, int by, int ox, int oy) {
    int c = sk_col;
    #define SKP(x, y) do { if (ox < 0) sk_put((x), (y), c); else if ((x) >= 0 && (y) >= 0 && (x) < SK_W && (y) < SK_H) gfx_pixel(ox + (x), oy + (y), sk_pal[c]); } while (0)
    if (sk_tool == SK_LINE) {
        int dx = bx > ax ? bx - ax : ax - bx, dy = by > ay ? by - ay : ay - by, n = dx > dy ? dx : dy; if (!n) n = 1;
        for (int k = 0; k <= n; k++) SKP(ax + (bx - ax) * k / n, ay + (by - ay) * k / n);
    } else if (sk_tool == SK_BOX) {
        int x0 = ax < bx ? ax : bx, x1 = ax < bx ? bx : ax, y0 = ay < by ? ay : by, y1 = ay < by ? by : ay;
        for (int x = x0; x <= x1; x++) { SKP(x, y0); SKP(x, y1); }
        for (int y = y0; y <= y1; y++) { SKP(x0, y); SKP(x1, y); }
    } else if (sk_tool == SK_RING) {                        /* an ellipse in the box */
        int cx = (ax + bx) / 2, cy = (ay + by) / 2, rx = (bx > ax ? bx - ax : ax - bx) / 2, ry = (by > ay ? by - ay : ay - by) / 2;
        if (rx < 1) rx = 1; if (ry < 1) ry = 1;
        int steps = 4 * (rx + ry) + 8;
        for (int k = 0; k < steps; k++) {                    /* walk the outline by angle, with a small sine table */
            int a = k * 256 / steps;                         /* 0..255 = a full turn */
            static const s16 q[65] = { 0,6,13,19,25,31,38,44,50,56,62,68,74,80,86,92,98,103,109,115,120,126,131,136,142,147,152,157,162,167,171,176,181,185,189,193,197,201,205,209,212,216,219,222,225,228,231,234,236,238,241,243,245,247,248,250,251,252,253,254,255,255,256,256,256 };
            int s, co; int i = a & 63, quad = a >> 6;
            if (quad == 0) { s = q[i]; co = q[64 - i]; } else if (quad == 1) { s = q[64 - i]; co = -q[i]; } else if (quad == 2) { s = -q[i]; co = -q[64 - i]; } else { s = -q[64 - i]; co = q[i]; }
            SKP(cx + co * rx / 256, cy + s * ry / 256);
        }
    }
    #undef SKP
}
static void sk_fill(int x, int y) {                         /* flood fill, with a stack in the heap */
    int from = sk_px[y * SK_W + x], to = sk_col; if (from == to) return;
    u32 hs; u8 *h = plat_heap(&hs); u16 *st = (u16 *)(h + (37u << 20)); int n = 0;
    st[n++] = (u16)(y * SK_W + x);
    while (n) {
        int p = st[--n], px = p % SK_W, py = p / SK_W;
        if (sk_px[p] != from) continue;
        int l = px, r = px; while (l > 0 && sk_px[py * SK_W + l - 1] == from) l--; while (r < SK_W - 1 && sk_px[py * SK_W + r + 1] == from) r++;
        for (int i = l; i <= r; i++) {
            sk_px[py * SK_W + i] = (u8)to;
            if (py > 0 && sk_px[(py - 1) * SK_W + i] == from && n < 60000) st[n++] = (u16)((py - 1) * SK_W + i);
            if (py < SK_H - 1 && sk_px[(py + 1) * SK_W + i] == from && n < 60000) st[n++] = (u16)((py + 1) * SK_W + i);
        }
    }
}
/* Save: /Pictures/SKETCH01.PNG, ... (saving again keeps the same file). Open: the next picture on the card. */
static int sk_hot = -1; static char sk_msg[40], sk_name[16]; static int sk_pick = -1;
u32 png_write(const u16 *px, int W, int H, int stride, u8 *raw, u8 *out);
static int nl_sd(void); void fat_now(u16 *fd, u16 *ft);
static int sk_pic_count(void); static const char *sk_pic_path(int i);
static void sk_save(void) {
    sk_msg[0] = 0;
    if (!nl_sd()) { cat_(sk_msg, "No SD card"); return; }
    FatEnt e; u16 fd, ft; fat_now(&fd, &ft);
    if (!fat_stat("/Pictures", &e) && !fat_mkdir("/", "Pictures", fd, ft)) { cat_(sk_msg, "Can't make /Pictures"); return; }
    if (!sk_name[0]) for (int n = 1; n < 1000; n++) {
        char p[40] = "/Pictures/", t[8]; sk_name[0] = 0; cat_(sk_name, "SKETCH"); itoa_(n, t); if (n < 10) cat_(sk_name, "0"); cat_(sk_name, t); cat_(sk_name, ".PNG");
        cat_(p, sk_name); if (!fat_stat(p, &e)) break;
    }
    u32 hs; u8 *h = plat_heap(&hs); u16 *img = (u16 *)(h + (12u << 20));
    for (int i = 0; i < SK_W * SK_H; i++) img[i] = sk_pal[sk_px[i]];
    u32 len = png_write(img, SK_W, SK_H, SK_W, h + (13u << 20), h + (14u << 20));
    if (fat_save("/Pictures", sk_name, h + (14u << 20), len, fd, ft)) { cat_(sk_msg, "Saved "); cat_(sk_msg, sk_name); sound_play(SND_DING); }
    else { cat_(sk_msg, "Not saved: "); cat_(sk_msg, fat_write_error()); sound_play(SND_ERROR); }
}
void pictures_forget(void);
int sketch_open_picture(const char *path) {                 /* any picture, to draw on (in Sketch's colours) */
    pictures_forget();
    u32 hs; u8 *h = plat_heap(&hs), *src = h + (12u << 20); u16 *img = (u16 *)(h + (14u << 20)); u32 got; ImageInfo inf;
    if (!nl_sd() || !fat_read(path, src, 2u << 20, &got) || !image_decode(src, got, img, SK_W, SK_H, &inf)) return 0;
    sk_push(); memset(sk_px, 0, sizeof sk_px);
    int ox = (SK_W - inf.w) / 2, oy = (SK_H - inf.h) / 2;
    for (int y = 0; y < inf.h; y++) for (int x = 0; x < inf.w; x++) {
        u16 c = img[y * inf.w + x]; int r = c >> 11, g = (c >> 5) & 63, b = c & 31, best = 0, bd = 1 << 30;
        for (int k = 0; k < SK_NC; k++) { u16 q = sk_pal[k]; int dr = r - (q >> 11), dg = (g - ((q >> 5) & 63)) / 2, db = b - (q & 31), d = dr * dr + dg * dg + db * db; if (d < bd) { bd = d; best = k; } }
        sk_px[(oy + y) * SK_W + ox + x] = (u8)best;
    }
    const char *b = path; for (const char *q = path; *q; q++) if (*q == '/') b = q + 1;
    sk_name[0] = 0; sk_msg[0] = 0; cat_(sk_msg, "Opened "); cat_(sk_msg, b);
    if (!mem_cmp(path, "/Pictures/SKETCH", 16)) { int k = 0; for (; b[k] && k < 15; k++) sk_name[k] = b[k]; sk_name[k] = 0; }   /* saving keeps it */
    ui_open(APP_SKETCH, -1);
    return 1;
}
static void sk_load_next(void) {
    sk_msg[0] = 0;
    int n = sk_pic_count();
    if (!n) { cat_(sk_msg, "No pictures on the card"); return; }
    sk_pick = (sk_pick + 1) % n;
    if (!sketch_open_picture(sk_pic_path(sk_pick))) { cat_(sk_msg, "Can't open it"); }
}
#define SK_OX 36
#define SK_OY 4
static void sk_draw(int cx, int cy) {
    gfx_fill(cx, cy, SK_W + 40, SK_H + 50, C_FACE);
    for (int i = 0; i < 6; i++) gfx_button(cx + 2, cy + 2 + i * 13, 32, 12, sk_tool == i, sk_tool_name[i]);
    gfx_button(cx + 2, cy + 82, 32, 12, 0, sk_size == 1 ? "1px" : "3px");
    gfx_button(cx + 2, cy + 96, 32, 12, sk_hot == 3 || !sk_nundo, "Undo");
    gfx_button(cx + 2, cy + 110, 32, 12, sk_hot == 4, "New");
    int ox = cx + SK_OX, oy = cy + SK_OY;
    gfx_bevel(ox - 2, oy - 2, SK_W + 4, SK_H + 4, 1);
    for (int y = 0; y < SK_H; y++) { u16 *row = gfx_fb + (oy + y) * VW + ox; const u8 *s = sk_px + y * SK_W; for (int x = 0; x < SK_W; x++) row[x] = sk_pal[s[x]]; }
    if (sk_drawing && sk_tool >= SK_LINE && sk_tool <= SK_RING) sk_shape(sk_ax, sk_ay, sk_bx, sk_by, ox, oy);   /* the shape being drawn */
    for (int i = 0; i < SK_NC; i++) {                        /* the colours: two rows of twelve */
        int px = ox + (i % 12) * 12, py = cy + SK_H + 10 + (i / 12) * 11;
        gfx_fill(px, py, 11, 10, sk_pal[i]); gfx_rect(px, py, 11, 10, i == sk_col ? C_TEXT : C_SHADOW);
        if (i == sk_col) gfx_rect(px + 1, py + 1, 9, 8, C_WHITE);
    }
    gfx_fill(ox + 148, cy + SK_H + 10, 26, 21, sk_pal[sk_col]); gfx_bevel(ox + 148, cy + SK_H + 10, 26, 21, 1);
    gfx_button(cx + 2, cy + SK_H + 34, 36, 13, sk_hot == 1, "Save"); gfx_button(cx + 40, cy + SK_H + 34, 36, 13, sk_hot == 2, "Open");
    gfx_clip(cx + 80, cy + SK_H + 33, SK_W - 42, 16); gfx_text(cx + 82, cy + SK_H + 37, sk_msg, C_SHADOW); gfx_noclip(); gfx_clip(cx, cy, SK_W + 40, SK_H + 50);
}
static void sk_press(int x, int y, int btn, int dbl) {
    (void)dbl;
    for (int i = 0; i < 6; i++) if (in(x, y, 2, 2 + i * 13, 32, 12)) { sk_tool = i; return; }
    if (in(x, y, 2, 82, 32, 12)) { sk_size = sk_size == 1 ? 2 : 1; return; }
    if (in(x, y, 2, 96, 32, 12)) { sk_hot = 3; sk_undo(); return; }
    if (in(x, y, 2, 110, 32, 12)) { sk_hot = 4; sk_push(); memset(sk_px, 0, sizeof sk_px); sk_name[0] = 0; sk_msg[0] = 0; return; }
    for (int i = 0; i < SK_NC; i++) if (in(x, y, SK_OX + (i % 12) * 12, SK_H + 10 + (i / 12) * 11, 11, 10)) { sk_col = i; return; }
    if (in(x, y, 2, SK_H + 34, 36, 13)) { sk_hot = 1; sk_save(); return; }
    if (in(x, y, 40, SK_H + 34, 36, 13)) { sk_hot = 2; sk_load_next(); return; }
    x -= SK_OX; y -= SK_OY;
    if (x >= 0 && y >= 0 && x < SK_W && y < SK_H) {
        if (btn == 1) { sk_col = sk_px[y * SK_W + x]; return; }   /* B = pick the colour */
        sk_push();
        if (sk_tool == SK_FILL) { sk_fill(x, y); return; }
        if (sk_tool >= SK_LINE) { sk_drawing = 1; sk_ax = sk_bx = x; sk_ay = sk_by = y; return; }
        sk_lx = x; sk_ly = y; sk_dot(x, y);
    }
}
static void sk_drag(int x, int y) {
    x -= SK_OX; y -= SK_OY;
    if (sk_drawing) { sk_bx = x; sk_by = y; return; }
    if (sk_lx < 0) return; sk_lineto(x, y); sk_lx = x; sk_ly = y;
}
static void sk_release(void) {
    if (sk_drawing) { sk_drawing = 0; sk_shape(sk_ax, sk_ay, sk_bx, sk_by, -1, -1); }
    sk_lx = -1; sk_hot = -1;
}
static const App app_sketch = { "Sketch", icon_sketch, SK_W + 40, SK_H + 50, sk_open, sk_draw, sk_press, sk_drag, sk_release, 0 };

/* =============================== Sweeper ============================== */
/* three sizes: Easy 9x9 (10 mines), Medium 16x16 (40), Hard 30x16 (99); the choice is kept.
 * The big boards use 10-pixel squares so they fit a screen. */
#define SW_MAXW 30
#define SW_MAXH 16
#define SW_C (ui_look.sw_level ? 10 : 12)
static const u8 sw_sizes[3][3] = { { 9, 9, 10 }, { 16, 16, 40 }, { 30, 16, 99 } };
static const char *const sw_level_name[3] = { "Easy", "Medium", "Hard" };
#define SW_W sw_sizes[ui_look.sw_level][0]
#define SW_H sw_sizes[ui_look.sw_level][1]
#define SW_MINES sw_sizes[ui_look.sw_level][2]
static u8 sw_mine[SW_MAXH][SW_MAXW], sw_state[SW_MAXH][SW_MAXW];   /* state 0 hidden 1 open 2 flag */
static int sw_over, sw_won, sw_time, sw_started, sw_flags, sw_hot = -1;
static u32 sw_rng = 0x1234567;
static u32 rnd(void) { sw_rng ^= sw_rng << 13; sw_rng ^= sw_rng >> 17; sw_rng ^= sw_rng << 5; return sw_rng; }
static int sw_winw(void) { int w = SW_W * SW_C + 8; return w < 168 ? 168 : w; }
static int sw_ox(void) { return (sw_winw() - SW_W * SW_C) / 2; }
static void sw_resize(void) { ui_set_client(APP_SWEEPER, sw_winw(), SW_H * SW_C + 30); }
static void sw_new(void) {
    memset(sw_mine, 0, sizeof sw_mine); memset(sw_state, 0, sizeof sw_state);
    sw_over = sw_won = sw_time = sw_started = sw_flags = 0;
}
static void sw_place(int sx, int sy) {
    sw_rng ^= plat_ms() * 2654435761u;
    for (int k = 0; k < SW_MINES;) {
        int x = rnd() % SW_W, y = rnd() % SW_H;
        if (sw_mine[y][x] || (x - sx <= 1 && sx - x <= 1 && y - sy <= 1 && sy - y <= 1)) continue;
        sw_mine[y][x] = 1; k++;
    }
}
static int sw_count(int x, int y) {
    int n = 0;
    for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
        int a = x + i, b = y + j; if (a >= 0 && b >= 0 && a < SW_W && b < SW_H) n += sw_mine[b][a];
    }
    return n;
}
static void sw_reveal(int x, int y) {
    if (x < 0 || y < 0 || x >= SW_W || y >= SW_H || sw_state[y][x]) return;
    sw_state[y][x] = 1;
    if (sw_mine[y][x]) { sw_over = 1; return; }
    if (!sw_count(x, y)) for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) sw_reveal(x + i, y + j);
}
static void sw_check(void) {
    int hidden = 0; for (int y = 0; y < SW_H; y++) for (int x = 0; x < SW_W; x++) if (sw_state[y][x] != 1) hidden++;
    if (hidden == SW_MINES && !sw_over) sw_won = sw_over = 1;
}
static void sw_open(int arg) { (void)arg; static int init; if (!init) { init = 1; sw_new(); } sw_resize(); }
static const u16 sw_numc[9] = { 0, RGB(40,80,200), RGB(40,130,60), RGB(200,50,40), RGB(30,30,120), RGB(120,30,30), RGB(30,120,120), C_BLACK, RGB(134,118,92) };
static void sw_draw(int cx, int cy) {
    int W = sw_winw();
    gfx_fill(cx, cy, W, SW_H * SW_C + 30, C_FACE);
    char t[8];
    field(cx + 4, cy + 3, 26, 14, C_BLACK); itoa_(SW_MINES - sw_flags, t); gfx_text(cx + 8, cy + 6, t, RGB(255, 80, 60));
    field(cx + W - 30, cy + 3, 26, 14, C_BLACK); itoa_(sw_time, t); gfx_text(cx + W - 26, cy + 6, t, RGB(255, 80, 60));
    gfx_button(cx + 34, cy + 2, 36, 16, sw_hot == 0, sw_won ? "Calm" : sw_over ? "Oops" : "New");
    gfx_button(cx + W - 82, cy + 2, 48, 16, sw_hot == 1, sw_level_name[ui_look.sw_level]);
    int ox = cx + sw_ox(), oy = cy + 22;
    gfx_bevel(ox - 1, oy - 1, SW_W * SW_C + 2, SW_H * SW_C + 2, 1);
    for (int y = 0; y < SW_H; y++) for (int x = 0; x < SW_W; x++) {
        int px = ox + x * SW_C, py = oy + y * SW_C, st = sw_state[y][x];
        if (st == 1 || (sw_over && sw_mine[y][x])) {
            gfx_fill(px, py, SW_C, SW_C, st == 1 && sw_mine[y][x] ? RGB(220, 80, 60) : C_LIGHT);
            gfx_rect(px, py, SW_C + 1, SW_C + 1, C_SHADOW);
            if (sw_mine[y][x]) gfx_disc(px + SW_C / 2, py + SW_C / 2, SW_C / 4, C_BLACK);
            else { int n = sw_count(x, y); if (n) { char s[2] = { (char)('0' + n), 0 }; gfx_text(px + (SW_C - 5) / 2, py + (SW_C - 8) / 2 + 1, s, sw_numc[n]); } }
        } else {
            gfx_fill(px, py, SW_C, SW_C, C_FACE); gfx_bevel(px, py, SW_C, SW_C, 0);
            if (st == 2) { int fx = px + SW_C / 2 - 1; gfx_vline(fx, py + 2, SW_C - 4, C_BLACK); gfx_fill(fx + 1, py + 2, 3, 3, RGB(200, 50, 40)); }
        }
    }
}
static void look_save(void);
static void sw_press(int x, int y, int btn, int dbl) {
    (void)dbl;
    int W = sw_winw();
    if (in(x, y, 34, 2, 36, 16)) { sw_hot = 0; sw_new(); return; }
    if (in(x, y, W - 82, 2, 48, 16)) { sw_hot = 1; ui_look.sw_level = (u8)((ui_look.sw_level + 1) % 3); sw_new(); sw_resize(); look_save(); return; }
    if (sw_over) return;
    x = (x - sw_ox()) / SW_C; y = (y - 22) / SW_C;
    if (x < 0 || y < 0 || x >= SW_W || y >= SW_H) return;
    if (btn == 1) { if (sw_state[y][x] == 0) { sw_state[y][x] = 2; sw_flags++; } else if (sw_state[y][x] == 2) { sw_state[y][x] = 0; sw_flags--; } return; }
    if (sw_state[y][x] == 2) return;
    if (!sw_started) { sw_started = 1; sw_place(x, y); }
    sw_reveal(x, y); sw_check();
    if (sw_won) sound_play(SND_TADA); else if (sw_over) sound_play(SND_ERROR);
}
static void sw_release(void) { sw_hot = -1; }
static void sw_tick(void) { if (sw_started && !sw_over && sw_time < 999) sw_time++; }
static const App app_sweeper = { "Sweeper", icon_sweeper, 168, 9 * 12 + 30, sw_open, sw_draw, sw_press, 0, sw_release, sw_tick };

/* =============================== Clock ================================ */
static const s16 sin16[16] = { 0, 107, 213, 316, 416, 512, 602, 685, 761, 828, 887, 935, 974, 1002, 1018, 1024 };
static int isin(int i) { i %= 60; if (i < 0) i += 60; if (i <= 15) return sin16[i]; if (i <= 30) return sin16[30 - i]; if (i <= 45) return -sin16[i - 30]; return -sin16[60 - i]; }
static void hand(int cx, int cy, int pos60, int len, u16 c, int thick) {
    int ex = cx + isin(pos60) * len / 1024, ey = cy - isin(pos60 + 15) * len / 1024;
    gfx_line(cx, cy, ex, ey, c);
    if (thick) { gfx_line(cx + 1, cy, ex + 1, ey, c); gfx_line(cx, cy + 1, ex, ey + 1, c); }
}
static void clk_draw(int cx, int cy) {
    RtcTime t; plat_rtc(&t);
    gfx_fill(cx, cy, 130, 150, C_FACE);
    int ox = cx + 65, oy = cy + 58;
    gfx_disc(ox, oy, 52, C_SHADOW); gfx_disc(ox, oy, 50, C_PAPER);
    for (int i = 0; i < 60; i++) {
        int r0 = i % 5 ? 46 : 40;
        gfx_line(ox + isin(i) * r0 / 1024, oy - isin(i + 15) * r0 / 1024, ox + isin(i) * 48 / 1024, oy - isin(i + 15) * 48 / 1024, i % 5 ? C_SHADOW : C_TEXT);
    }
    if (t.ok) {
        hand(ox, oy, (t.hour % 12) * 5 + t.min / 12, 26, C_TEXT, 1);
        hand(ox, oy, t.min, 38, C_TEXT, 1);
        hand(ox, oy, t.sec, 42, C_TITLE1, 0);
    }
    gfx_disc(ox, oy, 2, C_TITLE1);
    char b[24] = "";
    if (t.ok) { two(b, t.hour); cat_(b, ":"); two(b, t.min); cat_(b, ":"); two(b, t.sec); } else cat_(b, "RTC unavailable");
    gfx_textc(cx, cy + 116, 130, b, C_TEXT);
}
/* (the clock is a tab of System) */

/* =============================== Network ============================== */
#include "wififw.h"
#include "net.h"
#define NL_MAX 80
static char nl_text[NL_MAX][44]; static u8 nl_ok[NL_MAX]; static int nl_n, nl_hot = -1, nl_ran, nl_on;
static int nl_view, sv_sel = -1, sv_ask; static char sv_msg[48];   /* the list of saved networks is shown; the chosen one */
static int nl_top = -1;                       /* the first line shown; -1: it follows the end */
static s8 nl_net[NL_MAX];                    /* log row -> scan result index, or -1 */
static int nl_sel = -1, nl_online; static char nl_ssid[33];
static WifiInfo nl_info; static int nl_fw_ok;
static void nl_log(int ok, const char *m) {
    nl_view = 0; nl_top = -1;
    if (nl_n == NL_MAX) { for (int i = 1; i < NL_MAX; i++) { memcpy(nl_text[i - 1], nl_text[i], 44); nl_ok[i - 1] = nl_ok[i]; nl_net[i - 1] = nl_net[i]; } nl_n--; }
    nl_net[nl_n] = -1;
    int k = 0; while (m[k] && k < 43) { nl_text[nl_n][k] = m[k]; k++; } nl_text[nl_n][k] = 0;
    nl_ok[nl_n++] = (u8)ok;
}
static const char *const nl_stage[11] = { "Not started", "Module powered", "Card answered", "Card selected",
                                         "4-bit bus up", "Chip identified", "Function 1 ready", "Bus verified", "FW running", "FW ready", "Connected" };
static int nl_probe(void) { int ok = plat_wifi_probe(&nl_info, nl_log); nl_on = 1; return ok && nl_info.stage >= 6; }

/* Find the decrypted NWM module by its NCCH header (any file name), in a few
 * likely folders. Reports what it looked at when nothing matches. */
static u32 fw_need;                         /* bytes to read: up to the end of the ExeFS */
static int nwm_header(const u8 *h, u32 *need, char *why) {
    if (h[0x100] != 'N' || h[0x101] != 'C' || h[0x102] != 'C' || h[0x103] != 'H') { cat_(why, "not NCCH"); return 0; }
    u32 lo = h[0x118] | h[0x119] << 8 | h[0x11A] << 16 | (u32)h[0x11B] << 24;
    u32 hi = h[0x11C] | h[0x11D] << 8 | h[0x11E] << 16 | (u32)h[0x11F] << 24;
    if (hi != 0x00040130 || ((lo & 0x0FFFFFFF) != 0x2D02 && (lo & 0x0FFFFFFF) != 0x2D03)) {
        static const char hx[] = "0123456789ABCDEF"; char t[20]; int k = 0;
        cat_(why, "ID ");
        for (int b = 7; b >= 0; b--) t[k++] = hx[(hi >> (b * 4)) & 15];
        for (int b = 7; b >= 0; b--) t[k++] = hx[(lo >> (b * 4)) & 15];
        t[k] = 0; cat_(why, t); return 0;
    }
    u32 exefs = (h[0x1A0] | h[0x1A1] << 8 | h[0x1A2] << 16 | (u32)h[0x1A3] << 24) * 0x200;
    u32 exsz  = (h[0x1A4] | h[0x1A5] << 8 | h[0x1A6] << 16 | (u32)h[0x1A7] << 24) * 0x200;
    *need = exefs + exsz;
    if (!exefs || *need > FILE_BUF_SZ) { cat_(why, "ExeFS too big"); return 0; }
    return 1;
}
static char skip_msg[8][44]; static int skip_n, other_titles;
/* GodMode9 names its output after the title ID (e.g. 0004013000002d02.0000001e.app).
 * Returns 1 if the name starts with a 16-digit title ID that is not NWM. */
static int other_title_name(const char *nm) {
    static const char hx[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        char c = nm[i] | 32; int ok = 0;
        for (int k = 0; k < 16; k++) if (hx[k] == c) ok = 1;
        if (!ok) return 0;                              /* not a title-ID name: check its header instead */
    }
    char id[17]; for (int i = 0; i < 16; i++) id[i] = nm[i] | 32; id[16] = 0;
    const char *nwm[] = { "0004013000002d02", "0004013000002d03", "0004013020002d03" };
    for (int k = 0; k < 3; k++) { int same = 1; for (int i = 0; i < 16; i++) if (id[i] != nwm[k][i]) same = 0; if (same) return 0; }
    return 1;
}
static int nl_find_fw(char *path, int pathsz) {
    static const char *const dirs[] = { "/halcyon", "/gm9/out", "/gm9", "/" };
    skip_n = 0; other_titles = 0;
    static FatEnt ents[256];
    u8 hdr[0x200]; u32 got; int shown = 0, looked = 0;
    for (unsigned d = 0; d < sizeof dirs / sizeof *dirs; d++) {
        int n = fat_list(dirs[d], ents, 256);
        if (n <= 0) continue;
        for (int i = 0; i < n; i++) {
            if (ents[i].dir || ents[i].size < 0x400) continue;
            const char *nm = ents[i].name; int l = strlen_(nm);
            /* candidates: .app / .cxi / .ncch, or names containing 2d02 / 2d03 / nwm */
            int cand = 0;
            if (l > 4 && nm[l - 4] == '.') {
                char e0 = nm[l - 3] | 32, e1 = nm[l - 2] | 32, e2 = nm[l - 1] | 32;
                cand = (e0 == 'a' && e1 == 'p' && e2 == 'p') || (e0 == 'c' && e1 == 'x' && e2 == 'i');
            }
            if (l > 5 && nm[l - 5] == '.' && (nm[l - 4] | 32) == 'n' && (nm[l - 3] | 32) == 'c') cand = 1;
            for (int k = 0; k + 4 <= l; k++) {
                char a0 = nm[k] | 32, a1 = nm[k + 1] | 32, a2 = nm[k + 2] | 32, a3 = nm[k + 3] | 32;
                if (a0 == '2' && a1 == 'd' && a2 == '0' && (a3 == '2' || a3 == '3')) cand = 1;
                if (a0 == 'n' && a1 == 'w' && a2 == 'm') cand = 1;
            }
            if (!cand) continue;
            if (other_title_name(nm)) { other_titles++; continue; }   /* another module's dump: ignore */
            char p[128] = ""; cat_(p, dirs[d]); if (dirs[d][1]) cat_(p, "/");
            if (strlen_(p) + l >= (int)sizeof p) continue;
            cat_(p, nm);
            looked++;
            char why[40] = "";
            if (!fat_read(p, hdr, sizeof hdr, &got) || got < sizeof hdr) cat_(why, "read error");
            else if (nwm_header(hdr, &fw_need, why)) {
                if (strlen_(p) < pathsz) {
                    path[0] = 0; cat_(path, p);
                    return 1;
                }
            }
            if (shown < 8) {                       /* remember why each candidate was skipped */
                char *m = skip_msg[skip_n++]; int k = 0;
                m[k++] = ' '; m[k++] = ' ';
                for (int c = 0; p[c] && k < 24; c++) m[k++] = p[c];
                m[k] = 0; cat_(m, ": "); cat_(m, why); shown++;
            }
        }
    }
    for (int i = 0; i < skip_n; i++) nl_log(0, skip_msg[i]);     /* nothing matched: now they matter */
    if (other_titles) { char m[44] = "  ("; char t[4]; itoa_(other_titles, t); cat_(m, t); cat_(m, " dump(s) of other modules ignored)"); nl_log(0, m); }
    else if (!looked) nl_log(0, "  no .app/.cxi files in /halcyon, /gm9/out, /gm9 or /");
    return 0;
}
/* the Wi-Fi chip stopped answering while in use (wifi.c gave up on it): begin again from its start */
static void nl_chip_check(void) { if (nl_info.stage >= 9 && !plat_wifi_ready()) { nl_info.stage = 0; nl_on = 0; nl_fw_ok = 0; nl_online = 0; } }
static void nl_firmware(void) {
    nl_n = 0; nl_ran = 1;
    if (nl_info.stage < 6 || !nl_on) { nl_log(1, "Bringing up the Wi-Fi bus first..."); ui_draw_now(); if (!nl_probe()) { sound_play(SND_ERROR); return; } }
    nl_n = 0; nl_log(1, "Wi-Fi bus ready");
    if (!fat_mounted()) {
        SdInfo info; char e[110];
        if (!plat_sd_init(&info)) { nl_log(0, "SD card not readable:"); nl_log(0, info.err); sound_play(SND_ERROR); return; }
        if (!fat_mount(info.sectors, e, sizeof e)) { nl_log(0, "SD card filesystem error"); sound_play(SND_ERROR); return; }
    }
    char path[96];
    nl_log(1, "Searching the SD card...");
    if (!nl_find_fw(path, sizeof path)) {
        nl_log(0, "No NWM module found (see list above).");
        nl_log(0, "See WIFI.TXT (Files > HSYS) for how to");
        nl_log(0, "make one with GodMode9.");
        sound_play(SND_ERROR); return;
    }
    char m[44] = "Found "; int k = strlen_(m); for (int i = 0; path[i] && k < 43; i++) m[k++] = path[i]; m[k] = 0; nl_log(1, m);
    ui_draw_now();
    u32 got;
    if (!fat_read(path, file_buf, fw_need, &got) || got < fw_need) { nl_log(0, "Could not read the file"); sound_play(SND_ERROR); return; }
    static WifiFw fw;
    if (!wififw_parse(file_buf, got, fw_work, FW_WORK_SZ, &fw, nl_log)) { sound_play(SND_ERROR); return; }
    nl_log(1, "Uploading firmware to the chip...");
    ui_draw_now();
    nl_fw_ok = plat_wifi_upload(&fw, nl_log);
    if (nl_fw_ok) nl_info.stage = nl_fw_ok == 2 ? 9 : 8;
    sound_play(nl_fw_ok == 2 ? SND_TADA : nl_fw_ok ? SND_DING : SND_ERROR);
}
static WifiNet nets[48]; static int nets_n = -1;
/* ---- saved networks, the last used first. They hold the network's key derived from the password (not the
 * password itself), plus where the router was last seen. The first is in WIFI.CFG in /halcyon (or the
 * card's root), just as it was when there was only one, so older versions still find it; the others
 * are in WIFIMORE.CFG. */
#define SV_MAX 10
typedef struct { WifiNet net; char key[65]; } SavedNet;
static SavedNet sv[SV_MAX]; static int nsv, sv_read;                /* sv_read: the card's list was read (or there's none yet) */
static int sv_same(const WifiNet *a, const WifiNet *b) { return !mem_cmp(a->ssid, b->ssid, strlen_(a->ssid) + 1) && a->sec == b->sec; }
static int sv_find(const WifiNet *n) { for (int i = 0; i < nsv; i++) if (sv_same(&sv[i].net, n)) return i; return -1; }
static const char *sec_name(int s) { return s == SEC_WPA2 ? "WPA2" : s == SEC_WPA ? "WPA " : s == SEC_WEP ? "WEP " : "open"; }
static void nl_scan(void) {
    nl_n = 0; nl_ran = 1; nl_chip_check();
    if (nl_info.stage < 9) { nl_log(1, "Starting the Wi-Fi firmware first..."); ui_draw_now(); nl_firmware(); if (nl_info.stage < 9) return; nl_n = 0; }
    nl_log(1, "Scanning (about 20 seconds)..."); ui_draw_now();
    nets_n = plat_wifi_scan(nets, 48, nl_log);
    if (nets_n < 0) { sound_play(SND_ERROR); return; }
    char m[44]; itoa_(nets_n, m); cat_(m, nets_n == 1 ? " network" : " networks"); cat_(m, !nets_n ? " found" : nsv ? ": tap one, Join (* = saved)" : ": tap one, then Join"); nl_log(nets_n > 0, m); int head = nl_n - 1;
    for (int i = 0; i < nets_n; i++) {
        char t[8]; m[0] = 0;
        int bars = nets[i].snr >= 40 ? 4 : nets[i].snr >= 28 ? 3 : nets[i].snr >= 16 ? 2 : 1;
        for (int k = 0; k < 4; k++) cat_(m, k < bars ? "|" : ".");
        cat_(m, " ch"); itoa_(nets[i].channel, t); if (nets[i].channel < 10) cat_(m, " "); cat_(m, t);
        cat_(m, " "); cat_(m, sec_name(nets[i].sec)); cat_(m, sv_find(&nets[i]) >= 0 ? "*" : " ");
        int k = strlen_(m); const char *s = nets[i].ssid[0] ? nets[i].ssid : "(hidden)";
        for (int j = 0; s[j] && k < 43; j++) m[k++] = s[j]; m[k] = 0;
        nl_log(1, m); nl_net[nl_n - 1] = (s8)i;
    }
    nl_sel = -1; sv_ask = 0;
    nl_top = head;                                                  /* the strongest are the first: begin there */
    sound_play(nets_n > 0 ? SND_DING : SND_ERROR);
}
static char nl_pass[65];
static int nl_forget_armed;
static int nl_sd(void) {
    if (fat_mounted()) return 1;
    SdInfo info; char e[96];
    return plat_sd_init(&info) && fat_mount(info.sectors, e, sizeof e);
}
/* read a settings file: /halcyon/NAME, or NAME in the card's top folder (where they are saved
 * when the card has no halcyon folder) */
static int cfg_read(const char *name, void *buf, u32 max, u32 *got) {
    char p[40] = "/halcyon/"; cat_(p, name);
    if (fat_read(p, buf, max, got)) return 1;
    p[0] = '/'; p[1] = 0; cat_(p, name);
    return fat_read(p, buf, max, got);
}
const char *apps_cfg_dir(void); int apps_sd(void);
static const char *nl_cfg_dir(void) { FatEnt t[1]; return fat_list("/halcyon", t, 1) >= 0 ? "/halcyon" : "/"; }
const char *apps_cfg_dir(void) { return nl_cfg_dir(); }
int apps_sd(void) { return nl_sd(); }
/* the card, for settings read once: without one it is looked for again, but not at every frame */
int apps_sd_soon(void) { static u32 last; if (fat_mounted()) return 1; if (last && plat_ms() - last < 5000) return 0; last = plat_ms() | 1; return nl_sd(); }
static int hexv(char c) { c |= 32; return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static void sv_add(SavedNet *x) {                                   /* one from the file, if it's whole and new */
    WifiNet *n = &x->net;
    if (nsv >= SV_MAX || !n->ssid[0] || !n->channel || n->channel > 14 || (n->sec == SEC_WPA2 && strlen_(x->key) != 64) || sv_find(n) >= 0) return;
    n->mhz = (u16)(n->channel == 14 ? 2484 : 2407 + 5 * n->channel); sv[nsv++] = *x;
}
static void sv_blank(SavedNet *x) { memset(x, 0, sizeof *x); x->net.sec = SEC_WPA2; x->net.grp = 4; x->net.ccmp = 1; }
static void sv_parse(char *t) {                                     /* every "ssid=" begins another one */
    static SavedNet x; sv_blank(&x); WifiNet *n = &x.net;
    for (char *l = t; *l;) {
        char *e = l; while (*e && *e != '\n') e++;
        char save = *e; *e = 0; if (e > l && e[-1] == '\r') e[-1] = 0;
        char *v = l; while (*v && *v != '=') v++;
        if (*v == '=' && l[0] != '#') {
            *v++ = 0;
            if (!mem_cmp(l, "ssid", 5)) { sv_add(&x); sv_blank(&x); int k = 0; while (v[k] && k < 32) { n->ssid[k] = v[k]; k++; } n->ssid[k] = 0; }
            else if (!mem_cmp(l, "key", 4)) { int k = 0; while (v[k] && k < 64) { x.key[k] = v[k]; k++; } x.key[k] = 0; }
            else if (!mem_cmp(l, "bssid", 6)) { for (int i = 0; i < 6 && hexv(v[2 * i]) >= 0 && hexv(v[2 * i + 1]) >= 0; i++) n->bssid[i] = (u8)(hexv(v[2 * i]) * 16 + hexv(v[2 * i + 1])); }
            else if (!mem_cmp(l, "channel", 8)) { int c = 0; while (*v >= '0' && *v <= '9' && c < 100) c = c * 10 + (*v++ - '0'); n->channel = (u8)c; }
            else if (!mem_cmp(l, "security", 9)) n->sec = (v[0] | 32) == 'o' ? SEC_OPEN : SEC_WPA2;
            else if (!mem_cmp(l, "group", 6)) n->grp = (u8)(v[0] == '2' ? 2 : 4);
        }
        *e = save; l = *e ? e + 1 : e;
    }
    sv_add(&x);
}
static int sv_file(const char *name) {                              /* 0: it's there, but can't be read */
    static char t[4096]; u32 got = 0; if (cfg_read(name, t, sizeof t - 1, &got)) { t[got] = 0; sv_parse(t); return 1; }
    FatEnt e; char p[40] = "/halcyon/"; cat_(p, name); if (fat_stat(p, &e)) return 0; p[0] = '/'; p[1] = 0; cat_(p, name); return !fat_stat(p, &e);
}
static void nl_load_saved(void) {
    nsv = 0; sv_sel = -1; sv_read = 0; if (!nl_sd()) return;
    int a = sv_file("WIFI.CFG"), b = sv_file("WIFIMORE.CFG"); sv_read = a && b;
}
static int nl_write_cfg(const char *name, const char *text) {
    RtcTime r; plat_rtc(&r);
    u16 fd = r.ok && r.year >= 1980 ? (u16)((r.year - 1980) << 9 | r.month << 5 | r.day) : (u16)(46 << 9 | 1 << 5 | 1);
    u16 ft = r.ok ? (u16)(r.hour << 11 | r.min << 5 | r.sec / 2) : 0;
    return fat_save(nl_cfg_dir(), name, text, (u32)strlen_(text), fd, ft);
}
static void sv_text(char *t, const SavedNet *x) {
    const WifiNet *n = &x->net; char num[8];
    cat_(t, "ssid="); cat_(t, n->ssid); cat_(t, "\nsecurity="); cat_(t, n->sec == SEC_WPA2 ? "WPA2" : "open");
    if (n->sec == SEC_WPA2) { cat_(t, "\nkey="); cat_(t, x->key); }
    cat_(t, "\nbssid="); for (int i = 0; i < 6; i++) { char h[3] = { "0123456789ABCDEF"[n->bssid[i] >> 4], "0123456789ABCDEF"[n->bssid[i] & 15], 0 }; cat_(t, h); }
    cat_(t, "\nchannel="); itoa_(n->channel, num); cat_(t, num);
    cat_(t, "\ngroup="); itoa_(n->grp == 2 ? 2 : 4, num); cat_(t, num); cat_(t, "\n");
}
static int sv_write(void) {                                         /* the others first: cut off in between, one is there twice, none is lost */
    static char t[4096]; t[0] = 0; FatEnt e; char p[40] = ""; cat_(p, nl_cfg_dir()); if (p[1]) cat_(p, "/"); cat_(p, "WIFIMORE.CFG");
    if (nsv > 1 || fat_stat(p, &e)) {
        cat_(t, "# Halcyon: your other saved Wi-Fi networks, the last used first (see WIFI.CFG). Keep this file private.\n");
        for (int i = 1; i < nsv; i++) sv_text(t, &sv[i]);
        if (!nl_write_cfg("WIFIMORE.CFG", t)) return 0;
    }
    t[0] = 0; if (!nsv) return nl_write_cfg("WIFI.CFG", "# Halcyon: no saved Wi-Fi network.\n");
    cat_(t, "# Halcyon saved Wi-Fi network (joined by itself at start-up).\n# 'key' is made from your password - not the password itself - but it\n# still lets anyone join your network, so keep it private.\n# Delete this file, or press Forget in Network Neighborhood, to forget it.\n");
    sv_text(t, &sv[0]); return nl_write_cfg("WIFI.CFG", t);
}
static void nl_save(const WifiNet *n) {                             /* joined: it becomes the first in the list */
    static SavedNet x; memset(&x, 0, sizeof x); x.net = *n;
    if (n->sec == SEC_WPA2) { u8 k[32]; plat_wifi_key(k); for (int i = 0; i < 32; i++) { x.key[2 * i] = "0123456789abcdef"[k[i] >> 4]; x.key[2 * i + 1] = "0123456789abcdef"[k[i] & 15]; } x.key[64] = 0; }
    if (!sv_read) nl_load_saved();                                  /* (no card at start-up) */
    if (nsv && sv_same(&sv[0].net, n) && !mem_cmp(sv[0].key, x.key, 65) && sv[0].net.channel == n->channel && !mem_cmp(sv[0].net.bssid, n->bssid, 6)) return;  /* unchanged */
    if (!nl_sd()) { nl_log(0, "Could not save the network: no SD card"); return; }
    if (!sv_read) { nl_log(0, "Not saved: the saved list can't be read"); return; }
    int at = sv_find(n), known = at >= 0; char gone[33] = "";
    if (!known) { if (nsv == SV_MAX) { memcpy(gone, sv[SV_MAX - 1].net.ssid, 33); at = SV_MAX - 1; } else at = nsv++; }
    for (; at > 0; at--) sv[at] = sv[at - 1];
    sv[0] = x; sv_sel = -1;
    if (!sv_write()) { char m[44] = "Could not save: "; int k = strlen_(m); const char *w = fat_write_error(); while (*w && k < 43) m[k++] = *w++; m[k] = 0; nl_log(0, m); return; }
    if (!known) { char m[44] = "Saved ("; itoa_(nsv, m + 7); cat_(m, " of 10): joins by itself"); nl_log(1, m); }
    if (gone[0]) { char m[44] = "Forgot the oldest: "; int k = strlen_(m); for (int i = 0; gone[i] && k < 43; i++) m[k++] = gone[i]; m[k] = 0; nl_log(1, m); }
}
static void sv_say(const char *m) { int k = 0; for (; m[k] && k < 42; k++) sv_msg[k] = m[k]; sv_msg[k] = 0; }
static void nl_forget(void) {                                       /* the chosen one in the list of saved networks */
    if (nsv == 1) sv_sel = 0;
    if (sv_sel < 0 || sv_sel >= nsv) { nl_forget_armed = 0; sv_say("Tap the one to forget first."); sound_play(SND_ERROR); return; }
    if (!nl_forget_armed) { nl_forget_armed = 1; sv_say("Press Forget again to erase it."); return; }
    nl_forget_armed = 0; if (!nl_sd() || !sv_read) { sv_say("Could not forget it: check the SD card."); sound_play(SND_ERROR); return; }
    static SavedNet old; old = sv[sv_sel]; int at = sv_sel; nsv--; for (int i = at; i < nsv; i++) sv[i] = sv[i + 1];
    if (!sv_write()) { for (int i = nsv; i > at; i--) sv[i] = sv[i - 1]; sv[at] = old; nsv++; char m[80] = "Not forgotten: "; cat_(m, fat_write_error()); sv_say(m); sound_play(SND_ERROR); return; }
    sv_sel = -1; sv_say("Forgotten."); sound_play(SND_DING);
}
static void nl_do_connect(void);
static int nl_quiet;                                                /* no sound for one that fails: another is tried */
static void nl_join_saved(const SavedNet *x) {
    static SavedNet c; c = *x; nl_n = 0; nl_ran = 1;
    char m[44] = "Saved network: "; int k = strlen_(m); for (int i = 0; c.net.ssid[i] && k < 43; i++) m[k++] = c.net.ssid[i]; m[k] = 0; nl_log(1, m);
    ui_draw_now(); nl_chip_check();
    if (nl_info.stage < 9) { nl_firmware(); if (nl_info.stage < 9) return; }
    nets[0] = c.net; nets_n = 1; nl_sel = 0;
    memcpy(nl_pass, c.key, 65);
    nl_do_connect();
}
/* the one used last; if that doesn't work, your others that are nearby, the strongest first */
static void nl_join_auto(int tell) {
    if (!nsv) return;
    static SavedNet c[3], first; int nc = 0; first = sv[0]; net_cfg.up = 0;
    nl_quiet = nsv > 1; nl_join_saved(&first); nl_quiet = 0;
    if (net_cfg.up || nsv < 2 || nl_info.stage < 9) return;
    if (tell) { ui_notify("Looking for your other networks...", 1, 60000); }
    nl_log(1, "Looking for your other networks..."); ui_draw_now();
    int n = plat_wifi_scan_quick(nets, 48, nl_log); nl_sel = -1; nets_n = n;
    for (int i = 0; i < n && nc < 3; i++) {
        int j = sv_find(&nets[i]), dup = 0; if (j < 0 || sv_same(&sv[j].net, &first.net)) continue;
        for (int k = 0; k < nc; k++) if (sv_same(&c[k].net, &nets[i])) dup = 1;
        if (!dup) { c[nc].net = nets[i]; memcpy(c[nc].key, sv[j].key, 65); nc++; }
    }
    for (int i = 0; i < nc && !net_cfg.up; i++) {
        if (tell) { char m[44] = "Joining "; cat_(m, c[i].net.ssid); m[36] = 0; cat_(m, "..."); ui_notify(m, 1, 60000); }
        nl_quiet = i + 1 < nc; nl_join_saved(&c[i]); nl_quiet = 0;
    }
    if (!nc) { nl_log(0, "None of your networks is nearby"); sound_play(SND_ERROR); }
}
static void nl_do_connect(void) {
    WifiNet *n = &nets[nl_sel];          /* the join may update its channel */
    nl_chip_check(); if (nl_info.stage < 9) { nl_firmware(); if (nl_info.stage < 9) return; }
    nl_n = 0; net_cfg.up = 0;
    char m[44] = "Joining "; int k = strlen_(m); for (int i = 0; n->ssid[i] && k < 43; i++) m[k++] = n->ssid[i]; m[k] = 0; nl_log(1, m);
    ui_draw_now();
    int ok = plat_wifi_connect(n, nl_pass, nl_log);
    nl_online = ok; if (ok) { memcpy(nl_ssid, n->ssid, 33); nl_info.stage = 10; } else if (nl_info.stage > 9) nl_info.stage = 9;
    if (ok) {                                    /* get an address, then check the path to the router */
        nl_log(1, "Requesting an IP address..."); ui_draw_now();
        if (net_dhcp(nl_log)) {
            nl_info.stage = 11; ui_draw_now();
            if (net_cfg.have_gw_mac) net_ping(net_cfg.gw, 4, nl_log);
            nl_save(n);
        }
    }
    if (ok || !nl_quiet) sound_play(ok && net_cfg.up ? SND_TADA : ok ? SND_DING : SND_ERROR);
}
static void nl_pass_done(int ok) {
    if (!ok) { nl_log(0, "Join cancelled"); return; }
    if (strlen_(nl_pass) < 8) { nl_log(0, "WPA2 passwords are 8 to 63 characters"); sound_play(SND_ERROR); return; }
    nl_do_connect();
}
static void nl_join(void) {
    if (nl_view || !nl_n) { if (sv_sel >= 0 && sv_sel < nsv) { nl_join_saved(&sv[sv_sel]); return; } if (nsv) { nl_join_auto(0); return; } }
    if ((nl_sel < 0 || nl_sel >= nets_n) && nsv) { nl_join_auto(0); return; }
    if (nl_sel < 0 || nl_sel >= nets_n) { nl_log(0, "Scan, then tap a network to select it."); sound_play(SND_ERROR); return; }
    const WifiNet *n = &nets[nl_sel];
    if (!n->ssid[0]) { nl_log(0, "Hidden networks are not supported yet"); sound_play(SND_ERROR); return; }
    if (n->sec == SEC_WEP || n->sec == SEC_WPA) { nl_log(0, "Only open and WPA2 (AES) networks for now"); sound_play(SND_ERROR); return; }
    if (n->sec == SEC_OPEN) { nl_pass[0] = 0; nl_do_connect(); return; }
    int at = sv_find(n);
    if (at >= 0 && !(sv_ask && nl_sel == sv_ask - 1)) {              /* you've been here before */
        int me = nl_sel; memcpy(nl_pass, sv[at].key, 65); nl_do_connect(); sv_ask = 0;
        if (!nl_online) { sv_ask = me + 1; nl_log(0, "New password? Press Join again to type it."); }
        return;
    }
    sv_ask = 0;
    char t[40] = "Password: "; int k = strlen_(t); for (int i = 0; n->ssid[i] && k < 39; i++) t[k++] = n->ssid[i]; t[k] = 0;
    if (!nl_online || !nl_ssid[0] || strlen_(nl_pass) == 0 || strlen_(nl_pass) == 64) nl_pass[0] = 0;    /* keep the last password for a retry */
    ui_keyboard(t, nl_pass, 63, 1, nl_pass_done);
}
static void nl_show_log(void) {
    chk[0] = 0; cat_(chk, "Halcyon Network log\n\n");
    for (int i = 0; i < nl_n && strlen_(chk) < (int)sizeof chk - 60; i++) { cat_(chk, nl_ok[i] ? "ok  " : "ERR "); cat_(chk, nl_text[i]); cat_(chk, "\n"); }
    reader_open_text("Network log", chk, (u32)strlen_(chk));
}
#define NL_ROWS 13
static int nl_first(void) { int most = nl_n > NL_ROWS ? nl_n - NL_ROWS : 0; return nl_top < 0 || nl_top > most ? most : nl_top; }
static void nl_scroll(int d) { int t = nl_first() + d; if (t < 0) t = 0; nl_top = t; nl_top = nl_first(); }
#define NL_SX 254                                                   /* the scrollbar: in the field, x and y as nl_draw's cy */
#define NL_SY 27
#define NL_SH (NL_ROWS * 10 + 2)
static int nl_grab, nl_ly;                                          /* 1: the scrollbar's box is held, 2: the list */
static int nl_box(void) { int most = nl_n - NL_ROWS; return 13 + (most > 0 ? (NL_SH - 26 - 14) * nl_first() / most : 0); }
#ifdef HALCYON_APP
static void nl_draw(int cx, int cy) {                           /* the 3DS's own system does the joining */
    gfx_icon_scaled(cx + 14, cy + 16, icon_network, 2); char t[44] = "Online"; gfx_text2x(cx + 62, cy + 18, net_cfg.up ? t : "Not online", C_TEXT);
    if (net_cfg.up) { t[0] = 0; cat_(t, "Address: "); ip_str(net_cfg.ip, t + 9); gfx_text(cx + 62, cy + 38, t, C_SHADOW); }
    field(cx + 8, cy + 66, 254, 84, C_PAPER);
    gfx_text(cx + 16, cy + 76, "The 3DS joins Wi-Fi for this edition.", C_TEXT);
    gfx_text(cx + 16, cy + 94, "To choose a network: HOME Menu >", C_TEXT); gfx_text(cx + 16, cy + 106, "System Settings > Internet Settings.", C_TEXT);
    gfx_text(cx + 16, cy + 126, "Wi-Fi itself is switched on and off", C_SHADOW); gfx_text(cx + 16, cy + 136, "in the HOME Menu's settings (top left).", C_SHADOW);
}
static void nl_press(int x, int y, int btn, int dbl) { (void)x; (void)y; (void)btn; (void)dbl; (void)nl_stage; (void)nl_probe; (void)nl_scan; (void)nl_join; (void)nl_forget; (void)nl_show_log; (void)sv_sel; (void)nl_view; }
#else
static void nl_draw(int cx, int cy) {                           /* Network Neighborhood (drawn 16 px lower, as it was under System's tabs) */
    int bcy = cy; cy += 16;
    gfx_icon(cx + 4, cy + 3, icon_network);
    gfx_text(cx + 24, cy + 4, "Wireless adapter", C_TEXT);
    int st = nl_info.stage > 11 ? 11 : nl_info.stage;
    if (st >= 10) { char t[44] = "Online: "; if (net_cfg.up) ip_str(net_cfg.ip, t); else cat_(t, nl_ssid); gfx_clip(cx + 24, cy + 12, 98, 10); gfx_text(cx + 24, cy + 14, t, RGB(40, 90, 180)); gfx_noclip(); gfx_clip(cx, bcy + 16, 270, 180); }
    else gfx_text(cx + 24, cy + 14, nl_stage[st], st >= 7 ? RGB(40, 130, 60) : C_SHADOW);
    for (int i = 0; i < 9; i++) {
        int bx = cx + 124 + i * 16; u16 c = st >= 10 ? RGB(60, 110, 200) : i < st ? (i >= 7 ? RGB(236, 170, 64) : RGB(70, 160, 80)) : C_LIGHT;
        gfx_fill(bx, cy + 6, 13, 10, c); gfx_bevel(bx, cy + 6, 13, 10, 1);
    }
    field(cx + 2, cy + 26, 266, NL_ROWS * 10 + 4, C_PAPER);
    int first = nl_first(), list = nsv && (nl_view || !nl_n), bar = !list && nl_n > NL_ROWS;
    if (bar) {
        int sx = cx + NL_SX, sy = cy + NL_SY; gfx_fill(sx, sy, 13, NL_SH, C_LIGHT);
        gfx_button(sx, sy, 13, 13, nl_hot == 6, ""); gfx_button(sx, sy + NL_SH - 13, 13, 13, nl_hot == 7, "");
        for (int i = 0; i < 4; i++) { gfx_hline(sx + 6 - i, sy + 4 + i, 2 * i + 1, C_TEXT); gfx_hline(sx + 6 - i, sy + NL_SH - 5 - i, 2 * i + 1, C_TEXT); }
        gfx_button(sx, sy + nl_box(), 13, 14, 0, ""); gfx_clip(cx + 3, bcy + 16, NL_SX - 4, 180);
    }
    if (!list) for (int i = first; i < nl_n && i < first + NL_ROWS; i++) {
        int y = cy + 30 + (i - first) * 10;
        if (nl_ok[i]) { gfx_line(cx + 6, y + 4, cx + 8, y + 6, RGB(40, 140, 60)); gfx_line(cx + 8, y + 6, cx + 12, y + 1, RGB(40, 140, 60)); }
        else { gfx_line(cx + 6, y + 1, cx + 11, y + 6, RGB(200, 50, 40)); gfx_line(cx + 11, y + 1, cx + 6, y + 6, RGB(200, 50, 40)); }
        int sel = nl_net[i] >= 0 && nl_net[i] == nl_sel;
        if (sel) gfx_fill(cx + 14, y - 1, 252, 10, C_SEL);
        gfx_text(cx + 16, y, nl_text[i], sel ? C_WHITE : C_TEXT);
    }
    if (bar) { gfx_noclip(); gfx_clip(cx, bcy + 16, 270, 180); }
    if (list) {
        char m[44] = "Saved networks: "; itoa_(nsv, m + 16); cat_(m, " of 10"); gfx_text(cx + 8, cy + 30, m, C_SHADOW);
        for (int i = 0; i < nsv; i++) {
            int y = cy + 42 + i * 10, on = net_cfg.up && nl_online && !mem_cmp(nl_ssid, sv[i].net.ssid, strlen_(nl_ssid) + 1);
            if (i == sv_sel) gfx_fill(cx + 4, y - 1, 262, 10, C_SEL);
            gfx_text(cx + 8, y, sv[i].net.ssid, i == sv_sel ? C_WHITE : C_TEXT);
            const char *w = on ? "online" : sv[i].net.sec == SEC_OPEN ? "open" : "WPA2"; gfx_text(cx + 262 - gfx_textw(w), y, w, i == sv_sel ? C_WHITE : on ? RGB(40, 130, 60) : C_SHADOW);
        }
        gfx_text(cx + 8, cy + 148, sv_msg[0] ? sv_msg : sv_sel >= 0 ? "Join connects to it, Forget erases it." : "Tap one, or Join for the best one here.", C_SHADOW);
    }
    else if (!nl_n) { gfx_text(cx + 8, cy + 32, "Probe: bring up the Wi-Fi chip.", C_SHADOW); gfx_text(cx + 8, cy + 44, "Firmware: load it from the SD card.", C_SHADOW); gfx_text(cx + 8, cy + 56, "Scan: list nearby Wi-Fi networks.", C_SHADOW); gfx_text(cx + 8, cy + 68, "Join: connect to the selected one.", C_SHADOW); }
    gfx_button(cx + 2, bcy + 178, 40, 16, nl_hot == 0, list ? "Forget" : nsv ? "Saved" : "Probe");
    gfx_button(cx + 45, bcy + 178, 54, 16, nl_hot == 2, "Firmware");
    gfx_button(cx + 102, bcy + 178, 36, 16, nl_hot == 4, "Scan");
    gfx_button(cx + 141, bcy + 178, 34, 16, nl_hot == 5, "Join");
    gfx_button(cx + 178, bcy + 178, 30, 16, nl_hot == 1, "Off");
    gfx_button(cx + 211, bcy + 178, 30, 16, nl_hot == 3, "Log");
    gfx_text(cx + 246, bcy + 182, nl_on ? "on" : "off", nl_on ? RGB(40, 130, 60) : C_SHADOW);
}
static void nl_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    int list = nsv && (nl_view || !nl_n);
    if (list && in(x, y, 2, 42, 266, NL_ROWS * 10 + 4)) {      /* a saved network */
        int row = (y - 57) / 10; nl_forget_armed = 0; sv_msg[0] = 0;
        if (y >= 57 && row < nsv) { sv_sel = row; if (dbl) nl_join(); } else sv_sel = -1;
        return;
    }
    nl_grab = 0; nl_ly = y;
    if (nl_n > NL_ROWS && in(x, y, NL_SX - 2, 16 + NL_SY, 16, NL_SH)) {
        int yy = y - 16 - NL_SY, by = nl_box();
        if (yy < 13) { nl_hot = 6; nl_scroll(-3); } else if (yy >= NL_SH - 13) { nl_hot = 7; nl_scroll(3); }
        else if (yy >= by && yy < by + 14) nl_grab = 1; else nl_scroll(yy < by ? 1 - NL_ROWS : NL_ROWS - 1);
        return;
    }
    if (in(x, y, 14, 44, 252, NL_ROWS * 10)) {              /* tap a scan result to select it */
        int row = nl_first() + (y - 46) / 10; nl_grab = 2;
        if (row >= 0 && row < nl_n && nl_net[row] >= 0) { nl_sel = nl_net[row]; if (dbl) nl_join(); }
        return;
    }
    if (in(x, y, 102, 178, 36, 16)) { nl_hot = 4; ui_draw_now(); nl_scan(); return; }
    if (in(x, y, 141, 178, 34, 16)) { nl_hot = 5; nl_join(); return; }
    if (!in(x, y, 2, 178, 40, 16)) nl_forget_armed = 0;
    if (in(x, y, 2, 178, 40, 16) && list) { nl_hot = 0; nl_forget(); return; }
    if (in(x, y, 2, 178, 40, 16) && nsv) { nl_hot = 0; sound_play(SND_CLICK); nl_view = 1; sv_sel = -1; sv_msg[0] = 0; return; }
    if (in(x, y, 2, 178, 40, 16)) {
        nl_hot = 0; nl_n = 0; nl_ran = 1; ui_draw_now();
        int ok = nl_probe();
        sound_play(ok && nl_info.stage >= 7 ? SND_DING : SND_ERROR);
    } else if (in(x, y, 45, 178, 54, 16)) { nl_hot = 2; ui_draw_now(); nl_firmware(); }
    else if (in(x, y, 178, 178, 30, 16)) { nl_online = 0; net_cfg.up = 0; nl_hot = 1; plat_wifi_off(); nl_on = 0; nl_info.stage = 0; nl_fw_ok = 0; nl_log(1, "Radio powered down"); }
    else if (in(x, y, 211, 178, 30, 16)) { nl_hot = 3; nl_show_log(); }
}
#endif
static void nl_release(void) { nl_hot = -1; nl_grab = 0; }
static void nl_drag(int x, int y) {
    (void)x; if (nl_n <= NL_ROWS || !nl_grab) return;
    if (nl_grab == 1) { int most = nl_n - NL_ROWS, t = (y - 16 - NL_SY - 13 - 7) * most / (NL_SH - 26 - 14); nl_top = t < 0 ? 0 : t > most ? most : t; ui_dirty(); }
    else { int l = (nl_ly - y) / 10; if (l) { nl_scroll(l); nl_ly -= l * 10; ui_dirty(); } }
}
static void net_win_drag(int x, int y) { nl_drag(x, y + 16); }
static void net_win_scroll(int dx, int dy) { static int acc; (void)dx; if (nl_view) return; acc += dy; int l = acc / 10; if (l) { nl_scroll(l); acc -= l * 10; ui_dirty(); } }
/* After sleeping: if the router let go of us (or Wi-Fi was switched off for sleep), rejoin quietly. */
void video_wake(void);
void apps_wake(void) {
    video_wake();
    if (!net_cfg.up || plat_wifi_connected()) return;
    net_cfg.up = 0; nl_online = 0;
    if (!plat_wifi_ready()) { nl_info.stage = 0; nl_on = 0; nl_fw_ok = 0; }   /* switched off for sleep: start the chip again */
    else if (nl_info.stage > 9) nl_info.stage = 9;
    if (!nsv) { ui_notify("Wi-Fi disconnected while asleep", 0, 6000); return; }
    char m[44] = "Rejoining "; cat_(m, sv[0].net.ssid); m[36] = 0; cat_(m, "...");
    ui_notify(m, 1, 60000); ui_draw_now();
    nl_join_auto(1);
    if (net_cfg.up) { char a[44] = "Online again: "; char ip[16]; ip_str(net_cfg.ip, ip); cat_(a, ip); ui_notify(a, 1, 4000); }
    else ui_notify("Wi-Fi didn't reconnect (see Network Neighborhood)", 0, 8000);
    ui_dirty();
}
/* At start-up: join the saved network, if there is one. */
static void look_load(void);
/* at start-up, before the desktop is first drawn: the saved look, so the default never shows */
static void rb_load(void); static void apps_icons(void);
void music_settings(void);
void apps_early(void) { look_load(); music_settings(); if (fat_mounted()) { rb_load(); apps_icons(); } }
void apps_boot(void) {
    nl_load_saved();
    if (!nsv) return;
    char m[44] = "Joining "; cat_(m, sv[0].net.ssid); m[36] = 0; cat_(m, "...");
    ui_notify(m, 1, 60000); ui_draw_now();
    nl_join_auto(1);                                  /* quietly: the details stay in Network's log */
    if (net_cfg.up) { char a[44] = "Online: "; char ip[16]; ip_str(net_cfg.ip, ip); cat_(a, ip); ui_notify(a, 1, 4000); }
    else ui_notify("Wi-Fi didn't connect (see Network Neighborhood)", 0, 8000);
    ui_dirty();
}

#include "image.h"
/* =============================== Pictures ============================== */
/* A tapped picture is shown big on the top screen (over the wallpaper) until another page opens.
 * plat_heap(): [0, 10 MB) the picture's bytes; the decoder's scratch follows; the last 8 MB
 * (IMAGE_HEAP_TAIL) hold the small copies drawn inside pages. */
#define PIC_SRC_MAX (10u << 20)
static u16 pic_fit[400 * 240]; static ImageInfo pic_info; static int pic_showing;
static u8 *pic_src; static u32 pic_len; static char pic_name[64];
static int pic_mem(void) {
    u32 sz; u8 *h = plat_heap(&sz);
    if (!h || sz < IMAGE_HEAP_RESERVED + IMAGE_HEAP_TAIL + (8u << 20)) return 0;
    pic_src = h; return 1;
}
static int pv_zoom, pv_vx, pv_vy, pv_zw, pv_zh, pv_zok; static u16 *pv_zbuf;   /* zoom: 0 fit, 1 2x, 2 4x */
static void pic_top(void) {
    if (!pic_showing || !pic_info.w) return;
    if (pv_zoom && pv_zok) {                                          /* a 400x240 window onto the zoomed picture */
        for (int y = 0; y < 240; y++) for (int x = 0; x < 400; x++) gfx_fb[y * VW + x] = RGB(24, 24, 28);
        int w = pv_zw < 400 ? pv_zw : 400, h = pv_zh < 240 ? pv_zh : 240, ox = (400 - w) / 2, oy = (240 - h) / 2;
        for (int y = 0; y < h; y++) memcpy(gfx_fb + (oy + y) * VW + ox, pv_zbuf + (u32)(pv_vy + y) * (u32)pv_zw + (u32)pv_vx, (u32)w * 2);
        return;
    }
    for (int y = 0; y < 240; y++) for (int x = 0; x < 400; x++) gfx_fb[y * VW + x] = RGB(24, 24, 28);
    int w = pic_info.w, h = pic_info.h, ox = (400 - w) / 2, oy = (240 - h) / 2;
    for (int y = 0; y < h; y++) memcpy(gfx_fb + (oy + y) * VW + ox, pic_fit + y * w, (u32)w * 2);
}
void video_reclaim_top(void);
void pictures_hide(void) { if (pic_showing) { pic_showing = 0; ui_dirty(); } video_reclaim_top(); }
int pictures_show(const char *title, const u8 *data, u32 n) {
    if (!pic_src && !pic_mem()) return 0;
    if (n > PIC_SRC_MAX) n = PIC_SRC_MAX;
    if (data != pic_src) memcpy(pic_src, data, n);
    pic_len = n; { int k = 0; for (; title[k] && k < 63; k++) pic_name[k] = title[k]; pic_name[k] = 0; }
    if (!image_decode(pic_src, n, pic_fit, 400, 240, &pic_info)) { pic_info.w = 0; return 0; }
    pic_showing = 1; ui_top_draw = pic_top; ui_dirty();
    return 1;
}
/* small copies for pages: slots in the heap's tail */
#define PIC_SLOTS 160
static RdPic pg_pic[PIC_SLOTS]; static int pg_link[PIC_SLOTS], pg_n; static u32 pg_key[PIC_SLOTS];   /* pg_key: which address it came from */
#define PG_PIC_W PAGE_TEXT_W
#define PG_PIC_H 234
static u16 *pg_mem(void) { u32 sz; u8 *h = plat_heap(&sz); return h ? (u16 *)(h + sz - IMAGE_HEAP_TAIL) : 0; }
static u32 pg_used(void) { u32 e = 0; for (int i = 0; i < pg_n; i++) { u32 z = (u32)(pg_pic[i].px - pg_mem()) + (u32)(pg_pic[i].w * pg_pic[i].h); if (z > e) e = z; } return e; }      /* in points */
static const RdPic *pg_get(int link) { for (int i = 0; i < pg_n; i++) if (pg_link[i] == link) return &pg_pic[i]; return 0; }
static int pg_add(int link, const u8 *data, u32 n, int maxw, int maxh) {   /* decode a picture for link `link`, right after the last one */
    if (pg_n >= PIC_SLOTS || !pg_mem()) return 0;
    u32 at = pg_used(); ImageInfo inf; if (at + (u32)(maxw * maxh) > IMAGE_HEAP_TAIL / 2) { image_set_background(0xFFFFFF); return 0; }
    u16 *px = pg_mem() + at;
    if (!image_decode(data, n, px, maxw, maxh, &inf)) { image_set_background(0xFFFFFF); return 0; }
    image_set_background(0xFFFFFF);
    RdPic *p = &pg_pic[pg_n]; memset(p, 0, sizeof *p); p->w = inf.w; p->h = inf.h; p->px = px; p->spacer = inf.src_w <= 2 && inf.src_h <= 2; pg_link[pg_n++] = link;
    return 1;
}
void reader_rewrap(void) { int t = rd_top; rd_wrap(); rd_top = t; rd_scroll(0); ui_dirty(); }
/* Files: a picture opens in Reader, and big on the top screen */
static char last_pic_path[128];                                  /* the last picture opened in Files (for Look) */
/* ---- the Pictures viewer: the picture big on the top screen, the controls on the bottom one ---- */
#define PV_MAX 1000
static char pv_dir[160], pv_names[PV_MAX][64]; static int pv_n, pv_i, pv_hot = -1, pv_show, pv_show_t; static char pv_msg[48];
static const char *const pic_ext2[] = { "PNG", "JPG", "JPEG", "GIF", "WEBP", 0 };
void pictures_forget(void) { pv_zok = 0; }                     /* the zoom memory was used for something else */
static void pv_zoom_make(void) {                               /* decode again, 2x or 4x the fitted size */
    pv_zok = 0; if (!pv_zoom || !pic_info.w) return;
    pv_zbuf = (u16 *)(pic_src + PIC_SRC_MAX + (2560u << 10));  /* 12.5 MB: clear of the start-up/shutdown pictures */
    int k = pv_zoom == 1 ? 2 : 4; ImageInfo inf;
    if (!image_decode(pic_src, pic_len, pv_zbuf, 400 * k > 1600 ? 1600 : 400 * k, 240 * k > 960 ? 960 : 240 * k, &inf)) { pv_zoom = 0; return; }
    pv_zw = inf.w; pv_zh = inf.h; pv_zok = 1;
    pv_vx = pv_zw > 400 ? (pv_zw - 400) / 2 : 0; pv_vy = pv_zh > 240 ? (pv_zh - 240) / 2 : 0;
}
static void pv_pan(int dx, int dy) {
    if (!pv_zoom || !pv_zok) return;
    pv_vx += dx; pv_vy += dy;
    int mx = pv_zw > 400 ? pv_zw - 400 : 0, my = pv_zh > 240 ? pv_zh - 240 : 0;
    if (pv_vx < 0) pv_vx = 0; if (pv_vx > mx) pv_vx = mx; if (pv_vy < 0) pv_vy = 0; if (pv_vy > my) pv_vy = my;
    ui_dirty();
}
static int pv_load(int i) {
    if (i < 0 || i >= pv_n) return 0;
    pv_i = i; char p[224] = ""; cat_(p, pv_dir); if (pv_dir[1]) cat_(p, "/"); cat_(p, pv_names[i]);
    { int k = 0; for (; p[k] && k < 127; k++) last_pic_path[k] = p[k]; last_pic_path[k] = 0; }
    if (!pic_src && !pic_mem()) return 0;
    u32 got; pv_msg[0] = 0; cat_(pv_msg, "Loading..."); ui_draw_now(); pv_msg[0] = 0;
    if (!fat_read(p, pic_src, PIC_SRC_MAX, &got) || !pictures_show(pv_names[i], pic_src, got)) { cat_(pv_msg, "Can't show this one"); sound_play(SND_ERROR); return 0; }
    pv_zoom_make();
    char t[40] = "Pictures - "; cat_(t, pv_names[i]); t[27] = 0; ui_set_title(APP_PICTURES, t);
    return 1;
}
int pictures_load_file(const char *title, const char *path) {   /* Files: open this one, with its folder's others */
    (void)title;
    const char *b = path; for (const char *q = path; *q; q++) if (*q == '/') b = q + 1;
    int dl = (int)(b - path) - 1; if (dl < 1) dl = 1; if (dl > 159) dl = 159;
    for (int k = 0; k < dl; k++) pv_dir[k] = path[k]; pv_dir[dl] = 0;
    static FatEnt ents[PV_MAX]; int n = fat_list(pv_dir, ents, PV_MAX); pv_n = 0; int at = 0;
    for (int i = 0; i < n && pv_n < PV_MAX; i++) if (!ents[i].dir && ext_is(ents[i].name, pic_ext2)) {
        int k = 0; for (; ents[i].name[k] && k < 63; k++) pv_names[pv_n][k] = ents[i].name[k]; pv_names[pv_n][k] = 0;
        if (!mem_cmp(ents[i].name, b, strlen_(b) + 1)) at = pv_n;
        pv_n++;
    }
    if (!pv_n) return 0;
    pv_zoom = 0; pv_show = 0;
    ui_open(APP_PICTURES, -1); ui_move_to_bottom(APP_PICTURES);
    if (!pv_load(at)) return 0;
    sound_play(SND_DING);
    return 1;
}
#define PVW 230
#define PVH 150
static void pv_draw(int cx, int cy) {
    gfx_fill(cx, cy, PVW, PVH, C_FACE);
    static const char *const zl[3] = { "Fit", "2x", "4x" };
    gfx_button(cx + 2, cy + 2, 40, 15, pv_hot == 0, "< Prev"); gfx_button(cx + 44, cy + 2, 40, 15, pv_hot == 1, "Next >");
    gfx_button(cx + 86, cy + 2, 66, 15, pv_hot == 2 || pv_show, pv_show ? "Stop show" : "Slideshow");
    { char z[16] = "Zoom: "; cat_(z, zl[pv_zoom]); gfx_button(cx + 154, cy + 2, 74, 15, pv_hot == 3, z); }
    /* the preview: the fitted picture, small, with the part shown when zoomed */
    int px = cx + 4, py = cy + 22, pw = 136, ph = 82;
    gfx_fill(px, py, pw, ph, RGB(24, 24, 28)); gfx_bevel(px - 1, py - 1, pw + 2, ph + 2, 1);
    if (pic_info.w) {
        int w = pic_info.w, h = pic_info.h, sw = w * pw / 400, sh = h * ph / 240, ox = px + (pw - sw) / 2, oy = py + (ph - sh) / 2;
        for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) gfx_pixel(ox + x, oy + y, pic_fit[(y * h / sh) * w + x * w / sw]);
        if (pv_zoom && pv_zok) { int rw = sw * 400 / pv_zw, rh = sh * 240 / pv_zh; if (rw > sw) rw = sw; if (rh > sh) rh = sh;
            gfx_rect(ox + pv_vx * sw / pv_zw, oy + pv_vy * sh / pv_zh, rw, rh, RGB(255, 220, 80)); }
    }
    /* the details */
    char t[64]; int ix = cx + 146;
    gfx_clip(ix, cy + 22, PVW - 148, 82);
    gfx_text(ix, cy + 24, pv_n ? pv_names[pv_i] : "(no picture)", C_TEXT);
    t[0] = 0; char n[12]; itoa_(pic_info.src_w, n); cat_(t, n); cat_(t, " x "); itoa_(pic_info.src_h, n); cat_(t, n); gfx_text(ix, cy + 36, t, C_SHADOW);
    t[0] = 0; itoa_(pv_i + 1, n); cat_(t, n); cat_(t, " of "); itoa_(pv_n, n); cat_(t, n); gfx_text(ix, cy + 48, t, C_SHADOW);
    gfx_text(ix, cy + 64, pv_zoom ? "Drag preview" : "", C_SHADOW); gfx_text(ix, cy + 74, pv_zoom ? "or C-stick" : "", C_SHADOW);
    gfx_noclip(); gfx_clip(cx, cy, PVW, PVH);
    gfx_button(cx + 2, cy + 110, 70, 16, pv_hot == 4, "Wallpaper"); gfx_button(cx + 74, cy + 110, 60, 16, pv_hot == 5, "Edit");
    gfx_button(cx + 136, cy + 110, 92, 16, pv_hot == 6, pic_showing ? "Hide top" : "Show on top");
    gfx_text(cx + 4, cy + 134, pv_msg, C_TEXT);
}
void apps_save_look(void);
static void pv_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl; pv_msg[0] = 0;
    if (y < 18) {
        if (x < 42) { pv_hot = 0; pv_load((pv_i + pv_n - 1) % (pv_n ? pv_n : 1)); }
        else if (x < 84) { pv_hot = 1; pv_load((pv_i + 1) % (pv_n ? pv_n : 1)); }
        else if (x < 152) { pv_hot = 2; pv_show = !pv_show; pv_show_t = 0; }
        else { pv_hot = 3; pv_zoom = (pv_zoom + 1) % 3; pv_zoom_make(); ui_dirty(); }
        return;
    }
    if (y >= 22 && y < 104 && x < 140) {                     /* tap or drag the preview: centre the view there */
        if (!pv_zoom || !pv_zok || !pic_info.w) return;
        int sw = pic_info.w * 136 / 400, sh = pic_info.h * 82 / 240, ox = 4 + (136 - sw) / 2, oy = 22 + (82 - sh) / 2;
        pv_vx = (x - ox) * pv_zw / (sw ? sw : 1) - 200; pv_vy = (y - oy) * pv_zh / (sh ? sh : 1) - 120; pv_pan(0, 0); return;
    }
    if (y >= 110 && y < 126) {
        if (x < 72) {                                         /* the wallpaper */
            pv_hot = 4; int k = 0; for (; last_pic_path[k] && k < 127; k++) ui_look.pic[k] = last_pic_path[k]; ui_look.pic[k] = 0;
            ui_look.wall = 3; ui_look_apply(); apps_save_look(); pv_zok = 0; pv_zoom_make(); cat_(pv_msg, "Set as your wallpaper"); sound_play(SND_DING);
        } else if (x < 134) { pv_hot = 5; int sketch_open_picture(const char *); if (!sketch_open_picture(last_pic_path)) cat_(pv_msg, "Can't open it in Sketch"); pv_zok = 0; }
        else { pv_hot = 6; pic_showing = !pic_showing; ui_top_draw = pic_top; ui_dirty(); }
    }
}
static void pv_drag(int x, int y) { if (y >= 22 && y < 104 && x < 140) pv_press(x, y, 0, 0); }
static void pv_release(void) { pv_hot = -1; }
static void pv_tick(void) { if (pv_show && pv_n > 1 && ++pv_show_t >= 5) { pv_show_t = 0; pv_load((pv_i + 1) % pv_n); } }
static void pv_cstick(int dx, int dy) { pv_pan(dx, dy); }
static void pv_close(void) { pv_show = 0; pictures_hide(); }
static const App app_pictures = { "Pictures", icon_pictures, PVW, PVH, 0, pv_draw, pv_press, pv_drag, pv_release, pv_tick, 0, pv_close, pv_cstick };

/* =============================== Web ================================== */
#include "html.h"
#include "sites.h"
#include "image.h"
#include "svg.h"
#ifndef HOME_URL
#define HOME_URL "http://www.inode.com/"          /* Protoweb's start page (through the proxy) */
#endif
#ifndef WEB_DEFAULT
#define WEB_DEFAULT "www.inode.com"
#endif
#define WURL 512                                      /* the longest address */
static int web_get(const char *host, u16 port, const char *path, u8 *buf, u32 max, u32 *len, int secure, void (*log)(int, const char *)) {
    http_as_browser = 1; int r = http_get(host, port, path, buf, max, len, secure, log); http_as_browser = 0; return r;
}
static char web_url[WURL] = WEB_DEFAULT;
static char web_cur_title[60];          /* address bar (editable) */
static char web_cur[WURL];                             /* page being shown */
static char web_hist[8][WURL]; static int web_nhist;
static char web_status[3][44]; static u8 web_ok[3]; static int web_hot = -1, web_busy;
#include "tls.h"
static char web_pending_host[96], web_allowed_host[96];   /* untrusted certificate: asked / allowed by pressing Go again */
static int web_go, web_sec;                                /* web_sec: 0 plain HTTP, 1 verified, 2 NOT verified (allowed) */
static char web_query[80];
static const char *web_post; static u32 web_post_len;          /* form data for the next web_open (POST) */
static u8 web_buf[3 * 1024 * 1024]; static char web_text[256 * 1024];
static u32 web_log_ms;
static void web_log(int ok, const char *m) {
    web_log_ms = plat_ms();
    memcpy(web_status[0], web_status[1], 44); memcpy(web_status[1], web_status[2], 44); web_ok[0] = web_ok[1]; web_ok[1] = web_ok[2];
    int k = 0; while (m[k] && k < 43) { web_status[2][k] = m[k]; k++; } web_status[2][k] = 0; web_ok[2] = (u8)ok;
    ui_draw_now();
}
static void web_follow(int n);
static void web_load_pictures(void);
static int web_redirects, web_src_link; static const char *web_src; static u32 web_src_len; static char web_src_req[700], web_src_hdr[1200];
static int br_web_scroll;
static int br_mode;                                        /* Web's page area shows: 0 the web page, 1 bookmarks, 2 a list's choices, 3 setup, 4 tabs, 5 history, 6 where to begin */
static char br_buf[HTML_MAX_OPTS * 48 + 200];               /* the text of all of those but 0 */
static int web_touched, web_frag_at;                       /* something was typed on the page; where its #place scrolled to */
static struct { u32 t0, show, all; int sd; } web_time;     /* how long the last page took */
static void hist_note(void);
static int tb_live = -1;                                    /* the tab put aside whose scripts are still running */
static int web_page_w(void);
static void br_show_web(int keep_scroll);
static void br_show(const char *text, u32 len, void (*link)(int), const PagePic *(*gp)(int), int mode);
static void web_cookies_sync(int load);
static void px_load(void); static int px_is_on(void);
static int web_download(const char *url, const u8 *data, u32 len);
void pictures_hide(void);
void reader_release(const char *buf);
int video_open_url(const char *url);
int video_find(const u8 *p, u32 n, const char *page, char *out, int max, int *other);
static char web_video[256]; static int web_video_other;            /* the video found in the page (or another kind seen) */
static int is_video_url(const char *u) {                             /* .flv, .mp4, or an old YouTube-style get_video */
    int n = 0; while (u[n] && u[n] != '?' && u[n] != '#') n++;
    if (n > 4 && u[n - 4] == '.' && (((u[n - 3] | 32) == 'f' && (u[n - 2] | 32) == 'l' && (u[n - 1] | 32) == 'v') || ((u[n - 3] | 32) == 'm' && (u[n - 2] | 32) == 'p' && u[n - 1] == '4'))) return 1;
    for (int i = 0; u[i]; i++) if (!mem_cmp(u + i, "/get_video", 10) && (u[i + 10] == '?' || u[i + 10] == '.')) return 1;
    return 0;
}
static void copy_n(char *d, const char *s, int max) { int k = 0; while (s[k] && k < max - 1) { d[k] = s[k]; k++; } d[k] = 0; }
static void web_copy(char *d, const char *s) { int k = 0; while (s[k] && k < WURL - 1) { d[k] = s[k]; k++; } d[k] = 0; }
/* Clean up a typed address: trim spaces, drop spaces inside the host, accept any case of
 * "http://" / "https://" (and a single slash), so only real problems reach the parser. */
static void web_normalize(const char *in, char *out, int max) {
    while (*in == ' ' || *in == '\t') in++;
    int n = strlen_(in); while (n && (in[n - 1] == ' ' || in[n - 1] == '\t' || in[n - 1] == '\r' || in[n - 1] == '\n')) n--;
    char tmp[WURL]; int k = 0;
    for (int i = 0; i < n && k < WURL - 1; i++) tmp[k++] = in[i];
    tmp[k] = 0;
    int secure = 0, skip = 0;
    char low[9]; for (int i = 0; i < 8; i++) low[i] = (char)(tmp[i] >= 'A' && tmp[i] <= 'Z' ? tmp[i] + 32 : tmp[i]); low[8] = 0;
    if (!mem_cmp(low, "https://", 8)) { secure = 1; skip = 8; }
    else if (!mem_cmp(low, "https:/", 7)) { secure = 1; skip = 7; }
    else if (!mem_cmp(low, "http://", 7)) skip = 7;
    else if (!mem_cmp(low, "http:/", 6)) skip = 6;
    out[0] = 0; cat_(out, secure ? "https://" : "http://");
    int o = strlen_(out), in_host = 1;
    for (int i = skip; tmp[i] && o < max - 1; i++) {
        char ch = tmp[i];
        if (ch == '/' || ch == '?') in_host = 0;
        if (in_host && (ch == ' ' || ch < 32)) continue;          /* stray spaces in the host name */
        if (in_host && ch >= 'A' && ch <= 'Z') ch += 32;
        out[o++] = ch;
    }
    out[o] = 0;
}
#include "js.h"
/* JavaScript: the page's scripts run as it loads, each <script> replaced by what it
 * document.write()s (external scripts are fetched). Runs in place: the page moves to the end of
 * buf, and the new page is written from the start. Returns its length. */
static int ci_at(const u8 *p, u32 n, u32 i, const char *w) { for (u32 k = 0; w[k]; k++) { if (i + k >= n) return 0; u8 c = p[i + k]; if (c >= 'A' && c <= 'Z') c += 32; if (c != (u8)w[k]) return 0; } return 1; }
static int web_js_errors, web_js_count; static char web_js_err[44];
static void js_note_error(void) { if (!web_js_errors++) { web_js_err[0] = 0; cat_(web_js_err, js_error()); web_js_err[43] = 0; } }
static u32 web_scripts(u8 *buf, u32 len, u32 cap, const char *url) {
    js_page(url, "");
    web_js_errors = 0; web_js_count = 0;
    u32 i0 = 0; while (i0 + 7 <= len && !ci_at(buf, len, i0, "<script")) i0++;
    if (i0 + 7 > len || len >= cap / 2) return len;                   /* no scripts (or no room to work) */
    memmove(buf + cap - len, buf, len);
    const u8 *src = buf + cap - len; u32 o = 0, i = 0, last = 0; int ext = 0;
    while (i + 7 <= len) {
        if (!ci_at(src, len, i, "<script")) { i++; continue; }
        u32 te = i; while (te < len && src[te] != '>') te++;              /* the tag */
        if (te >= len) break;
        u32 ce = te + 1; while (ce + 8 <= len && !ci_at(src, len, ce, "</script")) ce++;
        if (ce + 8 > len) ce = len;
        u32 lim = cap - len + i;                                        /* writing may not reach unread page */
        for (u32 k = last; k < i && o < lim; k++) buf[o++] = src[k];
        char lang[24] = "", sref[WURL] = "";
        { u32 a = i + 7; char tagb[400]; u32 tl = te - a < 399 ? te - a : 399; memcpy(tagb, src + a, tl); tagb[tl] = 0;
          char low[400]; for (u32 k = 0; k <= tl; k++) low[k] = (char)(tagb[k] >= 'A' && tagb[k] <= 'Z' ? tagb[k] + 32 : tagb[k]);
          for (u32 k = 0; k < tl; k++) if (!mem_cmp(low + k, "vbscript", 8)) { lang[0] = 'v'; break; }
          for (u32 k = 0; k + 4 < tl; k++) if (!mem_cmp(low + k, "src=", 4) && (k == 0 || low[k - 1] == ' ' || low[k - 1] == '\t' || low[k - 1] == '\n')) {
              u32 q = k + 4; char qc = tagb[q] == '"' || tagb[q] == '\'' ? tagb[q++] : 0; int z = 0;
              while (q < tl && z < WURL - 1 && (qc ? tagb[q] != qc : tagb[q] != ' ' && tagb[q] != '>')) sref[z++] = tagb[q++];
              sref[z] = 0; break; } }
        if (lang[0] != 'v') {
            u32 lim2 = cap - len + ce;                                  /* the script's own text is read before writing past it */
            if (sref[0]) {
                char su[WURL]; u32 got = 0;
                if (ext < 8 && url_resolve(url, sref, su, sizeof su) == 1) {
                    char host[96], path[WURL]; u16 port; ext++;
                    if (url_split(su, host, sizeof host, &port, path, sizeof path) == 1 && web_get(host, port, path, (u8 *)web_text, sizeof web_text - 1, &got, 0, web_log) == 200 && got)
                        { web_js_count++; if (!js_run(web_text, got, (char *)buf, &o, lim2)) js_note_error(); }
                }
            } else { web_js_count++; if (!js_run((const char *)src + te + 1, ce - te - 1, (char *)buf, &o, lim2)) js_note_error(); }
        }
        i = ce; while (i < len && src[i] != '>') i++; if (i < len) i++;
        last = i;
    }
    for (u32 k = last; k < len && o < cap; k++) buf[o++] = src[k];
    js_run_timers((char *)buf, &o, cap - 1);
    return o;
}
/* a link's or button's script (javascript:...) */
static int web_open(const char *url_in, int add_history);
static void web_back(void);
static void web_show_html(u32 len);
static int web_js_typed;
static void web_js(const char *code) {
    static char out[32768]; u32 len = 0;
    int ok = js_run(code, (u32)strlen_(code), out, &len, sizeof out - 1);
    js_run_timers(out, &len, sizeof out - 1);
    if (!ok) { char m[48] = "Script: "; cat_(m, js_error()); m[43] = 0; web_log(0, m); sound_play(SND_ERROR); }
    else if (web_js_typed && !len && !js_nav()[0] && !js_alerts()[0]) {   /* typed: show the answer */
        char m[48] = "JavaScript: "; cat_(m, js_result()[0] ? js_result() : "(done)"); m[43] = 0; web_log(1, m); sound_play(SND_DING);
    }
    const char *al = js_alerts();
    if (al[0]) { char m[60]; int k = 0; for (; al[k] && al[k] != '\n' && k < 59; k++) m[k] = al[k]; m[k] = 0; ui_notify(m, 1, 6000); sound_play(SND_DING); }
    if (js_nav()[0]) { char nu[WURL], nav[WURL]; web_copy(nav, js_nav()); js_take(); if (url_resolve(web_cur, nav, nu, sizeof nu)) web_open(nu, 1); return; }
    if (js_nav_back()) { js_take(); web_back(); return; }
    js_take();
    if (len) { memcpy(web_buf, out, len); web_show_html(len); }       /* document.write after loading: a new page */
}
/* ---- the page cache: the last six pages as they arrived (each up to 1 MB), so Back is instant.
 * In the heap at 80 MB; a checksum notices if something else used that memory meanwhile. ---- */
#define WC_SLOTS 6
#define WC_MAX (1u << 20)
typedef struct { char url[WURL], final[WURL], ctype[64]; u32 len, sum, used; int sec; } WcEnt;
static WcEnt wc[WC_SLOTS]; static u32 wc_clock;
static u8 *wc_data(int i) { u32 hs; u8 *h = plat_heap(&hs); return h + HEAP_HIGH(hs) + (u32)i * WC_MAX; }
static u32 wc_sum(const u8 *d, u32 n) { u32 a = 1, b = 0; for (u32 i = 0; i < n; i++) { a = (a + d[i]) % 65521; b = (b + a) % 65521; } return b << 16 | a; }
static void wc_put(const char *url, const char *final, const u8 *d, u32 n, int sec) {
    if (n > WC_MAX || !n) return;
    int k = 0; for (int i = 0; i < WC_SLOTS; i++) { if (!mem_cmp(wc[i].url, url, strlen_(url) + 1)) { k = i; break; } if (wc[i].used < wc[k].used) k = i; }
    memcpy(wc_data(k), d, n); web_copy(wc[k].url, url); web_copy(wc[k].final, final);
    int q = 0; for (; http_ctype[q] && q < 63; q++) wc[k].ctype[q] = http_ctype[q]; wc[k].ctype[q] = 0;
    wc[k].len = n; wc[k].sum = wc_sum(d, n); wc[k].used = ++wc_clock; wc[k].sec = sec;
}
static int wc_get(const char *url, char *final, u32 *n, int *sec) {
    for (int i = 0; i < WC_SLOTS; i++) if (wc[i].len && !mem_cmp(wc[i].url, url, strlen_(url) + 1)) {
        if (wc_sum(wc_data(i), wc[i].len) != wc[i].sum) { wc[i].len = 0; return 0; }   /* overwritten meanwhile: fetch it */
        memcpy(web_buf, wc_data(i), wc[i].len); *n = wc[i].len; web_copy(final, wc[i].final); *sec = wc[i].sec;
        int q = 0; for (; wc[i].ctype[q]; q++) http_ctype[q] = wc[i].ctype[q]; http_ctype[q] = 0;
        wc[i].used = ++wc_clock; return 1;
    }
    return 0;
}
/* ---- modern pages: the page as a tree with its style sheets worked out (dom.c, css.c), written back as
 * simple HTML for html_to_text - or only its article (Reader view). Memory, in plat_heap (nothing
 * else is using it while a page is being opened): a copy of the page at 16 MB, the tree at 20, the rules at
 * 27, and the last style sheets, kept for the site's next page, at 29.5-31.75 MB. Drawings and pictures written into
 * the page are kept at 10 MB until they are drawn; the page as it came, while its sheets are fetched, at 35. ---- */
#define ART_AT (10u << 20)
#define ART_ROOM (1u << 20)
#define WAIT_AT (35u << 20)
#define WAIT_ROOM (2u << 20)
static u32 wait_len, wait_sum; static u8 *wait_mem(void) { u32 hs; return (u8 *)plat_heap(&hs) + WAIT_AT; }
#include "dom.h"
#include "webjs.h"
static int web_scripting = 1, web_live;                       /* modern pages' scripts: 0 never, 1 when a page needs them, 2 always; web_live: this page's scripts are listening */
static int web_styles = 1, web_reader, web_reader_on, web_modern;   /* reader: wanted / what is shown now */
static char web_base[WURL];                                    /* <base href>, or the page's own address */
#define SH_AT ((29u << 20) + (512u << 10))
#define SH_ROOM (2304u << 10)
#define SH_MAX 24
static struct { u32 h1, h2, off, len, sum; } sh[SH_MAX]; static int nsh; static u32 sh_used;
static int sh_find(const char *u) { u32 n = (u32)strlen_(u), a = dom_hash_cs(u, n), b = wc_sum((const u8 *)u, n); for (int i = 0; i < nsh; i++) if (sh[i].h1 == a && sh[i].h2 == b) return i; return -1; }
static u8 *sh_mem(void) { u32 hs; return (u8 *)plat_heap(&hs) + SH_AT; }
static struct { u32 t0; int got, tried; } sj;                   /* this page's sheets so far */
/* ---- pictures and style sheets kept on the SD card: /halcyon/CACHE, 256 files of up to 448 KB, a week each.
 * Each begins with whose it is (two sums of its address), the day it came, its length and sum. ---- */
#define SC_MAX (448u << 10)
static int web_keep = 1, sc_ready;                            /* Setup: keep them */
typedef struct { u32 magic, h1, h2, day, len, sum, pad[2]; } ScHead;
static u32 sc_day(void) { RtcTime r; plat_rtc(&r); if (!r.ok || r.year < 2020) return 0; int y = r.year, m = r.month; if (m < 3) y--, m += 12; return (u32)(365 * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + r.day); }
static u8 *sc_mem(void) { u32 hs; return (u8 *)plat_heap(&hs) + (11u << 20); }
static void sc_name(const char *u, char *name, ScHead *h) { u32 n = (u32)strlen_(u); h->magic = 0x31435748; h->h1 = dom_hash_cs(u, n); h->h2 = wc_sum((const u8 *)u, n); u32 k = (h->h1 ^ h->h1 >> 9 ^ h->h2) & 255; name[0] = 'C'; name[1] = "0123456789ABCDEF"[k >> 4]; name[2] = "0123456789ABCDEF"[k & 15]; copy_n(name + 3, ".DAT", 5); }
static u32 sc_get(const char *u, u8 *to, u32 max) {              /* its length, or 0 */
    if (!web_keep || !nl_sd()) return 0; ScHead w, *h = (ScHead *)(void *)sc_mem(); char p[40] = "/halcyon/CACHE/"; u32 got = 0; sc_name(u, p + 15, &w);
    if (!fat_read(p, h, SC_MAX + sizeof *h, &got) || got <= sizeof *h || h->magic != w.magic || h->h1 != w.h1 || h->h2 != w.h2 || h->len + sizeof *h != got || h->len > max) return 0;
    u32 now = sc_day(); if (!now || now < h->day || now - h->day > 7 || wc_sum((u8 *)(h + 1), h->len) != h->sum) return 0;
    memcpy(to, h + 1, h->len); web_time.sd++; return h->len;
}
static void sc_put(const char *u, const u8 *d, u32 n) {          /* right after it arrived (what the site and the request said is looked at) */
    if (!web_keep || !n || n > SC_MAX || !nl_sd() || !sc_day()) return; 
    if (!http_keepable) return;      /* only for this person, or not to be kept */
    RtcTime r; plat_rtc(&r); u16 fd = (u16)((r.year - 1980) << 9 | r.month << 5 | r.day), ft = (u16)(r.hour << 11 | r.min << 5 | r.sec / 2);
    if (!sc_ready) { FatEnt e; if (nl_cfg_dir()[1] == 0) return; if (!fat_stat("/halcyon/CACHE", &e) && !fat_mkdir("/halcyon", "CACHE", fd, ft)) return; sc_ready = 1; }
    ScHead *h = (ScHead *)(void *)sc_mem(); char name[12]; memset(h, 0, sizeof *h); sc_name(u, name, h); h->day = sc_day(); h->len = n; h->sum = wc_sum(d, n); memcpy(h + 1, d, n); fat_save("/halcyon/CACHE", name, h, n + sizeof *h, fd, ft);
}
#define SQ_MAX 8
static char sq[SQ_MAX][WURL]; static u32 sh_bad[8]; static int sq_n, sq_at, sh_later;  /* sheets still to be fetched, once the page is showing; later: only look, and note them */
static void sh_fetch(const char *base, const char *href, int depth) {
    char u[WURL]; if (!url_resolve(base, href, u, sizeof u)) return;
    if (sh_find(u) >= 0) return; u32 hn = (u32)strlen_(u);
    { static const char *const only_fonts[] = { "https://fonts.googleapis.com/", "https://fonts.bunny.net/", "https://use.typekit.net/", "https://rsms.me/inter" }; for (int i = 0; i < 4; i++) if (!mem_cmp(u, only_fonts[i], strlen_(only_fonts[i]))) return; }      /* letters Halcyon can't use: not worth a connection */
    if (sj.tried >= 8 || plat_ms() - sj.t0 > 15000) return;
    if (nsh >= SH_MAX || SH_ROOM - sh_used < (64u << 10)) return;
    { u32 kn = sc_get(u, sh_mem() + sh_used, SH_ROOM - sh_used - 16); if (kn) { sh[nsh].h1 = dom_hash_cs(u, hn); sh[nsh].h2 = wc_sum((const u8 *)u, hn); sh[nsh].off = sh_used; sh[nsh].len = kn; sh[nsh].sum = wc_sum(sh_mem() + sh_used, kn); nsh++; sh_used += (kn + 16) & ~15u; return; }
    }
    if (sh_later && depth == 0) { if (sq_n < SQ_MAX) web_copy(sq[sq_n++], u); return; }
    u32 me = dom_hash_cs(u, hn); for (int i = 0; i < 8; i++) if (sh_bad[i] == me) return;      /* it didn't come a moment ago */
    sh_bad[sj.tried & 7] = me; char m[44] = "Styles: sheet ", t[8]; itoa_(++sj.tried, t); cat_(m, t); cat_(m, "..."); web_log(1, m);
    static char host[96], path[WURL], r[WURL]; web_copy(r, u); u32 len = 0; int st = 0; u16 port; u8 *to = sh_mem() + sh_used; u32 room = SH_ROOM - sh_used - 1;
    for (int hop = 0; hop < 3; hop++) {
        int sec = url_split(r, host, sizeof host, &port, path, sizeof path); if (!sec) return;
        st = web_get(host, port, path, to, room, &len, sec == 2 ? 1 : 0, 0);
        if (st >= 300 && st < 400 && http_location[0]) { static char nu[WURL]; if (!url_resolve(r, http_location, nu, sizeof nu)) return; web_copy(r, nu); continue; }
        break;
    }
    if (st != 200 || !len || !mem_cmp(http_ctype, "text/html", 9)) return;
    if (len > room - 8) return;                                /* it didn't all fit */
    u32 n = (u32)strlen_(u); sh[nsh].h1 = dom_hash_cs(u, n); sh[nsh].h2 = wc_sum((const u8 *)u, n); sh[nsh].off = sh_used; sh[nsh].len = len; sh[nsh].sum = wc_sum(to, len); nsh++; sh_used += (len + 16) & ~15u; sj.got++; for (int i = 0; i < 8; i++) if (sh_bad[i] == me) sh_bad[i] = 0; sc_put(u, to, len);
    if (depth < 2) for (u32 k = 0; k + 12 < len && k < 6000; k++) {   /* the sheets it asks for itself */
        if (to[k] != '@' || !ci_at(to, len, k, "@import")) continue;
        char iu[WURL]; int z = 0; u32 q = k + 7; while (q < len && to[q] != '"' && to[q] != '\'' && to[q] != '(' && to[q] != ';') q++;
        if (q < len && to[q] == '(') { q++; while (q < len && (to[q] == ' ' || to[q] == '"' || to[q] == '\'')) q++; } else q++;
        while (q < len && to[q] != '"' && to[q] != '\'' && to[q] != ')' && to[q] != ';' && z < WURL - 1) iu[z++] = (char)to[q++]; iu[z] = 0; k = q;
        if (z) sh_fetch(u, iu, depth + 1);
    }
}
static void sh_add(const char *base, const char *href, int depth) {
    char u[WURL]; if (!url_resolve(base, href, u, sizeof u)) return; int i = sh_find(u); if (i < 0) return;
    if (depth < 2) { const u8 *d = sh_mem() + sh[i].off; for (u32 k = 0; k + 12 < sh[i].len && k < 6000; k++) if (d[k] == '@' && ci_at(d, sh[i].len, k, "@import")) {
        char iu[WURL]; int z = 0; u32 q = k + 7; while (q < sh[i].len && d[q] != '"' && d[q] != '\'' && d[q] != '(' && d[q] != ';') q++;
        if (q < sh[i].len && d[q] == '(') { q++; while (q < sh[i].len && (d[q] == ' ' || d[q] == '"' || d[q] == '\'')) q++; } else q++;
        while (q < sh[i].len && d[q] != '"' && d[q] != '\'' && d[q] != ')' && d[q] != ';' && z < WURL - 1) iu[z++] = (char)d[q++]; iu[z] = 0; k = q; if (z) sh_add(u, iu, depth + 1); } }
    { static char b[WURL]; web_copy(b, u); css_base = b; css_add((const char *)sh_mem() + sh[i].off, sh[i].len); css_base = 0; }
}
static int ci_find(const u8 *p, u32 n, const char *w) { for (u32 i = 0; i < n; i++) if ((p[i] | 32) == ((u8)w[0] | 32) && ci_at(p, n, i, w)) return 1; return 0; }
static int web_is_modern(const u8 *p, u32 n) { u32 k = n < 60000 ? n : 60000; return ci_find(p, k < 400 ? k : 400, "<!doctype html>") || ci_find(p, k, "name=\"viewport\"") || ci_find(p, k, "name=viewport") || ci_find(p, k, "name='viewport'"); }
/* is this element a style sheet for the screen? */
static int is_sheet(const Node *e, char *href, int max) {
    char t[80]; if (e->type != DN_ELEM || e->tag != T_link || !dom_attr(e, "rel", t, sizeof t)) return 0;
    if (!ci_find((const u8 *)t, (u32)strlen_(t), "stylesheet") || ci_find((const u8 *)t, (u32)strlen_(t), "alternate")) return 0;
    if (dom_attr(e, "media", t, sizeof t) && (!mem_cmp(t, "print", 5) || ci_find((const u8 *)t, (u32)strlen_(t), "color-scheme: dark") || ci_find((const u8 *)t, (u32)strlen_(t), "color-scheme:dark"))) return 0;
    u32 a, b; if (dom_attr_at(e, "disabled", &a, &b)) return 0;
    return dom_attr(e, "href", href, max) && href[0];
}
/* later: style sheets that aren't here yet are fetched afterwards (web_pic_step), and the page is drawn again */
static u32 web_simplify(u32 len, const char *url, const char *host, int later) {
    u32 hs; u8 *h = plat_heap(&hs), *src = h + (16u << 20); web_copy(web_base, url); web_reader_on = 0; html_modern = 0;
    if (!h || (!web_modern && !web_reader) || (!web_styles && !web_reader) || len > (3u << 20)) return len;
    static char href[WURL], nb[WURL];
    memset(&sj, 0, sizeof sj); sj.t0 = plat_ms(); sq_n = sq_at = 0; wait_len = 0; sh_later = later && len <= WAIT_ROOM && !web_reader && hs >= (64u << 20);
    if (sh_later) { memcpy(wait_mem(), web_buf, len); wait_len = len; wait_sum = wc_sum(web_buf, len); }
    { int bad = later && (nsh > SH_MAX - 12 || sh_used > SH_ROOM / 3); for (int i = 0; i < nsh && !bad; i++) bad = wc_sum(sh_mem() + sh[i].off, sh[i].len) != sh[i].sum; if (bad) { nsh = 0; sh_used = 0; } }   /* a picture was unpacked over them, or little room is left: start afresh */
    if (!dom_parse(web_buf, len, h + (20u << 20), 7u << 20)) return len;
    for (int i = 0; i < dom_count; i++) if (dom_n[i].tag == T_base && dom_n[i].type == DN_ELEM) { if (dom_attr(&dom_n[i], "href", href, sizeof href) && href[0] && url_resolve(url, href, nb, sizeof nb)) web_copy(web_base, nb); break; }
    if (web_styles) for (int i = 0; i < dom_count; i++) if (is_sheet(&dom_n[i], href, sizeof href)) sh_fetch(web_base, href, 0);
    if (!sq_n) wait_len = 0; sh_later = 0;
    memcpy(src, web_buf, len);                                /* (fetching used that memory) */
    if (!dom_parse(src, len, h + (20u << 20), 7u << 20)) return len;
    css_begin(h + (27u << 20), (2u << 20) + (512u << 10), (web_page_w() + 24) * 8 / 5);
    if (web_styles) for (int i = 0; i < dom_count; i++) {
        const Node *e = &dom_n[i]; if (e->type != DN_ELEM) continue;
        if (is_sheet(e, href, sizeof href)) sh_add(web_base, href, 0);
        else if (e->tag == T_style && e->first >= 0) css_add((const char *)src + dom_n[e->first].a, dom_n[e->first].b - dom_n[e->first].a);
    }
    css_compute(); dom_art_begin(h + ART_AT, ART_ROOM);
    u32 n = 0;
    if (web_reader) { n = reader_emit((char *)web_buf, sizeof web_buf - 1, host); web_reader_on = n != 0; }
    if (!n) {
        if (web_modern && web_styles) n = dom_emit((char *)web_buf, sizeof web_buf - 1); else { memcpy(web_buf, src, len); return len; }
        if (!web_reader && dom_n[0].tlen < 200) {              /* next to nothing in it: maybe the text is in the page's data */
            static u8 keep[4096]; if (n < sizeof keep) { memcpy(keep, web_buf, n); u32 r = reader_emit((char *)web_buf, sizeof web_buf - 1, host); if (r) { n = r; web_reader_on = 1; } else memcpy(web_buf, keep, n); }
        }
    }
    html_modern = 1; return n;
}
/* Fetch url (http:// or bare host; https:// goes through FrogFind's reader), following redirects. */
static char web_frag[80];                                      /* the place in the page an address names (after #) */
static char web_next[WURL]; static int web_next_hist;            /* a page that sends us on: opened when this one is finished with */
static void web_cut_frag(char *u) { for (int i = 0; u[i]; i++) if (u[i] == '#') { copy_n(web_frag, u + i + 1, sizeof web_frag); u[i] = 0; return; } }
/* how much there is to read in a page without its scripts (letters outside tags, up to 4000) */
static u32 web_letters(const u8 *p, u32 n) {
    static const char *const skip[] = { "<script", "<style", "<noscript", "<template", "<svg", "<title" }, *const ends[] = { "</script", "</style", "</noscript", "</template", "</svg", "</title" };
    u32 c = 0; for (u32 i = 0; i < n && c < 4000;) {
        if (p[i] != '<') { if (p[i] > ' ') c++; i++; continue; }
        if (i + 3 < n && p[i + 1] == '!' && p[i + 2] == '-') { i += 4; while (i + 2 < n && !(p[i] == '-' && p[i + 1] == '-' && p[i + 2] == '>')) i++; i += 3; continue; }
        int k = 0; for (; k < 6; k++) if (ci_at(p, n, i, skip[k])) break;
        if (k < 6) { i += 5; while (i < n && !(p[i] == '<' && ci_at(p, n, i, ends[k]))) i++; if (i >= n) break; }
        while (i < n && p[i] != '>') i++; i++;
    }
    return c;
}
static void web_alert(const char *al) { if (!al[0]) return; char m[60]; int k = 0; for (; al[k] && al[k] != '\n' && k < 59; k++) m[k] = al[k]; m[k] = 0; ui_notify(m, 1, 6000); sound_play(SND_DING); }
static int same_site(const char *a, const char *b) { char h1[96], h2[96]; static char pt[WURL]; u16 p1, p2; int s1 = url_split(a, h1, sizeof h1, &p1, pt, sizeof pt), s2 = url_split(b, h2, sizeof h2, &p2, pt, sizeof pt); return s1 && s1 == s2 && p1 == p2 && !mem_cmp(h1, h2, strlen_(h1) + 1); }
/* Google's results page only opens for the big browsers (a program in it checks). The same search at DuckDuckGo, whose plain page is made for
 * browsers like this one; 1: u was changed. Other links to Google's search (pictures, maps...) stay as they are. */
#define DDG_URL "https://html.duckduckgo.com/html/?q="
#define SP_URL "https://www.startpage.com/do/dsearch?cat=web&pl=opensearch&query="
static int web_engine;                                       /* Setup: who does the searches. 0 DuckDuckGo, 1 Startpage */
static const char *search_url(void) { return web_engine == 1 ? SP_URL : DDG_URL; }
static int google_search(char *u) {
    const char *h = u; if (!mem_cmp(h, "https://", 8)) h += 8; else if (!mem_cmp(h, "http://", 7)) h += 7; else return 0;
    if (!mem_cmp(h, "www.", 4)) h += 4; if (mem_cmp(h, "google.", 7)) return 0; while (*h && *h != '/' && *h != '?') h++; if (mem_cmp(h, "/search?", 8)) return 0;
    for (const char *p = h + 7; *p && *p != '#'; p++) if ((*p == '?' || *p == '&') && p[1] == 'q' && p[2] == '=' && p[3] && p[3] != '&') {
        static char n[WURL]; n[0] = 0; cat_(n, search_url()); int k = strlen_(n); for (p += 3; *p && *p != '&' && *p != '#' && k < WURL - 1; p++) n[k++] = *p; n[k] = 0; web_copy(u, n); return 1; }
    return 0;
}
static int is_book_url(const char *u) {                      /* a link to a .cbz or .epub */
    if (mem_cmp(u, "http", 4)) return 0; const char *h = u + 4; while (*h && *h != '/') h++; while (*h == '/') h++; while (*h && *h != '/') h++; if (!*h) return 0; int n = 0; while (h[n] && h[n] != '?' && h[n] != '#') n++; const char *e = h + n;
    return (n > 4 && e[-4] == '.' && (e[-3] | 32) == 'c' && (e[-2] | 32) == 'b' && (e[-1] | 32) == 'z') || (n > 5 && e[-5] == '.' && (e[-4] | 32) == 'e' && (e[-3] | 32) == 'p' && (e[-2] | 32) == 'u' && (e[-1] | 32) == 'b');
}
/* DuckDuckGo's results, laid out for this screen (its own look needs three times the room): what was found, and its Next button.
 * p: the page, changed in place; its new length (the same page when it isn't a list of results) */
static const char *in_page(const char *p, const char *e, const char *what) { int n = strlen_(what); for (; p + n <= e; p++) if (*p == *what && !mem_cmp(p, what, n)) return p; return 0; }
static u32 results_page(u8 *b, u32 n, u32 max) {
    u32 hs, k = 0; char *o = (char *)plat_heap(&hs) + (16u << 20); const char *p = (const char *)b, *e = p + n, *q, *z; int found = 0; u32 room = max < (2u << 20) ? max : 2u << 20;
    #define PUT(s_) do { const char *t_ = s_; while (*t_ && k < room) o[k++] = *t_++; } while (0)
    #define PUTN(a_, b_) do { for (const char *t_ = a_; t_ < (b_) && k < room; t_++) o[k++] = *t_; } while (0)
    PUT("<!doctype html><html><head><meta name=\"viewport\" content=\"width=device-width\"><style>a{color:#1a0dab;text-decoration:none}p{margin:10px 0 0}small{font-size:13px}</style>"); if ((q = in_page(p, e, "<title>")) && (z = in_page(q, e, "</title>"))) PUTN(q, z + 8); PUT("</head><body><form action=\"/html/\" method=\"get\">");
    if ((q = in_page(p, e, "<input name=\"q\"")) && (z = in_page(q, e, "value=\"")) && (q = in_page(z + 7, e, "\""))) { PUT("<input type=\"text\" name=\"q\" size=\"24\" placeholder=\"Search\" "); PUTN(z, q + 1); PUT(">"); } else return n;
    PUT(" <input type=\"submit\" value=\"Search\"></form><small>Results from DuckDuckGo</small>");
    for (q = p; (q = in_page(q, e, "class=\"result__a\" href=\"")) != 0;) {
        const char *next = in_page(q + 24, e, "class=\"result__a\""), *u = q + 24, *ue = in_page(u, e, "\""), *t = ue ? in_page(ue, e, ">") : 0, *te = t ? in_page(t, e, "</a>") : 0; if (!te) break; if (!next) next = e;
        const char *back = q; while (back > p && q - back < 700 && mem_cmp(back, "<div class=\"result ", 19)) back--; int ad = in_page(back, q, "result--ad") != 0;
        PUT("<p>"); if (ad) PUT("<small>Ad</small> "); PUT("<a href=\""); PUTN(u, ue); PUT("\"><b>"); PUTN(t + 1, te); PUT("</b></a>"); found++;
        if ((u = in_page(te, next, "class=\"result__url\"")) && (t = in_page(u, next, ">")) && (te = in_page(t, next, "</a>"))) { t++; while (t < te && (u8)*t <= 32) t++; while (te > t && (u8)te[-1] <= 32) te--; PUT("<br><small><font color=\"#207020\">"); PUTN(t, te); PUT("</font></small>"); }
        if ((u = in_page(ue, next, "class=\"result__snippet\"")) && (t = in_page(u, next, ">")) && (te = in_page(t, next, "</a>"))) { PUT("<br>"); PUTN(t + 1, te); }
        PUT("</p>"); q = ue;
    }
    if (!found) return n;                                       /* nothing found, or a question from the site: as it is */
    if ((q = in_page(p, e, "id=\"zero_click_abstract\">")) && (z = in_page(q, e, "</div>"))) { PUT("<p>"); int img = 0; for (q += 25; q < z && k < room; q++) { if (!mem_cmp(q, "<img", 4)) img = 1; if (!img) o[k++] = *q; else if (*q == '>') img = 0; } PUT("</p>"); }
    for (q = p; (q = in_page(q, e, "class=\"nav-link\"")) != 0; q = z) { if (!(z = in_page(q, e, "</form>"))) break; if ((q = in_page(q, z, "<form"))) PUTN(q, z + 7); }
    PUT("</body></html>"); if (k >= room) return n; memcpy(b, o, k); return k;
    #undef PUT
    #undef PUTN
}
/* pages laid out again for this screen (sites.c) */
static int reddit_simple;                                    /* Setup: Reddit in its own look (0) or as a simple list (1) */
static char reddit_plain[WURL];                              /* this page of Reddit's came out blank: the simple list for it */
static int reddit_as_list(const char *u) { return !mem_cmp(u, "https://www.reddit.com/", 23) && (reddit_simple || !mem_cmp(u, reddit_plain, strlen_(u) + 1)); }
static int reddit_blank(void) {                              /* only its top bar is there */
    if (html_nlinks >= 8 || mem_cmp(web_cur, "https://www.reddit.com/", 23) || web_reader || reddit_as_list(web_cur)) return 0;
    if (!mem_cmp(web_cur + 23, "login", 5) || !mem_cmp(web_cur + 23, "account", 7) || !mem_cmp(web_cur + 23, "register", 8)) return 0;
    web_copy(reddit_plain, web_cur); return 1;
}
static u32 site_pages(const char *u, u8 *b, u32 n, u32 max) {
    u32 hs, k = 0; char *o = (char *)plat_heap(&hs) + (16u << 20); if (max > (3u << 20)) max = 3u << 20;
    if (reddit_as_list(u)) k = site_reddit(u, (const char *)b, n, o, max);
    else if (!mem_cmp(u, "https://www.startpage.com/", 26) || !mem_cmp(u, "https://eu.startpage.com/", 25)) {
        static char w[300]; int j = 0; const char *q = u; while (*q && mem_cmp(q, "query=", 6)) q++;      /* what was asked, for the box */
        if (*q) for (q += 6; *q && *q != '&' && *q != '#' && j < 290; q++) { int c = (u8)*q; if (c == '+') c = ' '; else if (c == '%' && q[1] && q[2]) { int v = 0; for (int z = 1; z < 3; z++) { int h = q[z] | 32; v = v * 16 + (h >= 'a' ? h - 'a' + 10 : h - '0'); } c = v & 255; q += 2; }
            if (c == '"' || c == '<' || c == '&') { const char *s = c == '"' ? "&quot;" : c == '<' ? "&lt;" : "&amp;"; while (*s) w[j++] = *s++; } else if (c >= 32) w[j++] = (char)c; }
        w[j] = 0; k = site_startpage((const char *)b, n, w, o, max); }
    if (k) memcpy(b, o, k); return k ? k : n;
}
/* Startpage may first set the browser a puzzle, to keep robots out, that needs a bigger browser. Halcyon says so, and offers the same search at DuckDuckGo. */
static u32 sp_puzzle(const char *u, u8 *b, u32 n, u32 max) {
    if (mem_cmp(u, "https://www.startpage.com/", 26) || !in_page((const char *)b, (const char *)b + n, "anubis_challenge")) return n;
    static char o[WURL + 700]; o[0] = 0; const char *q = u; while (*q && mem_cmp(q, "query=", 6)) q++;
    cat_(o, "<html><head><title>Startpage</title></head><body><h3>Startpage wants a bigger browser</h3><p>It checks that you aren't a robot with a puzzle that Halcyon can't run, so it shows no results here.</p>");
    if (*q) { cat_(o, "<p><a href=\"" DDG_URL); int k = strlen_(o); for (q += 6; *q && *q != '&' && *q != '#' && *q != '"' && *q != '<' && k < (int)sizeof o - 200; q++) o[k++] = *q; o[k] = 0; cat_(o, "\"><b>Search with DuckDuckGo instead</b></a></p>"); }
    cat_(o, "<p>To always use DuckDuckGo: Setup > Searches.</p></body></html>"); u32 m = (u32)strlen_(o); if (m > max) return n; memcpy(b, o, m); return m;
}
int books_download(const char *url);
static int web_open1(const char *url_in, int add_history);
static int web_open(const char *url_in, int add_history) {
    static char u[WURL]; web_next[0] = 0; int r = web_open1(url_in, add_history);
    while (web_next[0]) { web_copy(u, web_next); web_next[0] = 0; int h = web_next_hist; web_redirects++; r = web_open1(u, h); }
    web_redirects = 0; return r;
}
static int web_go_on(const char *u, int hist, const char *why) { web_log(1, why); web_copy(web_next, u); web_next_hist = hist; return 1; }
static int web_open1(const char *url_in, int add_history) {
    { const char *p = url_in; while (*p == ' ') p++;              /* javascript: typed in the address bar runs here */
      char low[12]; int k = 0; for (; k < 11 && p[k]; k++) low[k] = (char)(p[k] >= 'A' && p[k] <= 'Z' ? p[k] + 32 : p[k]); low[k] = 0;
      if (!mem_cmp(low, "javascript:", 11)) {
          if (!js_ready()) js_page(web_cur[0] ? web_cur : "about:blank", "");
          web_js_typed = 1; web_js(p + 11); web_js_typed = 0;
          if (web_cur[0]) web_copy(web_url, web_cur);
          return 1;
      } }
    if (!mem_cmp(url_in, "halcyon:video", 13)) {                   /* the page's Flash player */
        if (web_video[0]) return video_open_url(web_video);
        web_log(0, web_video_other == 1 ? "RealPlayer videos can't play: choose the Flash player" : web_video_other == 2 ? "Windows Media videos can't play: choose the Flash player" :
                   "No Flash video address found in this page"); sound_play(SND_ERROR); return 0;
    }
    static char url[WURL]; web_normalize(url_in, url, sizeof url);
    if (!net_cfg.up) { web_log(0, "Not online: join Wi-Fi in Network Neighborhood first"); sound_play(SND_ERROR); return 0; }
    static char u[WURL], host[96], path[WURL]; u16 port;
    if (!mem_cmp(url, "https://", 8)) web_copy(u, url);                 /* direct TLS */
    else if (mem_cmp(url, "http://", 7)) { u[0] = 0; cat_(u, "http://"); int k = 7; for (int i = 0; url[i] && k < WURL - 1; i++) u[k++] = url[i]; u[k] = 0; }
    else web_copy(u, url);
    web_frag[0] = 0; web_cut_frag(u); web_cut_frag(url);
    web_cookies_sync(0); px_load();
    { int g = google_search(u); if (g) { web_copy(url, u); web_copy(web_url, u); web_log(1, web_engine == 1 ? "Searching with Startpage..." : "Searching with DuckDuckGo..."); } }
    if (!web_post && site_reddit_url(u)) { web_copy(url, u); web_copy(web_url, u); }
    if (is_book_url(u) && !web_post) { web_log(1, "A book: see the Books window"); return books_download(u); }
    if (is_video_url(u)) { web_log(1, "Video: playing in the Video window"); return video_open_url(u); }
    web_busy = 1; ui_draw_now(); web_time.t0 = plat_ms(); web_time.show = web_time.all = 0; web_time.sd = 0;
    int st = 0, hop_sec = 0; u32 len = 0, fell_back = 0, from_cache = 0;
    if (!add_history && !web_post && wc_get(u, u, &len, &hop_sec)) { st = 200; from_cache = 1; url_split(u, host, sizeof host, &port, path, sizeof path); web_log(1, "From memory (no download)"); goto fetched; }
    for (int hop = 0; hop < 7; hop++) {
        int sec = url_split(u, host, sizeof host, &port, path, sizeof path);
        if (!sec) {
            char m[44] = "Bad address: \""; int k = strlen_(m);           /* show exactly what arrived */
            for (int i = 0; u[i] && k < 36; i++) { char ch = u[i]; m[k++] = (ch >= 32 && ch < 127) ? ch : '#'; }
            m[k++] = '"'; m[k] = 0; web_log(0, m);
            char t[8]; m[0] = 0; cat_(m, "  (length "); itoa_(strlen_(u), t); cat_(m, t); cat_(m, ")"); web_log(0, m);
            break;
        }
        if (sec == 2 && web_go && web_pending_host[0] && !mem_cmp(host, web_pending_host, strlen_(host) + 1)) web_copy(web_allowed_host, host);
        int allow = sec == 2 && web_allowed_host[0] && !mem_cmp(host, web_allowed_host, strlen_(host) + 1);
        if (web_post && hop == 0) {                                     /* a form sent with POST: only the first request */
            st = http_request("POST", host, port, path, (const u8 *)web_post, web_post_len, 0, web_buf, sizeof web_buf - 1, &len, sec == 2 ? (allow ? 2 : 1) : 0, web_log);
        } else st = web_get(host, port, path, web_buf, sizeof web_buf - 1, &len, sec == 2 ? (allow ? 2 : 1) : 0, web_log);
        hop_sec = sec == 2 ? (tls_trusted() ? 1 : 2) : 0;
        if (st == -2) {                                                  /* certificate not trusted: stop here */
            web_copy(web_pending_host, host); web_copy(web_url, u);
            web_log(0, "Press Go again to open anyway (unsafe)");
            st = 0; break;
        }
        if (st == -1 && !fell_back) {                                    /* this server's TLS isn't supported: */
            char nu[WURL] = "http://frogfind.com/read.php?a="; int k = strlen_(nu);   /* use FrogFind's reader instead */
            for (int i = 0; u[i] && k < WURL - 1; i++) nu[k++] = u[i]; nu[k] = 0;
            web_log(0, "Secure connection failed; trying FrogFind");
            web_copy(u, nu); fell_back = 1; continue;
        }
        if (st < 0) st = 0;
        if (st >= 300 && st < 400 && http_location[0] && hop < 5) {
            char nu[WURL]; int via = url_resolve(u, http_location, nu, sizeof nu); web_cut_frag(nu);
            web_log(1, via == 3 ? "Redirect (HTTPS)..." : "Redirect...");
            web_copy(u, nu); continue;
        }
        break;
    }
fetched:
    web_busy = 0; web_post = 0;
    if (!st) { sound_play(SND_ERROR); return 0; }
    if (st == 200 && image_sniff(web_buf, len)) {                     /* a picture: show it, keep the page */
        const char *nm = u; for (const char *q = u; *q; q++) if (*q == '/' && q[1]) nm = q + 1;
        int ok = pictures_show(nm, web_buf, len);
        web_log(ok, ok ? "Picture on the top screen" : image_error());
        if (!ok) sound_play(SND_ERROR);
        return ok;
    }
    web_cookies_sync(0);
    if (st == 200 && ((len >= 3 && !mem_cmp(web_buf, "FLV", 3)) || !mem_cmp(http_ctype, "video/x-flv", 11) || !mem_cmp(http_ctype, "video/mp4", 9) || !mem_cmp(http_ctype, "video/flv", 9))) {
        web_log(1, "Video: playing in the Video window"); return video_open_url(u);   /* streams it again, playing as it comes */
    }
    if (st == 200 && http_ctype[0]) {                                 /* not a page or a picture: a download */
        char ct[64]; int q = 0; for (; http_ctype[q] && q < 63; q++) ct[q] = (char)(http_ctype[q] >= 'A' && http_ctype[q] <= 'Z' ? http_ctype[q] + 32 : http_ctype[q]); ct[q] = 0;
        int page = !mem_cmp(ct, "text/", 5) || !mem_cmp(ct, "application/xhtml", 17) || !mem_cmp(ct, "application/xml", 15) || !mem_cmp(ct, "application/json", 16);
        if (!page) { int ok = web_download(u, web_buf, len); sound_play(ok ? SND_DING : SND_ERROR); return ok; }
    }
    { static char k2[WURL]; web_copy(k2, url);
      if (st == 200 && !from_cache) { char kk[WURL]; if (!mem_cmp(k2, "https://", 8) || !mem_cmp(k2, "http://", 7)) web_copy(kk, k2); else { kk[0] = 0; cat_(kk, "http://"); cat_(kk, k2); }
          wc_put(kk, u, web_buf, len, hop_sec); wc_put(u, u, web_buf, len, hop_sec); } }
    char m[44] = "HTTP "; char t[8]; itoa_(st, t); cat_(m, t); cat_(m, st == 200 ? " OK" : "");
    reader_release(web_text);
    static char src_copy[6000]; static u32 src_len;                     /* the start of the raw page, for View source */
    src_len = len < sizeof src_copy ? len : sizeof src_copy; memcpy(src_copy, web_buf, src_len);
    web_touched = 0; web_frag_at = -1; memset(sh_bad, 0, sizeof sh_bad);
    { static const char wait[] = "Loading..."; page_load(wait, sizeof wait - 1, 0, web_page_w()); }   /* the old layout must not meet the new text */
    web_video[0] = 0; web_video_other = 0;
    if (st == 200 && video_find(web_buf, len, u, web_video, sizeof web_video, &web_video_other)) web_log(1, "This page has a video: tap Video");
    if (st == 202 && len) st = 200;                                   /* "accepted": a page like any other (DuckDuckGo asking whether a person is there, say) */
    if (st == 200 && !mem_cmp(u, "https://html.duckduckgo.com/html", 32)) { len = results_page(web_buf, len, sizeof web_buf - 1); web_buf[len] = 0; }
    if (st == 200 && web_redirects < 4 && reddit_as_list(u) && site_reddit_empty(u, (const char *)web_buf, len)) return web_go_on("https://www.reddit.com/r/popular/", add_history, "Opening Reddit's popular posts...");
    if (st == 200) { len = site_pages(u, web_buf, len, sizeof web_buf - 1); web_buf[len] = 0; }
    { u32 was = len; len = sp_puzzle(u, web_buf, len, sizeof web_buf - 1); if (len != was) { web_buf[len] = 0; st = 200; web_log(0, "Startpage wants a bigger browser"); } }
    web_modern = st == 200 && web_is_modern(web_buf, len); html_modern = 0; web_copy(web_base, u);
    static char cert[44], ctype[64]; { const char *n = tls_cert_note(); int k = 0; while (n[k] && k < 43) { cert[k] = n[k]; k++; } cert[k] = 0; copy_n(ctype, http_ctype, 64); copy_n(web_src_req, http_last_request, sizeof web_src_req); copy_n(web_src_hdr, http_last_headers, sizeof web_src_hdr); }   /* fetching the styles and scripts changes these */
    web_live = 0; tb_live = -1; webjs_close(); int ran = 0; web_js_count = 0;
    if (web_modern && web_scripting && webjs_ok() && ci_find(web_buf, len, "<script")) {   /* a modern page's scripts (webjs.c) */
        u32 had = web_letters(web_buf, len);
        if (web_scripting == 2 || had < 1200) {
            u32 hs; u8 *keep = (u8 *)plat_heap(&hs) + (32u << 20); u32 klen = len; memcpy(keep, web_buf, len);
            web_busy = 1; web_log(1, "Running the page's scripts (B stops)...");
            static WebJsState js; int up = webjs_open((const char *)web_buf, len, u, web_log); web_busy = 0;
            if (up) {
                webjs_state(&js); web_alert(js.alerts); web_cookies_sync(0);
                if (js.nav[0] && !js.post_body && web_redirects < 4 && strlen_(js.nav) < WURL - 1 && (!mem_cmp(js.nav, "http://", 7) || !mem_cmp(js.nav, "https://", 8))) { webjs_close(); return web_go_on(js.nav, add_history, "Page script redirects..."); }
                u32 n = webjs_html((char *)web_buf, sizeof web_buf - 1);
                if (n && !(had > 400 && web_letters(web_buf, n) < had / 2)) { len = n; web_live = ran = 1; web_js_count = js.scripts; if (js.url[0] && strlen_(js.url) < WURL - 1 && same_site(js.url, u)) { web_copy(u, js.url); static char fr[80]; copy_n(fr, web_frag, sizeof fr); web_cut_frag(u); if (!web_frag[0]) copy_n(web_frag, fr, sizeof web_frag); } }
                else { memcpy(web_buf, keep, klen); len = klen; webjs_close(); }   /* they made it worse, or it didn't fit: the page as it came */
            } else { memcpy(web_buf, keep, klen); web_log(0, "The page's scripts couldn't start"); }
        }
    }
    if (st == 200 && !ran && !(web_modern && len > 60000)) {            /* JavaScript of old pages (big modern pages' scripts are beyond it) */
        len = web_scripts(web_buf, len, sizeof web_buf - 1, u);
        const char *al = js_alerts();
        if (al[0]) { char am[60]; int k = 0; for (; al[k] && al[k] != '\n' && k < 59; k++) am[k] = al[k]; am[k] = 0; ui_notify(am, 1, 6000); }
        if (js_nav()[0] && web_redirects < 4 && (!web_modern || len < 4000)) {                         /* the page's script moves on: follow it */
            char nu[WURL], nav[WURL]; web_copy(nav, js_nav()); js_take();
            if (url_resolve(u, nav, nu, sizeof nu)) return web_go_on(nu, add_history, "Page script redirects...");
        }
        js_take();
        if (web_js_errors && !web_modern) { char em[48] = "Script error: "; cat_(em, web_js_err); em[43] = 0; web_log(0, em); }
    }
    if (st == 200) len = web_simplify(len, u, host, 1); else sq_n = 0;
    copy_n(http_ctype, ctype, 64);
    html_styled = 1;
    u32 tl = html_to_text(web_buf, len, web_text, sizeof web_text);
    html_styled = 0;
    /* an old-style instant redirect (<meta refresh>), or a frameset with no text of its own: follow it */
    int has_text = 0; for (u32 q = 0; q < tl && !has_text; q++) if ((u8)web_text[q] > ' ') has_text = 1;
    if (has_text && web_modern && !web_letters(web_buf, len)) {   /* only empty boxes? */
        static const char *const see[] = { "<img", "<input", "<button", "<select", "<textarea", "<video", "<audio", "<iframe" };
        has_text = 0; for (unsigned q = 0; q < sizeof see / sizeof *see; q++) if (ci_find(web_buf, len, see[q])) has_text = 1;
    }
    if (st == 200 && web_redirects < 4 && html_refresh[0] && (html_refresh_delay <= 5 || !has_text)) {
        char nu[WURL]; if (url_resolve(u, html_refresh, nu, sizeof nu)) return web_go_on(nu, add_history, "Page redirects (meta refresh)...");
    }
    if (st == 200 && web_redirects < 4 && html_frameset && html_main_frame) {   /* frames: open the main one */
        char nu[WURL]; char base[WURL]; web_copy(base, u);
        if (url_resolve(base, html_links[html_main_frame - 1], nu, sizeof nu)) {
            return web_go_on(nu, 1, "Frames: opening the main frame");
        }
    }
    if (!has_text && st == 200) {                                     /* nothing to show: say what arrived */
        char t2[12]; tl = 0; web_text[0] = 0;
        cat_(web_text, "\x01" "Nothing to show\x02\n\nThis page came back with no readable text. ");
        itoa_((int)len, t2); cat_(web_text, t2); cat_(web_text, " bytes arrived");
        if (http_ctype[0]) { cat_(web_text, " (type: "); cat_(web_text, http_ctype); cat_(web_text, ")"); }
        cat_(web_text, http_proxy_used >= 0 ? ", through the proxy.\n\n" : ".\n\n");
        if (web_modern) cat_(web_text, ran ? "Its scripts ran, but put nothing on the page.\n\n" : !web_scripting ? "It is probably built by scripts, which are off (see Setup).\n\n" : !webjs_ok() ? "It is probably built by scripts, which need a New 3DS.\n\n" : "It is probably built by scripts that Halcyon can't run.\n\n");
        cat_(web_text, "\x05View source\x06"); { char nb[8]; itoa_(html_nlinks + 1, nb); cat_(web_text, nb); } cat_(web_text, "\x06 (the raw page)\n");
        web_src_link = html_nlinks + 1; web_src = src_copy; web_src_len = src_len;
        tl = (u32)strlen_(web_text);
    } else web_src_link = 0;
    if (html_nlinks) { cat_(m, ", "); itoa_(html_nlinks, t); cat_(m, t); cat_(m, " links"); }
    if (web_reader) { m[0] = 0; cat_(m, web_reader_on ? "Reader view" : "No article here: showing the page"); }
    else if (web_reader_on) { m[0] = 0; cat_(m, "Only the article could be read"); }
    else if (web_js_count && (!web_modern || ran)) { cat_(m, ", "); itoa_(web_js_count, t); cat_(m, t); cat_(m, web_js_count == 1 ? " script" : " scripts"); }
    if (sq_n && st == 200 && strlen_(m) < 30) cat_(m, ", loading...");      /* its styles are still to come */
    web_log(st == 200, m);
    if (hop_sec) {                                   /* keep who vouched for the site in view, above the result */
        const char *n = cert; int k = 0;
        while (n[k] && k < 43) { web_status[0][k] = n[k]; k++; } web_status[0][k] = 0; web_ok[0] = (u8)(hop_sec == 1);
        ui_draw_now();
    }
    if (add_history && web_cur[0]) { if (web_nhist == 8) { for (int k = 1; k < 8; k++) memcpy(web_hist[k - 1], web_hist[k], WURL); web_nhist--; } web_copy(web_hist[web_nhist++], web_cur); }
    web_copy(web_cur, u); web_copy(web_url, u); web_sec = hop_sec;
    { int q = 0; const char *tt = html_title[0] ? html_title : host; for (; tt[q] && q < 59; q++) web_cur_title[q] = tt[q]; web_cur_title[q] = 0; }
    if (!tl) { web_text[0] = '('; web_text[1] = 'e'; web_text[2] = 'm'; web_text[3] = 'p'; web_text[4] = 't'; web_text[5] = 'y'; web_text[6] = ')'; web_text[7] = 0; tl = 7; }
    pictures_hide(); pg_n = 0;
    br_show_web(0);
    sound_play(st == 200 ? SND_DING : SND_ERROR);
    web_time.show = plat_ms() - web_time.t0; if (st == 200) hist_note();
    if (st == 200 && !sq_n && web_redirects < 4 && reddit_blank()) return web_go_on(reddit_plain, 0, "It came out blank: a simple list");
    web_load_pictures();
    if (web_frag[0]) { s32 at = html_anchor(web_frag); if (at >= 0 && page_goto((u32)at)) web_frag_at = page_scroll_pos(); }
    if (st == 200 && html_onload && !web_modern) web_js(html_js + html_onload - 1);   /* <body onload="..."> */
    return 1;
}
/* what a script wrote after the page loaded: shown as the page */
static void web_show_html(u32 len) {
    html_modern = 0; web_reader_on = 0; web_copy(web_base, web_cur); sq_n = 0; web_touched = 0;
    reader_release(web_text);
    { static const char wait[] = "Loading..."; page_load(wait, sizeof wait - 1, 0, web_page_w()); }
    html_styled = 1; u32 tl = html_to_text(web_buf, len, web_text, sizeof web_text); html_styled = 0;
    if (!tl) { web_text[0] = 0; cat_(web_text, "(empty)"); }
    pictures_hide(); pg_n = 0;
    br_show_web(0);
    web_load_pictures();
}
/* Fetch the page's pictures in the background: one picture per step of the main loop, so the
 * page can be scrolled (or left) while they arrive. Each one appears in place when it is ready. */
#define PJ_NET 60                                            /* pictures fetched for one page, at most */
static int pg_down;
static struct { int on, tried, shown, total, nbad; char page[WURL], host[96], bad[96]; u8 seen[(HTML_MAX_LINKS + 7) / 8]; } pj;
static void web_redraw(u32 n);
static void web_pic_done(void) {
    pj.on = 0; ui_idle = 0; web_time.all = plat_ms() - web_time.t0;
    char m[44] = ""; char t[8]; itoa_(pj.shown, t); cat_(m, t); cat_(m, pj.shown == 1 ? " picture shown" : " pictures shown");
    if (pj.shown < pj.tried) { cat_(m, ", "); itoa_(pj.tried - pj.shown, t); cat_(m, t); cat_(m, " not"); }
    if (pj.total > 0) web_log(pj.shown > 0, m); ui_dirty();
}
static u32 web_key(const char *u) { u32 n = (u32)strlen_(u); return dom_hash_cs(u, n) ^ wc_sum((const u8 *)u, n) * 31u; }
static int art_no(const char *l) { if (mem_cmp(l, "halcyon:pic-", 12)) return 0; int n = 0; for (l += 12; *l >= '0' && *l <= '9' && n < 9999; l++) n = n * 10 + *l - '0'; return n; }
/* the picture of link i+1 is in web_buf: decoded at the size the page asks for (if any), over the colour behind it */
static int web_pic_take(int i, u32 len) {
    if (!image_sniff(web_buf, len)) return 0;
    const HtmlPicInfo *pi = &html_pic[i]; int back = html_link_pic[i] == 3, mw = web_page_w() < PG_PIC_W ? web_page_w() : PG_PIC_W, mh = PG_PIC_H;
    if (html_modern && mh > 180) mh = 180;
    if (html_link_pic[i] == 1 && pi->w && !(html_modern && pi->w > mw)) mw = pi->w < PG_PIC_W ? pi->w : PG_PIC_W;   /* a stated width is kept (the page scrolls sideways) */
    if (html_link_pic[i] == 1 && pi->h && pi->h < mh && !html_modern) mh = pi->h;
    if (html_link_pic[i] == 1 && pi->h && html_modern && pi->w && pi->w <= mw && pi->h < mh) mh = pi->h + 1;
    int a = art_no(html_links[i]); svg_want_w = back ? mw : pi->w; svg_want_h = back ? 0 : pi->h; svg_color = a ? dom_art[a - 1].color : 0; image_set_background(page_colour(pi->bg));
    int ok = pg_add(i + 1, web_buf, len, mw, mh); svg_want_w = svg_want_h = 0; svg_color = 0; if (!ok) return 0;
    RdPic *p = &pg_pic[pg_n - 1]; pg_key[pg_n - 1] = web_key(html_links[i]) ^ (pi->bg * 7u + pi->w); p->rad = pi->rad; p->bg = (u16)((pi->bg >> 19 & 31) << 11 | (pi->bg >> 10 & 63) << 5 | (pi->bg >> 3 & 31));
    if (back) { int k = pi->dark / 8; if (k < 10) k = 10; u16 *q = (u16 *)p->px; for (int z = 0; z < p->w * p->h; z++) q[z] = gfx_mix(q[z], p->bg, k); }      /* the words on it stay readable */
    return 1;
}
/* the page, drawn again where it was: its styles have come, or its scripts changed it */
static void web_restyle(void) {
    u32 n = wait_len; if (!n || wc_sum(wait_mem(), n) != wait_sum) { wait_len = 0; return; }
    memcpy(web_buf, wait_mem(), n); int h0 = page_height(), at = page_scroll_pos(), frag = at == web_frag_at;
    web_redraw(n); int h1 = page_height(); if (h0 > 0 && at > 0) page_set_scroll((int)((long long)at * h1 / h0));
    if (frag && web_frag[0]) { s32 a = html_anchor(web_frag); if (a >= 0) page_goto((u32)a); }
}
static void web_pic_step(void) {
    if (!pj.on) { ui_idle = 0; return; }
    { extern int video_busy_net(void); if (video_busy_net()) return; }   /* the video's download has the line: pictures wait */
    if (mem_cmp(pj.page, web_cur, strlen_(web_cur) + 1)) { pj.on = 0; ui_idle = 0; return; }   /* left the page */
    if (sq_n) {                                                /* its styles first */
        if (sq_at < sq_n) { static char u[WURL]; web_copy(u, sq[sq_at++]); sj.t0 = plat_ms(); web_busy = 1; sh_fetch(u, u, 0); web_busy = 0; ui_dirty(); return; }
        if (br_mode || page_selected() || pg_down) { ui_idle_quiet = 1; return; }      /* not under someone's finger */
        sq_n = 0; if (!web_touched && sj.got) web_restyle(); wait_len = 0; if (reddit_blank()) { static char ru[WURL]; web_copy(ru, reddit_plain); web_log(1, "It came out blank: a simple list"); web_open(ru, 0); return; } { char m[44] = "Ready, ", t[8]; itoa_(html_nlinks, t); cat_(m, t); cat_(m, " links"); web_log(1, m); } web_load_pictures(); return;
    }
    #define SEEN(i_) (pj.seen[(i_) >> 3] >> ((i_) & 7) & 1)
    int took = 0;                                              /* the ones written into the page: many at a time */
    for (int i = 0; i < html_nlinks && took < 12; i++) if (html_link_pic[i] && !SEEN(i)) {
        int a = art_no(html_links[i]); if (!a && mem_cmp(html_links[i], "halcyon:", 8)) continue;
        pj.seen[i >> 3] |= (u8)(1 << (i & 7)); if (pg_get(i + 1)) continue;
        u32 len = a ? dom_art_open(a, web_buf, sizeof web_buf - 1) : 0; if (len) { web_pic_take(i, len); took++; }
    }
    if (took) { if (br_mode == 0) page_relayout(); ui_dirty(); return; }
    int at = -1; static char u[WURL], host[96], path[WURL]; u16 port;
    for (int i = 0, first = 1; i < html_nlinks; i++) if (html_link_pic[i] && !SEEN(i) && !pg_get(i + 1)) {      /* the next one; one from the site we are connected to goes first */
        if (!url_resolve(web_base[0] ? web_base : pj.page, html_links[i], u, sizeof u) || !url_split(u, host, sizeof host, &port, path, sizeof path)) { pj.seen[i >> 3] |= (u8)(1 << (i & 7)); continue; }
        if (pj.nbad >= 2 && !mem_cmp(host, pj.bad, strlen_(host) + 1)) { pj.seen[i >> 3] |= (u8)(1 << (i & 7)); continue; }      /* twice no answer there */
        int same = !mem_cmp(host, pj.host, strlen_(host) + 1); if (same || first) at = i; first = 0; if (same || !pj.host[0]) break; if (i > at + 40) break;
    }
    if (at < 0 || pj.tried >= PJ_NET || pg_n >= PIC_SLOTS) { web_pic_done(); return; }
    int i = at; pj.seen[i >> 3] |= (u8)(1 << (i & 7)); pj.tried++;
    int via = url_resolve(web_base[0] ? web_base : pj.page, html_links[i], u, sizeof u); static char key[WURL]; web_copy(key, u);
    u32 len = via ? sc_get(u, web_buf, sizeof web_buf - 1) : 0; int st = len ? 200 : 0;
    if (!st) {
        char m[44] = "Pictures: "; char t[8]; itoa_(pj.tried, t); cat_(m, t); cat_(m, " of "); itoa_(pj.total < PJ_NET ? pj.total : PJ_NET, t); cat_(m, t); web_log(1, m);
        web_busy = 1;
        for (int hop = 0; via && hop < 3; hop++) {
            int sec = url_split(u, host, sizeof host, &port, path, sizeof path); if (!sec) break;
            st = web_get(host, port, path, web_buf, sizeof web_buf - 1, &len, sec == 2 ? 1 : 0, 0); copy_n(pj.host, host, sizeof pj.host);
            if (st <= 0) { if (mem_cmp(host, pj.bad, strlen_(host) + 1)) pj.nbad = 0; copy_n(pj.bad, host, sizeof pj.bad); pj.nbad++; }
            if (st >= 300 && st < 400 && http_location[0]) { static char nu[WURL]; if (!url_resolve(u, http_location, nu, sizeof nu)) break; web_copy(u, nu); continue; }
            break;
        }
        web_busy = 0; if (st == 200 && image_sniff(web_buf, len)) sc_put(key, web_buf, len);
    }
    if (st == 200 && web_pic_take(i, len)) { pj.shown++; if (br_mode == 0) page_relayout(); }
    ui_dirty();
}
static void web_load_pictures(void) {
    memset(&pj, 0, sizeof pj); int art = 0;
    for (int i = 0; i < html_nlinks; i++) if (html_link_pic[i]) { if (!mem_cmp(html_links[i], "halcyon:", 8)) art++; else if (!pg_get(i + 1)) pj.total++; }
    if (pj.total <= 0 && !art && !sq_n) { web_time.all = web_time.show; return; }
    web_copy(pj.page, web_cur); pj.on = 1; ui_idle = web_pic_step;
}
/* ---- a page whose scripts are listening: taps and typing go to them, and the page is drawn again if they changed it ---- */
static void web_live_draw(void) {
    u32 n = webjs_html((char *)web_buf, sizeof web_buf - 1); if (!n) { web_live = 0; web_log(0, "The page's scripts stopped"); return; }
    sq_n = 0; web_redraw(n);
}
static void web_redraw(u32 n) {                              /* the page's HTML is in web_buf */
    char host[96]; static char path[WURL]; u16 port; url_split(web_cur, host, sizeof host, &port, path, sizeof path);
    if (br_mode == 0) br_web_scroll = page_scroll_pos();
    reader_release(web_text); { static const char wait[] = "Loading..."; page_load(wait, sizeof wait - 1, 0, web_page_w()); }
    web_modern = 1; n = web_simplify(n, web_cur, host, 0); html_styled = 1; u32 tl = html_to_text(web_buf, n, web_text, sizeof web_text); html_styled = 0; web_src_link = 0; web_touched = 0;
    if (!tl) { web_text[0] = 0; cat_(web_text, "(empty)"); }
    if (html_title[0]) copy_n(web_cur_title, html_title, sizeof web_cur_title);
    int kept = 0; for (int i = 0; i < pg_n; i++) { u32 k = pg_key[i]; int was = pg_link[i]; pg_link[i] = was > 0 ? -1 : 0; if (was > 0) for (int j = 0; j < html_nlinks; j++) if (html_link_pic[j] && !art_no(html_links[j]) && !pg_get(j + 1) && (web_key(html_links[j]) ^ (html_pic[j].bg * 7u + html_pic[j].w)) == k) { pg_link[i] = j + 1; kept++; break; } }
    if (kept * 2 < pg_n || pg_used() > IMAGE_HEAP_TAIL / 4) pg_n = 0;                             /* mostly new pictures: start again */
    pictures_hide(); br_show_web(1); web_load_pictures(); ui_dirty();
}
static void web_live_after(int redraw) {
    static WebJsState js; webjs_state(&js); web_busy = 0; web_alert(js.alerts); web_cookies_sync(0);
    if (js.nav[0] && strlen_(js.nav) < WURL - 1 && (!mem_cmp(js.nav, "http://", 7) || !mem_cmp(js.nav, "https://", 8))) { static char nu[WURL]; web_copy(nu, js.nav); if (js.post_body) { web_post = js.post_body; web_post_len = js.post_len; } web_open(nu, 1); return; }
    if (js.back) { web_back(); return; }
    static char now[WURL]; now[0] = 0; if (js.url[0] && strlen_(js.url) < WURL - 1 && same_site(js.url, web_cur)) web_copy(now, js.url);
    web_frag[0] = 0; if (now[0]) web_cut_frag(now);
    int moved = now[0] && mem_cmp(now, web_cur, strlen_(now) + 1);
    if (moved) { if (web_nhist == 8) { for (int k = 1; k < 8; k++) memcpy(web_hist[k - 1], web_hist[k], WURL); web_nhist--; } web_copy(web_hist[web_nhist++], web_cur); web_copy(web_cur, now); web_copy(web_url, now); }
    web_log(!js.stopped, js.stopped ? "The page's script was stopped" : "Done");
    if (js.changed || moved || redraw) web_live_draw();
    if (moved) page_set_scroll(0);
    static char last[80]; if (web_frag[0] && (moved || mem_cmp(last, web_frag, strlen_(web_frag) + 1))) { s32 at = html_anchor(web_frag); if (at >= 0) page_goto((u32)at); } copy_n(last, web_frag, sizeof last);
    ui_dirty();
}
static void web_live_tap(int n) { if (!web_live || !webjs_live() || web_busy) { web_log(0, "This page's scripts aren't running"); return; } web_busy = 1; web_log(1, "Asking the page..."); webjs_tap(n); web_live_after(0); }
static void web_live_type(int n, const char *v) { if (!web_live || !webjs_live() || web_busy) return; web_busy = 1; web_log(1, "Telling the page..."); webjs_type(n, v); web_live_after(0); }
/* ---- forms ---- */
static int web_field;                                       /* field being typed into */
static void web_submit(int f);
/* OK after typing does what Enter does on a computer when the form has one box and no button that is shown: it sends the form */
static int enter_sends(int f) {
    const HtmlField *d = &html_fields[f]; if (d->type != FLD_TEXT || !d->value[0] || !d->name[0] || d->form >= html_nforms) return 0; int boxes = 0;
    for (int i = 0; i < html_nfields; i++) if (html_fields[i].form == d->form) { int y = html_fields[i].type; if (y == FLD_SUBMIT || y == FLD_TEXTAREA) return 0; boxes += y == FLD_TEXT || y == FLD_PASSWORD; }
    return boxes == 1;
}
static int reddit_search(int f) {                            /* Reddit's own box works by scripts: its results page, straight away */
    const HtmlField *d = &html_fields[f]; if (mem_cmp(web_cur, "https://www.reddit.com/", 23) || d->type != FLD_TEXT || !d->value[0] || !(ci_find((const u8 *)d->label, (u32)strlen_(d->label), "search") || !mem_cmp(d->name, "q", 2))) return 0;
    static char u[WURL], q[640]; u[0] = 0; cat_(u, "https://www.reddit.com/search/?q="); url_encode(d->value, q, sizeof q); cat_(u, q); web_log(1, "Searching Reddit..."); web_open(u, 1); return 1;
}
static void web_field_done(int ok) {
    html_field_show(web_text, web_field); web_touched = 1; ui_dirty();
    if (ok && reddit_search(web_field)) return;
    if (ok && html_fields[web_field].hj) { static char v[200]; copy_n(v, html_fields[web_field].value, sizeof v); web_live_type(html_fields[web_field].hj, v); }
    else if (ok && enter_sends(web_field)) web_submit(web_field);
}
/* a list (drop-down): its choices as a page of links; picking one returns to the page */
#define choose_page br_buf
static void choose_tap(int n) {
    HtmlField *d = &html_fields[web_field];
    if (n >= 1 && n <= d->nopt) {
        web_touched = 1; d->cur = (u16)(n - 1); const HtmlOpt *op = &html_opts[d->opt0 + d->cur];
        int k = 0; for (; op->value[k]; k++) d->value[k] = op->value[k]; d->value[k] = 0;
        html_field_show(web_text, web_field);
    }
    br_show_web(1);
    if (n >= 1 && n <= d->nopt && d->hj) { static char v[200]; copy_n(v, d->value, sizeof v); web_live_type(d->hj, v); return; }
    if (n >= 1 && n <= d->nopt && d->onchange && d->onchange - 1 < HTML_JS_MAX) {   /* <select onchange="..."> */
        static const char *vals[64]; int k = d->nopt < 64 ? d->nopt : 64;
        for (int i = 0; i < k; i++) vals[i] = html_opts[d->opt0 + i].value;
        js_set_select(vals, k, d->cur);
        web_js(html_js + d->onchange - 1);
    }
}
static void web_choose(int fi) {
    HtmlField *d = &html_fields[fi]; web_field = fi;
    choose_page[0] = 0; char t[8];
    cat_(choose_page, "\x01" "Choose\x02\n"); cat_(choose_page, d->label[0] ? d->label : d->name); cat_(choose_page, "\n\n");
    for (int i = 0; i < d->nopt && strlen_(choose_page) < (int)sizeof choose_page - 60; i++) {
        cat_(choose_page, i == d->cur ? "* " : "  "); cat_(choose_page, "\x05"); cat_(choose_page, html_opts[d->opt0 + i].text[0] ? html_opts[d->opt0 + i].text : "(empty)");
        cat_(choose_page, "\x06"); itoa_(i + 1, t); cat_(choose_page, t); cat_(choose_page, "\x06\n");
    }
    cat_(choose_page, "\nBack keeps the current choice.");
    br_show(choose_page, (u32)strlen_(choose_page), choose_tap, 0, 2);
}
static void form_add(char *q, int max, const char *name, const char *val) {   /* "&name=value", URL-encoded */
    static char e[620];
    if (!name[0]) return;
    if (q[0] && strlen_(q) + 1 < max) cat_(q, "&");
    url_encode(name, e, sizeof e); if (strlen_(q) + strlen_(e) + 2 >= max) return; cat_(q, e); cat_(q, "=");
    url_encode(val, e, sizeof e); if (strlen_(q) + strlen_(e) + 1 >= max) return; cat_(q, e);
}
static void web_submit(int f) {
    const HtmlField *b = &html_fields[f]; const HtmlForm *F = &html_forms[b->form];
    static char q[2048]; q[0] = 0;
    for (int i = 0; i < html_nfields; i++) {
        const HtmlField *d = &html_fields[i];
        if (d->form != b->form) continue;
        if (d->type == FLD_SUBMIT && i != f) continue;          /* only the button that was pressed */
        if ((d->type == FLD_CHECK || d->type == FLD_RADIO) && !d->checked) continue;
        form_add(q, sizeof q, d->name, d->value);
    }
    static char url[WURL]; char base[WURL];
    web_copy(base, F->action[0] && web_base[0] ? web_base : web_cur);
    if (!url_resolve(base, F->action[0] ? F->action : base, url, sizeof url)) { web_log(0, "Can't send this form"); return; }
    if (F->post) {
        static char body[2048];
        int k = 0; while (q[k] && k < (int)sizeof body - 1) { body[k] = q[k]; k++; } body[k] = 0;
        web_post = body; web_post_len = (u32)k;
        web_log(1, "Sending form...");
    } else {
        int k = 0; while (url[k] && url[k] != '?' && url[k] != '#') k++; url[k] = 0;   /* GET: the fields become the query */
        if (strlen_(url) + strlen_(q) + 2 < (int)sizeof url) { cat_(url, "?"); cat_(url, q); }
        else { web_log(0, "Form too long to send"); return; }
        web_log(1, "Searching...");
    }
    web_open(url, 1);
}
static void web_follow(int n) {
    if (web_src_link && n == web_src_link) {                      /* View source: the raw bytes as plain text */
        static char view[8400]; view[0] = 0;
        cat_(view, "-- Request sent --\n"); cat_(view, web_src_req); cat_(view, "\n-- Reply headers --\n"); cat_(view, web_src_hdr);
        cat_(view, "\n\n-- Page --\n");
        u32 k = (u32)strlen_(view);
        for (u32 i = 0; i < web_src_len && k + 2 < sizeof view; i++) { u8 c = (u8)web_src[i]; view[k++] = c == '\n' || c == '\t' || c >= 32 ? (char)c : c == '\r' ? ' ' : '.'; }
        view[k] = 0;
        if (!web_src_len) { cat_(view, "(empty: 0 bytes)"); k = (u32)strlen_(view); }
        reader_open_text("Page source", view, k); return;
    }
    if (web_busy || n < 1 || n > html_nlinks) return;
    int fi = html_link_field[n - 1] - 1;
    if (fi >= 0 && fi < html_nfields) {
        if (html_fields[fi].type == FLD_CHECK || html_fields[fi].type == FLD_RADIO) web_touched = 1;
        HtmlField *d = &html_fields[fi];
        if (d->type == FLD_SUBMIT) { web_submit(fi); return; }
        if (d->hj && (d->type == FLD_CHECK || d->type == FLD_RADIO)) { web_live_tap(d->hj); return; }
        if (d->type == FLD_CHECK) { d->checked = !d->checked; html_field_show(web_text, fi); ui_dirty(); return; }
        if (d->type == FLD_RADIO) {
            for (int i = 0; i < html_nfields; i++) if (html_fields[i].type == FLD_RADIO && html_fields[i].form == d->form && !mem_cmp(html_fields[i].name, d->name, 48)) { html_fields[i].checked = 0; html_field_show(web_text, i); }
            d->checked = 1; html_field_show(web_text, fi); ui_dirty(); return;
        }
        if (d->type == FLD_SELECT) { if (d->nopt) web_choose(fi); return; }
        /* a text box: type into it */
        web_field = fi;
        ui_keyboard(d->label[0] ? d->label : "Type here", d->value, 199, d->type == FLD_PASSWORD, web_field_done);
        return;
    }
    if (!mem_cmp(html_links[n - 1], "halcyon:js-", 11)) { int k = 0; for (const char *c = html_links[n - 1] + 11; *c >= '0' && *c <= '9' && k < 100000; c++) k = k * 10 + *c - '0'; web_live_tap(k); return; }
    if (!mem_cmp(html_links[n - 1], "halcyon:", 8)) { web_open(html_links[n - 1], 0); return; }
    if (!mem_cmp(html_links[n - 1], "javascript:", 11)) {
        const char *c = html_links[n - 1] + 11;
        if (c[0] == '@') { int off = 0; for (c++; *c >= '0' && *c <= '9'; c++) off = off * 10 + (*c - '0'); if (off < HTML_JS_MAX) web_js(html_js + off); }
        else web_js(c);
        return;
    }
    if (html_links[n - 1][0] == '#') { s32 at = html_anchor(html_links[n - 1] + 1); if (at >= 0 && page_goto((u32)at)) ui_dirty(); else web_log(0, "That place isn't on this page"); return; }
    char u[WURL]; int via = url_resolve(web_base[0] ? web_base : web_cur, html_links[n - 1], u, sizeof u);
    { int k = strlen_(web_cur); if (u[k] == '#' && !mem_cmp(u, web_cur, k)) { s32 at = html_anchor(u + k + 1); if (at >= 0 && page_goto((u32)at)) ui_dirty(); return; } }
    { const char *dd = "https://duckduckgo.com/l/?uddg="; int k = strlen_(dd);                    /* its results go through a page of its own: straight there instead */
      if (!mem_cmp(u, dd, k)) { static char d[WURL]; int o = 0; for (const char *q = u + k; *q && *q != '&' && o < WURL - 1; q++) { if (*q == '%' && q[1] && q[2]) { int a = q[1] <= '9' ? q[1] - '0' : (q[1] | 32) - 'a' + 10, b = q[2] <= '9' ? q[2] - '0' : (q[2] | 32) - 'a' + 10; d[o++] = (char)((a & 15) << 4 | (b & 15)); q += 2; } else d[o++] = *q; } d[o] = 0;
          int bad = 0; for (int i = 0; i < o; i++) if ((u8)d[i] <= 32) bad = 1; if (!bad && (!mem_cmp(d, "https://", 8) || !mem_cmp(d, "http://", 7))) web_copy(u, d); } }
    { const char *rd = "http://frogfind.com/read.php?a="; int k = strlen_(rd);                 /* a search result: straight to the page, not FrogFind's copy */
      if (web_styles && !mem_cmp(u, rd, k)) { char d[WURL]; int o = 0; for (const char *q = u + k; *q && *q != '&' && o < WURL - 1; q++) { if (*q == '%' && q[1] && q[2]) { int a, b; a = (q[1] >= '0' && q[1] <= '9') ? q[1] - '0' : (q[1] | 32) - 'a' + 10; b = (q[2] >= '0' && q[2] <= '9') ? q[2] - '0' : (q[2] | 32) - 'a' + 10; d[o++] = (char)((a & 15) << 4 | (b & 15)); q += 2; } else d[o++] = *q; } d[o] = 0;
          if (!mem_cmp(d, "https://", 8)) { web_copy(u, d); via = 3; } } }
    if (!via) { web_log(0, "Can't follow that link"); return; }
    char m[44] = "Link "; char t[6]; itoa_(n, t); cat_(m, t); cat_(m, via == 3 ? " (HTTPS)" : ""); web_log(1, m);
    web_open(u, 1);
}
static void web_url_done(int ok) { if (ok) web_open(web_url, 1); }
static void web_search_done(int ok) {
    if (!ok || !web_query[0]) return;
    px_load(); char q[640], u[WURL] = ""; cat_(u, px_is_on() && !web_engine ? "http://frogfind.com/?q=" : search_url()); url_encode(web_query, q, sizeof q); cat_(u, q);
    web_open(u, 1);
}
void web_test_open(const char *u, int back);   /* for the simulator's tests */
static void web_back(void) {
    if (!web_nhist) { web_log(0, "No earlier page"); return; }
    char u[WURL]; web_copy(u, web_hist[--web_nhist]); int n = web_nhist;
    if (!web_open(u, 0) && web_nhist == n) web_nhist++;            /* it didn't come: Back can try it again */
}
void web_open_url(const char *url) { ui_open(APP_WEB, -3); web_copy(web_url, url); ui_draw_now(); web_open(url, 1); }   /* News: open an article */
void web_test_open(const char *u, int back) { ui_open(APP_WEB, -1); if (back) web_back(); else web_open(u, 1); }
/* ---- bookmarks: /halcyon/BOOKMARK.TXT, one "address<TAB>title" per line ---- */
#define BM_MAX 40
static char bm_url[BM_MAX][200], bm_title[BM_MAX][60]; static int bm_n = -1;
#define bm_page br_buf
#define CFG_TEXT_MAX 27000
static char *cfg_mem(void) { u32 hs; return (char *)plat_heap(&hs) + (11u << 20) + (512u << 10); }      /* a settings file being read or written */
#define cfg_text cfg_mem()
static void bm_defaults(void) {
    static const char *const d[][2] = { {"https://html.duckduckgo.com/html/", "DuckDuckGo (search)"}, {"https://www.startpage.com/", "Startpage (search)"}, {"http://frogfind.com/", "FrogFind (search)"}, {"https://en.m.wikipedia.org/", "Wikipedia"},
        {"https://lite.cnn.com/", "CNN Lite (news)"}, {"https://text.npr.org/", "NPR text (news)"}, {"http://68k.news/", "68k.news (headlines)"} };
    bm_n = 0;
    for (unsigned i = 0; i < sizeof d / sizeof *d; i++) { web_copy(bm_url[bm_n], d[i][0]); int k = 0; for (; d[i][1][k]; k++) bm_title[bm_n][k] = d[i][1][k]; bm_title[bm_n][k] = 0; bm_n++; }
}
static int bm_nosd;
static void bm_load(void) {
    if (bm_n >= 0 && !(bm_nosd && fat_mounted())) return;
    char *t = cfg_text; u32 got = 0;
    if (!nl_sd()) { bm_defaults(); bm_nosd = 1; return; }
    bm_nosd = 0; if (!cfg_read("BOOKMARK.TXT", t, BM_MAX * 270 - 1, &got)) { bm_defaults(); return; }
    t[got] = 0; bm_n = 0;
    for (char *l = t; *l && bm_n < BM_MAX;) {
        char *e = l; while (*e && *e != '\n') e++;
        char *tab = l; while (tab < e && *tab != '\t') tab++;
        if (l[0] != '#' && tab > l) {
            int k = 0; for (char *p = l; p < tab && k < 199; p++) bm_url[bm_n][k++] = *p; bm_url[bm_n][k] = 0;
            k = 0; for (char *p = tab + 1; p < e && *p != '\r' && k < 59; p++) bm_title[bm_n][k++] = *p; bm_title[bm_n][k] = 0;
            if (!k) web_copy(bm_title[bm_n], "(untitled)");
            bm_n++;
        }
        l = *e ? e + 1 : e;
    }
}
static int bm_save(void) {
    char *t = cfg_text; t[0] = 0;
    cat_(t, "# Halcyon bookmarks: address, a tab, then the title.\n");
    for (int i = 0; i < bm_n; i++) { cat_(t, bm_url[i]); cat_(t, "\t"); cat_(t, bm_title[i]); cat_(t, "\n"); }
    if (!nl_sd()) return 0;
    RtcTime r; plat_rtc(&r);
    u16 fd = r.ok && r.year >= 1980 ? (u16)((r.year - 1980) << 9 | r.month << 5 | r.day) : 0, ft = r.ok ? (u16)(r.hour << 11 | r.min << 5 | r.sec / 2) : 0;
    return fat_save(nl_cfg_dir(), "BOOKMARK.TXT", t, (u32)strlen_(t), fd, ft);
}
static void bm_show(void); static void (*br_link)(int n); static const char *home_url(void);
static void br_top(int which); static int br_top_tap(int n);
static const char *bm_save_msg(int ok) { static char m[44]; m[0] = 0; if (!ok) { cat_(m, "Not saved: "); cat_(m, fat_write_error()[0] ? fat_write_error() : "no SD card"); } else if (0) { cat_(m, "Not saved: "); cat_(m, fat_write_error()); } else cat_(m, "Bookmarks saved"); return m; }
static void bm_tap(int n) {                     /* 1: add this page; 2k+2: open bookmark k; 2k+3: remove it */
    if (br_top_tap(n)) return;
    if (n == 1) {
        if (!web_cur[0]) { web_log(0, "Open a page first"); return; }
        if (bm_n >= BM_MAX) { web_log(0, "Bookmarks are full"); return; }
        for (int i = 0; i < bm_n; i++) if (!mem_cmp(bm_url[i], web_cur, strlen_(web_cur) + 1)) { web_log(0, "Already bookmarked"); return; }
        if (strlen_(web_cur) > 199) { web_log(0, "That address is too long to keep"); return; }
        web_copy(bm_url[bm_n], web_cur); int k = 0; for (; web_cur_title[k] && k < 59; k++) bm_title[bm_n][k] = web_cur_title[k]; bm_title[bm_n][k] = 0; bm_n++;
        { int ok = bm_save(); web_log(ok, bm_save_msg(ok)); } bm_show(); return;
    }
    int k = (n - 2) / 2; if (k < 0 || k >= bm_n) return;
    if (n % 2 == 0) { web_copy(web_url, bm_url[k]); web_open(web_url, 1); return; }
    for (int i = k; i + 1 < bm_n; i++) { memcpy(bm_url[i], bm_url[i + 1], 200); memcpy(bm_title[i], bm_title[i + 1], 60); }
    bm_n--; { int ok = bm_save(); web_log(ok, bm_save_msg(ok)); } bm_show();
}
static void bm_show(void) {
    bm_load();
    char t[12]; br_top(1);
    if (web_cur[0]) { cat_(bm_page, "+ \x05" "Add this page\x06" "1\x06: "); cat_(bm_page, web_cur_title); cat_(bm_page, "\n\x1aS8\x1a"); }
    if (!bm_n) cat_(bm_page, "(none yet)\n");
    for (int i = 0; i < bm_n; i++) {
        cat_(bm_page, "\x05"); cat_(bm_page, bm_title[i]); cat_(bm_page, "\x06"); itoa_(2 * i + 2, t); cat_(bm_page, t); cat_(bm_page, "\x06   (\x05remove\x06");
        itoa_(2 * i + 3, t); cat_(bm_page, t); cat_(bm_page, "\x06)\n\x1aS3\x1a");
    }
    cat_(bm_page, "\x1aS9\x1aTap a bookmark to open it. They are saved on the SD card in /halcyon/BOOKMARK.TXT.");
    br_show(bm_page, (u32)strlen_(bm_page), bm_tap, 0, 1);
}
/* ---- tabs: up to four pages open. The ones not shown are put aside in the heap at 52 MB (the text, its links and fields, and
 * as many pictures as fit in 2 MB); a sum tells if something else used that memory, and the page is opened again then. ---- */
#define TB_MAX 4
#define TB_ROOM (2u << 20)
#define TB_AT (52u << 20)
#define HEAP_HIGH_ROOM (14u << 20)
typedef struct { char hist[8][WURL], base[WURL], video[256]; int nhist, sec, modern, reader, reader_on, other, npic, live; u32 text, state, pics; RdPic pic[PIC_SLOTS]; int link[PIC_SLOTS]; u32 key[PIC_SLOTS]; } TabHead;
static struct { char url[WURL], title[60]; int used, scroll; u32 len, sum; } tb[TB_MAX]; static int tb_now;
static void tabs_show(void); static void hist_show(void);
static int tb_count(void) { int n = 0; for (int i = 0; i < TB_MAX; i++) n += i == tb_now || tb[i].used; return n; }
static u8 *tb_mem(int i) { u32 hs; return (u8 *)plat_heap(&hs) + TB_AT + (u32)i * TB_ROOM; }
static void tb_stop(void) { pj.on = 0; if (ui_idle == web_pic_step) ui_idle = 0; sq_n = 0; }
static void tb_put_aside(void) {
    int i = tb_now; tb_stop(); tb[i].used = 1; web_copy(tb[i].url, web_cur); copy_n(tb[i].title, web_cur[0] ? web_cur_title : "New tab", 60); tb[i].scroll = br_mode ? br_web_scroll : page_scroll_pos(); tb[i].len = 0;
    u32 hs; plat_heap(&hs); if (!web_cur[0] || hs < TB_AT + TB_MAX * TB_ROOM + HEAP_HIGH_ROOM) return; u8 *m = tb_mem(i); TabHead *h = (TabHead *)(void *)m; u32 o = (sizeof *h + 7) & ~7u;
    memcpy(h->hist, web_hist, sizeof h->hist); web_copy(h->base, web_base); copy_n(h->video, web_video, sizeof h->video); h->nhist = web_nhist; h->sec = web_sec; h->modern = web_modern; h->reader = web_reader; h->reader_on = web_reader_on; h->other = web_video_other; h->live = web_live; if (web_live) tb_live = i;
    h->text = (u32)strlen_(web_text) + 1; memcpy(m + o, web_text, h->text); o += (h->text + 7) & ~7u;
    h->state = html_state(m + o, TB_ROOM - o, 0); if (!h->state) return; o += (h->state + 7) & ~7u; h->pics = o; h->npic = 0;
    for (int k = 0; k < pg_n; k++) { u32 z = (u32)(pg_pic[k].w * pg_pic[k].h) * 2; if (pg_link[k] <= 0 || o + z > TB_ROOM) continue; int q = h->npic++; h->pic[q] = pg_pic[k]; h->link[q] = pg_link[k]; h->key[q] = pg_key[k]; memcpy(m + o, pg_pic[k].px, z); o += (z + 7) & ~7u; }
    tb[i].len = o; tb[i].sum = wc_sum(m, o);
}
static void tb_blank(void) {                                /* nothing open in this tab yet */
    tb_stop(); web_cur[0] = web_cur_title[0] = web_video[0] = web_text[0] = web_base[0] = 0; web_copy(web_url, ""); web_nhist = web_sec = web_reader = web_reader_on = web_live = web_src_link = 0; html_nlinks = 0; pg_n = 0; pictures_hide();
    page_load("", 0, 0, web_page_w()); br_link = 0; br_mode = 0;
}
static void tb_bring(int i) {                               /* show tab i (the one shown was put aside, or closed) */
    tb_now = i; tb[i].used = 0; reader_release(web_text); tb_blank();
    if (!tb[i].url[0]) { if (net_cfg.up) { px_load(); web_open(home_url(), 1); } else bm_show(); return; }
    u8 *m = tb_mem(i); TabHead *h = (TabHead *)(void *)m; u32 o = (sizeof *h + 7) & ~7u;
    if (!tb[i].len || tb[i].len > TB_ROOM || wc_sum(m, tb[i].len) != tb[i].sum) { static char u[WURL]; web_copy(u, tb[i].url); web_copy(web_url, u); int at = tb[i].scroll; if (web_open(u, 0)) page_set_scroll(at); return; }
    memcpy(web_hist, h->hist, sizeof h->hist); web_copy(web_base, h->base); copy_n(web_video, h->video, sizeof web_video); web_nhist = h->nhist; web_sec = h->sec; web_modern = h->modern; web_reader = h->reader; web_reader_on = h->reader_on; web_video_other = h->other;
    web_live = h->live && tb_live == i && webjs_live(); memcpy(web_text, m + o, h->text); o += (h->text + 7) & ~7u; html_state(m + o, h->state, 1); web_copy(web_cur, tb[i].url); web_copy(web_url, web_cur); copy_n(web_cur_title, tb[i].title, 60);
    o = h->pics; u32 at = 0; pg_n = 0; for (int k = 0; k < h->npic; k++) { u32 z = (u32)(h->pic[k].w * h->pic[k].h) * 2; pg_pic[pg_n] = h->pic[k]; pg_pic[pg_n].px = pg_mem() + at; memcpy(pg_mem() + at, m + o, z); at += z / 2; pg_link[pg_n] = h->link[k]; pg_key[pg_n++] = h->key[k]; o += (z + 7) & ~7u; }
    br_web_scroll = tb[i].scroll; br_show_web(1); web_touched = 0; web_load_pictures();
    for (int k = 0; k < html_nlinks; k++) if (html_link_pic[k] && art_no(html_links[k])) pj.seen[k >> 3] |= (u8)(1 << (k & 7));      /* (those belonged to the page opened since) */
    web_log(1, web_cur_title);
}
static int tb_free(void) { for (int i = 0; i < TB_MAX; i++) if (i != tb_now && !tb[i].used) return i; return -1; }
static void tb_open(const char *url) {                      /* a new tab, with this page (0: the home page) */
    int i = tb_free(); if (i < 0) { web_log(0, "Four tabs are open: close one first"); sound_play(SND_ERROR); return; }
    static char u[WURL]; u[0] = 0; if (url) web_copy(u, url); tb_put_aside(); tb_now = i; tb[i].used = 0; tb[i].url[0] = 0; reader_release(web_text); tb_blank();
    if (!u[0]) { px_load(); web_copy(u, home_url()); } web_copy(web_url, u); if (net_cfg.up) web_open(u, 1); else bm_show(); if (!web_cur[0] && br_mode == 0) tabs_show();
}
static void tb_close(int i) {
    if (i != tb_now) { tb[i].used = 0; tb[i].len = 0; if (tb_live == i) tb_live = -1; tabs_show(); return; }
    int k = -1; for (int q = 1; q < TB_MAX && k < 0; q++) { int z = (tb_now + TB_MAX - q) % TB_MAX; if (tb[z].used) k = z; }
    if (k >= 0) { tb_bring(k); tabs_show(); } else { reader_release(web_text); tb_blank(); tabs_show(); }
}
/* the row on top of Tabs, Bookmarks and History */
static void br_pill(const char *t, int n, int on) { char k[8]; cat_(br_buf, "\x05\x0eP-----\x0e"); cat_(br_buf, on ? "FFFFFF\x0eG2A746" : "202020\x0eGE73C6"); cat_(br_buf, t); cat_(br_buf, "\x0f\x0f\x0f\x06"); itoa_(n, k); cat_(br_buf, k); cat_(br_buf, "\x06 "); }
static void br_top(int which) {
    br_buf[0] = 0; cat_(br_buf, "\x1aM\x1a\x1aS3\x1a"); char t[20] = "Tabs ("; itoa_(tb_count(), t + 6); cat_(t, ")"); br_pill(t, 1001, which == 0); br_pill("Bookmarks", 1002, which == 1); br_pill("History", 1003, which == 2); cat_(br_buf, "\n\x1aS9\x1a");
}
static int br_top_tap(int n) { if (n == 1001) tabs_show(); else if (n == 1002) bm_show(); else if (n == 1003) hist_show(); else return 0; return 1; }
static void br_words(const char *t, int max) { int k = strlen_(br_buf); for (int i = 0; t[i] && i < max; i++) if ((u8)t[i] >= 32) br_buf[k++] = t[i]; br_buf[k] = 0; }      /* (a title or address: no marks in it) */
static void br_link_to(const char *t, int max, int n) { char k[8]; cat_(br_buf, "\x05"); br_words(t, max); cat_(br_buf, "\x06"); itoa_(n, k); cat_(br_buf, k); cat_(br_buf, "\x06"); }
static void tabs_tap(int n) {                               /* 10+i: show; 20+i: close; 1: new; 2: new with this page's address */
    if (br_top_tap(n)) return; if (n == 1) { tb_open(0); return; }
    int i = n % 10; if (i >= TB_MAX) return;
    if (n >= 20) { tb_close(i); return; } if (i == tb_now) { if (web_cur[0]) br_show_web(1); return; } if (!tb[i].used) return;
    ui_draw_now(); tb_put_aside(); tb_bring(i);
}
static void tabs_show(void) {
    br_top(0);
    for (int i = 0; i < TB_MAX; i++) { int now = i == tb_now; if (!now && !tb[i].used) continue; const char *u = now ? web_cur : tb[i].url, *t = now ? web_cur_title : tb[i].title;
        cat_(br_buf, "\x1aS6\x1a\x19" "c="); cat_(br_buf, now ? "E4ECFA" : "F6F6F8"); cat_(br_buf, ";e="); cat_(br_buf, now ? "8FAEE0" : "D8D8E0"); cat_(br_buf, ";k=15;l=6;r=6;t=4;d=4;q=5;\x1f");
        br_link_to(u[0] ? t : "New tab", 58, 10 + i); if (now) cat_(br_buf, "  (showing)"); cat_(br_buf, "\n\x0e" "707070"); br_words(u, 44); cat_(br_buf, "\x0f\x1e"); br_pill("Close", 20 + i, 0); cat_(br_buf, "\n\x1b"); }
    cat_(br_buf, "\x1aS9\x1a"); if (tb_free() >= 0) br_pill("+ New tab", 1, 1); else cat_(br_buf, "Four tabs are open: that is all that fit.");
    cat_(br_buf, "\n\x1aS9\x1a\x0e" "707070Hold a link on a page to open it in a new tab.\x0f\n");
    br_show(br_buf, (u32)strlen_(br_buf), tabs_tap, 0, 4);
}
/* ---- history: the last 80 pages, newest first, in /halcyon/HISTORY.TXT ("time<TAB>address<TAB>title"); Setup can turn it off ---- */
#define HI_MAX 80
static struct { char url[200], title[56], when[14]; } *hi; static int hi_n = -1, hi_dirty, hi_on = 1; static u32 hi_saved;
static int web_begin = 0;                                    /* the first page of a session: 0 ask, 1 the home page, 2 the last page */
static u8 hi_mem[HI_MAX * 270] __attribute__((aligned(4)));
static void hist_load(void) {
    hi = (void *)hi_mem; static int nosd; if (hi_n >= 0 && !(nosd && fat_mounted())) return;
    int had = hi_n > 0 ? hi_n : 0; if (!nl_sd()) { nosd = 1; if (hi_n < 0) hi_n = 0; return; } nosd = 0; if (had) { hi_n = had; return; }
    hi_n = 0; u32 got = 0; if (!cfg_read("HISTORY.TXT", cfg_text, CFG_TEXT_MAX - 1, &got)) return; cfg_text[got] = 0;
    for (char *l = cfg_text; *l && hi_n < HI_MAX;) {
        char *e = l; while (*e && *e != '\n') e++; char *a = l; while (a < e && *a != '\t') a++; char *b = a + 1; while (b < e && *b != '\t') b++;
        if (l[0] != '#' && b < e && b - a > 8) { char sv = *e; *a = *b = *e = 0; if (e[-1] == '\r') e[-1] = 0; copy_n(hi[hi_n].when, l, 14); copy_n(hi[hi_n].url, a + 1, 200); copy_n(hi[hi_n].title, b + 1, 56); hi_n++; *e = sv; }
        l = *e ? e + 1 : e;
    }
}
static int hist_save(void) {
    char *t = cfg_text; int k = 0; t[0] = 0; hi_dirty = 0; hi_saved = plat_ms() | 1; if (!nl_sd()) return 0; cat_(t, "# Halcyon: pages visited (Web > History clears them)\n"); k = strlen_(t);
    for (int i = 0; i < hi_n; i++) { const char *p[3] = { hi[i].when, hi[i].url, hi[i].title }; for (int q = 0; q < 3; q++) { for (const char *c = p[q]; *c; c++) t[k++] = (u8)*c < 32 ? ' ' : *c; t[k++] = q < 2 ? '\t' : '\n'; } }
    t[k] = 0; RtcTime r; plat_rtc(&r); u16 fd = r.ok && r.year >= 1980 ? (u16)((r.year - 1980) << 9 | r.month << 5 | r.day) : 0, ft = r.ok ? (u16)(r.hour << 11 | r.min << 5 | r.sec / 2) : 0;
    return fat_save(nl_cfg_dir(), "HISTORY.TXT", t, (u32)k, fd, ft);
}
static void hist_note(void) {                                /* the page now shown was opened */
    if (!hi_on || !web_cur[0] || strlen_(web_cur) > 198) return; hist_load(); int at = hi_n;
    for (int i = 0; i < hi_n; i++) if (!mem_cmp(hi[i].url, web_cur, strlen_(web_cur) + 1)) { at = i; break; }      /* once each: it moves to the top */
    if (at == hi_n) { if (hi_n < HI_MAX) hi_n++; else at = HI_MAX - 1; }
    for (int i = at; i > 0; i--) hi[i] = hi[i - 1];
    static const char *const mo[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    RtcTime r; plat_rtc(&r); char *w = hi[0].when; w[0] = 0; if (r.ok && r.month >= 1 && r.month <= 12) { cat_(w, mo[r.month - 1]); cat_(w, " "); itoa_(r.day, w + strlen_(w)); cat_(w, " "); itoa_(r.hour, w + strlen_(w)); cat_(w, r.min < 10 ? ":0" : ":"); itoa_(r.min, w + strlen_(w)); }
    copy_n(hi[0].url, web_cur, 200); copy_n(hi[0].title, web_cur_title[0] ? web_cur_title : web_cur, 56); hi_dirty = 1;
}
static void hist_tap(int n) {                               /* 100+i: open it; 1: clear; 2: yes, clear */
    if (br_top_tap(n)) return;
    if (n >= 100 && n < 100 + hi_n) { static char u[WURL]; web_copy(u, hi[n - 100].url); web_copy(web_url, u); web_open(u, 1); return; }
    if (n == 1) { br_top(2); cat_(br_buf, "Forget every page in this list?\n\x1aS8\x1a"); br_pill("Clear the history", 2, 1); cat_(br_buf, "\x1e"); br_pill("Keep it", 1003, 0); cat_(br_buf, "\n"); br_show(br_buf, (u32)strlen_(br_buf), hist_tap, 0, 5); return; }
    if (n == 2) { hi_n = 0; int ok = hist_save(); web_log(ok, ok ? "History cleared" : "Couldn't clear the file on the SD card"); hist_show(); }
}
static void hist_show(void) {
    hist_load(); br_top(2); if (!hi_on) cat_(br_buf, "History is off (see Setup): new pages aren't noted.\n\x1aS8\x1a"); if (!hi_n) cat_(br_buf, "Pages you open are listed here.\n");
    for (int i = 0; i < hi_n; i++) { cat_(br_buf, "\x0e" "808080"); br_words(hi[i].when, 13); cat_(br_buf, "\x0f\x1e"); br_link_to(hi[i].title, 55, 100 + i); cat_(br_buf, "\n\x1aS2\x1a"); }
    if (hi_n) { cat_(br_buf, "\x1aS9\x1a"); br_pill("Clear the history", 1, 0); cat_(br_buf, "\n"); }
    br_show(br_buf, (u32)strlen_(br_buf), hist_tap, 0, 5);
}
static void begin_tap(int n) { if (br_top_tap(n)) return; static char u[WURL]; hist_load(); if (n == 1 && hi_n) web_copy(u, hi[0].url); else { px_load(); web_copy(u, home_url()); } web_copy(web_url, u); web_open(u, 1); }
static int begin_ask(void) {                                /* the first time Web opens: where to? 0: the home page */
    static int asked; if (asked) return 0; asked = 1; hist_load(); if (!hi_n || web_begin == 1 || !net_cfg.up) return 0;
    if (web_begin == 2) { begin_tap(1); return 1; }
    br_buf[0] = 0; cat_(br_buf, "\x1aM\x1a\x1aS8\x1a\x0eS1----Welcome back\x0f\n\x1aS6\x1aThe last page you had open:\n\x1aS6\x1a\x19" "c=E4ECFA;e=8FAEE0;k=15;l=6;r=6;t=5;d=5;q=5;\x1f"); br_link_to(hi[0].title, 55, 1); cat_(br_buf, "\n\x0e" "707070"); br_words(hi[0].url, 44); cat_(br_buf, "\x0f\n\x1b\x1aS10\x1a");
    br_pill("Open it", 1, 1); cat_(br_buf, "\x1e"); br_pill("Home page", 2, 0); cat_(br_buf, "\x1e"); br_pill("History", 1003, 0); cat_(br_buf, "\n\x1aS12\x1a\x0e" "707070Setup can always open one of them.\x0f\n");
    br_show(br_buf, (u32)strlen_(br_buf), begin_tap, 0, 6); return 1;
}
/* ---- the Web window: address, buttons, status, then the page (bigger when maximised) ---- */
static int pg_px, pg_py, pg_ly, pg_lx, pg_moved, sb_drag, hb_drag;
static int pg_sel, pg_anchor, pg_hot = -1; static u32 pg_t0;          /* press and hold, then drag: select text */
#define PG_HOLD 450
#define PG_TOP 50                                            /* the page area starts here in the window */
static int web_hbar(int pw) { return page_total_width() > pw + 1; }   /* the page is wider than the window: a slider below it */
static void web_area(int *w, int *h) { int cw, ch; ui_client_size(APP_WEB, &cw, &ch); *w = cw - 16; *h = ch - PG_TOP - 2; if (web_hbar(*w)) *h -= 14; }
static int web_page_w(void) { int w, h; web_area(&w, &h); return w - 8; }
static int web_letters_size = 1;                            /* Setup: 0 small, 1 normal, 2 large */
static int web_smooth = 1;                                  /* Setup: smooth letters on modern pages */
static void web_look(void) { static int ok = -1; if (ok < 0) { int k = hsys_find("WEBFONT.BIN"); u32 n = 0; const u8 *d = k >= 0 ? (const u8 *)hsys_data(k, &n) : 0; ok = d && wf_ready(d, n); } page_smooth(ok && web_smooth); page_text_size(web_letters_size); }
static void br_show(const char *text, u32 len, void (*link)(int), const PagePic *(*gp)(int), int mode) {
    if (mode != 0 && br_mode == 0) br_web_scroll = page_scroll_pos();          /* remember the place in the web page */
    web_look(); page_load(text, len, gp, web_page_w()); br_link = link; br_mode = mode;
    ui_open(APP_WEB, -3); ui_dirty();
}
static void br_show_web(int keep_scroll) {
    if (!web_cur[0]) { bm_show(); return; }
    web_look();
    page_load(web_text, (u32)strlen_(web_text), pg_get, web_page_w()); br_link = web_follow; br_mode = 0;
    if (keep_scroll) page_set_scroll(br_web_scroll);
    ui_open(APP_WEB, -3); ui_dirty();
}
static void br_save(void);
/* ---- saving to the SD card: downloads, the shown picture, or the page's text ---- */
static void short_name(const char *url, const char *ext_hint, char *out) {   /* an 8.3 name from the address */
    const char *nm = url; for (const char *q = url; *q && *q != '?' && *q != '#'; q++) if (*q == '/' && q[1] && q[1] != '?') nm = q + 1;
    char base[9] = "", ext[4] = ""; int b = 0, e = 0; const char *dot = 0;
    for (const char *q = nm; *q && *q != '?' && *q != '#' && *q != '/'; q++) if (*q == '.') dot = q;
    for (const char *q = nm; *q && *q != '?' && *q != '#' && *q != '/' && q != dot && b < 8; q++) { char c = *q; if (c >= 'a' && c <= 'z') c -= 32; if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') base[b++] = c; }
    if (dot) for (const char *q = dot + 1; *q && *q != '?' && *q != '#' && e < 3; q++) { char c = *q; if (c >= 'a' && c <= 'z') c -= 32; if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) ext[e++] = c; }
    base[b] = 0; ext[e] = 0;
    if (!b) { const char *d = "DOWNLOAD"; for (b = 0; d[b]; b++) base[b] = d[b]; base[b] = 0; }
    if (!e) { for (e = 0; ext_hint[e] && e < 3; e++) ext[e] = ext_hint[e]; ext[e] = 0; }
    out[0] = 0; cat_(out, base); if (ext[0]) { cat_(out, "."); cat_(out, ext); }
}
static int save_file(const char *url, const char *ext_hint, const u8 *data, u32 len) {
    if (!nl_sd()) { web_log(0, "No SD card to save to"); return 0; }
    char name[16]; short_name(url, ext_hint, name);
    const char *dir = nl_cfg_dir();
    char first[16]; web_copy(first, name); const char *dot = first; while (*dot && *dot != '.') dot++;
    for (int num = 2; ; num++) {                                      /* keep earlier downloads: NAME~2, NAME~3 ... */
        FatEnt e; char p[40] = ""; cat_(p, dir); if (dir[1]) cat_(p, "/"); cat_(p, name);
        if (!fat_stat(p, &e)) break;
        if (num > 999) { web_log(0, "Not saved: too many files with that name"); return 0; }
        char d[8]; itoa_(num, d); int k = 0, most = 7 - strlen_(d); for (; first[k] && first + k < dot && k < most; k++) name[k] = first[k];
        name[k] = 0; cat_(name, "~"); cat_(name, d); cat_(name, dot);
    }
    web_log(1, "Saving to the SD card..."); ui_draw_now();
    RtcTime r; plat_rtc(&r);
    u16 fd = r.ok && r.year >= 1980 ? (u16)((r.year - 1980) << 9 | r.month << 5 | r.day) : 0, ft = r.ok ? (u16)(r.hour << 11 | r.min << 5 | r.sec / 2) : 0;
    if (!fat_save(dir, name, data, len, fd, ft)) { char m[44] = "Not saved: "; cat_(m, fat_write_error()); web_log(0, m); return 0; }
    char m[44] = "Saved "; cat_(m, dir[1] ? dir : ""); cat_(m, "/"); cat_(m, name); web_log(1, m);
    return 1;
}
static int web_download(const char *url, const u8 *data, u32 len) {
    const char *hint = "BIN"; const char *ct = http_ctype;
    if (!mem_cmp(ct, "application/pdf", 15)) hint = "PDF"; else if (!mem_cmp(ct, "application/zip", 15)) hint = "ZIP";
    else if (!mem_cmp(ct, "audio/mpeg", 10)) hint = "MP3"; else if (!mem_cmp(ct, "audio/wav", 9) || !mem_cmp(ct, "audio/x-wav", 11)) hint = "WAV";
    char m[44] = "Downloading a file ("; char t[12]; itoa_((int)(len / 1024), t); cat_(m, t); cat_(m, " KB)"); web_log(1, m);
    if (len >= sizeof web_buf - 1) { web_log(0, "Too big: only the first 3 MB arrived"); return 0; }
    return save_file(url, hint, data, len);
}
static void br_save(void) {
    if (pic_showing && pic_len) {                                      /* the picture on the top screen */
        const char *hint = pic_src[0] == 0x89 ? "PNG" : pic_src[0] == 0xFF ? "JPG" : pic_src[0] == 'G' ? "GIF" : "WEB";
        save_file(pic_name, hint, pic_src, pic_len); return;
    }
    if (br_mode != 0 || !web_cur[0]) { web_log(0, "Open a page (or tap a picture) to save it"); return; }
    u32 k = 0, n = (u32)strlen_(web_text);                            /* the page's text, without the style marks */
    for (u32 i = 0; i < n && k + 2 < FILE_BUF_SZ; i++) {
        char c = web_text[i];
        if (c == '\x06' || c == '\x07' || c == '\x1a') { i++; while (i < n && web_text[i] != c) i++; continue; }
        if (c == '\x10' || c == '\x11' || c == '\x12' || c == '\x19') { while (i < n && web_text[i] != '\x1f') i++; continue; }   /* (and what follows other marks) */
        if (c == '\x0e') { i += 6; continue; } if (c == '\x0b') { i++; continue; } if (c == '\x1e') c = ' ';
        if ((u8)c < 32 && c != '\n') continue;
        if (c == '\n') file_buf[k++] = '\r';
        file_buf[k++] = (u8)c;
    }
    char hint[WURL]; web_copy(hint, web_cur); { int q = 0; while (hint[q] && hint[q] != '?') q++; hint[q] = 0; }
    char name_url[300] = ""; cat_(name_url, hint); { int l = strlen_(name_url); if (l && name_url[l - 1] == '/') cat_(name_url, "PAGE"); }
    { int l = strlen_(name_url), dot = 0; for (int q = l - 1; q >= 0 && name_url[q] != '/'; q--) if (name_url[q] == '.') dot = q; if (dot) name_url[dot] = 0; cat_(name_url, ".TXT"); }
    save_file(name_url, "TXT", file_buf, k);
}
/* cookies (sign-ins) live on the SD card in /halcyon/COOKIES.TXT */
static void web_cookies_sync(int load) {
    static int loaded; static u32 last_save;
    if (!nl_sd()) return;
    static char t[64 * 620];
    if (!loaded || load) {
        loaded = 1; u32 got = 0;
        if (cfg_read("COOKIES.TXT", t, sizeof t - 1, &got)) http_cookies_load(t, got);
        return;
    }
    if (!http_cookies_dirty() || (last_save && plat_ms() - last_save < 10000)) return;
    u32 n = http_cookies_save(t, sizeof t);
    RtcTime r; plat_rtc(&r);
    u16 fd = r.ok && r.year >= 1980 ? (u16)((r.year - 1980) << 9 | r.month << 5 | r.day) : 0, ft = r.ok ? (u16)(r.hour << 11 | r.min << 5 | r.sec / 2) : 0;
    last_save = plat_ms() | 1; fat_save(nl_cfg_dir(), "COOKIES.TXT", t, n, fd, ft);
}
static void web_tick(void) { if (http_cookies_dirty()) web_cookies_sync(0); if (hi_dirty && !pj.on && !web_busy && (!hi_saved || plat_ms() - hi_saved > 8000)) hist_save(); }   /* a sign-in changed just after the last save */
/* ---- proxies (e.g. Protoweb): /halcyon/PROXY.CFG; a primary and a secondary for http:// pages ---- */
static char web_home[WURL];                                      /* the home page (empty: HOME_URL) */
#define GOOGLE_URL "https://www.google.com/"
static const char *home_url(void);                              /* the person's own; else Protoweb's start page with the proxies on, Google without */
static struct { int loaded, on; char primary[100], secondary[100]; } pxc = { 0, 1, "wayback.protoweb.org:7851", "wayback2.protoweb.org:7851" };   /* Protoweb, on by default */
#define px_page br_buf
static int px_is_on(void) { return pxc.on; }
static const char *home_url(void) { return web_home[0] ? web_home : pxc.on ? HOME_URL : GOOGLE_URL; }
static void px_apply(void) { http_proxy_set(pxc.on, pxc.primary, pxc.secondary); }
static void px_load(void) {
    if (pxc.loaded) return;
    if (nl_sd()) pxc.loaded = 1;
    static char t[900]; u32 got = 0;
    if (nl_sd() && cfg_read("PROXY.CFG", t, sizeof t - 1, &got)) {
        t[got] = 0;
        for (char *l = t; *l;) {
            char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; if (e > l && e[-1] == '\r') e[-1] = 0;
            if (!mem_cmp(l, "on=", 3)) pxc.on = l[3] == '1';
            else if (!mem_cmp(l, "primary=", 8)) copy_n(pxc.primary, l + 8, 100);
            else if (!mem_cmp(l, "secondary=", 10)) copy_n(pxc.secondary, l + 10, 100);
            else if (!mem_cmp(l, "styles=", 7)) web_styles = l[7] != '0'; else if (!mem_cmp(l, "scripts=", 8)) web_scripting = l[8] == '0' ? 0 : l[8] == '2' ? 2 : 1; else if (!mem_cmp(l, "home=", 5)) copy_n(web_home, l + 5, 200);
            else if (!mem_cmp(l, "text=", 5)) web_letters_size = l[5] >= '0' && l[5] <= '2' ? l[5] - '0' : 1; else if (!mem_cmp(l, "history=", 8)) hi_on = l[8] != '0'; else if (!mem_cmp(l, "begin=", 6)) web_begin = l[6] >= '0' && l[6] <= '2' ? l[6] - '0' : 0; else if (!mem_cmp(l, "keep=", 5)) web_keep = l[5] != '0'; else if (!mem_cmp(l, "smooth=", 7)) web_smooth = l[7] != '0'; else if (!mem_cmp(l, "search=", 7)) web_engine = l[7] == '1'; else if (!mem_cmp(l, "reddit=", 7)) reddit_simple = l[7] == '1';
            *e = sv; l = *e ? e + 1 : e;
        }
        pxc.primary[99] = pxc.secondary[99] = 0;
    }
    px_apply();
}
static void px_save(void) {
    static char t[900]; t[0] = 0;
    cat_(t, "# Halcyon web proxies (address:port). The secondary is used if the primary can't be reached.\n");
    cat_(t, "on="); cat_(t, pxc.on ? "1" : "0"); cat_(t, "\nprimary="); cat_(t, pxc.primary); cat_(t, "\nsecondary="); cat_(t, pxc.secondary); cat_(t, "\nstyles="); cat_(t, web_styles ? "1" : "0"); cat_(t, "\nscripts="); cat_(t, web_scripting == 0 ? "0" : web_scripting == 2 ? "2" : "1"); cat_(t, "\nhome="); cat_(t, web_home); { char d[2] = "0"; const char *const nm[] = { "\ntext=", "\nhistory=", "\nbegin=", "\nkeep=", "\nsmooth=", "\nsearch=", "\nreddit=" }; int v[] = { web_letters_size, hi_on, web_begin, web_keep, web_smooth, web_engine, reddit_simple }; for (int i = 0; i < 7; i++) { cat_(t, nm[i]); d[0] = (char)('0' + v[i]); cat_(t, d); } } cat_(t, "\n");
    RtcTime r; plat_rtc(&r);
    u16 fd = r.ok && r.year >= 1980 ? (u16)((r.year - 1980) << 9 | r.month << 5 | r.day) : 0, ft = r.ok ? (u16)(r.hour << 11 | r.min << 5 | r.sec / 2) : 0;
    if (!nl_sd() || !fat_save(nl_cfg_dir(), "PROXY.CFG", t, (u32)strlen_(t), fd, ft)) web_log(0, "Settings not saved (SD card?)");
}
static void px_show(void);
static void px_edit_done(int ok) { (void)ok; pxc.primary[99] = pxc.secondary[99] = 0; px_apply(); px_save(); px_show(); }
static void px_tap(int n) {
    if (n == 1) { pxc.on = !pxc.on; px_apply(); px_save(); web_log(1, pxc.on ? "Proxies on (http:// pages)" : "Proxies off"); px_show(); }
    else if (n == 2) ui_keyboard("Primary proxy (address:port)", pxc.primary, 98, 0, px_edit_done);
    else if (n == 3) ui_keyboard("Secondary proxy (address:port)", pxc.secondary, 98, 0, px_edit_done);
    else if (n == 4) { web_copy(web_url, "http://www.yahoo.com/"); web_open(web_url, 1); }
    else if (n == 5) { web_styles = !web_styles; px_save(); web_log(1, web_styles ? "Page styles on (from the next page)" : "Page styles off (from the next page)"); px_show(); }
    else if (n == 8 || n == 9 || n == 10) { web_scripting = n == 8 ? 1 : n == 9 ? 2 : 0; px_save(); web_log(1, n == 8 ? "Scripts: when a page needs them" : n == 9 ? "Scripts: always (slower)" : "Scripts: never"); px_show(); }
    else if (n == 6) { if (!web_cur[0] || strlen_(web_cur) > 198) { web_log(0, "Open a page first"); return; } web_copy(web_home, web_cur); web_home[199] = 0; px_save(); web_log(1, "Home is now this page"); px_show(); }
    else if (n >= 11 && n <= 13) { web_letters_size = n - 11; px_save(); web_log(1, n == 11 ? "Small text" : n == 13 ? "Large text" : "Normal text"); px_show(); }
    else if (n == 14) { hi_on = !hi_on; px_save(); web_log(1, hi_on ? "History on" : "History off"); px_show(); }
    else if (n >= 15 && n <= 17) { web_begin = n - 15; px_save(); web_log(1, n == 15 ? "Web asks where to begin" : n == 16 ? "Web begins at the home page" : "Web begins at the last page"); px_show(); }
    else if (n == 23 || n == 24) { reddit_simple = n - 23; reddit_plain[0] = 0; px_save(); web_log(1, reddit_simple ? "Reddit: a simple list" : "Reddit: its own look"); px_show(); }
    else if (n == 21 || n == 22) { web_engine = n - 21; px_save(); web_log(1, web_engine ? "Searches go to Startpage" : "Searches go to DuckDuckGo"); px_show(); }
    else if (n == 20) { web_smooth = !web_smooth; px_save(); web_log(1, web_smooth ? "Smooth letters on modern pages" : "Pixel letters everywhere"); px_show(); }
    else if (n == 18) { web_keep = !web_keep; px_save(); web_log(1, web_keep ? "Pictures and styles are kept" : "Nothing new is kept"); px_show(); }
    else if (n == 19) { FatEnt e; int ok = nl_sd() && (!fat_stat("/halcyon/CACHE", &e) || fat_erase("/halcyon/CACHE", 0)); sc_ready = 0; web_log(ok, ok ? "Kept pictures and styles deleted" : "Couldn't delete them (SD card?)"); px_show(); }
    else if (n == 7) { web_home[0] = 0; px_save(); web_log(1, pxc.on ? "Home is Protoweb's start page" : "Home is Google"); px_show(); }
}
static void px_pick(int on, const char *t, int n) { char k[8]; cat_(px_page, on ? "\x05(*) " : "\x05( ) "); cat_(px_page, t); cat_(px_page, "\x06"); itoa_(n, k); cat_(px_page, k); cat_(px_page, "\x06   "); }
static void px_secs(u32 ms) { char k[12]; itoa_((int)(ms / 1000), k); cat_(px_page, k); cat_(px_page, "."); itoa_((int)(ms / 100 % 10), k); cat_(px_page, k); cat_(px_page, " s"); }
static void px_show(void) {
    px_load(); int keep_at = br_mode == 3 ? page_scroll_pos() : 0;
    px_page[0] = 0;
    cat_(px_page, "\x01Setup\x02\n\n\x03Text size\x04\n"); px_pick(web_letters_size == 0, "Small", 11); px_pick(web_letters_size == 1, "Normal", 12); px_pick(web_letters_size == 2, "Large", 13); cat_(px_page, "\n\x05"); cat_(px_page, web_smooth ? "[x] Smooth letters on modern pages" : "[ ] Smooth letters on modern pages"); cat_(px_page, "\x06" "20\x06\n");
    cat_(px_page, "\n\n\x03Searches\x04\n"); px_pick(web_engine == 0, "DuckDuckGo", 21); px_pick(web_engine == 1, "Startpage", 22); cat_(px_page, "\nStartpage has many of Google's results. With DuckDuckGo and the proxies on, the Search button asks FrogFind.");
    cat_(px_page, "\n\n\x03Reddit\x04\n"); px_pick(reddit_simple == 0, "Its own look", 23); px_pick(reddit_simple == 1, "Simple list (faster)", 24);
    cat_(px_page, "\n\n\x03When Web opens\x04\n"); px_pick(web_begin == 0, "Ask", 15); px_pick(web_begin == 1, "Home", 16); px_pick(web_begin == 2, "Last page", 17);
    cat_(px_page, "\n\x05"); cat_(px_page, hi_on ? "[x] Keep a history" : "[ ] Keep a history"); cat_(px_page, "\x06" "14\x06  (Marks > History shows and clears it)\n\n");
    cat_(px_page, "\x03Loading\x04\n\x05"); cat_(px_page, web_keep ? "[x] Keep pictures and styles on the SD card" : "[ ] Keep pictures and styles on the SD card"); cat_(px_page, "\x06" "18\x06\nFor a week, so a site you visit again opens faster. \x05" "Delete them\x06" "19\x06\n");
    if (web_time.show) { cat_(px_page, "Last page: words after "); px_secs(web_time.show); if (web_time.all) { cat_(px_page, ", everything after "); px_secs(web_time.all); } if (web_time.sd) { char k[8]; itoa_(web_time.sd, k); cat_(px_page, " ("); cat_(px_page, k); cat_(px_page, " from the SD card)"); } cat_(px_page, "\n"); }
    cat_(px_page, "\n\x03Modern pages\x04\n\x05"); cat_(px_page, web_styles ? "[x] Use page styles" : "[ ] Use page styles"); cat_(px_page, "\x06" "5\x06\nColours, sizes and columns from the page's style sheets. Off is faster and plainer.\n\n");
    if (webjs_ok()) { cat_(px_page, "\x03Scripts (JavaScript) of modern pages\x04\n\x05"); cat_(px_page, web_scripting == 1 ? "(*) When needed" : "( ) When needed"); cat_(px_page, "\x06" "8\x06   \x05"); cat_(px_page, web_scripting == 2 ? "(*) Always" : "( ) Always"); cat_(px_page, "\x06" "9\x06   \x05"); cat_(px_page, web_scripting == 0 ? "(*) Never" : "( ) Never"); cat_(px_page, "\x06" "10\x06\nWhen needed: only for pages with little to read without them. Always: every page's buttons work, but pages open more slowly.\n\n"); }
    cat_(px_page, "\x03Home page\x04\n"); cat_(px_page, web_home[0] ? web_home : pxc.on ? "Automatic: Protoweb's start page (proxies on)" : "Automatic: Google (proxies off)"); cat_(px_page, "\n\x05Use the page I was on\x06" "6\x06   \x05" "Automatic\x06" "7\x06\n\n");
    cat_(px_page, "\x03Proxy\x04\nSend http:// pages through a proxy - for example Protoweb, which serves the web as it was in the late 1990s.\n\n");
    cat_(px_page, "\x05"); cat_(px_page, pxc.on ? "[x] Use proxies" : "[ ] Use proxies"); cat_(px_page, "\x06" "1\x06\n\n");
    cat_(px_page, "\x03Primary:\x04 \x05"); cat_(px_page, pxc.primary[0] ? pxc.primary : "(none - tap to set)"); cat_(px_page, "\x06" "2\x06\n");
    cat_(px_page, "\x03Secondary:\x04 \x05"); cat_(px_page, pxc.secondary[0] ? pxc.secondary : "(none - tap to set)"); cat_(px_page, "\x06" "3\x06\n\n");
    cat_(px_page, "If the primary can't be reached, the secondary is used (and Halcyon keeps using it for a minute before trying the primary again). https:// pages always connect directly.\n\n");
    if (pxc.on) { cat_(px_page, "\x05Try it: open Yahoo\x06" "4\x06\n\n"); }
    cat_(px_page, "Last page: "); cat_(px_page, http_proxy_used == 0 ? "through the primary proxy" : http_proxy_used == 1 ? "through the secondary proxy" : "direct");
    br_show(px_page, (u32)strlen_(px_page), px_tap, 0, 3); if (keep_at) page_set_scroll(keep_at);
}
static const char *const tb_lab[7] = { "Search", "Home", "Marks", "Save", "Setup", "Find", "Read" };   /* the buttons */
static const s16 tb_x[7] = { 2, 45, 76, 113, 144, 181, 212 }, tb_w[7] = { 42, 30, 36, 30, 36, 30, 44 }, tb_hot[7] = { 2, 3, 4, 5, 6, 8, 9 };
static void web_read_toggle(void) {                         /* Read: the article alone; again: the whole page */
    if (br_mode) { if (web_cur[0]) br_show_web(1); return; }
    web_reader = !web_reader; if (!web_cur[0]) { web_log(1, web_reader ? "Reader view on" : "Reader view off"); return; }
    ui_draw_now(); if (web_live && webjs_live()) { web_live_draw(); page_set_scroll(0); web_log(1, web_reader_on ? "Reader view" : web_reader ? "No article here: showing the page" : "The whole page"); return; }
    static char u[WURL]; web_copy(u, web_cur); web_open(u, 0);
}
static int web_origin_x, web_origin_y;                     /* where the client area was drawn (for taps) */
static char web_find_word[48], web_find_last[48];
static void web_find_done(int ok) {
    if (!ok || !web_find_word[0]) return;
    int same = 1; for (int i = 0; i < 48; i++) { if (web_find_word[i] != web_find_last[i]) { same = 0; break; } if (!web_find_word[i]) break; }
    memcpy(web_find_last, web_find_word, 48);
    int r = page_find(web_find_word, same);
    char m[80] = ""; cat_(m, r == 0 ? "Not on this page: " : r == 2 ? "Found again from the top: " : "Found: "); cat_(m, web_find_word);
    web_log(r != 0, m); if (!r) sound_play(SND_ERROR); ui_dirty();
}
static void web_draw(int cx, int cy) {
    int cw, ch; ui_client_size(APP_WEB, &cw, &ch); web_origin_x = cx; web_origin_y = cy;
    gfx_fill(cx, cy, cw, ch, C_FACE);
    gfx_button(cx + 2, cy + 2, 20, 16, web_hot == 1, "<");
    { char tn[4]; itoa_(tb_count(), tn); int hot = web_hot == 10; gfx_button(cx + 24, cy + 2, 18, 16, hot || br_mode == 4, 0); gfx_rect(cx + 28 + hot, cy + 5 + hot, 10, 10, C_TEXT); gfx_text(cx + 31 + hot, cy + 6 + hot, tn, C_TEXT); }      /* how many tabs */
    field(cx + 44, cy + 2, cw - 74, 16, C_PAPER);
    const char *shown = web_busy ? "Loading..." : br_mode == 1 ? "Bookmarks" : br_mode == 2 ? "Choose one" : br_mode == 3 ? "Web setup" : br_mode == 4 ? "Tabs" : br_mode == 5 ? "History" : br_mode == 6 ? "Web" : web_url;
    if (!mem_cmp(shown, "http://", 7)) shown += 7;
    int lock = web_sec == 1 && br_mode == 0 && !web_busy && web_cur[0];
    gfx_clip(cx + 46, cy + 2, cw - 78, 16);
    if (lock) { gfx_fill(cx + 48, cy + 9, 5, 5, RGB(60, 140, 70)); gfx_rect(cx + 49, cy + 6, 3, 4, RGB(60, 140, 70)); }
    int unsafe = web_sec == 2 && br_mode == 0 && !web_busy && web_cur[0];                /* always said, also beside a Video button */
    if (unsafe) gfx_text(cx + 48, cy + 6, "Unsafe", RGB(170, 40, 30));
    gfx_text(cx + (lock ? 56 : unsafe ? 90 : 48), cy + 6, shown, C_TEXT); gfx_noclip(); gfx_clip(cx, cy, cw, ch);
    gfx_button(cx + cw - 28, cy + 2, 26, 16, web_hot == 0 || web_busy, web_busy ? ".." : "Go");
    for (int i = 0; i < 7; i++) gfx_button(cx + tb_x[i], cy + 20, tb_w[i], 15, web_hot == tb_hot[i] || (i == 6 && web_reader), tb_lab[i]);
    gfx_clip(cx + 258, cy + 20, cw - 260, 16);
    if (web_video[0] && br_mode == 0) gfx_button(cx + 259, cy + 20, 38, 15, web_hot == 7, "Video"); else
    if (pxc.on && cw > 330 && http_proxy_used >= 0) gfx_text(cx + 262, cy + 24, http_proxy_used == 1 ? "prx 2" : "proxy", RGB(40, 90, 180)); else
    if (br_mode == 0) gfx_text(cx + 262, cy + 24, web_sec == 1 ? "Secure" : web_sec == 2 ? (cw > 340 ? "NOT verified" : "Unsafe") : "", web_sec == 2 ? RGB(170, 40, 30) : RGB(40, 120, 60));
    gfx_noclip(); gfx_clip(cx, cy, cw, ch);
    gfx_text(cx + 4, cy + 38, web_status[2], web_ok[2] ? C_TEXT : RGB(170, 40, 30));
    /* the page, and its scrollbar */
    int pw, ph; web_area(&pw, &ph);
    if (page_width() != pw - 8) page_set_width(pw - 8);
    field(cx + 1, cy + PG_TOP - 1, pw + 2, ph + 2, C_PAPER);
    page_draw(cx + 2, cy + PG_TOP, pw, ph);
    if (page_selected()) {                                    /* Copy / Clear */
        gfx_fill(cx + 3, cy + PG_TOP + ph - 18, 86, 18, C_FACE); gfx_rect(cx + 3, cy + PG_TOP + ph - 18, 86, 18, C_SHADOW);
        gfx_button(cx + 4, cy + PG_TOP + ph - 17, 40, 16, pg_hot == 0, "Copy"); gfx_button(cx + 46, cy + PG_TOP + ph - 17, 42, 16, pg_hot == 1, "Clear");
    }
    if (!web_cur[0] && br_mode == 0 && !web_text[0] && !web_busy) { gfx_clip(cx + 2, cy + PG_TOP, pw, ph); gfx_text(cx + 8, cy + PG_TOP + 8, "Type an address, or tap Marks.", C_SHADOW); gfx_noclip(); gfx_clip(cx, cy, cw, ch); }
    int sx = cx + cw - 14, sy = cy + PG_TOP - 1, sh = ph + 2;
    gfx_fill(sx, sy, 13, sh, C_LIGHT);
    for (int y = sy + 13; y < sy + sh - 13; y++) for (int x = sx + (y & 1); x < sx + 13; x += 2) gfx_pixel(x, y, C_FACE);
    gfx_button(sx, sy, 13, 13, 0, 0); gfx_button(sx, sy + sh - 13, 13, 13, 0, 0);
    for (int i = 0; i < 4; i++) { gfx_hline(sx + 6 - i, sy + 4 + i, 2 * i + 1, C_TEXT); gfx_hline(sx + 6 - i, sy + sh - 5 - i, 2 * i + 1, C_TEXT); }
    int total = page_height(), track = sh - 26 - 14;
    int ty = sy + 13 + (total > ph ? track * page_scroll_pos() / (total - ph) : 0);
    gfx_button(sx, ty, 13, 14, sb_drag, 0);
    if (web_hbar(pw)) {                                       /* sideways slider: arrows and a box */
        int hx = cx + 1, hy = cy + PG_TOP + ph + 1, hw = pw + 2;
        gfx_fill(hx, hy, hw, 13, C_LIGHT);
        for (int y = hy; y < hy + 13; y++) for (int x = hx + 13 + (y & 1); x < hx + hw - 13; x += 2) gfx_pixel(x, y, C_FACE);
        gfx_button(hx, hy, 13, 13, 0, 0); gfx_button(hx + hw - 13, hy, 13, 13, 0, 0);
        for (int i = 0; i < 4; i++) { gfx_vline(hx + 4 + i, hy + 6 - i, 2 * i + 1, C_TEXT); gfx_vline(hx + hw - 5 - i, hy + 6 - i, 2 * i + 1, C_TEXT); }
        int total = page_total_width(), track = hw - 26, bw = track * pw / total; if (bw < 14) bw = 14; if (bw > track) bw = track;
        int bx = hx + 13 + (total > pw ? (track - bw) * page_scroll_x() / (total - pw) : 0);
        gfx_button(bx, hy, bw, 13, hb_drag, 0);
    }
}
static void hb_to(int x) {                                   /* drag the sideways slider's box */
    int pw, ph; web_area(&pw, &ph); int total = page_total_width(), hw = pw + 2, track = hw - 26, bw = track * pw / total; if (bw < 14) bw = 14;
    if (total <= pw || track <= bw) return;
    page_set_scroll_x((x - 1 - 13 - bw / 2) * (total - pw) / (track - bw)); ui_dirty();
}
static void sb_to(int y) {                                   /* drag the scrollbar's box */
    int pw, ph; web_area(&pw, &ph); int total = page_height(), track = ph + 2 - 26 - 14;
    if (total <= ph || track <= 0) return;
    page_set_scroll((y - (PG_TOP - 1) - 13 - 7) * (total - ph) / track); ui_dirty();
}
static void web_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    int cw, ch; ui_client_size(APP_WEB, &cw, &ch); int pw, ph; web_area(&pw, &ph);
    pg_down = 0; sb_drag = 0; hb_drag = 0;
    if (web_busy) return;
    if (in(x, y, 2, 2, 20, 16)) { web_hot = 1; ui_draw_now(); if (pic_showing) pictures_hide(); else if (br_mode) br_show_web(1); else web_back(); return; }
    if (in(x, y, 24, 2, 18, 16)) { web_hot = 10; if (br_mode == 4 && web_cur[0]) br_show_web(1); else tabs_show(); return; }
    if (in(x, y, 44, 2, cw - 74, 16)) { ui_keyboard("Web address", web_url, 200, 0, web_url_done); return; }
    if (in(x, y, cw - 28, 2, 26, 16)) { web_hot = 0; ui_draw_now(); web_go = 1; web_open(web_url, 1); web_go = 0; return; }
    for (int i = 0; i < 7; i++) if (in(x, y, tb_x[i], 20, tb_w[i], 15)) {
        web_hot = tb_hot[i];
        if (i == 0) { web_query[0] = 0; ui_keyboard("Search (FrogFind)", web_query, 70, 0, web_search_done); return; }
        if (i == 5) { ui_keyboard("Find on this page (OK again: next)", web_find_word, 40, 0, web_find_done); return; }
        ui_draw_now();
        if (i == 1) { px_load(); web_open(home_url(), 1); } else if (i == 2) bm_show(); else if (i == 3) br_save(); else if (i == 4) px_show(); else web_read_toggle();
        return;
    }
    if (web_video[0] && br_mode == 0 && in(x, y, 259, 20, 38, 15)) { web_hot = 7; ui_draw_now(); video_open_url(web_video); return; }
    if (x >= cw - 14 && y >= PG_TOP - 1) {                  /* scrollbar */
        int sh = ph + 2, yy = y - (PG_TOP - 1);
        if (yy < 13) page_scroll(-30); else if (yy >= sh - 13) page_scroll(30);
        else { int total = page_height(), track = sh - 26 - 14, ty = 13 + (total > ph ? track * page_scroll_pos() / (total - ph) : 0);
               if (yy >= ty && yy < ty + 14) sb_drag = 1; else page_scroll(yy < ty ? -(ph - 20) : ph - 20); }
        ui_dirty(); return;
    }
    if (web_hbar(pw) && in(x, y, 1, PG_TOP + ph + 1, pw + 2, 13)) {   /* sideways slider */
        int hw = pw + 2, xx = x - 1, total = page_total_width(), track = hw - 26, bw = track * pw / total; if (bw < 14) bw = 14; if (bw > track) bw = track;
        int bx = 13 + (total > pw ? (track - bw) * page_scroll_x() / (total - pw) : 0);
        if (xx < 13) page_hscroll(-30); else if (xx >= hw - 13) page_hscroll(30);
        else if (xx >= bx && xx < bx + bw) hb_drag = 1; else page_hscroll(xx < bx ? -(pw - 20) : pw - 20);
        ui_dirty(); return;
    }
    if (page_selected() && in(x, y, 4, PG_TOP + ph - 17, 84, 16)) {          /* the Copy / Clear bar */
        if (x < 46) { static char t[16384]; u32 n = page_selection_text(t, sizeof t); ui_clip_set(t, n);
                      char m[40] = "Copied "; char k[12]; itoa_((int)n, k); cat_(m, k); cat_(m, n == 1 ? " character" : " characters"); web_log(1, m); pg_hot = 0; }
        else { pg_hot = 1; }
        page_select(0, 0); ui_dirty(); return;
    }
    if (in(x, y, 2, PG_TOP, pw, ph)) { pg_down = 1; pg_px = x; pg_py = y; pg_ly = y; pg_lx = x; pg_moved = 0; pg_sel = 0; pg_t0 = plat_ms(); }
}
static void web_drag(int x, int y) {
    if (sb_drag) { sb_to(y); return; }
    if (hb_drag) { hb_to(x); return; }
    if (!pg_down) return;
    if (!pg_sel && !pg_moved && plat_ms() - pg_t0 >= PG_HOLD) {           /* held still, now moving: selecting */
        int p = page_pos_at(pg_px + web_origin_x, pg_py + web_origin_y); if (p >= 0) { pg_sel = 1; pg_anchor = p; }
    }
    if (pg_sel) { int p = page_pos_at(x + web_origin_x, y + web_origin_y); if (p >= 0) page_select((u32)pg_anchor, (u32)p); ui_dirty(); return; }
    if (y != pg_ly) { page_scroll(pg_ly - y); pg_ly = y; ui_dirty(); }
    if (x != pg_lx) { page_hscroll(pg_lx - x); pg_lx = x; ui_dirty(); }       /* sideways too */
    if (y - pg_py > 5 || pg_py - y > 5 || x - pg_px > 5 || pg_px - x > 5) pg_moved = 1;
}
static void web_release(void) {
    web_hot = -1; sb_drag = 0; hb_drag = 0; pg_hot = -1;
    if (!pg_down) return;
    pg_down = 0;
    if (pg_sel) { pg_sel = 0; return; }                      /* a selection made */
    if (!pg_moved && plat_ms() - pg_t0 >= PG_HOLD && !web_busy) {         /* held, not moved: a link opens in a new tab, else the word there is chosen */
        int ln = br_mode == 0 && !pic_showing ? page_hit(pg_px + web_origin_x, pg_py + web_origin_y) : 0;
        if (ln > 0 && ln <= html_nlinks && !(web_src_link && ln == web_src_link) && !html_link_field[ln - 1] && mem_cmp(html_links[ln - 1], "halcyon:", 8) && mem_cmp(html_links[ln - 1], "javascript:", 11) && html_links[ln - 1][0] != '#') { static char u[WURL]; if (url_resolve(web_base[0] ? web_base : web_cur, html_links[ln - 1], u, sizeof u)) { tb_open(u); return; } }
        int p = page_pos_at(pg_px + web_origin_x, pg_py + web_origin_y); if (p >= 0) { page_select_word((u32)p); ui_dirty(); return; }
    }
    if (pg_moved || web_busy) return;
    if (pic_showing) { pictures_hide(); return; }
    int cx = 0, cy = 0; (void)cx; (void)cy;
    int n = page_hit(pg_px + web_origin_x, pg_py + web_origin_y);       /* page_hit takes drawn (screen) points */
    if (n && br_link) br_link(n);
}
static void web_app_open(int arg) {                         /* opening Web: the home page (or bookmarks while offline) */
    if (arg == -3 || web_cur[0] || br_mode != 0) return;
    px_load(); if (begin_ask()) return; web_copy(web_url, home_url());
    if (net_cfg.up) { ui_draw_now(); web_open(web_url, 1); } else bm_show();
}
static void web_cstick(int dx, int dy) { if (dy) page_scroll(dy); if (dx) page_hscroll(dx); ui_dirty(); }
static const App app_web = { "Web", icon_web, 300, 186, web_app_open, web_draw, web_press, web_drag, web_release, web_tick, 1, 0, web_cstick };

/* =============================== System ===============================
 * One program, four tabs: About, Network (Wi-Fi), Look (desktop and window colours, the
 * wallpaper, your name) and Controls (buttons, sliders, the New 3DS C-stick). */
static int sys_tab = 0, sys_hot = -1;
int ui_live_redraw;                                             /* ui.c: redraw often (Controls shows live values) */
#define SYS_TABS 5
#define TAB_W 53
static const char *const sys_tabs[SYS_TABS] = { "About", "Look", "Screens", "Controls", "Clock" };
enum { TAB_ABOUT, TAB_LOOK, TAB_SCREENS, TAB_CONTROLS, TAB_CLOCK };
/* ---- Look: saved on the SD card in /halcyon/LOOK.CFG ---- */
                                                                 /* last_pic_path: the last picture opened in Files */
static char look_msg[48];
static int picture_fill(const char *path, u16 *dst, int w, int h);
int look_picture(u16 *dst, int w, int h) { return picture_fill(ui_look.pic, dst, w, h); }   /* the wallpaper */
/* the startup and shutdown pictures (System > Screens), decoded into the Pictures memory after
 * the decoder's own space: [11 MB, 11.2 MB) startup, [11.25 MB, 11.45 MB) shutdown */
static char scr_have[2][128];
#define SCR_RAW (256 + 400 * 240 * 2)
const u16 *apps_screen(int shutdown, int fresh) {
    const char *path = shutdown ? ui_look.shut : ui_look.boot;
    if (!path[0] || (!pic_src && !pic_mem())) return 0;
    u16 *dst = (u16 *)(pic_src + PIC_SRC_MAX + (1u << 20) + (shutdown ? (1u << 18) : 0));
    if (!fresh && !mem_cmp(scr_have[shutdown], path, strlen_(path) + 1)) return dst;
    scr_have[shutdown][0] = 0;
    /* a ready-to-show copy is kept on the card (BOOT.RAW / SHUT.RAW, next to LOOK.CFG), so the
     * picture doesn't have to be decoded and scaled each time: that is what made starting slower */
    const char *raw = shutdown ? "SHUT.RAW" : "BOOT.RAW";
    u32 srcsize = 0, got = 0; u8 one[4];
    if (!nl_sd() || !fat_read_at(path, 0, one, 1, &got, &srcsize)) return 0;
    u8 *hdr = pic_src; int k;
    if (cfg_read(raw, hdr, SCR_RAW, &got) && got == SCR_RAW && !mem_cmp(hdr, "HSCRRAW1", 8) &&
        (hdr[8] | hdr[9] << 8 | hdr[10] << 16 | (u32)hdr[11] << 24) == srcsize && !mem_cmp(hdr + 16, path, strlen_(path) + 1)) {
        memcpy(dst, hdr + 256, 400 * 240 * 2);
    } else {
        if (!picture_fill(path, dst, 400, 240)) return 0;
        memset(hdr, 0, 256); memcpy(hdr, "HSCRRAW1", 8);
        hdr[8] = (u8)srcsize; hdr[9] = (u8)(srcsize >> 8); hdr[10] = (u8)(srcsize >> 16); hdr[11] = (u8)(srcsize >> 24);
        for (k = 0; path[k] && k < 200; k++) hdr[16 + k] = (u8)path[k];
        memcpy(hdr + 256, dst, 400 * 240 * 2);
        fat_save(nl_cfg_dir(), raw, hdr, SCR_RAW, 0, 0);
    }
    for (k = 0; path[k] && k < 127; k++) scr_have[shutdown][k] = path[k]; scr_have[shutdown][k] = 0;
    return dst;
}
/* very early at start-up (before the startup screen is first drawn): just the boot= line of LOOK.CFG */
void apps_boot_screen(void) {
    static char t[3072]; u32 got = 0;
    if (!nl_sd() || !cfg_read("LOOK.CFG", t, sizeof t - 1, &got)) return;
    t[got] = 0;
    for (char *l = t; *l;) {
        char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; if (e > l && e[-1] == '\r') e[-1] = 0;
        if (!mem_cmp(l, "boot=", 5)) { int k = 0; for (; l[5 + k] && k < 127; k++) ui_look.boot[k] = l[5 + k]; ui_look.boot[k] = 0; }
        if (!mem_cmp(l, "post=", 5)) ui_look.post_off = l[5] == '0';
        *e = sv; l = *e ? e + 1 : e;
    }
    if (ui_look.boot[0]) apps_screen(0, 1);
}
static int picture_fill(const char *path, u16 *dst, int w, int h) {   /* a picture filling w x h (edges trimmed) */
    if (!path[0] || !nl_sd()) return 0;
    if (!pic_src && !pic_mem()) return 0;
    u32 got; if (!fat_read(path, pic_src, PIC_SRC_MAX, &got)) return 0;
    u16 *tmp = (u16 *)(pic_src + PIC_SRC_MAX); ImageInfo inf;        /* decoded up to 2x the screen, after the file */
    if (!image_decode(pic_src, got, tmp, w * 2, h * 2, &inf) || inf.w < 1 || inf.h < 1) return 0;
    u32 sx, sy;                                                       /* source pixels per screen pixel (16.16) */
    if ((u32)inf.w * (u32)h > (u32)inf.h * (u32)w) { sy = ((u32)inf.h << 16) / (u32)h; sx = sy; } else { sx = ((u32)inf.w << 16) / (u32)w; sy = sx; }
    int ox = (inf.w - (int)(((u32)w * sx) >> 16)) / 2, oy = (inf.h - (int)(((u32)h * sy) >> 16)) / 2;
    for (int y = 0; y < h; y++) {
        int yy = oy + (int)(((u32)y * sy) >> 16); if (yy >= inf.h) yy = inf.h - 1; if (yy < 0) yy = 0;
        for (int x = 0; x < w; x++) { int xx = ox + (int)(((u32)x * sx) >> 16); if (xx >= inf.w) xx = inf.w - 1; if (xx < 0) xx = 0; dst[y * w + x] = tmp[yy * inf.w + xx]; }
    }
    return 1;
}
/* pictures on the SD card to choose from: the card's top folder, /wallpapers, /pictures, /halcyon,
 * and the 3DS camera's folders in /DCIM */
#define LOOK_MAXPICS 200
static char look_pics[LOOK_MAXPICS][128]; static int look_npics, look_pick = -1, look_scanned;
static void look_scan_dir(const char *dir) {
    static FatEnt ents[400]; int n = fat_list(dir, ents, 400);
    for (int i = 0; i < n && look_npics < LOOK_MAXPICS; i++) {
        if (ents[i].dir || !ext_is(ents[i].name, pic_ext)) continue;
        char *o = look_pics[look_npics]; o[0] = 0; if (dir[1]) { cat_(o, dir); } cat_(o, "/"); if (strlen_(o) + strlen_(ents[i].name) >= 127) continue; cat_(o, ents[i].name);
        look_npics++;
    }
}
static void look_scan(void) {
    look_scanned = 1; look_npics = 0; look_pick = -1;
    if (!nl_sd()) return;
    static const char *const dirs[] = { "/wallpapers", "/pictures", "/halcyon/wallpapers", "/halcyon/screens", "/screens", "/halcyon", "/", 0 };
    for (int i = 0; dirs[i]; i++) look_scan_dir(dirs[i]);
    static FatEnt d[120]; int n = fat_list("/DCIM", d, 120);
    for (int i = 0; i < n; i++) if (d[i].dir && d[i].name[0] != '.') { char p[96] = "/DCIM/"; cat_(p, d[i].name); look_scan_dir(p); }
    for (int i = 0; i < look_npics; i++) if (!mem_cmp(look_pics[i], ui_look.pic, strlen_(look_pics[i]) + 1)) look_pick = i;
}
static int sk_pic_count(void) { if (!look_scanned) look_scan(); return look_npics; }
static const char *sk_pic_path(int i) { return look_pics[i]; }
void theme_colors_write(char *o, u16 mask, const u16 *col); void theme_colors_read(const char *p, u16 *mask, u16 *col); void theme_sounds(void); void sound_reset(void);
static void look_save(void) {
    static char t[3072]; t[0] = 0; char n[8];
    cat_(t, "# Halcyon look (System > Look)\n");
    cat_(t, "wall="); itoa_(ui_look.wall, n); cat_(t, n); cat_(t, "\ndesk="); itoa_(ui_look.desk, n); cat_(t, n);
    cat_(t, "\naccent="); itoa_(ui_look.accent, n); cat_(t, n); cat_(t, "\nface="); itoa_(ui_look.face, n); cat_(t, n);
    cat_(t, "\ntext="); itoa_(ui_look.text, n); cat_(t, n); cat_(t, "\nlabel="); itoa_(ui_look.label, n); cat_(t, n);
    cat_(t, "\nclock12="); cat_(t, ui_look.clock12 ? "1" : "0");
    cat_(t, "\nuser="); cat_(t, ui_look.user); cat_(t, "\npic="); cat_(t, ui_look.pic);
    cat_(t, "\nboot="); cat_(t, ui_look.boot); cat_(t, "\nshut="); cat_(t, ui_look.shut);
    cat_(t, "\nstartico="); itoa_(ui_look.startico, n); cat_(t, n); cat_(t, "\nstartlbl="); cat_(t, ui_look.startlbl);
    cat_(t, "\npost="); cat_(t, ui_look.post_off ? "0" : "1");
    cat_(t, "\naudio="); itoa_(ui_look.audio, n); cat_(t, n);
    cat_(t, "\nicons="); cat_(t, ui_look.icons);
    cat_(t, "\nsol3="); cat_(t, ui_look.sol_draw3 ? "1" : "0"); cat_(t, "\nswlevel="); itoa_(ui_look.sw_level, n); cat_(t, n);
    cat_(t, "\npinmute="); cat_(t, ui_look.pin_mute ? "1" : "0");
    cat_(t, "\nalarm="); itoa_(ui_look.alarm_hm, n); cat_(t, n); cat_(t, "\nalarmon="); cat_(t, ui_look.alarm_on ? "1" : "0");
    cat_(t, "\nalarmday="); cat_(t, ui_look.alarm_daily ? "1" : "0"); cat_(t, "\nalarmradio="); cat_(t, ui_look.alarm_radio); cat_(t, "\nbright="); itoa_(ui_look.bright, n); cat_(t, n);
    cat_(t, "\nreversi="); itoa_(ui_look.rv_level, n); cat_(t, n); cat_(t, "\nchess="); itoa_(ui_look.ch_level, n); cat_(t, n); cat_(t, "\nwiki="); itoa_(ui_look.wiki_lang, n); cat_(t, n);
    cat_(t, "\nupdoff="); cat_(t, ui_look.upd_off ? "1" : "0"); { char d[12]; cat_(t, "\nupday="); itoa_((int)ui_look.upd_day, d); cat_(t, d); } cat_(t, "\nupnew="); cat_(t, ui_look.upd_new);
    cat_(t, "\nstyle="); itoa_(ui_look.style, n); cat_(t, n); cat_(t, "\ntheme="); cat_(t, ui_look.theme); cat_(t, "\ncolors="); theme_colors_write(t, ui_look.col_on, ui_look.col);
    cat_(t, "\nworld="); for (int i = 0; i < 5; i++) { if (i) cat_(t, ","); itoa_(ui_look.world[i], n); cat_(t, n); }
    cat_(t, "\nsaverwait="); itoa_(ui_look.saver_wait, n); cat_(t, n); cat_(t, "\nsaver="); cat_(t, ui_look.saver);
    cat_(t, "\nwelcome="); cat_(t, ui_look.welcome_off ? "0" : "1"); cat_(t, "\n");
    RtcTime r; plat_rtc(&r);
    u16 fd = r.ok && r.year >= 1980 ? (u16)((r.year - 1980) << 9 | r.month << 5 | r.day) : 0, ft = r.ok ? (u16)(r.hour << 11 | r.min << 5 | r.sec / 2) : 0;
    int ok = nl_sd() && fat_save(nl_cfg_dir(), "LOOK.CFG", t, (u32)strlen_(t), fd, ft);
    look_msg[0] = 0; cat_(look_msg, ok ? "Saved" : "Not saved: SD card?");
    if (!ok) sound_play(SND_ERROR);
}
static void look_load(void) {
    static char t[3072]; u32 got = 0;
    if (!nl_sd() || !cfg_read("LOOK.CFG", t, sizeof t - 1, &got)) return;
    t[got] = 0;
    for (char *l = t; *l;) {
        char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; if (e > l && e[-1] == '\r') e[-1] = 0;
        int v = 0; for (char *q = l; *q; q++) if (*q == '=') { for (char *z = q + 1; *z >= '0' && *z <= '9' && v < 10000000; z++) v = v * 10 + (*z - '0'); break; }
        if (!mem_cmp(l, "wall=", 5)) ui_look.wall = (u8)v; else if (!mem_cmp(l, "desk=", 5)) ui_look.desk = (u8)v;
        else if (!mem_cmp(l, "accent=", 7)) ui_look.accent = (u8)v; else if (!mem_cmp(l, "face=", 5)) ui_look.face = (u8)v;
        else if (!mem_cmp(l, "text=", 5)) ui_look.text = (u8)v; else if (!mem_cmp(l, "label=", 6)) ui_look.label = (u8)v;
        else if (!mem_cmp(l, "clock12=", 8)) ui_look.clock12 = (u8)(v != 0);
        else if (!mem_cmp(l, "user=", 5)) { int k = 0; for (; l[5 + k] && k < 23; k++) ui_look.user[k] = l[5 + k]; ui_look.user[k] = 0; }
        else if (!mem_cmp(l, "pic=", 4)) { int k = 0; for (; l[4 + k] && k < 127; k++) ui_look.pic[k] = l[4 + k]; ui_look.pic[k] = 0; }
        else if (!mem_cmp(l, "boot=", 5)) { int k = 0; for (; l[5 + k] && k < 127; k++) ui_look.boot[k] = l[5 + k]; ui_look.boot[k] = 0; }
        else if (!mem_cmp(l, "shut=", 5)) { int k = 0; for (; l[5 + k] && k < 127; k++) ui_look.shut[k] = l[5 + k]; ui_look.shut[k] = 0; }
        else if (!mem_cmp(l, "post=", 5)) ui_look.post_off = l[5] == '0';
        else if (!mem_cmp(l, "audio=", 6)) ui_look.audio = (u8)(v <= 2 ? v : 0);
        else if (!mem_cmp(l, "welcome=", 8)) ui_look.welcome_off = l[8] == '0';
        else if (!mem_cmp(l, "alarm=", 6)) ui_look.alarm_hm = (u16)(v % 1440);
        else if (!mem_cmp(l, "alarmon=", 8)) ui_look.alarm_on = (u8)(v != 0);
        else if (!mem_cmp(l, "alarmday=", 9)) ui_look.alarm_daily = (u8)(v != 0);
        else if (!mem_cmp(l, "alarmradio=", 11)) { int k = 0; for (; l[11 + k] && l[11 + k] != '\r' && k < 35; k++) ui_look.alarm_radio[k] = l[11 + k]; ui_look.alarm_radio[k] = 0; }
        else if (!mem_cmp(l, "world=", 6)) { const char *q = l + 6; for (int i = 0; i < 5 && *q; i++) { int w = 0; while (*q >= '0' && *q <= '9') { if (w < 1000) w = w * 10 + (*q - '0'); q++; } ui_look.world[i] = (u8)(w < 255 ? w : 255); if (*q == ',') q++; } }
        else if (!mem_cmp(l, "reversi=", 8)) ui_look.rv_level = (u8)(v & 3);
        else if (!mem_cmp(l, "chess=", 6)) ui_look.ch_level = (u8)(v & 3);
        else if (!mem_cmp(l, "wiki=", 5)) ui_look.wiki_lang = (u8)(v % 5);
        else if (!mem_cmp(l, "style=", 6)) ui_look.style = (u8)(v <= 2 ? v : 0);
        else if (!mem_cmp(l, "theme=", 6)) { int k = 0; for (; l[6 + k] && k < 31; k++) ui_look.theme[k] = l[6 + k]; ui_look.theme[k] = 0; }
        else if (!mem_cmp(l, "colors=", 7)) theme_colors_read(l + 7, &ui_look.col_on, ui_look.col);
        else if (!mem_cmp(l, "updoff=", 7)) ui_look.upd_off = l[7] == '1';
        else if (!mem_cmp(l, "upday=", 6)) { u32 d = 0; for (const char *q = l + 6; *q >= '0' && *q <= '9'; q++) d = d * 10 + (u32)(*q - '0'); ui_look.upd_day = d; }
        else if (!mem_cmp(l, "upnew=", 6)) { int k = 0; for (; l[6 + k] > ' ' && k < 15; k++) ui_look.upd_new[k] = l[6 + k]; ui_look.upd_new[k] = 0; }
        else if (!mem_cmp(l, "bright=", 7)) ui_look.bright = (u8)(v <= 4 ? v : 2);
        else if (!mem_cmp(l, "sol3=", 5)) ui_look.sol_draw3 = (u8)(v != 0);
        else if (!mem_cmp(l, "swlevel=", 8)) ui_look.sw_level = (u8)(v < 3 ? v : 0);
        else if (!mem_cmp(l, "pinmute=", 8)) ui_look.pin_mute = (u8)(v != 0);
        else if (!mem_cmp(l, "saverwait=", 10)) ui_look.saver_wait = (u8)(v < 6 ? v : 0);
        else if (!mem_cmp(l, "saver=", 6)) { int k = 0; for (; l[6 + k] && k < 127; k++) ui_look.saver[k] = l[6 + k]; ui_look.saver[k] = 0; }
        else if (!mem_cmp(l, "icons=", 6)) { int k = 0; for (; l[6 + k] && k < 255; k++) ui_look.icons[k] = l[6 + k]; ui_look.icons[k] = 0; }
        else if (!mem_cmp(l, "startico=", 9)) ui_look.startico = (u8)(v < 8 ? v : 0);
        else if (!mem_cmp(l, "startlbl=", 9)) { int k = 0; for (; l[9 + k] && k < 11; k++) ui_look.startlbl[k] = l[9 + k]; ui_look.startlbl[k] = 0; }
        *e = sv; l = *e ? e + 1 : e;
    }
    plat_brightness(ui_look.bright);
    ui_look_apply();
}
#define LOOK_ROWS 6
static u8 *look_field(int r) { UiLook *L = &ui_look; return r == 0 ? &L->wall : r == 1 ? &L->desk : r == 2 ? &L->accent : r == 3 ? &L->face : r == 4 ? &L->text : &L->label; }
static int look_count(int r) { static const u8 c[LOOK_ROWS] = { LOOK_WALLS, LOOK_DESKS, LOOK_ACCENTS, LOOK_FACES, LOOK_TEXTS, LOOK_LABELS }; return c[r]; }
static const char *look_value(int r) {
    int v = *look_field(r);
    switch (r) { case 0: return look_wall_names[v]; case 1: return look_desk_names[v]; case 2: return look_accent_names[v];
                 case 3: return look_face_names[v]; case 4: return look_text_names[v]; default: return look_label_names[v]; }
}
static void look_draw(int cx, int cy) {
    static const char *const lab[LOOK_ROWS] = { "Wallpaper", "Desktop colour", "Title bars", "Windows", "Window text", "Icon labels" };
    for (int r = 0; r < LOOK_ROWS; r++) {
        int y = cy + 20 + r * 18;
        gfx_text(cx + 8, y + 4, lab[r], C_TEXT);
        gfx_button(cx + 112, y, 16, 15, sys_hot == 10 + r * 2, "<");
        field(cx + 130, y, 116, 15, C_PAPER); gfx_textc(cx + 130, y + 4, 116, look_value(r), C_TEXT);
        gfx_button(cx + 248, y, 16, 15, sys_hot == 11 + r * 2, ">");
    }
    int y = cy + 20 + LOOK_ROWS * 18;
    gfx_text(cx + 8, y + 4, "Your name", C_TEXT);
    field(cx + 112, y, 152, 15, C_PAPER); gfx_text(cx + 116, y + 4, ui_look.user, C_TEXT);
    y += 18;
    gfx_text(cx + 8, y + 4, "Picture", C_TEXT);
    if (!look_scanned) look_scan();
    gfx_button(cx + 112, y, 16, 15, sys_hot == 33, "<");
    field(cx + 130, y, 116, 15, C_PAPER);
    { const char *nm = look_pick >= 0 ? look_pics[look_pick] : look_npics ? "(choose one)" : "(none found)"; const char *b = nm; for (const char *q = nm; *q; q++) if (*q == '/' && q[1]) b = q + 1;
      gfx_clip(cx + 131, y, 114, 15); gfx_textc(cx + 130, y + 4, 116, b, C_TEXT); gfx_noclip(); gfx_clip(cx, cy, 270, 196); }
    gfx_button(cx + 248, y, 16, 15, sys_hot == 34, ">");
    gfx_clip(cx + 8, y + 18, 256, 10);
    if (look_pick >= 0) gfx_text(cx + 8, y + 19, look_pics[look_pick], C_SHADOW);
    else gfx_text(cx + 8, y + 19, "Put PNG or JPG files in /wallpapers on the SD card", C_SHADOW);
    gfx_noclip(); gfx_clip(cx, cy, 270, 196);
    gfx_button(cx + 2, cy + 178, 60, 16, sys_hot == 32, "Defaults");
    gfx_button(cx + 66, cy + 178, 54, 16, sys_hot == 35, "Rescan");
    gfx_button(cx + 124, cy + 178, 66, 16, sys_hot == 36, "Themes...");
    gfx_text(cx + 196, cy + 182, look_msg, C_TEXT);
}
static void look_name_done(int ok) { (void)ok; ui_look_apply(); look_save(); }
void apps_save_look(void) { look_save(); }
void apps_theme_files(void);
static void look_press(int x, int y) {                     /* every change is saved at once */
    for (int r = 0; r < LOOK_ROWS; r++) {
        int ry = 20 + r * 18, n = look_count(r); u8 *f = look_field(r);
        if (in(x, y, 112, ry, 16, 15)) { sys_hot = 10 + r * 2; *f = (u8)((*f + n - 1) % n); }
        else if (in(x, y, 248, ry, 16, 15)) { sys_hot = 11 + r * 2; *f = (u8)((*f + 1) % n); }
        else continue;
        if (r == 0 && *f == 3 && !ui_look.pic[0]) {                  /* Picture: the first one found */
            if (!look_scanned) look_scan();
            if (look_npics) { look_pick = 0; int k = 0; for (; look_pics[0][k] && k < 127; k++) ui_look.pic[k] = look_pics[0][k]; ui_look.pic[k] = 0; }
            else if (last_pic_path[0]) { int k = 0; for (; last_pic_path[k] && k < 127; k++) ui_look.pic[k] = last_pic_path[k]; ui_look.pic[k] = 0; }
        }
        ui_look.col_on &= (u16)~(r == 1 ? 3 : r == 2 ? 12 : r == 3 ? 0x1F0 : r == 4 ? 0x200 : 0);   /* the theme's own colours give way */
        ui_draw_now(); ui_look_apply(); look_save(); return;
    }
    int y2 = 20 + LOOK_ROWS * 18;
    if (in(x, y, 112, y2, 152, 15)) { ui_keyboard("Your name", ui_look.user, 22, 0, look_name_done); return; }
    if ((in(x, y, 112, y2 + 18, 16, 15) || in(x, y, 248, y2 + 18, 16, 15)) && look_npics) {   /* choose a picture */
        int fwd = x >= 200; sys_hot = fwd ? 34 : 33;
        look_pick = look_pick < 0 ? 0 : (look_pick + (fwd ? 1 : look_npics - 1)) % look_npics;
        int k = 0; for (; look_pics[look_pick][k] && k < 127; k++) ui_look.pic[k] = look_pics[look_pick][k]; ui_look.pic[k] = 0;
        ui_look.wall = 3; look_msg[0] = 0; cat_(look_msg, "Loading the picture..."); ui_draw_now();
        ui_look_apply(); look_save(); return;
    }
    if (in(x, y, 2, 178, 60, 16)) {
        sys_hot = 32; UiLook *L = &ui_look; L->wall = L->desk = L->accent = L->face = L->text = L->label = L->style = 0; L->col_on = 0; L->pic[0] = 0;
        L->theme[0] = 0; look_pick = -1; ui_look_apply(); apps_theme_files(); look_save();
    }
    if (in(x, y, 124, 178, 66, 16)) { sys_hot = 36; ui_open(APP_THEMES, 0); return; }
    if (in(x, y, 66, 178, 54, 16)) { sys_hot = 35; look_scan(); look_msg[0] = 0; char t[8]; itoa_(look_npics, t); cat_(look_msg, t); cat_(look_msg, " found"); }
}
/* ---- Controls: live values; the C-stick chip's bytes are shown raw for now ---- */
static int ctl_reset;
static void ctl_draw(int cx, int cy) {
    Input in_; plat_input(&in_);
    PlatExtra e; plat_extra(&e);
    char b[64], t[12]; int y = cy + 22;
    static const char *const bn[12] = { "A", "B", "SELECT", "START", "Right", "Left", "Up", "Down", "R", "L", "X", "Y" };
    b[0] = 0; cat_(b, "Buttons: "); for (int i = 0; i < 12; i++) if (in_.held & (1u << i)) { cat_(b, bn[i]); cat_(b, " "); }
    gfx_text(cx + 8, y, b, C_TEXT); y += 12;
    b[0] = 0; cat_(b, "Circle Pad: "); itoa_(in_.cx, t); cat_(b, t); cat_(b, ", "); itoa_(in_.cy, t); cat_(b, t);
    gfx_text(cx + 8, y, b, C_TEXT); y += 12;
    b[0] = 0; cat_(b, "Stylus: "); if (in_.touch) { itoa_(in_.tx, t); cat_(b, t); cat_(b, ", "); itoa_(in_.ty, t); cat_(b, t); } else cat_(b, "-");
    gfx_text(cx + 8, y, b, C_TEXT); y += 12;
    b[0] = 0; cat_(b, "3D slider: "); itoa_(e.slider3d, t); cat_(b, t); cat_(b, "/255, depth "); itoa_(ui_depth3d(), t); cat_(b, t);
    gfx_text(cx + 8, y, b, C_TEXT);
    { extern int ui_3d_test; gfx_button(cx + 196, y - 4, 66, 15, ui_3d_test, ui_3d_test ? "3D test off" : "3D test"); }
    y += 18;
    gfx_text(cx + 8, y, "C-stick, ZL, ZR (New 3DS):", C_TEXT);
    if (e.ok) { b[0] = 0; itoa_(EXTRA_CX(e), t); cat_(b, t); cat_(b, ", "); itoa_(EXTRA_CY(e), t); cat_(b, t);
                if (e.raw[1] & EXTRA_ZL) cat_(b, " ZL"); if (e.raw[1] & EXTRA_ZR) cat_(b, " ZR"); gfx_text(cx + 172, y, b, RGB(40, 130, 60)); }
    y += 12;
    static u8 lo[16], hi[16]; static int have;
    if (!e.ok) { gfx_text(cx + 16, y, "the C-stick chip doesn't answer", RGB(170, 40, 30)); return; }
    if (!have || ctl_reset) { for (int i = 0; i < 16; i++) lo[i] = hi[i] = e.raw[i]; have = 1; ctl_reset = 0; }
    for (int i = 0; i < 16; i++) { if (e.raw[i] < lo[i]) lo[i] = e.raw[i]; if (e.raw[i] > hi[i]) hi[i] = e.raw[i]; }
    static const char hx[] = "0123456789ABCDEF";
    for (int row = 0; row < 2; row++) {                   /* now: 16 bytes; under each, the lowest-highest seen */
        b[0] = 0; cat_(b, row ? "8-15: " : "0-7:  ");
        for (int i = row * 8; i < row * 8 + 8; i++) { char h[4] = { hx[e.raw[i] >> 4], hx[e.raw[i] & 15], ' ', 0 }; cat_(b, h); }
        gfx_text(cx + 8, y, b, RGB(40, 90, 180)); y += 10;
        b[0] = 0; cat_(b, "seen: ");
        for (int i = row * 8; i < row * 8 + 8; i++) { char h[4] = { lo[i] == hi[i] ? '.' : hx[(hi[i] - lo[i]) >> 4], lo[i] == hi[i] ? '.' : hx[(hi[i] - lo[i]) & 15], ' ', 0 }; cat_(b, h); }
        gfx_text(cx + 8, y, b, C_SHADOW); y += 12;
    }
    gfx_button(cx + 196, y - 2, 66, 15, 0, "Reset");
    gfx_text(cx + 8, y, "Reset also takes the C-stick's", C_SHADOW); y += 10;
    gfx_text(cx + 8, y, "position now as its centre.", C_SHADOW);
}
/* ---- Clock: the analogue clock, the date, and the taskbar clock's format ---- */
extern int ct_panel; void ct_draw(int x, int y); int ct_press(int x, int y, int px, int py); void ct_release(void); int ct_live(void);
static const char *const ct_names[5] = { "Date", "Alarm", "Timer", "Stopwatch", "World" };
static const s16 ct_bx[5] = { 8, 54, 104, 154, 216 }, ct_bw[5] = { 44, 48, 48, 60, 48 };
static void clock_tab_draw(int cx, int cy) {
    clk_draw(cx + 6, cy + 22);
    for (int i = 0; i < 5; i++) gfx_button(cx + ct_bx[i], cy + 156, ct_bw[i], 15, ct_panel == i, ct_names[i]);
    if (ct_panel) {
        ct_draw(cx + 146, cy + 22);
        gfx_text(cx + 8, cy + 180, "Taskbar clock:", C_TEXT);
        gfx_button(cx + 196, cy + 176, 70, 16, sys_hot == 40, ui_look.clock12 ? "12-hour" : "24-hour");
        return;
    }
    RtcTime t; plat_rtc(&t);
    static const char *const wd[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char *const mo[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
    int x = cx + 146, y = cy + 34;
    if (t.ok) {
        int m = t.month, yr = t.year; if (m < 3) { m += 12; yr--; }
        int w = (t.day + 13 * (m + 1) / 5 + yr + yr / 4 - yr / 100 + yr / 400 + 6) % 7;   /* Zeller: 0 = Sunday */
        char b[32] = "";
        if (ui_look.clock12) { int h = t.hour % 12; if (!h) h = 12; char n[4]; itoa_(h, n); cat_(b, n); cat_(b, ":"); two(b, t.min); cat_(b, t.hour < 12 ? " am" : " pm"); }
        else { two(b, t.hour); cat_(b, ":"); two(b, t.min); }
        gfx_text2x(x, y, b, C_TEXT); y += 24;
        gfx_text(x, y, wd[w], C_TEXT); y += 12;
        b[0] = 0; char n[8]; itoa_(t.day, n); cat_(b, n); cat_(b, " "); cat_(b, t.month >= 1 && t.month <= 12 ? mo[t.month - 1] : "?"); gfx_text(x, y, b, C_TEXT); y += 12;
        itoa_(t.year, n); gfx_text(x, y, n, C_TEXT); y += 20;
    } else { gfx_text(x, y, "The clock can't be read", C_TEXT); y += 20; }
    u32 up = ui_uptime_s(); char u[32] = "Up for "; two(u, up / 3600); cat_(u, ":"); two(u, up / 60 % 60); cat_(u, ":"); two(u, up % 60);
    gfx_text(x, y, u, C_SHADOW);
    gfx_text(cx + 8, cy + 180, "Taskbar clock:", C_TEXT);
    gfx_button(cx + 196, cy + 176, 70, 16, sys_hot == 40, ui_look.clock12 ? "12-hour" : "24-hour");
    gfx_text(cx + 100, cy + 180, "tap to change ->", C_SHADOW);
}

/* ---- Screens: the startup and shutdown pictures, the Start button ---- */
static const char *const start_icons[8] = { "Sun", "Computer", "Folder", "Globe", "Inbox", "Network", "None", "Your picture" };
static int scr_index(const char *path) {                      /* -1: Halcyon's own screen */
    if (!path[0]) return -1;
    for (int i = 0; i < look_npics; i++) if (!mem_cmp(look_pics[i], path, strlen_(path) + 1)) return i;
    return -1;
}
static const char *scr_name(const char *path) {
    if (!path[0]) return "Halcyon";
    const char *b = path; for (const char *q = path; *q; q++) if (*q == '/' && q[1]) b = q + 1;
    return b;
}
static int cy_sys;
static void scr_row(int cx, int y, const char *label, const char *value, int hot, int show) {
    gfx_text(cx + 8, y + 4, label, C_TEXT);
    gfx_button(cx + 76, y, 16, 15, sys_hot == hot, "<");
    field(cx + 94, y, 112, 15, C_PAPER);
    gfx_clip(cx + 95, y, 110, 15); gfx_textc(cx + 94, y + 4, 112, value, C_TEXT); gfx_noclip(); gfx_clip(cx, cy_sys, 270, 196);
    gfx_button(cx + 208, y, 16, 15, sys_hot == hot + 1, ">");
    if (show) gfx_button(cx + 228, y, 38, 15, sys_hot == hot + 2, "Show");
}
static void scr_draw(int cx, int cy) {
    if (!look_scanned) look_scan();
    cy_sys = cy;
    scr_row(cx, cy + 20, "Startup", scr_name(ui_look.boot), 50, 1);
    scr_row(cx, cy + 37, "Shutdown", scr_name(ui_look.shut), 53, 1);
    scr_row(cx, cy + 54, "Start icon", start_icons[ui_look.startico & 7], 56, 0);
    gfx_text(cx + 8, cy + 75, "Start text", C_TEXT);
    field(cx + 76, cy + 71, 148, 15, C_PAPER); gfx_text(cx + 80, cy + 75, ui_look.startlbl[0] ? ui_look.startlbl : "Start", C_TEXT);
    gfx_button(cx + 228, cy + 71, 38, 15, sys_hot == 59, "Reset");
    gfx_text(cx + 8, cy + 92, "Hardware", C_TEXT);
    gfx_button(cx + 76, cy + 88, 148, 15, sys_hot == 60, ui_look.post_off ? "Hardware check: off" : "Hardware check: on");
    scr_row(cx, cy + 106, "Saver", saver_choice_name(saver_choice_of(ui_look.saver)), 61, 1);
    scr_row(cx, cy + 123, "Wait", saver_wait_name(), 64, 0);
    static const char *const bright_names[5] = { "Dim", "Low", "Normal", "Bright", "Brightest" };
    scr_row(cx, cy + 140, "Brightness", bright_names[ui_look.bright % 5], 66, 0);
    gfx_text(cx + 8, cy + 159, "Pictures: /halcyon/screens (400 x 240);", C_SHADOW);
    gfx_text(cx + 8, cy + 168, "savers: GIFs in /halcyon/screensavers.", C_SHADOW);
    gfx_button(cx + 2, cy + 178, 60, 16, sys_hot == 35, "Rescan");
    gfx_text(cx + 70, cy + 182, look_msg, C_TEXT);
}
static void scr_cycle(char *path, int fwd) {
    if (!look_scanned) look_scan();
    if (!look_npics) { look_msg[0] = 0; cat_(look_msg, "No pictures found on the card"); return; }
    int i = scr_index(path), n = look_npics + 1;                 /* -1 (Halcyon's own) is one of the choices */
    i = ((i + 1) + (fwd ? 1 : n - 1)) % n - 1;
    if (i < 0) path[0] = 0; else { int k = 0; for (; look_pics[i][k] && k < 127; k++) path[k] = look_pics[i][k]; path[k] = 0; }
    look_msg[0] = 0; look_save();
}
static void scr_label_done(int ok) { (void)ok; look_save(); ui_dirty(); }
static void scr_press(int x, int y) {
    if (in(x, y, 76, 20, 16, 15)) { sys_hot = 50; scr_cycle(ui_look.boot, 0); }
    else if (in(x, y, 208, 20, 16, 15)) { sys_hot = 51; scr_cycle(ui_look.boot, 1); }
    else if (in(x, y, 228, 20, 38, 15)) { sys_hot = 52; ui_preview_screen(0); }
    else if (in(x, y, 76, 37, 16, 15)) { sys_hot = 53; scr_cycle(ui_look.shut, 0); }
    else if (in(x, y, 208, 37, 16, 15)) { sys_hot = 54; scr_cycle(ui_look.shut, 1); }
    else if (in(x, y, 228, 37, 38, 15)) { sys_hot = 55; ui_preview_screen(1); }
    else if (in(x, y, 76, 54, 16, 15)) { sys_hot = 56; ui_look.startico = (u8)((ui_look.startico + 7) & 7); look_save(); }
    else if (in(x, y, 208, 54, 16, 15)) { sys_hot = 57; ui_look.startico = (u8)((ui_look.startico + 1) & 7); look_save(); }
    else if (in(x, y, 76, 71, 148, 15)) ui_keyboard("Start button text", ui_look.startlbl, 10, 0, scr_label_done);
    else if (in(x, y, 228, 71, 38, 15)) { sys_hot = 59; ui_look.startlbl[0] = 0; look_save(); }
    else if (in(x, y, 76, 88, 148, 15)) { sys_hot = 60; ui_look.post_off = !ui_look.post_off; look_save(); }
    else if (in(x, y, 76, 106, 16, 15) || in(x, y, 208, 106, 16, 15)) {          /* the screen saver */
        int n = saver_count(), i = saver_choice_of(ui_look.saver); sys_hot = x < 150 ? 61 : 62;
        i = (i + (x < 150 ? n - 1 : 1)) % n; saver_set_choice(i); look_save();
    }
    else if (in(x, y, 228, 106, 38, 15)) { sys_hot = 63; saver_begin(); }
    else if (in(x, y, 76, 123, 16, 15)) { sys_hot = 64; ui_look.saver_wait = (u8)((ui_look.saver_wait + 5) % 6); look_save(); }
    else if (in(x, y, 208, 123, 16, 15)) { sys_hot = 65; ui_look.saver_wait = (u8)((ui_look.saver_wait + 1) % 6); look_save(); }
    else if (in(x, y, 76, 140, 16, 15)) { sys_hot = 66; if (ui_look.bright) ui_look.bright--; plat_brightness(ui_look.bright); look_save(); }
    else if (in(x, y, 208, 140, 16, 15)) { sys_hot = 67; if (ui_look.bright < 4) ui_look.bright++; plat_brightness(ui_look.bright); look_save(); }
    else if (in(x, y, 2, 178, 60, 16)) { sys_hot = 35; look_scan(); saver_scan(); look_msg[0] = 0; char t[8]; itoa_(look_npics, t); cat_(look_msg, t); cat_(look_msg, " pictures found"); }
    ui_dirty();
}
/* ---- the window ---- */
static void sys_win_draw(int cx, int cy) {
    gfx_fill(cx, cy, 270, 196, C_FACE);
    for (int i = 0; i < SYS_TABS; i++) {
        int tx = cx + 2 + i * TAB_W, sel = i == sys_tab;
        gfx_fill(tx, cy + (sel ? 0 : 2), TAB_W - 1, sel ? 15 : 13, sel ? C_FACE : C_LIGHT);
        gfx_rect(tx, cy + (sel ? 0 : 2), TAB_W - 1, sel ? 15 : 13, C_SHADOW);
        gfx_textc(tx, cy + (sel ? 4 : 5), TAB_W - 1, sys_tabs[i], C_TEXT);
    }
    gfx_hline(cx, cy + 15, 270, C_SHADOW);
    ui_live_redraw = sys_tab == TAB_CONTROLS || (sys_tab == TAB_CLOCK && ct_live());
    if (sys_tab == TAB_ABOUT) sys_draw(cx, cy + 14);
    else if (sys_tab == TAB_LOOK) look_draw(cx, cy);
    else if (sys_tab == TAB_SCREENS) scr_draw(cx, cy);
    else if (sys_tab == TAB_CONTROLS) ctl_draw(cx, cy);
    else clock_tab_draw(cx, cy);
}
static void sys_win_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    if (y < 15) { int t = (x - 2) / TAB_W; if (t >= 0 && t < SYS_TABS) { sys_tab = t; sound_play(SND_CLICK); } return; }
    if (sys_tab != TAB_ABOUT) crash_armed = 0;
#ifdef HALCYON_APP
    if (sys_tab == TAB_ABOUT) return;
#endif
    if (sys_tab == TAB_ABOUT) { if (in(x, y, 10, 176, 96, 15)) { crash_armed = 0; ui_open(APP_UPDATE, 0); return; } if (in(x, y, 188, 176, 74, 15)) crash_test(); else if (in(x, y, 110, 176, 74, 15)) freeze_test(); else crash_armed = 0; return; }
    if (sys_tab == TAB_CLOCK && in(x, y, 196, 176, 70, 16)) { sys_hot = 40; ui_look.clock12 = !ui_look.clock12; ui_look_apply(); look_save(); return; }
    if (sys_tab == TAB_CLOCK && y >= 156 && y < 171) for (int i = 0; i < 5; i++) if (x >= ct_bx[i] && x < ct_bx[i] + ct_bw[i]) { ct_panel = i; sound_play(SND_CLICK); return; }
    if (sys_tab == TAB_CLOCK && ct_panel && ct_press(x, y, 146, 22)) return;
    if (sys_tab == TAB_LOOK) look_press(x, y);
    else if (sys_tab == TAB_SCREENS) scr_press(x, y);
    else if (sys_tab == TAB_CONTROLS && in(x, y, 196, 54, 66, 15)) { extern int ui_3d_test; ui_3d_test = !ui_3d_test; sound_play(SND_CLICK); }
    else if (sys_tab == TAB_CONTROLS && in(x, y, 196, 130, 66, 15)) { ctl_reset = 1; plat_cstick_center(); sound_play(SND_CLICK); }
}
static void sys_win_release(void) { sys_hot = -1; ct_release(); }
static void sys_win_open(int arg) { if (arg >= 100) sys_tab = arg - 100; }
static void sys_tick(void) { if (sys_tab == TAB_CLOCK) ui_dirty(); }
static void sys_win_close(void) { extern int ui_3d_test; ui_live_redraw = 0; ui_3d_test = 0; }
static const App app_system = { "System", icon_system, 270, 196, sys_win_open, sys_win_draw, sys_win_press, 0, sys_win_release, sys_tick, 0, sys_win_close };
extern const App app_video;
/* ============================== Screenshots ============================== */
/* L + R: both screens as one picture, /Screenshots/SCR0001.PNG ... (an uncompressed PNG: 400 x 480) */
static u32 crc_tab[256];
static u32 png_crc(u32 c, const u8 *p, u32 n) {
    if (!crc_tab[1]) for (u32 i = 0; i < 256; i++) { u32 v = i; for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; crc_tab[i] = v; }
    for (u32 i = 0; i < n; i++) c = crc_tab[(c ^ p[i]) & 255] ^ (c >> 8);
    return c;
}
static u8 *png_chunk(u8 *o, const char *type, const u8 *data, u32 n) {
    o[0] = (u8)(n >> 24); o[1] = (u8)(n >> 16); o[2] = (u8)(n >> 8); o[3] = (u8)n;
    memcpy(o + 4, type, 4); if (data != o + 8) memmove(o + 8, data, n);
    u32 c = ~png_crc(0xFFFFFFFFu, o + 4, n + 4); u8 *e = o + 8 + n;
    e[0] = (u8)(c >> 24); e[1] = (u8)(c >> 16); e[2] = (u8)(c >> 8); e[3] = (u8)c;
    return e + 4;
}
void apps_screenshot(void) {
    if (!nl_sd()) { ui_notify("Screenshot: no SD card", 0, 4000); sound_play(SND_ERROR); return; }
    FatEnt e; u16 fd, ft; fat_now(&fd, &ft);
    if (!fat_stat("/Screenshots", &e) && !fat_mkdir("/", "Screenshots", fd, ft)) { ui_notify("Screenshot: can't make /Screenshots", 0, 4000); sound_play(SND_ERROR); return; }
    char name[16] = "", path[40]; int n = 1;
    for (; n < 10000; n++) { name[0] = 0; cat_(name, "SCR"); char t[8]; itoa_(n, t); for (int z = strlen_(t); z < 4; z++) cat_(name, "0"); cat_(name, t); cat_(name, ".PNG");
                             path[0] = 0; cat_(path, "/Screenshots/"); cat_(path, name); if (!fat_stat(path, &e)) break; }
    u32 hs; u8 *h = plat_heap(&hs), *raw = h + (16u << 20), *out = h + (20u << 20);
    u32 len = png_write(gfx_fb, VW, VH, VW, raw, out);
    if (fat_save("/Screenshots", name, out, len, fd, ft)) { char m[48] = "Screenshot saved: "; cat_(m, name); ui_notify(m, 1, 4000); sound_play(SND_CLICK); }
    else { char m[64] = "Screenshot not saved: "; cat_(m, fat_write_error()); ui_notify(m, 0, 5000); sound_play(SND_ERROR); }
}
/* an RGB565 picture as an (uncompressed) PNG; raw: scratch of (w*3+1)*h bytes. Returns the size. */
u32 png_write(const u16 *px, int W, int H, int stride, u8 *raw, u8 *out) {
    u32 rl = (u32)W * 3 + 1, rawn = rl * (u32)H;
    for (int y = 0; y < H; y++) {                    /* rows: filter 0, then RGB */
        u8 *r = raw + (u32)y * rl; *r++ = 0;
        for (int x = 0; x < W; x++) { u16 c = px[y * stride + x]; int R = c >> 11, G = (c >> 5) & 63, B = c & 31;
            *r++ = (u8)(R << 3 | R >> 2); *r++ = (u8)(G << 2 | G >> 4); *r++ = (u8)(B << 3 | B >> 2); }
    }
    u8 *o = out; memcpy(o, "\x89PNG\r\n\x1a\n", 8); o += 8;
    u8 ihdr[13] = { 0, 0, (u8)(W >> 8), (u8)W, 0, 0, (u8)(H >> 8), (u8)H, 8, 2, 0, 0, 0 };
    o = png_chunk(o, "IHDR", ihdr, 13);
    u8 *z = o + 8, *zs = z; *z++ = 0x78; *z++ = 0x01;     /* zlib, stored blocks */
    u32 a1 = 1, a2 = 0;
    for (u32 i = 0; i < rawn; ) {
        u32 k = rawn - i > 65535 ? 65535 : rawn - i;
        *z++ = (u8)(i + k == rawn); *z++ = (u8)k; *z++ = (u8)(k >> 8); *z++ = (u8)~k; *z++ = (u8)(~k >> 8);
        memcpy(z, raw + i, k);
        for (u32 j = 0; j < k; j++) { a1 += z[j]; if (a1 >= 65521) a1 -= 65521; a2 += a1; if (a2 >= 65521) a2 -= 65521; }
        z += k; i += k;
    }
    u32 ad = a2 << 16 | a1; *z++ = (u8)(ad >> 24); *z++ = (u8)(ad >> 16); *z++ = (u8)(ad >> 8); *z++ = (u8)ad;
    o = png_chunk(o, "IDAT", zs, (u32)(z - zs));
    o = png_chunk(o, "IEND", o, 0);
    return (u32)(o - out);
}

/* ============================= Recycle Bin ============================= */
/* Deleting on the SD card hides the file or folder where it is (FAT's hidden flag) and notes it in
 * RECYCLE.TXT; Restore clears the flag, Empty erases for good. Nothing moves, so long names stay. */
#define RB_MAX 100
typedef struct { char path[164]; u32 size; u8 dir; char when[18]; } RbEnt;
static RbEnt rb[RB_MAX]; static int rb_n, rb_sel = -1, rb_top, rb_hot = -1, rb_armed;
static char rb_msg[80];
static char rb_txt[RB_MAX * 200];
static void rb_load(void) {
    rb_n = 0; u32 got = 0;
    if (!nl_sd() || !cfg_read("RECYCLE.TXT", rb_txt, sizeof rb_txt - 1, &got)) return;
    rb_txt[got] = 0;
    for (char *l = rb_txt; *l && rb_n < RB_MAX;) {
        char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0; if (e > l && e[-1] == '\r') e[-1] = 0;
        if (l[0] == '0' || l[0] == '1') {                         /* dir|size|when|path */
            RbEnt *r = &rb[rb_n]; char *f[4]; int nf = 0; f[nf++] = l;
            for (char *q = l; *q && nf < 4; q++) if (*q == '|') { *q = 0; f[nf++] = q + 1; }
            if (nf == 4 && f[3][0] == '/') {
                r->dir = f[0][0] == '1'; r->size = 0; for (char *z = f[1]; *z >= '0' && *z <= '9'; z++) r->size = r->size * 10 + (u32)(*z - '0');
                int k = 0; for (; f[2][k] && k < 17; k++) r->when[k] = f[2][k]; r->when[k] = 0;
                k = 0; for (; f[3][k] && k < 163; k++) r->path[k] = f[3][k]; r->path[k] = 0;
                rb_n++;
            }
        }
        *e = sv; l = *e ? e + 1 : e;
    }
}
static int rb_save(void) {
    rb_txt[0] = 0; char n[12];
    cat_(rb_txt, "# Halcyon Recycle Bin: things deleted in Files. They are still on the card, hidden,\n# until the bin is emptied. dir|size|deleted|path\n");
    for (int i = 0; i < rb_n; i++) {
        cat_(rb_txt, rb[i].dir ? "1|" : "0|"); itoa_((int)rb[i].size, n); cat_(rb_txt, n); cat_(rb_txt, "|");
        cat_(rb_txt, rb[i].when); cat_(rb_txt, "|"); cat_(rb_txt, rb[i].path); cat_(rb_txt, "\n");
    }
    RtcTime r; plat_rtc(&r);
    u16 fd = r.ok && r.year >= 1980 ? (u16)((r.year - 1980) << 9 | r.month << 5 | r.day) : 0, ft = r.ok ? (u16)(r.hour << 11 | r.min << 5 | r.sec / 2) : 0;
    return fat_save(nl_cfg_dir(), "RECYCLE.TXT", rb_txt, (u32)strlen_(rb_txt), fd, ft);
}
static int ieq_(const char *a, const char *b) { while (*a && (*a | 32) == (*b | 32)) a++, b++; return !*a && !*b; }
/* Files > Delete: 1 = in the bin; msg says what happened either way */
static int recycle_put(const char *path, u32 size, int dir, char *msg) {
    msg[0] = 0;
    if (ieq_(path, "/halcyon") || ieq_(path, "/halcyon/RECYCLE.TXT") || ieq_(path, "/RECYCLE.TXT")) { cat_(msg, "Halcyon needs this one - it stays"); return 0; }
    if (strlen_(path) > 163) { cat_(msg, "Can't delete: it is too many folders deep"); return 0; }
    if (nl_sd()) rb_load();                                /* (the list on the card: it may not have been read yet) */
    if (rb_n >= RB_MAX) { cat_(msg, "The Recycle Bin is full - empty it first"); return 0; }
    if (!fat_hide(path, 1)) { cat_(msg, "Can't delete: "); cat_(msg, fat_write_error()); return 0; }
    RbEnt *e = &rb[rb_n]; int k = 0; for (; path[k] && k < 163; k++) e->path[k] = path[k]; e->path[k] = 0;
    e->size = size; e->dir = (u8)dir; e->when[0] = 0;
    RtcTime t; plat_rtc(&t);
    if (t.ok) { char y[8]; itoa_(t.year, y); cat_(e->when, y); cat_(e->when, "-"); two(e->when, t.month); cat_(e->when, "-"); two(e->when, t.day);
                cat_(e->when, " "); two(e->when, t.hour); cat_(e->when, ":"); two(e->when, t.min); }
    rb_n++;
    if (!rb_save()) { rb_n--; fat_hide(path, 0); cat_(msg, "Can't write RECYCLE.TXT: "); cat_(msg, fat_write_error()); return 0; }
    cat_(msg, "Moved to the Recycle Bin"); rb_sel = -1; ui_dirty();
    return 1;
}
static const char *rb_base(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/') b = p + 1; return b; }
static void rb_drop(int i) { for (int k = i; k + 1 < rb_n; k++) rb[k] = rb[k + 1]; rb_n--; if (rb_sel >= rb_n) rb_sel = rb_n - 1; }
static void rb_restore(void) {
    rb_armed = 0;
    if (rb_sel < 0 || rb_sel >= rb_n) { rb_msg[0] = 0; cat_(rb_msg, "Pick something to restore"); return; }
    rb_msg[0] = 0;
    if (fat_hide(rb[rb_sel].path, 0)) { cat_(rb_msg, "Restored to "); cat_(rb_msg, rb[rb_sel].path); rb_drop(rb_sel); sound_play(SND_DING); }
    else {
        const char *e = fat_write_error();
        if (e[0] == 'n') { cat_(rb_msg, "It isn't on the card any more"); rb_drop(rb_sel); }   /* "not in the Recycle Bin" */
        else { cat_(rb_msg, "Can't restore: "); cat_(rb_msg, e); sound_play(SND_ERROR); return; }
    }
    rb_save(); ui_dirty();
}
static int rb_erase(int i) { if (!fat_erase(rb[i].path, 1) && mem_cmp(fat_write_error(), "not found", 10)) return 0; rb_drop(i); return 1; }   /* 0: still on the card, and in the list */
static void rb_delete(void) {
    if (rb_sel < 0 || rb_sel >= rb_n) { rb_msg[0] = 0; cat_(rb_msg, "Pick something to delete"); rb_armed = 0; return; }
    if (rb_armed != 1) { rb_armed = 1; rb_msg[0] = 0; cat_(rb_msg, "Tap Delete again to erase it for good"); return; }
    rb_armed = 0; rb_msg[0] = 0;
    if (rb_erase(rb_sel)) { rb_save(); cat_(rb_msg, "Erased"); } else { cat_(rb_msg, "Not erased: "); cat_(rb_msg, fat_write_error()); sound_play(SND_ERROR); }
    ui_dirty();
}
static void rb_empty(void) {
    if (!rb_n) { rb_msg[0] = 0; cat_(rb_msg, "The Recycle Bin is already empty"); rb_armed = 0; return; }
    if (rb_armed != 2) { char t[12]; itoa_(rb_n, t); rb_armed = 2; rb_msg[0] = 0; cat_(rb_msg, "Tap Empty again to erase "); cat_(rb_msg, t); cat_(rb_msg, rb_n == 1 ? " item" : " items"); return; }
    rb_armed = 0; rb_msg[0] = 0; cat_(rb_msg, "Emptying..."); ui_draw_now();
    int kept = 0; for (int i = rb_n - 1; i >= 0; i--) if (!rb_erase(i)) kept++;
    rb_save(); rb_sel = -1; rb_top = 0; rb_msg[0] = 0;
    if (kept) { char t[12]; itoa_(kept, t); cat_(rb_msg, "Not erased ("); cat_(rb_msg, fat_write_error()[0] ? fat_write_error() : "card error"); cat_(rb_msg, "): "); cat_(rb_msg, t); sound_play(SND_ERROR); }
    else { cat_(rb_msg, "The Recycle Bin is empty"); sound_play(SND_DING); }
    ui_dirty();
}
#define RB_W 240
#define RB_H 150
#define RB_ROWS 8
static void rb_open(int arg) { (void)arg; rb_load(); rb_sel = -1; rb_top = 0; rb_armed = 0; rb_msg[0] = 0; }
static void rb_draw(int cx, int cy) {
    gfx_fill(cx, cy, RB_W, RB_H, C_FACE);
    int lx = cx + 2, ly = cy + 2, lw = RB_W - 18, lh = RB_ROWS * 12 + 4;
    field(lx, ly, lw, lh, C_PAPER);
    for (int r = 0; r < RB_ROWS && rb_top + r < rb_n; r++) {
        int i = rb_top + r, y = ly + 3 + r * 12; u16 c = i == rb_sel ? C_WHITE : C_TEXT;
        if (i == rb_sel) gfx_fill(lx + 2, y - 1, lw - 4, 12, C_SEL);
        gfx_clip(lx + 2, y - 1, lw - 4, 12);
        gfx_icon(lx + 3, y - 3, rb[i].dir ? icon_folder : icon_doc);
        gfx_clip(lx + 2, y - 1, 104, 12); gfx_text(lx + 22, y + 1, rb_base(rb[i].path), c);
        char from[164]; int k = 0; for (; rb[i].path[k]; k++) from[k] = rb[i].path[k]; from[k] = 0;
        char *b = (char *)rb_base(from); if (b > from + 1) b[-1] = 0; else b[0] = 0;
        if (!from[0] || (from[0] == '/' && !from[1])) { from[0] = '/'; from[1] = 0; }
        gfx_clip(lx + 108, y - 1, 74, 12); gfx_text(lx + 108, y + 1, from, i == rb_sel ? C_WHITE : C_SHADOW);
        gfx_noclip(); gfx_clip(cx, cy, RB_W, RB_H);
        if (!rb[i].dir) { char t[16]; u32 sz = rb[i].size; if (sz >= 10240) { itoa_((int)(sz / 1024), t); cat_(t, "K"); } else itoa_((int)sz, t); gfx_text(lx + lw - 4 - gfx_textw(t), y + 1, t, c); }
    }
    if (!rb_n) { gfx_icon_scaled(lx + lw / 2 - 16, ly + 24, icon_recycle, 2); gfx_textc(lx, ly + 64, lw, "The Recycle Bin is empty", C_SHADOW); }
    int sx = cx + RB_W - 14;
    gfx_button(sx, ly, 12, lh / 2, 0, 0); gfx_button(sx, ly + lh / 2, 12, lh - lh / 2, 0, 0);
    for (int k = 0; k < 4; k++) { gfx_hline(sx + 6 - k, ly + lh / 4 - 2 + k, 2 * k + 1, C_TEXT); gfx_hline(sx + 6 - k, ly + lh * 3 / 4 + 2 - k, 2 * k + 1, C_TEXT); }
    int by = cy + lh + 6;
    gfx_button(cx + 2, by, 56, 15, rb_hot == 0, "Restore");
    gfx_button(cx + 62, by, 52, 15, rb_hot == 1 || rb_armed == 1, "Delete");
    gfx_button(cx + 118, by, 52, 15, rb_hot == 2 || rb_armed == 2, "Empty");
    gfx_clip(cx + 2, by + 18, RB_W - 4, 26);
    if (rb_msg[0]) gfx_text(cx + 4, by + 20, rb_msg, C_TEXT);
    else if (rb_sel >= 0 && rb_sel < rb_n) { char t[60] = "Deleted "; cat_(t, rb[rb_sel].when[0] ? rb[rb_sel].when : "(time unknown)"); gfx_text(cx + 4, by + 20, t, C_TEXT); }
    { char t[48]; u32 tot = 0; for (int i = 0; i < rb_n; i++) tot += rb[i].size / 1024;
      itoa_(rb_n, t); cat_(t, rb_n == 1 ? " item, " : " items, "); char k[12]; itoa_((int)tot, k); cat_(t, k); cat_(t, " KB of files");
      gfx_text(cx + 4, by + 31, t, C_SHADOW); }
    gfx_noclip();
}
static void rb_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    int lw = RB_W - 18, lh = RB_ROWS * 12 + 4, by = lh + 6;
    if (in(x, y, RB_W - 14, 2, 12, lh / 2)) { rb_top -= RB_ROWS - 1; if (rb_top < 0) rb_top = 0; return; }
    if (in(x, y, RB_W - 14, 2 + lh / 2, 12, lh / 2)) { if (rb_top + RB_ROWS < rb_n) rb_top += RB_ROWS - 1; return; }
    if (in(x, y, 4, 5, lw - 4, RB_ROWS * 12)) { int i = rb_top + (y - 5) / 12; rb_sel = i < rb_n ? i : -1; rb_armed = 0; rb_msg[0] = 0; return; }
    if (in(x, y, 2, by, 56, 15)) { rb_hot = 0; rb_restore(); }
    else if (in(x, y, 62, by, 52, 15)) { rb_hot = 1; rb_delete(); }
    else if (in(x, y, 118, by, 52, 15)) { rb_hot = 2; rb_empty(); }
}
static void rb_release(void) { rb_hot = -1; }
static void rb_scroll(int dx, int dy) { (void)dx; static int acc; acc += dy; while (acc >= 12) { acc -= 12; if (rb_top + RB_ROWS < rb_n) rb_top++; } while (acc <= -12) { acc += 12; if (rb_top > 0) rb_top--; } }
const App app_recycle = { "Recycle Bin", icon_recycle, RB_W, RB_H, rb_open, rb_draw, rb_press, 0, rb_release, 0, 0, 0, rb_scroll };

/* ====================== custom icons and sounds ======================== */
/* Pictures in /halcyon/icons (or /icons) named after an app replace its icon: PNG, ICO, BMP, GIF, JPG.
 * WAV files in /halcyon/sounds (or /sounds) named like the sound scheme's replace those sounds. */
static u16 cic[NAPPS + 2][32 * 32];            /* then: the Recycle Bin when it has things in it, the Start button */
static u8 cic_have[NAPPS + 2];
static const char *const icon_names[NAPPS + 2][4] = {
    { "SYSTEM", "COMPUTER", "MYCOMP", "MY COMPUTER" }, { "FILES", "FOLDER", "EXPLORER", 0 }, { "NOTES", "INBOX", "NOTEPAD", "READER" },
    { "ABACUS", "CALC", "CALCULATOR", 0 }, { "SKETCH", "PAINT", 0, 0 }, { "SWEEPER", "MINES", 0, 0 },
    { "WEB", "INTERNET", "THE INTERNET", "BROWSER" }, { "VIDEO", "MEDIA", 0, 0 },
    { "NETWORK", "NETWORK NEIGHBORHOOD", "NETHOOD", 0 }, { "RECYCLE", "RECYCLE BIN", "RECYCLE_EMPTY", "BIN" },
    { "MUSIC", "MEDIA PLAYER", "CD PLAYER", 0 }, { "SOLITAIRE", "CARDS", 0, 0 }, { "PINBALL", 0, 0, 0 }, { "RECORDER", "SOUND RECORDER", "SNDREC", 0 }, { "CALENDAR", "DATE", 0, 0 }, { "PICTURES", "PHOTOS", "VIEWER", 0 }, { "HELP", 0, 0, 0 }, { "WELCOME", 0, 0, 0 }, { "WEATHER", 0, 0, 0 }, { "CAMERA", 0, 0, 0 }, { "REVERSI", 0, 0, 0 }, { "NEWS", 0, 0, 0 }, { "RADIO", 0, 0, 0 }, { "PODCASTS", "PODCAST", 0, 0 }, { "CHESS", 0, 0, 0 }, { "WIKIPEDIA", "WIKI", 0, 0 }, { "MAPS", "MAP", 0, 0 }, { "UPDATES", "UPDATE", 0, 0 }, { "THEMES", "THEME", 0, 0 }, { "CHAT", "IRC", 0, 0 }, { "BOOKS", "BOOK", 0, 0 },
    [NAPPS] = { "RECYCLEF", "RECYCLE_FULL", "RECYCLE BIN FULL", "BINFULL" }, [NAPPS + 1] = { "START", "START BUTTON", "STARTBTN", 0 } };   /* fixed places: a new app needs its own row above */
const char *const *apps_icon_art(int a) {
    if (a == APP_RECYCLE) return rb_n ? icon_recycle_full : icon_recycle;
    return a >= 0 && a < NAPPS ? apps[a]->icon : icon_doc;
}
const u16 *apps_icon_pic(int a) {
    if (a == APP_RECYCLE && rb_n && cic_have[NAPPS]) return cic[NAPPS];
    return a >= 0 && a < NAPPS && cic_have[a] ? cic[a] : 0;
}
int apps_start_icon(int x, int y, int draw) {
    static const char *const *const arts[8] = { icon_sun, icon_system, icon_folder, icon_web, icon_inbox, icon_network, 0, icon_sun };
    int k = ui_look.startico & 7;
    if (k == 6) return 0;
    if (!draw) return 1;
    if (k == 7 && cic_have[NAPPS + 1]) {
        const u16 *p = cic[NAPPS + 1];
        for (int j = 0; j < 16; j++) for (int i = 0; i < 16; i++) {
            int r = 0, g = 0, b = 0, n = 0;
            for (int v = 0; v < 2; v++) for (int u = 0; u < 2; u++) { u16 c = p[(2 * j + v) * 32 + 2 * i + u]; if (c == ICON_CLEAR) continue; r += c >> 11; g += (c >> 5) & 63; b += c & 31; n++; }
            if (n >= 2) gfx_pixel(x + i, y + j, (u16)((r / n) << 11 | (g / n) << 5 | (b / n)));
        }
    } else gfx_icon(x, y, arts[k] ? arts[k] : icon_sun);
    return 1;
}
static u32 rdl(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
/* a DIB (BITMAPINFOHEADER and on) -> ARGB. ico: height is doubled and an AND mask follows. */
static int dib_argb(const u8 *d, u32 n, int ico, u32 *px, int *W, int *H) {
    if (n < 40) return 0;
    u32 hs = rdl(d); int w = (int)rdl(d + 4), h = (int)rdl(d + 8), bpp = d[14] | d[15] << 8; u32 comp = rdl(d + 16), used = rdl(d + 32);
    int down = 1; if (h < 0) { h = -h; down = 0; }
    if (ico) h /= 2;
    if (w < 1 || h < 1 || w > 256 || h > 256 || (comp != 0 && comp != 3) || hs < 40 || hs > n) return 0;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32) return 0;
    u32 ncol = bpp <= 8 ? (used ? used : 1u << bpp) : 0; if (ncol > 256) return 0;
    const u8 *pal = d + hs + (comp == 3 && hs == 40 ? 12 : 0), *bits = pal + ncol * 4;
    u32 stride = (u32)((w * bpp + 31) / 32) * 4, mstride = (u32)((w + 31) / 32) * 4;
    if ((u32)(bits - d) + stride * (u32)h > n) return 0;
    const u8 *mask = ico && (u32)(bits - d) + stride * (u32)h + mstride * (u32)h <= n ? bits + stride * (u32)h : 0;
    int any_alpha = 0;
    for (int y = 0; y < h; y++) {
        const u8 *row = bits + stride * (u32)(down ? h - 1 - y : y), *mrow = mask ? mask + mstride * (u32)(down ? h - 1 - y : y) : 0;
        for (int x = 0; x < w; x++) {
            u32 c;
            if (bpp == 32) { c = rdl(row + x * 4); if (c >> 24) any_alpha = 1; }
            else if (bpp == 24) c = 0xFF000000u | row[x * 3] | row[x * 3 + 1] << 8 | (u32)row[x * 3 + 2] << 16;
            else { int v = bpp == 8 ? row[x] : bpp == 4 ? (row[x / 2] >> (x & 1 ? 0 : 4)) & 15 : (row[x / 8] >> (7 - (x & 7))) & 1;
                   if ((u32)v >= ncol) v = 0; c = 0xFF000000u | pal[v * 4] | pal[v * 4 + 1] << 8 | (u32)pal[v * 4 + 2] << 16; }
            if (bpp != 32) c |= 0xFF000000u;
            if (mrow && (mrow[x / 8] >> (7 - (x & 7)) & 1)) c &= 0x00FFFFFF;          /* AND mask: see-through */
            px[y * w + x] = c;
        }
    }
    if (bpp == 32 && !any_alpha && !mask) for (int i = 0; i < w * h; i++) px[i] |= 0xFF000000u;
    if (bpp == 32 && !any_alpha && mask) {                      /* old 32-bit icons: alpha all zero, use the mask */
        for (int y = 0; y < h; y++) { const u8 *mrow = mask + mstride * (u32)(down ? h - 1 - y : y);
            for (int x = 0; x < w; x++) px[y * w + x] = (mrow[x / 8] >> (7 - (x & 7)) & 1) ? 0 : px[y * w + x] | 0xFF000000u; }
    }
    *W = w; *H = h; return 1;
}
/* ARGB -> the 32x32 icon: shrink (area average) or grow (whole steps) to fit, centred */
static void icon_fit(const u32 *px, int w, int h, u16 *out) {
    for (int i = 0; i < 32 * 32; i++) out[i] = ICON_CLEAR;
    int big = w > h ? w : h, ow, oh;
    if (big <= 32) { int s = 32 / big; ow = w * s; oh = h * s; }
    else { ow = w * 32 / big; oh = h * 32 / big; if (ow < 1) ow = 1; if (oh < 1) oh = 1; }
    int ox = (32 - ow) / 2, oy = (32 - oh) / 2;
    for (int y = 0; y < oh; y++) for (int x = 0; x < ow; x++) {
        int x0 = x * w / ow, x1 = (x + 1) * w / ow, y0 = y * h / oh, y1 = (y + 1) * h / oh;
        if (x1 <= x0) x1 = x0 + 1; if (y1 <= y0) y1 = y0 + 1;
        u32 r = 0, g = 0, b = 0, a = 0, n = 0;
        for (int v = y0; v < y1; v++) for (int u = x0; u < x1; u++) { u32 c = px[v * w + u], al = c >> 24; a += al; r += (c >> 16 & 255) * al; g += (c >> 8 & 255) * al; b += (c & 255) * al; n++; }
        if (a < 128 * n) continue;
        r /= a; g /= a; b /= a;
        u16 c = RGB(r, g, b); if (c == ICON_CLEAR) c ^= 0x20;
        out[(oy + y) * 32 + ox + x] = c;
    }
}
static int icon_load(const u8 *d, u32 n, u16 *out, u8 *scratch) {
    u32 *px = (u32 *)scratch; int w = 0, h = 0;
    if (n >= 6 && d[0] == 0 && d[1] == 0 && (d[2] == 1 || d[2] == 2) && d[3] == 0) {       /* .ICO / .CUR */
        int cnt = d[4] | d[5] << 8, best = -1, bscore = -1;
        for (int i = 0; i < cnt && 6 + i * 16 + 16 <= (int)n; i++) {
            const u8 *e = d + 6 + i * 16; int ew = e[0] ? e[0] : 256, bpp = e[6] | e[7] << 8;
            if (!bpp) bpp = e[2] == 0 ? 8 : e[2] <= 2 ? 1 : e[2] <= 16 ? 4 : 8;
            int score = (ew == 32 ? 4000 : ew > 32 ? 3000 - ew : 2000 + ew) * 64 + bpp;
            if (score > bscore) { bscore = score; best = i; }
        }
        if (best < 0) return 0;
        const u8 *e = d + 6 + best * 16; u32 sz = rdl(e + 8), off = rdl(e + 12);
        if (off >= n) return 0; if (sz > n - off) sz = n - off;
        d += off; n = sz;
        if (n < 8 || mem_cmp(d, "\x89PNG", 4)) { if (!dib_argb(d, n, 1, px, &w, &h)) return 0; icon_fit(px, w, h, out); return 1; }
    } else if (n > 54 && d[0] == 'B' && d[1] == 'M') {                                     /* .BMP: the corner colour is see-through */
        if (!dib_argb(d + 14, n - 14, 0, px, &w, &h)) return 0;
        u32 key = px[0] & 0xFFFFFF; for (int i = 0; i < w * h; i++) if ((px[i] & 0xFFFFFF) == key) px[i] = 0;
        icon_fit(px, w, h, out); return 1;
    }
    /* PNG, GIF, JPEG: decode on black and on white; the difference gives the transparency */
    static u16 ob[32 * 32], ow_[32 * 32]; ImageInfo ia, ib;
    image_set_background(0x000000); int ok = image_decode(d, n, ob, 32, 32, &ia);
    image_set_background(0xFFFFFF); ok = ok && image_decode(d, n, ow_, 32, 32, &ib) && ia.w == ib.w && ia.h == ib.h;
    if (!ok) return 0;
    w = ia.w; h = ia.h;
    for (int i = 0; i < w * h; i++) {
        u16 p = ob[i], q = ow_[i];
        int rb_ = (p >> 11) * 255 / 31, gb = (p >> 5 & 63) * 255 / 63, bb = (p & 31) * 255 / 31;
        int rw = (q >> 11) * 255 / 31, gw = (q >> 5 & 63) * 255 / 63, bw = (q & 31) * 255 / 31;
        int a = 255 - ((rw - rb_) + (gw - gb) + (bw - bb)) / 3; if (a < 0) a = 0; if (a > 255) a = 255;
        if (a < 8) { px[i] = 0; continue; }
        int r = rb_ * 255 / a, g = gb * 255 / a, b = bb * 255 / a; if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
        px[i] = (u32)a << 24 | (u32)r << 16 | (u32)g << 8 | (u32)b;
    }
    icon_fit(px, w, h, out); return 1;
}
static int base_is(const char *file, const char *want) {           /* "My Computer.ico" vs "MY COMPUTER" */
    const char *dot = 0; for (const char *p = file; *p; p++) if (*p == '.') dot = p;
    if (!dot) return 0;
    const char *a = file, *b = want;
    for (; a < dot && *b; a++, b++) { char x = *a, y = *b; if (x >= 'a' && x <= 'z') x -= 32; if (x == '_' || x == '-') x = ' '; if (y == '_') y = ' '; if (x != y) return 0; }
    return a == dot && !*b;
}
static int icons_found, sounds_found;
/* the theme's own icons and sounds come first (its folder in /halcyon/themes) */
static char th_icons[80], th_sounds[80];
static void th_dirs(void) {
    th_icons[0] = th_sounds[0] = 0; if (!ui_look.theme[0]) return;
    cat_(th_icons, "/halcyon/themes/"); cat_(th_icons, ui_look.theme); cat_(th_sounds, th_icons); cat_(th_icons, "/icons"); cat_(th_sounds, "/sounds");
}
static void apps_icons(void) {
    th_dirs(); static FatEnt ents[200]; const char *const dirs[3] = { th_icons, "/halcyon/icons", "/icons" };
    u32 hsz; u8 *h = plat_heap(&hsz); if (!h) return;
    for (int dk = 0; dk < 3; dk++) {
        int n = dirs[dk][0] ? fat_list(dirs[dk], ents, 200) : 0;
        for (int i = 0; i < n; i++) {
            if (ents[i].dir || ents[i].size > (4u << 20) || !ents[i].size) continue;
            for (int a = 0; a <= NAPPS + 1; a++) {
                if (cic_have[a]) continue;
                int hit = 0; for (int k = 0; k < 4 && icon_names[a][k]; k++) if (base_is(ents[i].name, icon_names[a][k])) hit = 1;
                if (!hit) continue;
                char p[160] = ""; cat_(p, dirs[dk]); cat_(p, "/"); cat_(p, ents[i].name);
                u32 got = 0;
                if (fat_read(p, h, 4u << 20, &got) && icon_load(h, got, cic[a], h + (4u << 20))) { cic_have[a] = 1; icons_found++; }
            }
        }
    }
    image_set_background(0xFFFFFF);
}
void apps_sounds(void) {
    theme_sounds(); if (!nl_sd()) return;
    th_dirs(); static FatEnt ents[200]; const char *const dirs[3] = { th_sounds, "/halcyon/sounds", "/sounds" };
    u32 hsz; u8 *h = plat_heap(&hsz); if (!h) return;
    u8 done[NSND] = { 0 };
    for (int dk = 0; dk < 3; dk++) {
        int n = dirs[dk][0] ? fat_list(dirs[dk], ents, 200) : 0;
        for (int i = 0; i < n; i++) {
            if (ents[i].dir || !ents[i].size) continue;
            for (int s = 0; s < NSND; s++) {
                char want[16] = ""; const char *f = sound_file_name(s); int k = 0; for (; f[k] && f[k] != '.'; k++) want[k] = f[k]; want[k] = 0;
                if (done[s] || !base_is(ents[i].name, want)) continue;
                char p[160] = ""; cat_(p, dirs[dk]); cat_(p, "/"); cat_(p, ents[i].name);
                u32 got = 0;
                if (fat_read(p, h, 10u << 20, &got) && sound_set_custom(s, h, got)) { done[s] = 1; sounds_found++; }
            }
        }
    }
}

/* a new theme: its icons and sounds, or yours again */
void apps_theme_files(void) {
    memset(cic_have, 0, sizeof cic_have); icons_found = 0; if (nl_sd()) apps_icons();
    sounds_found = 0; sound_reset(); apps_sounds();
}
void ui_open_look(void) { sys_tab = TAB_LOOK; ui_open(APP_SYSTEM, -1); sys_tab = TAB_LOOK; }

/* ======================== Network Neighborhood ======================== */
#define NET_H 180
static void net_win_draw(int cx, int cy) {
    gfx_fill(cx, cy, 270, NET_H, C_FACE);
    gfx_clip(cx, cy, 270, NET_H);
    nl_draw(cx, cy - 16);                     /* its layout leaves 16 px on top (System's tabs, once) */
    gfx_noclip();
}
static void net_win_press(int x, int y, int btn, int dbl) { nl_press(x, y + 16, btn, dbl); }
static const App app_network = { "Network Neighborhood", icon_network, 270, NET_H, 0, net_win_draw, net_win_press, net_win_drag, nl_release, 0, 0, 0, net_win_scroll };
extern const App app_chat, app_books, app_youtube, app_store;
extern const App app_music, app_solitaire, app_pinball, app_recorder, app_calendar, app_help, app_welcome, app_weather, app_camera, app_reversi, app_abacus, app_news, app_radio, app_podcasts, app_chess, app_wiki, app_maps, app_update, app_themes;
static const App app_pictures;
const App *const apps[NAPPS] = { &app_system, &app_files, &app_reader, &app_abacus, &app_sketch, &app_sweeper, &app_web, &app_video, &app_network, &app_recycle, &app_music, &app_solitaire, &app_pinball, &app_recorder, &app_calendar, &app_pictures, &app_help, &app_welcome, &app_weather, &app_camera, &app_reversi, &app_news, &app_radio, &app_podcasts, &app_chess, &app_wiki, &app_maps, &app_update, &app_themes, &app_chat, &app_books, &app_youtube, &app_store };
