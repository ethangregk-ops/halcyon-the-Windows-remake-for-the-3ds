/* Tests of the engine for modern pages' scripts (webjs.c, src/js/page.js, QuickJS): pages, taps, typing, and what a page may not do. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "webjs.h"
#include "platform.h"
#include "net.h"
volatile u32 plat_heartbeat;
u32 plat_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u32)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static u32 b_at; u32 plat_buttons(void) { return b_at && plat_ms() > b_at ? BTN_B : 0; }        /* B: held from this time on */
void plat_rtc(RtcTime *r) { memset(r, 0, sizeof *r); r->ok = 1; r->year = 2026; r->month = 1; r->day = 2; r->hour = 3; }
void plat_random(u8 *o, u32 n) { while (n--) *o++ = (u8)rand(); }
u8 *plat_js_area(u32 *n) { static u8 *a; if (!a) a = malloc(110u << 20); *n = 110u << 20; return a; }
void plat_js_call(void (*f)(void *), void *a) { f(a); }
int http_no_home, http_no_cookies, http_as_browser; const char *http_accept; char *http_heads; u32 http_heads_max; char http_location[2200], http_auth[2100];
static char jar[200];
void http_cookie_js_get(const char *h, const char *p, int s, char *o, int m) { (void)h; (void)p; (void)s; snprintf(o, (size_t)m, "%s", jar); }
void http_cookie_js_set(const char *h, const char *p, const char *l, int s) { (void)h; (void)p; (void)s; snprintf(jar, sizeof jar, "%.*s", (int)strcspn(l, ";"), l); }
static char asked[8192];                                          /* every request, in order: "GET host/path[ anonymous] body\n" */
int http_request(const char *me, const char *host, u16 port, const char *path, const u8 *body, u32 bl, const char *ct, u8 *out, u32 max, u32 *len, int sec, void (*log)(int, const char *)) {
    (void)port; (void)ct; (void)sec; (void)log; size_t k = strlen(asked);
    snprintf(asked + k, sizeof asked - k, "%s %s%s%s %.*s\n", me, host, path, http_no_cookies ? " anonymous" : "", (int)bl, body ? (const char *)body : "");
    http_location[0] = 0; const char *r = "{\"ok\":true}", *cors = "";
    if (!strcmp(path, "/lib.js")) r = "window.lib='loaded'";
    else if (!strcmp(path, "/m.js")) r = "import {two} from './n.js'; export const four = two * two; document.getElementById('o').textContent = 'module ' + four";
    else if (!strcmp(path, "/n.js")) r = "export const two = 2";
    else if (!strcmp(path, "/404")) { *len = 0; if (http_heads) snprintf(http_heads, http_heads_max, "HTTP/1.1 404 Not Found\n"); return 404; }
    if (strstr(path, "open")) cors = "access-control-allow-origin: *\n";
    if (http_heads) snprintf(http_heads, http_heads_max, "HTTP/1.1 200 OK\ncontent-type: application/json\n%s", cors);
    *len = (u32)snprintf((char *)out, max, "%s", r); return 200;
}
static void lg(int ok, const char *m) { (void)ok; (void)m; }
static char out[1 << 20]; static WebJsState st; static int bad, all;
static void check(const char *name, int ok) { all++; if (!ok) { bad++; printf("FAIL %s\n  error: %s\n  page: %.300s\n  asked: %.300s\n", name, st.error, out, asked); } }
static void page(const char *html, const char *url) { asked[0] = 0; webjs_open(html, (u32)strlen(html), url, lg); u32 n = webjs_html(out, sizeof out - 1); out[n] = 0; webjs_state(&st); }
static void after(void) { u32 n = webjs_html(out, sizeof out - 1); out[n] = 0; webjs_state(&st); }
static int num(const char *near_) { char *p = strstr(out, near_); while (p && p > out && strncmp(p, "hj=\"", 4)) p--; if (!p || p == out) { p = strstr(out, "halcyon:js-"); return p ? atoi(p + 11) : 0; } return atoi(p + 4); }
#define HAS(s) (strstr(out, s) != 0)
#define ASKED(s) (strstr(asked, s) != 0)
#define P(js) "<!doctype html><title>t</title><p id=o>-</p><script>const o=document.getElementById('o');" js "</script>"
int main(void) {
    const char *U = "https://site.test/dir/page";
    check("memory", webjs_ok());
    page(P("const f=async()=>{const r=await fetch('/data');o.textContent=`got ${(await r.json())?.ok ?? 'none'}`};f()"), U); check("fetch, async, template strings", HAS("got true") && ASKED("GET site.test/data"));
    page("<!doctype html><p id=o></p><script type=module src=/m.js></script>", U); check("modules", HAS("module 4"));
    page("<!doctype html><p id=o></p><script src=/lib.js></script><script>o.textContent=lib+(this===window)</script>", U); check("outside scripts", HAS("loadedtrue"));
    page(P("class A{#x=1;static s=2;get x(){return this.#x}} o.textContent=[new A().x,A.s,[1,[2]].flat().at(-1),2n**64n,Object.entries({a:1})].join()"), U); check("modern syntax", HAS("1,2,2,18446744073709551616,a,1"));
    page(P("setTimeout(()=>o.textContent+='2',500);Promise.resolve().then(()=>o.textContent+='1');o.textContent='0'"), U); check("timers and promises in order", HAS("012"));
    page(P("o.innerHTML='<b class=x>a</b>&amp;<i data-k=v>c</i>';o.querySelector('.x').classList.add('y');o.append(o.querySelector('[data-k=v]').dataset.k)"), U); check("page changes", HAS("class=\"x y\"") && HAS("</i>v"));
    page("<!doctype html><button id=b>Press</button><p id=o>0</p><script>let n=0;b.addEventListener('click',()=>{o.textContent=++n})</script>", U); webjs_tap(num("Press")); after(); webjs_tap(num("Press")); after(); check("taps", HAS("<p id=\"o\">2</p>"));
    page("<!doctype html><input id=i placeholder=here><p id=o></p><script>i.oninput=()=>{o.textContent=i.value.toUpperCase()}</script>", U); webjs_type(1, "h\"<i"); after(); check("typing", HAS("H\"&lt;I") || HAS("H&quot;&lt;I"));
    page("<!doctype html><form action=/go method=post><input name=a value='1 2'><button>Send</button></form><script>0</script>", U); webjs_tap(num("Send")); webjs_state(&st); check("sending a form", !strcmp(st.nav, "https://site.test/go") && st.post_body && st.post_len == 5 && !memcmp(st.post_body, "a=1+2", 5));
    page(P("location.href='../next?x'"), U); check("going elsewhere", !strcmp(st.nav, "https://site.test/next?x"));
    page(P("location.href='javascript:1'"), U); check("not to javascript:", !st.nav[0]);
    page(P("history.pushState({},'','/new');o.textContent=location.pathname"), U); check("pushState", HAS("/new") && !strcmp(st.url, "https://site.test/new"));
    page(P("try{history.pushState({},'','https://bank.test/');o.textContent='let it'}catch(e){o.textContent='no: '+e.name}"), U); check("pushState can't fake another site", HAS("no: ") && !strstr(st.url, "bank"));
    page(P("fetch('https://other.test/secret').then(()=>o.textContent='read',()=>o.textContent='refused')"), U); check("another site's data stays closed", HAS("refused") && !HAS("read<"));
    check("asked without cookies", !ASKED("other.test") || ASKED("other.test/secret anonymous"));
    page(P("fetch('https://other.test/open').then(r=>r.json()).then(j=>o.textContent='open '+j.ok)"), U); check("CORS", HAS("open true"));
    page(P("fetch('https://other.test/x',{method:'DELETE'}).catch(()=>o.textContent='refused')"), U); check("asks before a dangerous request", HAS("refused") && !ASKED("DELETE"));
    static const char *const home[] = { "http://192.168.1.1/x-open", "http://10.0.0.1/x-open", "http://127.0.0.1/x-open", "http://router/x-open", "http://printer.local/x-open", "http://169.254.1.1/x-open", "http://3232235777/x-open", "http://0x7f.1/x-open" };
    for (unsigned i = 0; i < sizeof home / sizeof *home; i++) { char h[500]; snprintf(h, sizeof h, P("fetch('%s').then(()=>o.textContent='reached',()=>o.textContent='refused');new Image().src='%s'"), home[i], home[i]); page(h, "http://site.test/"); check(home[i], HAS("refused") && !asked[0]); }
    page("<!doctype html><p id=o>safe</p><script src=http://site.test/lib.js></script><script>o.textContent+=typeof lib</script>", U); check("no plain http scripts on a secure page", HAS("safeundefined") && !ASKED("lib.js"));
    page(P("fetch('file:///x').catch(()=>o.textContent='refused')"), U); check("only http and https", HAS("refused") && !asked[0]);
    page(P("document.cookie='a=b; path=/';o.textContent=document.cookie"), U); check("cookies", HAS("a=b"));
    page(P("localStorage.setItem('k','v');o.textContent=localStorage.getItem('k')"), U); check("localStorage", HAS(">v<"));
    page(P("(function f(){f()})()"), U); check("endless recursion stops", st.errors == 1 && strstr(st.error, "stack"));
    page(P("const a=[];try{for(;;)a.push(new Uint8Array(1e6))}catch(e){a.length=0;o.textContent='full'}"), U); check("memory runs out politely", HAS("full"));
    page(P("let s='x';try{for(;;)s+=s}catch(e){o.textContent='long'}"), U); check("a huge string", HAS("long"));
    b_at = plat_ms() + 300; page(P("o.textContent='start';for(;;){}"), U); check("B stops an endless loop, and the page is shown", st.stopped && HAS("start")); b_at = 0; asked[0] = 0;
    page(P("null.x"), U); check("errors are reported", st.errors == 1 && st.error[0] && HAS("-"));
    page(P("alert('hi');o.textContent=confirm('?')"), U); check("alerts", !strncmp(st.alerts, "hi", 2));
    page("<!doctype html><p>a<template><p>b</template><table><tr><td>1<td>2</table><svg><path d=1 /></svg><textarea><b></textarea><script>document.body.lastElementChild.remove()</script>", U); check("odd HTML", HAS("<td>2</td>") && HAS("&lt;b"));
    page(P("const x=new XMLHttpRequest;let n=0;x.onload=()=>{n++;o.textContent='loads '+n+' '+x.responseText};x.open('GET','/data');x.send();x.abort();x.open('GET','/data');x.send()"), U); check("a request object used again after abort", HAS("loads 1 {"));
    webjs_close(); check("closed", !webjs_live() && !webjs_html(out, sizeof out)); webjs_tap(1); webjs_type(1, "x");
    printf("%d of %d checks passed\n", all - bad, all); return bad != 0;
}
