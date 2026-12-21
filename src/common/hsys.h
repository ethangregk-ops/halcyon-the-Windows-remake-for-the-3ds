#ifndef HALCYON_HSYS_H
#define HALCYON_HSYS_H
#include "gfx.h"
/* HSYS: Halcyon's read-only system volume, packed into the FIRM. */
int hsys_mount(void);
int hsys_count(void);
const char *hsys_name(int i);
const char *hsys_data(int i, u32 *size);
int hsys_find(const char *name);
/* HALCYON.INI lookup; returns def if missing */
const char *ini_get(const char *key, const char *def, char *buf, int bufsz);
int ini_int(const char *key, int def);
#endif
