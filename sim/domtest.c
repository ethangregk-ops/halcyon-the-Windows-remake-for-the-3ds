/* Modern pages: the tree, the style sheets, the simplified HTML and Reader view. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "html.h"
#include "dom.h"
static int bad, n_ok; static char out[1 << 20]; static unsigned char *m1, *m2;
static void run(const char *h, const char *css, int width) {
    dom_parse((const u8 *)h, (u32)strlen(h), m1, 3 << 20); css_begin(m2, 3 << 20, width);
    for (int i = 0; i < dom_count; i++) if (dom_n[i].type == DN_ELEM && dom_n[i].tag == T_style && dom_n[i].first >= 0) { Node *t = &dom_n[dom_n[i].first]; css_add(h + t->a, t->b - t->a); }
    if (css) css_add(css, (u32)strlen(css)); css_compute(); out[dom_emit(out, sizeof out - 1)] = 0;
}
static void ck(const char *name, int ok) { printf("%-52s %s\n", name, ok ? "PASS" : "FAIL"); if (ok) n_ok++; else { bad++; printf("   got: %.300s\n", out); } }
static int has(const char *s) { return strstr(out, s) != 0; }
static Style *of(const char *id) { u32 h = dom_hash_cs(id, (u32)strlen(id)); for (int i = 0; i < dom_count; i++) if (dom_n[i].id == h) return &dom_s[i]; static Style none; return &none; }
#define COL(css, want) do { run("<body><p id=x>hello</p>", css, 480); char t[90]; snprintf(t, 90, "colour: %s", css); ck(t, (of("x")->color & 0xFFFFFF) == want); } while (0)
int main(void) {
    m1 = calloc(1, 3 << 20); m2 = calloc(1, 3 << 20);
    run("<ul><li>one<li>two</ul><p>a<p>b", 0, 480); ck("list items and paragraphs close themselves", dom_n[1].type == DN_ELEM && has("one") && has("two") && has("a") && has("b"));
    run("<p>shown</p><p class=x>secret</p><div hidden>secret</div><p style='display:none'>secret</p>", ".x{display:none}", 480); ck("hidden parts are left out", has("shown") && !has("secret"));
    run("<p class=sr>secret</p><p>shown</p>", ".sr{position:absolute;width:1px;height:1px;overflow:hidden;clip:rect(0,0,0,0)}", 480); ck("text for screen readers only is left out", has("shown") && !has("secret"));
    run("<title>T</title><p>x</p>", 0, 480); ck("the title stays a title", has("<title>T</title>"));
    run("<h2 id=k>Head<a href=#k>#</a></h2>", 0, 480); ck("a lone # link is left out", has("Head") && !has(">#<"));
    COL("p{color:#ff0000}", 0xFF0000); COL("p{color:#0a0}", 0x00AA00); COL("p{color:rgb(1,2,3)}", 0x010203); COL("p{color:hsl(120 100% 25%)}", 0x008000);
    COL("p{color:red}#x{color:#112233}p{color:blue}", 0x112233); COL("p{color:#112233 !important}#x{color:red}", 0x112233);
    COL(":root{--a:#112233}p{color:var(--a)}", 0x112233); COL("p{color:var(--no,#112233)}", 0x112233);
    COL("@media (max-width:600px){p{color:#112233}}", 0x112233); COL("p{color:#112233}@media (min-width:900px){p{color:red}}", 0x112233); COL("p{color:#112233}@media print{p{color:red}}", 0x112233);
    COL("body>p:not(.z):first-child{color:#112233}", 0x112233); COL("p:hover{color:red}p{color:#112233}", 0x112233); COL("/* } */p{color:#112233;}junk{{}", 0x112233);
    run("<div class=a><section><div class=b><div><p id=x>hello</p></div></div></section></div><div class=c><p id=y>hi</p></div>", ".a .b p{color:#112233}.a > .b p{color:red}.b .a p{color:red}.a > section > .b > div p{font-weight:bold}.a + .c > p{color:#445566}.c ~ .a p{color:red}", 480);
    ck("selectors with several parts", (of("x")->color & 0xFFFFFF) == 0x112233 && of("x")->bold && (of("y")->color & 0xFFFFFF) == 0x445566);
    COL("@layer a{p{color:red}}p{color:#112233}", 0x112233); COL("p{color:#112233;color:nonsense(3)}", 0x112233);
    run("<div class=r><div><h3>Left</h3><p>This side has enough words in it to need a column of its own on the page</p></div><div><h3>Right</h3><p>This side has enough words in it to need a column of its own on the page</p></div></div>", ".r{display:flex}", 480); ck("side by side parts become a row", has("<hrow") && has("<hcell"));
    run("<div class=r><div>left</div><div>right</div></div>", ".r{display:flex;flex-direction:column}", 480); ck("a column stays a column", !has("<hrow"));
    run("<style>@import url(a.css);@import \"b.css\" print;p{color:red}</style><p>x", 0, 480); { char u[80]; int r = css_import(0, u, 80); ck("@import is listed", r && !strcmp(u, "a.css")); }
    char *h = malloc(20000); strcpy(h, "<title>Big story - Site</title><nav><a href=/a>World</a> <a href=/b>Sport</a></nav><div class=cookie-banner><p>We use cookies, lots of them, all day long, every day.</p></div><main><article><h1>Big story</h1>");
    for (int i = 0; i < 8; i++) strcat(h, "<p>This is a paragraph of the story, with commas, some length, and a <a href=/x>link</a> to look at while reading it.</p>");
    strcat(h, "<img src=/p.jpg width=600 height=400 alt=Pic></article></main><aside><a href=/1>Most read things</a></aside><footer>Contact us</footer>");
    run(h, 0, 480); u32 k = reader_emit(out, sizeof out - 1, "site.example"); out[k] = 0;
    ck("Reader: the article is found", k && has("paragraph of the story") && has("Big story")); ck("Reader: its picture and links are kept", has("/p.jpg") && has("/x")); ck("Reader: menus, notices and footers are not", !has("Sport") && !has("cookies") && !has("Contact us") && !has("Most read"));
    run("<p>Hello</p>", 0, 480); k = reader_emit(out, sizeof out - 1, "e"); ck("Reader: a page without an article says so", k == 0);
    char u[600]; url_resolve("https://a.b/c/d/e.html?q=/../z", "../x/./y.css?v=../1", u, sizeof u); ck("addresses: .. and . are worked out", !strcmp(u, "https://a.b/c/x/y.css?v=../1"));
    url_resolve("https://a.b/c/", "../../../up", u, sizeof u); ck("addresses: .. stops at the top", !strcmp(u, "https://a.b/up"));
    char *big = malloc(400001); for (int i = 0; i < 400000; i += 5) memcpy(big + i, "<div>", 5); big[400000] = 0; run(big, "div div>div~div{color:red}", 480); ck("80,000 parts inside each other", dom_count > 0);
    { char *q = big; for (int i = 0; i < 150; i++) q += sprintf(q, "<div class=k>"); for (int i = 0; i < 3000; i++) q += sprintf(q, "<i class=z>x</i>"); clock_t t0 = clock(); run(big, ".no .k .k .k .k .k .z{color:red}", 480); ck("a long selector on a deep page doesn't take for ever", dom_count > 3000 && clock() - t0 < 3 * CLOCKS_PER_SEC); }
    printf("%d/%d checks passed\n", n_ok, n_ok + bad); return bad != 0;
}
