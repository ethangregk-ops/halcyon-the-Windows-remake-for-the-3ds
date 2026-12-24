#ifndef HALCYON_MANGA_H
#define HALCYON_MANGA_H
#include "gfx.h"
/* Manga and comics, for Books: opens on both screens. A folder, or a ZIP (cd: its directory, in memory until this returns).
 * 0, or what's wrong. closed(page from 1, pages) is called when the reader leaves. */
const char *manga_open(const char *path, int is_dir, const u8 *cd, u32 cd_n, int files, int page, void (*closed)(int, int));
int manga_is_folder(const char *path);
extern int manga_zoom, manga_rtl;            /* kept with Books' settings */
#endif
