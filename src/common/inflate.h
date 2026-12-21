#ifndef HALCYON_INFLATE_H
#define HALCYON_INFLATE_H
#include "gfx.h"
/* DEFLATE decompression (RFC 1951) with zlib (RFC 1950) and gzip (RFC 1952) wrappers.
 * All return the number of bytes written, or -1 on bad or truncated data. Output
 * stops (without error) when `max` is reached. *used, if given, gets the input consumed. */
int inflate_raw(const u8 *in, u32 n, u8 *out, u32 max, u32 *used);
int zlib_decode(const u8 *in, u32 n, u8 *out, u32 max);
int gzip_decode(const u8 *in, u32 n, u8 *out, u32 max);
#endif
