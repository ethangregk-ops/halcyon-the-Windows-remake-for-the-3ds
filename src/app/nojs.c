/* The app edition leaves modern pages' scripts out: an app doesn't get the memory they need. */
#include "../common/webjs.h"
int  webjs_ok(void) { return 0; }
int  webjs_open(const char *h, u32 n, const char *u, void (*log)(int, const char *)) { (void)h; (void)n; (void)u; (void)log; return 0; }
int  webjs_live(void) { return 0; }
u32  webjs_html(char *o, u32 m) { (void)o; (void)m; return 0; }
void webjs_tap(int n) { (void)n; }
void webjs_type(int n, const char *v) { (void)n; (void)v; }
void webjs_state(WebJsState *s) { memset(s, 0, sizeof *s); }
void webjs_close(void) {}
