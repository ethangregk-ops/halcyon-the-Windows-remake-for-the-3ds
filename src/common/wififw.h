#ifndef HALCYON_WIFIFW_H
#define HALCYON_WIFIFW_H
#include "gfx.h"
/* Locating the Atheros AR6014 firmware inside the user's own (decrypted)
 * NWM system module. Nothing is bundled with Halcyon. */
typedef struct { const u8 *p; u32 n, dst; } FwBlock;
typedef struct {
    FwBlock stub_data, stub_code, database, main;   /* main = Type4, LZ-compressed */
    u32 code_size; int newer_layout;
    u32 program_id_lo;
} WifiFw;
int wififw_parse(const u8 *file, u32 len, u8 *work, u32 worksz, WifiFw *fw, void (*log)(int ok, const char *msg));
/* 3DS "backward LZ" (.code compression). Returns decompressed size, 0 on error. */
u32 blz_decompress(const u8 *in, u32 in_len, u8 *out, u32 out_max);
#endif
