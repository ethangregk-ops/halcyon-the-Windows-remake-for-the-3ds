#ifndef HALCYON_HJS_H
#define HALCYON_HJS_H
#include "gfx.h"
/* Programs from the Store: one JavaScript file each, run by QuickJS in memory of their own, on both screens.
 * They can draw, play sounds, read the buttons and keep one small file of their own (/halcyon/appdata/ID.SAV): no other files,
 * no internet (Claude aside, see below), nothing of Halcyon's. docs/APPS.md describes what they can call. New 3DS only (webjs_ok()).
 * All of this lives with the engine in .jcode: nothing here may be called when webjs_ok() is 0. */
#define HJS_API 2                        /* a program's "needs:" */
#define HJS_SRC_MAX (256u << 10)
int  hjs_start(const char *src, u32 n, const char *id, const char *name, const char *version, int uses);   /* in full screen until it ends */
/* the memory that is theirs: 0-384 KB the picture, then 128 KB to spare, 512 KB on the Store's lists, 2 MB on the engine, 16-22 MB the piano */
u8  *hjs_mem(u32 kb);
#define USES_CLAUDE 1                    /* "uses: claude": it may talk to Claude, with the key Halcyon keeps for you, once you have said yes */
#endif
