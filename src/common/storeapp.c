/* The Store's window and its place in the Start menu; the work is in hstore.c, which only a New 3DS has. */
#include "ui.h"
#include "webjs.h"
#include "hstore.h"
extern const App app_store;
#define W 304
#define H 198
static void s_open(int arg) { (void)arg; if (webjs_ok()) hst_open(); }
static void s_draw(int cx, int cy) {
    if (webjs_ok()) { hst_draw(cx, cy); return; }
    gfx_fill(cx, cy, W, H, C_FACE); gfx_icon_scaled(cx + 136, cy + 40, app_store.icon, 2);
    gfx_textc(cx, cy + 86, W, "The Store needs a New 3DS.", C_TEXT); gfx_textc(cx, cy + 102, W, "Its programs run in memory that this", C_SHADOW); gfx_textc(cx, cy + 113, W, "console doesn't have.", C_SHADOW);
}
static void s_press(int x, int y, int btn, int dbl) { (void)dbl; if (!btn && webjs_ok()) hst_press(x, y); }
static void s_release(void) { if (webjs_ok()) hst_release(); }
static void s_scroll(int dx, int dy) { (void)dx; if (webjs_ok()) hst_scroll(dy); }
int store_menu_n(void) { int n = webjs_ok() ? hst_count() : 0; return n > 10 ? 10 : n; }
const char *store_menu_name(int i) { return hst_name(i); }
void store_menu_icon(int i, int x, int y) { hst_icon(i, x, y); }
void store_menu_run(int i) { hst_run(i); }
const char *const icon_store[] = {                               /* a shopping basket with a star */
"................","......kkkk......",".....k....k.....","....k......k....","....k......k....",".kkkkkkkkkkkkkk.",".kooooooooooook.",".koooooyyoooook.",".kooooyyyyooook.",".kooyyyyyyyyook.",".koooyyyyyyoook.",".koooyyyyyyoook.",".kooyyyooyyyook.",".kooyooooooyook.",".kkkkkkkkkkkkkk.","................"};
const App app_store = { "Store", icon_store, W, H, s_open, s_draw, s_press, 0, s_release, 0, 0, 0, s_scroll };
