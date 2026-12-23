/* The app edition: libctru and Halcyon both name their types u8, u32... - on the ARM the same sizes, but not the same
 * types to the compiler. Files here that need both include this: Halcyon's become h_u8, h_u32... */
#ifndef HALCYON_CTR_H
#define HALCYON_CTR_H
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define u8 h_u8
#define u16 h_u16
#define u32 h_u32
#define s8 h_s8
#define s16 h_s16
#define s32 h_s32
#define vu8 h_vu8
#define vu16 h_vu16
#define vu32 h_vu32
#define memset hal_memset
#define memcpy hal_memcpy
#define memmove hal_memmove
#include "../common/platform.h"
#include "../common/fat.h"
#include "../common/net.h"
#include "../common/bsod.h"
#include "../common/text.h"
#undef memset
#undef memcpy
#undef memmove
#undef u8
#undef u16
#undef u32
#undef s8
#undef s16
#undef s32
#undef vu8
#undef vu16
#undef vu32
extern u32 *soc;                  /* the sockets' 1 MB */
void app_net_tick(void);          /* netsys.c */
void app_net_exit(void);
void app_rng_bad(void);
#endif
