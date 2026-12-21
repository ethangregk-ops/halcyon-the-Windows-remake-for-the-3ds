#ifndef HALCYON_FAT_H
#define HALCYON_FAT_H
#include "gfx.h"
/* FAT16/FAT32 with long file names, on top of plat_sd_read / plat_sd_write. */
typedef struct { char name[64]; u32 size, cluster; u8 dir, attr; } FatEnt;
int  fat_mount(u32 card_sectors, char *err, int errsz);   /* 1 = ok */
int  fat_table_was_odd(void);                  /* mounted via boot-sector search */
int  fat_mounted(void);
const char *fat_label(void);
const char *fat_kind(void);                    /* "FAT16" / "FAT32" */
u32  fat_size_mb(void);
int  fat_list(const char *path, FatEnt *out, int max);          /* entries, or -1 */
int  fat_read(const char *path, void *buf, u32 max, u32 *got);  /* 1 = ok */
int  fat_read_at(const char *path, u32 off, void *buf, u32 max, u32 *got, u32 *size);   /* part of a file; *size = its length */
/* Create or replace a file (up to 64 MB) in an existing folder; long names are fine.
 * fdate/ftime: FAT-format timestamps. 1 = ok, else fat_write_error() says why. */
int  fat_save(const char *dir, const char *name, const void *data, u32 len, u16 fdate, u16 ftime);
const char *fat_write_error(void);
int  fat_append(const char *path, const void *data, u32 len);   /* to the end of a file; 1 = ok */
int  fat_mkdir(const char *parent, const char *name, u16 fdate, u16 ftime);   /* a new, empty folder */
int  fat_rename(const char *path, const char *newname);                        /* same folder, new name */
int  fat_stat(const char *path, FatEnt *out);                                  /* 1 if it exists */
/* Hidden entries are left out of fat_list and every path lookup: the Recycle Bin hides things.
 * fat_hide(path, 1) hides a visible entry; fat_hide(path, 0) brings a hidden one back. */
int  fat_hide(const char *path, int hide);
/* Delete for good (a folder with everything in it). hidden: the entry is a hidden one. */
int  fat_erase(const char *path, int hidden);
#endif
