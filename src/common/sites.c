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

/* =============================== Reddit =============================== */
int site_reddit_url(char *u) {
    static const char old[] = "https://old.reddit.com"; int n = len_(u), k = sizeof old - 1;
    if (!at_(u, u + n, old) || (u[k] && u[k] != '/' && u[k] != '?' && u[k] != '#')) return 0;
    u[8] = u[9] = u[10] = 'w'; return 1;                     /* the same length */
}
/* the next element whose name is t (a whole word: "shreddit-post" isn't "shreddit-post-flair") */
static const char *elem(const char *p, const char *e, const char *t) { for (p++; (p = find(p, e, t)) != 0; p++) if (p[-1] == '<' && is_tag(p - 1, e, t)) return p - 1; return 0; }
/* the element that has attribute name=value (or, part: a value that holds this): its insides, up to the end tag that belongs to it */
static const char *holder(const char *p, const char *e, const char *name, const char *value, int part, const char **end) {
    for (const char *q = p; (q = find(q, e, value)) != 0; q++) {
        const char *t = q; int k = 0; while (t > p && *t != '<' && k < 900) t--, k++; const char *te = tag_end(t, e), *z, *v; if (*t != '<' || t[1] == '/' || !te || te < q || !(v = attr(t, te, name, &z)) || q < v || q >= z || (!part && (q != v || z - v != len_(value)))) continue;
        char w[24]; int n = 0; for (const char *c = t + 1; n < 23 && c < te && (u8)*c > 32 && *c != '/'; c++) w[n++] = *c; w[n] = 0; int deep = 1;
        for (const char *c = te + 1; c < e; c++) if (*c == '<') { if (is_tag(c, e, w)) deep++; else if (c + 2 + n < e && c[1] == '/' && at_(c + 2, e, w) && (c[2 + n] == '>' || (u8)c[2 + n] <= 32) && !--deep) { *end = c; return te + 1; } }
        *end = e; return te + 1;
    }
    return 0;
}
static int num_of(const char *t, const char *te, const char *name) { const char *z, *v = attr(t, te, name, &z); int n = 0; if (v) for (; v < z && *v >= '0' && *v <= '9' && n < 100000; v++) n = n * 10 + *v - '0'; return n; }
static void count(const char *t, const char *te, const char *name, const char *one, const char *many) { const char *z, *v = attr(t, te, name, &z); if (!v || v == z) return; putn(v, z); put(z - v == 1 && *v == '1' ? one : many); }
static int bare(const char *t, const char *te, const char *name) { for (const char *p = t; (p = find(p, te, name)) != 0; p++) { char c = p[len_(name)]; if ((u8)p[-1] <= 32 && (c == '>' || c == '=' || (u8)c <= 32)) return 1; } return 0; }
/* the other lists of the same part of Reddit: its ordinary pages. (What its scripts fetch more posts from is closed to browsers.) */
static void sorts(const char *url, const char *ue, const char *first) {
    static const char *const nm[] = { "Hot", "New", "Top", "Rising" }, *const ad[] = { "hot/", "new/", "top/", "rising/" };
    const char *r = find(url, ue, "reddit.com/r/"), *z; if (!r) return; r += 10; z = r + 3; while (z < ue && *z != '/' && *z != '?' && *z != '#') z++; if (z == r + 3) return;
    const char *now = z < ue && *z == '/' ? z + 1 : ue; put("<p class=\"r\">"); put(first);
    for (int k = 0; k < 4; k++) { if (k) put(" | "); int here = at_(now, ue, ad[k]) || (!k && (now >= ue || *now == '?')); if (here) { put("<b>"); put(nm[k]); put("</b>"); continue; } put("<a href=\""); putn(r, z); put("/"); put(ad[k]); put("\">"); put(nm[k]); put("</a>"); } put("</p>");
    if (at_(now, ue, "top/")) {                              /* the best of a day, a week... : other posts each time */
        static const char *const tn[] = { "Today", "Week", "Month", "Year", "All time" }, *const ta[] = { "day", "week", "month", "year", "all" }; const char *t = find(now, ue, "t="); while (t && t[-1] != '?' && t[-1] != '&') t = find(t + 1, ue, "t="); put("<p>");
        for (int k = 0; k < 5; k++) { if (k) put(" | "); if (t ? at_(t + 2, ue, ta[k]) : !k) { put("<b>"); put(tn[k]); put("</b>"); continue; } put("<a href=\""); putn(r, z); put("/top/?t="); put(ta[k]); put("\">"); put(tn[k]); put("</a>"); } put("</p>");
    }
}
/* the next few posts: the same page's address, from after the last post on */
static void next_posts(const char *url, const char *ue, const char *id, const char *idz) {
    const char *q = url, *t; while (q < ue && *q != '?' && *q != '#') q++; for (const char *c = id; c < idz; c++) if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_')) return;
    put("<p class=\"r\"><a href=\""); putn(url, q); put("?"); t = find(q, ue, "t="); while (t && t[-1] != '?' && t[-1] != '&') t = find(t + 1, ue, "t="); if (t) { const char *z = t; while (z < ue && *z != '&' && *z != '#') z++; putn(t, z); put("&amp;"); } put("after="); putn(id, idz); put("\"><b>Next posts</b></a></p>");
}
/* The regular site keeps what it knows of a post in <shreddit-post ...>'s attributes, and a comment's in <shreddit-comment ...>'s. url: the page's address */
u32 site_reddit(const char *url, const char *in, u32 n, char *o, u32 max) {
    const char *e = in + n, *p = in, *z, *v, *ue = url + len_(url); const char *id = 0, *idz = 0, *aft = find(url, ue, "after=t3_"); int same = 0, posts = 0, comments = 0, thread = find(url, ue, "/comments/") != 0; O = o; on = 0; omax = max;
    head("Reddit"); put("<form action=\"https://www.reddit.com/search/\" method=\"get\"><a href=\"https://www.reddit.com/r/popular/\"><b>Reddit</b></a> <input type=\"text\" name=\"q\" placeholder=\"Search Reddit\"> <input type=\"submit\" value=\"Search\"></form>");
    { const char *t = find(in, e, "<title"), *te = t ? tag_end(t, e) : 0, *x = te ? find(te, e, "</title>") : 0; if (x) { put("<p class=\"s\">"); inner(te + 1, x, 0); put("</p>"); } }
    if (!thread) sorts(url, ue, "");
    while ((p = elem(p, e, "shreddit-post")) != 0 && posts < 100) {
        const char *te = tag_end(p, e); if (!te) break; const char *next = elem(te, e, "shreddit-post"); if (!next) next = e; { const char *c = elem(te, next, "shreddit-comment"); if (c) next = c; }
        const char *lz = 0, *link = attr(p, te, "permalink", &lz), *tz, *t = attr(p, te, "post-title", &tz); if (!t || t == tz || !link) { p = te; continue; }
        put("<div class=\"r\">"); if ((v = attr(p, te, "subreddit-prefixed-name", &z)) != 0) { put("<p class=\"s\"><a href=\"/"); putn(v, z); put("/\">"); putn(v, z); put("</a></p>"); }
        put("<p class=\"t\"><a href=\""); putn(link, lz); put("\">"); for (const char *q = t; q < tz; q++) if (*q == '<') put("&lt;"); else putn(q, q + 1); put("</a></p>");
        if (!bare(p, te, "nsfw") && !bare(p, te, "spoiler")) {      /* its picture: the page's own smaller copy */
            for (const char *q = te; (q = find(q, next, "<img")) != 0; q++) { const char *ie = tag_end(q, next), *sz, *s; if (!ie) break; if ((s = attr(q, ie, "src", &sz)) != 0 && find(s, sz, "preview.redd.it/")) { put("<p><a href=\""); putn(link, lz); put("\"><img width=\"400\" src=\""); putn(s, sz); put("\"></a></p>"); break; } q = ie; } }
        { const char *b, *m = holder(te, next, "slot", "text-body", 0, &b); if (!m) m = holder(te, next, "id", "-post-rtjson-content", 1, &b); if (m) { if (thread) inner(m, b, 1); else { put("<p>"); u32 at = on; inner(m, b, 0); if (on > at + 240) { on = at + 240; while (on > at && ((u8)O[on] & 0xC0) == 0x80) on--; for (u32 k = on; k > at && k + 9 > on; k--) if (O[k - 1] == '&') { on = k - 1; break; } put("..."); } put("</p>"); } } }
        put("<p class=\"s\">"); count(p, te, "score", " point | ", " points | "); put("<a href=\""); putn(link, lz); put("\">"); { u32 at = on; count(p, te, "comment-count", " comment", " comments"); if (on == at) put("Comments"); } put("</a>");
        if ((v = attr(p, te, "content-href", &z)) != 0 && (at_(v, z, "http://") || at_(v, z, "https://")) && !at_(v, z, "https://www.reddit.com/") && !find(v, z, "redd.it")) { const char *h = find(v, z, "://"); h += 3; const char *he = h; while (he < z && *he != '/') he++; put(" | <a href=\""); putn(v, z); put("\">"); putn(h, he); put("</a>"); }
        put("</p></div>"); posts++;
        if ((v = attr(p, te, "id", &z)) != 0 && at_(v, z, "t3_")) { id = v; idz = z; if (aft) { const char *x = aft + 6, *y = v; while (x < ue && y < z && *x == *y) x++, y++; if (y == z && (x == ue || *x == '&' || *x == '#')) same = 1; } }
        p = te;
    }
    for (p = in; (p = elem(p, e, "shreddit-comment")) != 0 && comments < 400; ) {
        const char *te = tag_end(p, e); if (!te) break; const char *next = elem(te, e, "shreddit-comment"); if (!next) next = e;
        const char *b, *m = holder(te, next, "slot", "comment", 0, &b); if (!m) m = holder(te, next, "id", "-rtjson-content", 1, &b); if (!m) { p = te; continue; }
        int d = num_of(p, te, "depth"); if (d > 4) d = 4; for (int k = 0; k <= d; k++) put("<div class=\"c\">");
        put("<p class=\"s\"><b>"); if ((v = attr(p, te, "author", &z)) != 0 && z > v) putn(v, z); else put("[deleted]"); put("</b> "); { const char *sz, *s = attr(p, te, "score", &sz); if (s && sz > s) { put("| "); count(p, te, "score", " point", " points"); } } put("</p>"); inner(m, b, 1);
        for (int k = 0; k <= d; k++) put("</div>"); comments++; p = te;
    }
    if (!posts && !comments) {                               /* a search's results: links to posts */
        const char *last = 0, *lastz = 0; if (!find(url, ue, "/search")) return 0;
        for (p = in; (p = find(p, e, "<a ")) != 0 && posts < 100; ) {
            const char *te = tag_end(p, e), *hz, *h; if (!te) break; const char *x = find(te, e, "</a>"); if (!x) break; h = attr(p, te, "href", &hz); const char *a = p; p = te;
            if (!h || !find(h, hz, "/comments/")) continue; int same = last && lastz - last == hz - h; for (const char *q = h, *y = last; same && q < hz; q++, y++) if (*q != *y) same = 0; if (same) continue;
            u32 back = on; put("<div class=\"r\"><p class=\"t\"><a href=\""); putn(h, hz); put("\">"); u32 at = on; if ((v = attr(a, te, "aria-label", &z)) != 0 && z > v) putn(v, z); else inner(te + 1, x, 0);
            int seen = 0; for (u32 k = at; k < on; k++) seen += (u8)O[k] > 32; if (seen < 4) { on = back; continue; } put("</a></p>");
            const char *r = find(h, hz, "/r/"); if (r) { const char *re = r + 3; while (re < hz && *re != '/') re++; put("<p class=\"s\">"); putn(r + 1, re); put("</p>"); } put("</div>"); last = h; lastz = hz; posts++;
        }
        if (!posts) return 0;
    } else if (thread && !comments && !find(in, e, "comment-count=\"0\"")) return 0;      /* its comments aren't in a form known here: the page as it is */
    if (!thread && !comments) {
        if (same) put("<p class=\"r\">Reddit gives no more posts of this list. The others have different ones:</p>"); else if (id && find(url, ue, "reddit.com/r/")) next_posts(url, ue, id, idz);
        sorts(url, ue, "More: "); }
    put("</body></html>"); return on >= omax ? 0 : on;
}
int site_reddit_empty(const char *url, const char *in, u32 n) {      /* the front page, without any posts in it */
    const char *h = "https://www.reddit.com"; int k = len_(h); return at_(url, url + len_(url), h) && (!url[k] || (url[k] == '/' && (!url[k + 1] || url[k + 1] == '?'))) && find(in, in + n, "<shreddit-app") && !elem(in, in + n, "shreddit-post");
}
