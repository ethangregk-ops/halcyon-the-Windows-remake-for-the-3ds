/* See sites.h. Written from what these pages are known to be made of (class names and data- attributes), and careful about everything else:
 * whatever isn't found is left out, and a page without any results is given back as it came. */
#include "sites.h"
static char *O; static u32 on, omax;
static void put(const char *s) { while (*s && on < omax) O[on++] = *s++; }
static void putn(const char *a, const char *b) { while (a < b && on < omax) O[on++] = *a++; }
static int len_(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int at_(const char *p, const char *e, const char *w) { for (; *w; p++, w++) if (p >= e || *p != *w) return 0; return 1; }
static const char *find(const char *p, const char *e, const char *w) { int n = len_(w); for (; p && p + n <= e; p++) if (*p == *w && at_(p, e, w)) return p; return 0; }
static const char *tag_end(const char *p, const char *e) { char q = 0; for (; p < e; p++) { if (q) { if (*p == q) q = 0; } else if (*p == '"' || *p == '\'') q = *p; else if (*p == '>') return p; } return 0; }     /* p: at '<' */
/* an attribute of the tag [t, te): where its value is */
static const char *attr(const char *t, const char *te, const char *name, const char **end) {
    int n = len_(name); char q = 0;
    for (const char *p = t + 1; p < te; p++) {
        if (q) { if (*p == q) q = 0; continue; } if (*p == '"' || *p == '\'') { q = *p; continue; }
        if (((u8)p[-1] <= 32 || p[-1] == '"') && at_(p, te, name) && p + n + 1 < te && p[n] == '=' && (p[n + 1] == '"' || p[n + 1] == '\'')) { const char *v = p + n + 2, *z = v; while (z < te && *z != p[n + 1]) z++; *end = z; return v; }
    }
    return 0;
}
static int has(const char *t, const char *te, const char *name, const char *word) {     /* the attribute has this word (class="a b c") */
    const char *z, *v = attr(t, te, name, &z); int n = len_(word); if (!v) return 0;
    for (; v + n <= z; v++) if (at_(v, z, word) && ((u8)v[-1] <= 32 || v[-1] == '"' || v[-1] == '\'') && (v + n == z || (u8)v[n] <= 32)) return 1; return 0;
}
static int is_tag(const char *p, const char *e, const char *t) { int n = len_(t); return p + n + 1 < e && *p == '<' && at_(p + 1, e, t) && !((p[n + 1] >= 'a' && p[n + 1] <= 'z') || (p[n + 1] >= '0' && p[n + 1] <= '9') || p[n + 1] == '-'); }
/* what's between a and b. all 0: only its words (tags become nothing); 1: simple tags too, without their attributes, but for links' */
static void inner(const char *a, const char *b, int all) {
    static const char *const drop[] = { "script", "style", "svg", "form", "iframe", "button", "noscript", 0 }, *const keep[] = { "p", "a", "b", "strong", "i", "em", "ul", "ol", "li", "blockquote", "pre", "code", "br", "hr", "h1", "h2", "h3", "h4", "h5", "h6", "table", "tr", "td", "th", "del", "sup", 0 };
    while (a < b) {
        if (*a != '<') { putn(a, a + 1); a++; continue; }
        const char *te = tag_end(a, b); if (!te) return; int k;
        for (k = 0; drop[k]; k++) if (is_tag(a, b, drop[k])) break;
        if (drop[k]) { char w[14] = "</"; int n = 2; for (const char *q = drop[k]; *q; q++) w[n++] = *q; w[n] = 0; const char *z = te[-1] == '/' ? 0 : find(te, b, w); const char *ze = z ? tag_end(z, b) : te; if (!ze) return; a = ze + 1; continue; }
        if (all) {
            int close = a + 1 < b && a[1] == '/';
            for (k = 0; keep[k]; k++) if (close ? (at_(a + 2, b, keep[k]) && a + 2 + len_(keep[k]) == te) : is_tag(a, b, keep[k])) break;
            if (keep[k]) { put(close ? "</" : "<"); put(keep[k]); if (!close && k == 1) { const char *z, *v = attr(a, te, "href", &z); if (v) { put(" href=\""); putn(v, z); put("\""); } } put(">"); }
        }
        a = te + 1;
    }
}
static void head(const char *title) {
    put("<!doctype html><html><head><meta name=\"viewport\" content=\"width=device-width\"><title>"); put(title);
    put("</title><style>body{background:#fff;color:#202124}a{color:#1a0dab;text-decoration:none}p,h2{margin:0}.r{margin:10px 0 0}.t{font-weight:bold}.u{color:#207020;font-size:13px}.s{color:#5f6368;font-size:13px}.c{border-left:2px solid #c0c8d4;padding-left:8px;margin:8px 0 0}</style></head><body>");
}

/* =============================== Startpage =============================== */
u32 site_startpage(const char *in, u32 n, const char *query, char *o, u32 max) {
    const char *p = in, *e = in + n, *last = 0, *laste = 0; int found = 0; O = o; on = 0; omax = max;
    const char *qi = query[0] ? 0 : find(in, e, "name=\"query\""), *qz = 0; if (qi) { while (qi > in && *qi != '<') qi--; const char *qe = tag_end(qi, e); qi = qe ? attr(qi, qe, "value", &qz) : 0; }
    head("Startpage"); put("<form action=\"/do/dsearch\" method=\"get\"><input type=\"hidden\" name=\"cat\" value=\"web\"><input type=\"hidden\" name=\"pl\" value=\"opensearch\"><input type=\"text\" name=\"query\" placeholder=\"Search\" value=\""); if (qi) putn(qi, qz); else put(query); put("\"> <input type=\"submit\" value=\"Search\"></form><p class=\"s\">Results from Startpage</p>");
    while ((p = find(p, e, "result-link")) != 0) {
        const char *a = p, *te, *hz, *h; int k = 0; while (a > in && *a != '<' && k < 1500) a--, k++;       /* the tag this word is in */
        p += 11; if (!is_tag(a, e, "a") || !(te = tag_end(a, e)) || te < p || !has(a, te, "class", "result-link") || !(h = attr(a, te, "href", &hz)) || !at_(h, hz, "http")) continue;
        const char *z = find(te, e, "</a>"); if (!z) break;
        int same = last && hz - h == laste - last; for (const char *x = h, *y = last; same && x < hz; x++, y++) if (*x != *y) same = 0;
        p = z; if (same) continue;
        u32 back = on; put("<div class=\"r\"><p class=\"t\"><a href=\""); putn(h, hz); put("\">"); u32 t0 = on; inner(te + 1, z, 0); { int seen = 0; for (u32 i = t0; i < on; i++) if ((u8)O[i] > 32) { seen = 1; break; } if (!seen) { on = back; continue; } }
        put("</a></p><p class=\"u\">"); { const char *s = find(h, hz, "://"), *q = s ? s + 3 : h; if (at_(q, hz, "www.")) q += 4; const char *w = q; while (w < hz && *w != '?' && *w != '#' && w - q < 60) w++; if (w > q && w[-1] == '/') w--; putn(q, w); } put("</p>");
        const char *next = find(z, e, "result-link"); if (!next) next = e;
        for (const char *d = z; (d = find(d, next, "description")) != 0; d += 11) {
            const char *b = d; int m = 0; while (b > z && *b != '<' && m < 600) b--, m++; const char *be = tag_end(b, next); if (*b != '<' || b[1] == '/' || !be || be < d || !has(b, be, "class", "description")) continue;
            const char *f = is_tag(b, next, "p") ? find(be, next, "</p>") : is_tag(b, next, "div") ? find(be, next, "</div>") : is_tag(b, next, "span") ? find(be, next, "</span>") : 0; if (!f) continue;
            put("<p>"); inner(be + 1, f, 0); put("</p>"); break;
        }
        put("</div>"); last = h; laste = hz; found++;
    }
    if (!found) return 0;
    /* the next page: its own form, when there is one */
    for (p = in; (p = find(p, e, "<form")) != 0; p++) {
        const char *z = find(p, e, "</form>"), *te = tag_end(p, e); if (!z || !te) break; if (te > z || !find(te, z, "name=\"page\"") || !(find(te, z, "Next") || find(te, z, "next"))) continue;
        const char *vz, *v = attr(p, te, "action", &vz); put("<form method=\"post\" action=\""); if (v) putn(v, vz); else put("/sp/search"); put("\">");
        for (const char *i = te; (i = find(i, z, "<input")) != 0; i++) { const char *ie = tag_end(i, z), *a, *az; if (!ie) break; if ((a = attr(i, ie, "name", &az)) != 0) { put("<input type=\"hidden\" name=\""); putn(a, az); put("\" value=\""); if ((a = attr(i, ie, "value", &az)) != 0) putn(a, az); put("\">"); } }
        put("<p class=\"r\"><input type=\"submit\" value=\"Next page\"></p></form>"); break;
    }
    put("</body></html>"); return on >= omax ? 0 : on;
}

/* =============================== old.reddit.com =============================== */
int site_reddit_url(char *u, int max) {
    const char *h = u, *s; int n = len_(u); if (at_(h, u + n, "https://")) h += 8; else if (at_(h, u + n, "http://")) h += 7; else return 0;
    static const char *const from[] = { "www.reddit.com", "reddit.com", "m.reddit.com", "new.reddit.com", "sh.reddit.com", "i.reddit.com", 0 }; int k;
    for (k = 0; from[k]; k++) { s = h + len_(from[k]); if (at_(h, u + n, from[k]) && (!*s || *s == '/' || *s == '?')) break; }
    if (!from[k]) return 0;
    static const char *const not[] = { "/media", "/login", "/register", "/account", "/svc", "/settings", "/gallery", 0 }; for (int i = 0; not[i]; i++) if (at_(s, u + n, not[i])) return 0;
    for (const char *q = s; *q && *q != '?'; q++) if (at_(q, u + n, "/s/")) return 0;                /* a short link: reddit says where it goes */
    static char t[2100]; int o = 0; for (const char *q = "https://old.reddit.com"; *q; q++) t[o++] = *q; if (*s != '/') t[o++] = '/';
    for (; *s && o < (int)sizeof t - 1; s++) t[o++] = *s; t[o] = 0; if (*s || o >= max) return 0;
    for (k = 0; k <= o; k++) u[k] = t[k]; return 1;
}
static void count(const char *t, const char *te, const char *name, const char *one, const char *many) { const char *z, *v = attr(t, te, name, &z); if (!v || v == z) return; putn(v, z); put(z - v == 1 && *v == '1' ? one : many); }
/* the writing inside <div class="md">: up to the </div> that ends it */
static const char *md_text(const char *p, const char *e, const char **b) {
    const char *d = find(p, e, "<div class=\"md\">"); if (!d) return 0; d += 16; int deep = 1;
    for (const char *q = d; q < e; q++) if (*q == '<') { if (is_tag(q, e, "div")) deep++; else if (at_(q, e, "</div>") && !--deep) { *b = q; return d; } }
    return 0;
}
u32 site_reddit(const char *in, u32 n, char *o, u32 max) {
    const char *p = in, *e = in + n, *z, *v; int posts = 0, comments = 0, open = 0, deep = 0, lv = 0; static int lev[64]; O = o; on = 0; omax = max;
    const char *tt = find(in, e, "<title>"), *tz = tt ? find(tt, e, "</title>") : 0;
    head("Reddit"); put("<form action=\"/search\" method=\"get\"><a href=\"/\"><b>Reddit</b></a> <input type=\"text\" name=\"q\" placeholder=\"Search Reddit\"> <input type=\"submit\" value=\"Search\"></form>");
    if (tt && tz) { put("<p class=\"s\">"); inner(tt + 7, tz, 0); put("</p>"); }
    if ((v = find(in, e, "class=\"tabmenu"))) { const char *f = find(v, e, "</ul>"); int c = 0; if (f) for (const char *a = v; (a = find(a, f, "<a ")) != 0 && c < 6; ) { const char *te = tag_end(a, f), *x = te ? find(te, f, "</a>") : 0, *hz, *h; if (!x) break; if ((h = attr(a, te, "href", &hz)) != 0) { put(c ? " | " : "<p>"); put("<a href=\""); putn(h, hz); put("\">"); inner(te + 1, x, 0); put("</a>"); c++; } a = x; } if (c) put("</p>"); }
    for (; p < e; p++) {
        if (*p != '<') continue;
        if (at_(p, e, "</div>")) { deep--; while (lv && lev[lv - 1] > deep) { lv--; if (lv < 5) { put("</div>"); open--; } } continue; }
        if (is_tag(p, e, "script") || is_tag(p, e, "style")) { const char *x = find(p, e, p[2] == 'c' ? "</script" : "</style"); if (!x) break; p = x; continue; }
        if (!is_tag(p, e, "div")) continue;
        const char *te = tag_end(p, e); if (!te) break; deep++;
        if (!has(p, te, "class", "thing")) { p = te; continue; }
        const char *next = te; while ((next = find(next, e, "<div")) != 0) { const char *ne = tag_end(next, e); if (!ne) { next = 0; break; } if (has(next, ne, "class", "thing")) break; next = ne; } if (!next) next = e;
        if (has(p, te, "class", "link") && !(has(p, te, "class", "promoted") || has(p, te, "class", "promotedlink"))) {
            const char *a = te, *ae = 0, *ax = 0, *hz = 0, *h = 0;
            while ((a = find(a, next, "<a ")) != 0) { ae = tag_end(a, next); if (!ae) { a = 0; break; } if (has(a, ae, "class", "title")) break; a = ae; }
            if (a && (ax = find(ae, next, "</a>")) != 0) {
                put("<div class=\"r\">");
                { const char *im = find(te, next, "<img"), *ie = im ? tag_end(im, next) : 0, *sz, *s = ie ? attr(im, ie, "src", &sz) : 0; if (s && im < a && find(s, sz, "thumbs.")) { put("<img align=\"left\" width=\"56\" src=\""); putn(s, sz); put("\"> "); } }
                put("<p class=\"t\"><a href=\""); if ((h = attr(a, ae, "href", &hz)) != 0) putn(h, hz); put("\">"); inner(ae + 1, ax, 0); put("</a></p><p class=\"s\">");
                if ((v = attr(p, te, "data-subreddit-prefixed", &z)) != 0) { put("<a href=\"/"); putn(v, z); put("/\">"); putn(v, z); put("</a> | "); }
                count(p, te, "data-score", " point | ", " points | ");
                if ((v = attr(p, te, "data-permalink", &z)) != 0) { put("<a href=\""); putn(v, z); put("\">"); u32 b0 = on; count(p, te, "data-comments-count", " comment", " comments"); if (on == b0) put("comments"); put("</a>"); }
                put("</p>"); const char *mb, *m = md_text(ax, next, &mb); if (m) { put("<p>"); inner(m, mb, 1); put("</p>"); } put("</div>"); posts++;
            }
        } else if (has(p, te, "class", "comment")) {
            if (lv < 64) { lev[lv++] = deep; if (lv <= 5) { put("<div class=\"c\">"); open++; } }
            put("<p class=\"s\"><b>"); if ((v = attr(p, te, "data-author", &z)) != 0) putn(v, z); else put("[deleted]"); put("</b>");
            { const char *s = find(te, next, "class=\"score unvoted\""), *x; if (s && (s = tag_end(s, next)) != 0 && (x = find(s, next, "</span>")) != 0) { put(" | "); inner(s + 1, x, 0); } } put("</p>");
            const char *mb, *m = md_text(te, next, &mb); if (m) inner(m, mb, 1); comments++;
        }
        p = te;
    }
    while (open-- > 0) put("</div>");
    if (!posts && !comments) return 0;
    if ((v = find(in, e, "class=\"next-button\"")) != 0) { const char *a = find(v, e, "<a "), *ae = a && a - v < 200 ? tag_end(a, e) : 0; if (ae && (v = attr(a, ae, "href", &z)) != 0) { put("<p class=\"r\"><a href=\""); putn(v, z); put("\"><b>Next page</b></a></p>"); } }
    put("</body></html>"); return on >= omax ? 0 : on;
}
int site_reddit_ok(const char *in, u32 n) { return find(in, in + n, "id=\"header\"") != 0; }      /* one of old.reddit.com's own pages, not an error */
