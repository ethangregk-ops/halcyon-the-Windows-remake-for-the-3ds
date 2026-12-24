#ifndef HALCYON_HSTORE_H
#define HALCYON_HSTORE_H
#include "gfx.h"
/* The Store: programs from the store folder of Halcyon's GitHub page, kept in /halcyon/apps. hstore.c lives in .jcode, so
 * nothing in it may be called when webjs_ok() is 0; storeapp.c (always there) asks first. */
void hst_open(void); void hst_draw(int cx, int cy); void hst_press(int x, int y); void hst_release(void); void hst_scroll(int dy);
int  hst_count(void); const char *hst_name(int i); void hst_icon(int i, int x, int y); void hst_run(int i);   /* the installed ones */
/* for the Start menu: works on every console */
int  store_menu_n(void); const char *store_menu_name(int i); void store_menu_icon(int i, int x, int y); void store_menu_run(int i);
#endif
