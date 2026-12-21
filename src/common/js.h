#ifndef HALCYON_JS_H
#define HALCYON_JS_H
#include "gfx.h"
/* A small JavaScript interpreter for the web of the late 1990s and early 2000s: the language of
 * JavaScript 1.x / ES3 (vars, functions and closures, objects, arrays, strings, numbers, regular
 * expressions, try/catch, switch, for-in), its built-ins (Math, Date, String, Array, parseInt...)
 * and the browser objects old pages used: document.write, location, window.open, navigator,
 * alert, setTimeout, getElementById (a stand-in element).
 *
 * One page at a time: js_page() starts afresh (its memory is reused); scripts then share globals,
 * so a link's javascript: code can call the page's functions. */
void js_page(const char *url, const char *title);
/* Run a script. document.write output goes into out (len updated, up to max). 1 = ran to the end,
 * 0 = stopped by an error (js_error() says which). */
int  js_run(const char *code, u32 n, char *out, u32 *len, u32 max);
void js_run_timers(char *out, u32 *len, u32 max);   /* setTimeout callbacks, once, after the scripts */
const char *js_error(void);
const char *js_result(void);           /* the value of the last js_run's last expression, as text ("" if none) */
int  js_ready(void);                   /* js_page has run */
/* What the scripts asked the browser for (cleared by js_page and js_take_*): */
const char *js_nav(void);              /* a page to go to (as written: may be relative), or "" */
int  js_nav_back(void);                /* history.back() */
const char *js_alerts(void);           /* alert() texts, one per line, or "" */
void js_take(void);                    /* forget the requests above */
/* <select onchange>: this.options[i].value / this.selectedIndex and this.value for the handler */
void js_set_select(const char *const *values, int n, int selected);
#endif
