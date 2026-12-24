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
/* the words between a and b, without the tags */
static void words(const char *a, const char *b) {
    static const char *const drop[] = { "script", "style", "svg", 0 };
    while (a < b) {
        if (*a != '<') { putn(a, a + 1); a++; continue; }
        const char *te = tag_end(a, b); if (!te) return; int k; for (k = 0; drop[k]; k++) if (is_tag(a, b, drop[k])) break;
        if (drop[k] && te[-1] != '/') { char w[14] = "</"; int n = 2; for (const char *q = drop[k]; *q; q++) w[n++] = *q; w[n] = 0; const char *z = find(te, b, w); te = z ? tag_end(z, b) : 0; if (!te) return; }
        a = te + 1;
    }
}
static void head(const char *title) {
    put("<!doctype html><html><head><meta name=\"viewport\" content=\"width=device-width\"><title>"); put(title);
    put("</title><style>body{background:#fff;color:#202124}a{color:#1a0dab;text-decoration:none}p,h2{margin:0}.r{margin:10px 0 0}.t{font-weight:bold}.u{color:#207020;font-size:13px}.s{color:#5f6368;font-size:13px}</style></head><body>");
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
        u32 back = on; put("<div class=\"r\"><p class=\"t\"><a href=\""); putn(h, hz); put("\">"); u32 t0 = on; words(te + 1, z); { int seen = 0; for (u32 i = t0; i < on; i++) if ((u8)O[i] > 32) { seen = 1; break; } if (!seen) { on = back; continue; } }
        put("</a></p><p class=\"u\">"); { const char *s = find(h, hz, "://"), *q = s ? s + 3 : h; if (at_(q, hz, "www.")) q += 4; const char *w = q; while (w < hz && *w != '?' && *w != '#' && w - q < 60) w++; if (w > q && w[-1] == '/') w--; putn(q, w); } put("</p>");
        const char *next = find(z, e, "result-link"); if (!next) next = e;
        for (const char *d = z; (d = find(d, next, "description")) != 0; d += 11) {
            const char *b = d; int m = 0; while (b > z && *b != '<' && m < 600) b--, m++; const char *be = tag_end(b, next); if (*b != '<' || b[1] == '/' || !be || be < d || !has(b, be, "class", "description")) continue;
            const char *f = is_tag(b, next, "p") ? find(be, next, "</p>") : is_tag(b, next, "div") ? find(be, next, "</div>") : is_tag(b, next, "span") ? find(be, next, "</span>") : 0; if (!f) continue;
            put("<p>"); words(be + 1, f); put("</p>"); break;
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
int site_is_reddit(const char *u) {
    const char *h = u, *e = u + len_(u), *s; if (at_(h, e, "https://")) h += 8; else if (at_(h, e, "http://")) h += 7; else return 0;
    static const char *const names[] = { "www.reddit.com", "reddit.com", "old.reddit.com", "m.reddit.com", "new.reddit.com", "sh.reddit.com", "np.reddit.com", 0 };
    for (int k = 0; names[k]; k++) { s = h + len_(names[k]); if (at_(h, e, names[k]) && (!*s || *s == '/' || *s == '?' || *s == '#')) return !at_(s, e, "/media"); }
    return 0;
}
u32 site_reddit_note(const char *u, char *o, u32 max) {
    O = o; on = 0; omax = max; head("Reddit"); put("<h2>Reddit doesn't work here</h2><p class=\"r\">Reddit turns small browsers like Halcyon's away: its pages come up empty or with an error. Nothing is wrong with your 3DS or your Wi-Fi.</p><p class=\"r\">A phone or a computer can open it.</p><p class=\"r\"><a href=\"halcyon:anyway/");
    for (; *u && *u != '#'; u++) { if (*u == '"') put("%22"); else if (*u == '<') put("%3C"); else putn(u, u + 1); } put("\">Try it anyway</a></p></body></html>"); return on >= omax ? 0 : on;
}
