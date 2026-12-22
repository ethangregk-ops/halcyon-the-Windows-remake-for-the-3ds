/* Unit tests for html.c: text conversion, numbered links and URL resolution. */
#include <stdio.h>
#include "../src/common/html.h"
extern int strcmp(const char *, const char *);
static int fails;
extern int sprintf(char *, const char *, ...);
static void eq(const char *name, const char *got, const char *want) { int ok = !strcmp(got, want); printf("%-46s %s\n", name, ok ? "PASS" : "FAIL"); if (!ok) { printf("   got  [%s]\n   want [%s]\n", got, want); fails++; } }
int main(void) {
    static const char page[] =
        "<!doctype html><html><head><title> Lake &amp; Shore </title><style>p{color:red}</style>"
        "<script>var x = '<a href=\"/no\">no</a>';</script></head><body>\n<h1>Welcome</h1>\n"
        "<p>Fish &lt;3   the\n   water. See <a href=\"/about.html\">about us</a> or "
        "<A HREF='http://other.example/x?a=1&amp;b=2'>elsewhere</A>.</p>"
        "<ul><li><a href=\"https://secure.example/page\">secure</a></li><li><a href=\"#top\">top</a></li>"
        "<li><a href=\"javascript:void(0)\">js</a></li><li><a href=sub/page2.html>two</a></li></ul>"
        "<p>Caf&eacute; ok&nbsp;now<br>next line</p></body></html>";
    static char out[2000];
    html_to_text((const u8 *)page, sizeof page - 1, out, sizeof out);
    printf("---- text ----\n%s\n--------------\n", out);
    eq("title extracted", html_title, "Lake & Shore");
    char n[8]; sprintf(n, "%d", html_nlinks); eq("5 links (skips #; javascript: kept for scripts)", n, "5");
    eq("javascript: link keeps its code", html_links[3], "javascript:@0"); eq("its code", html_js, "\nvoid(0)");
    eq("link 1 href", html_links[0], "/about.html");
    eq("link 2 href (&amp; decoded, uppercase tag)", html_links[1], "http://other.example/x?a=1&b=2");
    eq("link 5 href (unquoted)", html_links[4], "sub/page2.html");
    char u[300];
    url_resolve("http://frogfind.com/dir/page.html", "/about.html", u, sizeof u); eq("resolve absolute path", u, "http://frogfind.com/about.html");
    url_resolve("http://frogfind.com/dir/page.html", "sub/page2.html", u, sizeof u); eq("resolve relative path", u, "http://frogfind.com/dir/sub/page2.html");
    url_resolve("http://frogfind.com/?q=cats", "read.php?a=http://x.org", u, sizeof u); eq("resolve relative from a query URL", u, "http://frogfind.com/read.php?a=http://x.org");
    url_resolve("http://frogfind.com:8080/a/b", "?q=2", u, sizeof u); eq("resolve query-only, keeps port", u, "http://frogfind.com:8080/a/b?q=2");
    int r = url_resolve("http://x.org/", "https://secure.example/page", u, sizeof u); eq("https link kept as https (direct TLS)", u, "https://secure.example/page");
    sprintf(n, "%d", r); eq("  ...and is flagged secure (3)", n, "3");
    url_resolve("https://secure.example/a/b", "c.html", u, sizeof u); eq("relative link on an https page", u, "https://secure.example/a/c.html");
    url_resolve("http://x.org/", "//cdn.example/y", u, sizeof u); eq("protocol-relative", u, "http://cdn.example/y");
    url_encode("cats & dogs/100%", u, sizeof u); eq("url_encode", u, "cats+%26+dogs%2F100%25");
    char host[96], path[256]; unsigned short port;
    url_split("http://example.com:8080/p?q=1", host, 96, &port, path, 256); sprintf(u, "%s %u %s", host, port, path); eq("url_split", u, "example.com 8080 /p?q=1");
    url_split("frogfind.com", host, 96, &port, path, 256); sprintf(u, "%s %u %s", host, port, path); eq("url_split bare host", u, "frogfind.com 80 /");
    int sr = url_split("https://example.org/x", host, 96, &port, path, 256); sprintf(u, "%d %s %u %s", sr, host, port, path); eq("url_split https", u, "2 example.org 443 /x");
    static const char ent[] = "<p>LG&#8217;s &#8220;AI&#8221; &#x2014; caf\xc3\xa9 \xe2\x80\x9cquote\xe2\x80\x9d &#169;</p>";
    html_to_text((const unsigned char *)ent, sizeof ent - 1, out, sizeof out);
    eq("numeric entities and UTF-8 to the font", out, "LG's \"AI\" - caf\xe9 \"quote\" \xa9\n\n");
    static const char old[] = "<p>\xc9t\xe9 &eacute;&Ouml;&szlig;&nbsp;&hellip;&#146;&bogus; \x93x\x94 \xc5\x82&#x10D;</p>";      /* a Windows-1252 page */
    html_to_text((const unsigned char *)old, sizeof old - 1, out, sizeof out);
    eq("Windows letters, named entities, Polish and Czech", out, "\xc9t\xe9 \xe9\xd6\xdf .'&bogus; \"x\" \x88\x82\n\n");
    static const char adj[] = "<p><a href=\"/a\">One</a><a href=\"/b\">Two</a> end</p>";
    html_to_text((const unsigned char *)adj, sizeof adj - 1, out, sizeof out);
    eq("adjacent links separated", out, "One[1] Two[2] end\n\n");
    {   /* forms */
        const char *f = "<form action=\"/search\" method=get><input type=hidden name=src value=3ds>"
            "<input name=q placeholder=\"Search words\" value=\"lake\"><input type=checkbox name=safe checked> Safe"
            "<input type=radio name=sz value=s> S <input type=radio name=sz value=l checked> L"
            "<select name=lang><option value=en>English<option value=fr selected>French</select>"
            "<input type=submit value=Go></form>"
            "<form method=POST action=login.php><input name=user><input type=password name=pw value=secret>"
            "<button>Sign in</button><button type=button>Help</button></form><a href=/x>after</a>";
        static char out[4000]; html_to_text((const u8 *)f, (u32)strlen(f), out, sizeof out);
        char n[64];
        sprintf(n, "%d %d", html_nforms, html_nfields); eq("forms: 2 forms, 10 fields", n, "2 10");
        eq("forms: GET action", html_forms[0].action, "/search"); sprintf(n, "%d %d", html_forms[0].post, html_forms[1].post); eq("forms: methods", n, "0 1");
        eq("forms: text box shown with value", strstr(out, "Search words: [lake______________][1]") ? "yes" : out, "yes");
        eq("forms: checkbox checked", strstr(out, "[x][2]") ? "yes" : out, "yes");
        eq("forms: radio, second checked", strstr(out, "( )[3]") && strstr(out, "(*)[4]") ? "yes" : out, "yes");
        sprintf(n, "%s", html_fields[5].value); eq("forms: select takes the selected option", n, "fr");
        eq("forms: submit button", strstr(out, "[ Go ][6]") ? "yes" : out, "yes");
        eq("forms: password hidden", strstr(out, "pw: [******____________][8]") ? "yes" : out, "yes");
        eq("forms: <button> wraps its text", strstr(out, "[ Sign in ][9]") ? "yes" : out, "yes");
        eq("forms: type=button ignored, link after", html_links[9], "/x");
        sprintf(n, "%d %d", html_link_field[0], html_link_field[9]); eq("forms: link->field map", n, "2 0");
        strcpy(html_fields[1].value, "a much longer search phrase"); html_field_show(out, 1);
        eq("forms: long text shows its end", strstr(out, "[nger search phrase][1]") ? "yes" : out, "yes");
        eq("forms: list shows its choice, not its options", strstr(out, "lang: [French           v][5]") && !strstr(out, "English") ? "yes" : out, "yes");
        sprintf(n, "%d %s %s", html_fields[5].nopt, html_opts[html_fields[5].opt0].text, html_opts[html_fields[5].opt0].value); eq("forms: list options captured", n, "2 English en");
        eq("forms: fields spaced from text", strstr(out, "Safe ( )[3]") ? "yes" : out, "yes");
    }
    {   /* 1990s pages: meta refresh, framesets */
        static char out[2000];
        const char *r = "<html><head><META HTTP-EQUIV=\"Refresh\" CONTENT=\"0; URL=/home/index.html\"></head><body></body></html>";
        html_to_text((const u8 *)r, (u32)strlen(r), out, sizeof out);
        char n[300]; sprintf(n, "%s %d", html_refresh, html_refresh_delay); eq("meta refresh found", n, "/home/index.html 0");
        const char *f = "<frameset cols=\"150,*\"><frame src=\"menu.html\" name=\"nav\"><frame src=\"/main.html\" name=\"main\"><frame src=\"ads.html\"></frameset><noframes>Get a browser with frames</noframes>";
        html_to_text((const u8 *)f, (u32)strlen(f), out, sizeof out);
        sprintf(n, "%d %d %d %s", html_frameset, html_nframes, html_main_frame, html_links[html_main_frame - 1]); eq("frameset: frames listed, main chosen", n, "1 3 2 /main.html");
        eq("frameset: frames shown as links", strstr(out, "Frame: nav[1]") && strstr(out, "Frame: main[2]") ? "yes" : out, "yes");
    }
    return fails;
}
