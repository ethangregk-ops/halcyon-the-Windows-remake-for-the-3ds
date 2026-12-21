/* Halcyon: HTML to readable text with numbered links, plus URL helpers. */
#include "gfx.h"
#include "html.h"

char html_links[HTML_MAX_LINKS][HTML_LINK_LEN];
int html_nlinks;
char html_js[HTML_JS_MAX]; static int html_js_len; int html_onload;
/* keep JavaScript code for later (a handler); returns its offset + 1, or 0 */
static int js_keep(const char *a, const char *b, const char *c) {
    int n = 0; const char *parts[3] = { a, b, c };
    for (int i = 0; i < 3; i++) if (parts[i]) n += strlen_(parts[i]);
    if (html_js_len + n + 1 >= HTML_JS_MAX) return 0;
    int at = html_js_len;
    for (int i = 0; i < 3; i++) if (parts[i]) for (const char *q = parts[i]; *q; q++) html_js[html_js_len++] = *q;
    html_js[html_js_len++] = 0;
    return at + 1;
}
static void js_link(char *out, int max, int h) { out[0] = 0; if (!h) return; cat_(out, "javascript:@"); char t[8]; itoa_(h - 1, t); cat_(out, t); (void)max; }
u8 html_link_pic[HTML_MAX_LINKS];
HtmlField html_fields[HTML_MAX_FIELDS]; int html_nfields;
HtmlForm html_forms[HTML_MAX_FORMS]; int html_nforms;
u8 html_link_field[HTML_MAX_LINKS];
HtmlOpt html_opts[HTML_MAX_OPTS]; int html_nopts;
int html_styled;
HtmlPicInfo html_pic[HTML_MAX_LINKS];
static int hexd(char c) { c = (char)(c | 32); return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
/* "#rrggbb", "#rgb", "rrggbb" or a colour name -> 0xRRGGBB */
static int parse_color(const char *v, u32 *rgb) {
    while (*v == ' ') v++;
    int n = 0; while (v[n] && v[n] != ' ' && v[n] != ';' && v[n] != '!') n++;
    const char *h = v[0] == '#' ? v + 1 : v; int hn = v[0] == '#' ? n - 1 : n;
    int ok = hn == 6 || hn == 3; for (int i = 0; i < hn && ok; i++) ok = hexd(h[i]) >= 0;
    if (ok && hn == 6) { u32 r = 0; for (int i = 0; i < 6; i++) r = r << 4 | (u32)hexd(h[i]); *rgb = r; return 1; }
    if (ok && hn == 3) { *rgb = (u32)(hexd(h[0]) * 17) << 16 | (u32)(hexd(h[1]) * 17) << 8 | (u32)(hexd(h[2]) * 17); return 1; }
    static const struct { const char *n; u32 c; } names[] = {
        {"black",0x000000},{"silver",0xC0C0C0},{"gray",0x808080},{"grey",0x808080},{"white",0xFFFFFF},{"maroon",0x800000},{"red",0xFF0000},
        {"purple",0x800080},{"fuchsia",0xFF00FF},{"magenta",0xFF00FF},{"green",0x008000},{"lime",0x00FF00},{"olive",0x808000},{"yellow",0xFFFF00},
        {"navy",0x000080},{"blue",0x0000FF},{"teal",0x008080},{"aqua",0x00FFFF},{"cyan",0x00FFFF},{"orange",0xFFA500},{"darkblue",0x00008B},
        {"darkred",0x8B0000},{"darkgreen",0x006400},{"lightgray",0xD3D3D3},{"lightgrey",0xD3D3D3},{"darkgray",0xA9A9A9},{"darkgrey",0xA9A9A9},
        {"gold",0xFFD700},{"brown",0xA52A2A},{"pink",0xFFC0CB},{"beige",0xF5F5DC},{"ivory",0xFFFFF0},{"lightblue",0xADD8E6},{"lightyellow",0xFFFFE0},
        {"lightgreen",0x90EE90},{"skyblue",0x87CEEB},{"tan",0xD2B48C},{"wheat",0xF5DEB3},{"khaki",0xF0E68C},{"cornsilk",0xFFF8DC},{"gainsboro",0xDCDCDC},
        {"whitesmoke",0xF5F5F5},{"lavender",0xE6E6FA},{"steelblue",0x4682B4},{"royalblue",0x4169E1},{"midnightblue",0x191970},{"crimson",0xDC143C},
        {"firebrick",0xB22222},{"darkorange",0xFF8C00},{"indigo",0x4B0082},{"violet",0xEE82EE},{"salmon",0xFA8072},{"coral",0xFF7F50},{"chocolate",0xD2691E} };
    for (unsigned k = 0; k < sizeof names / sizeof *names; k++) {
        int l = strlen_(names[k].n); if (l != n) continue;
        int m = 1; for (int i = 0; i < l && m; i++) m = (char)(v[i] | 32) == names[k].n[i];
        if (m) { *rgb = names[k].c; return 1; }
    }
    return 0;
}
/* a few inline CSS properties: color, background(-color), text-align, display:none, font-weight:bold */
typedef struct { int has_color, has_bg, hide, bold; u32 color, bg; char align; } Css;
static void parse_css(const char *st, Css *c) {
    memset(c, 0, sizeof *c);
    while (*st) {
        while (*st == ' ' || *st == ';') st++;
        char prop[24]; int k = 0; while (*st && *st != ':' && *st != ';' && k < 23) { prop[k++] = (char)(*st | 32); st++; } prop[k] = 0;
        while (k && prop[k - 1] == ' ') prop[--k] = 0;
        if (*st != ':') { while (*st && *st != ';') st++; continue; }
        st++; while (*st == ' ') st++;
        char val[40]; k = 0; while (*st && *st != ';' && k < 39) { val[k++] = *st; st++; } val[k] = 0;
        for (int q = 0; val[q]; q++) val[q] = (char)(val[q] | (val[q] >= 'A' && val[q] <= 'Z' ? 32 : 0));
        if (!mem_cmp(prop, "color", 6)) c->has_color = parse_color(val, &c->color);
        else if (!mem_cmp(prop, "background-color", 17) || !mem_cmp(prop, "background", 11)) c->has_bg = parse_color(val, &c->bg);
        else if (!mem_cmp(prop, "text-align", 11)) c->align = val[0] == 'c' ? 'C' : val[0] == 'r' ? 'R' : val[0] == 'l' ? 'L' : 0;
        else if (!mem_cmp(prop, "display", 8) && !mem_cmp(val, "none", 4)) c->hide = 1;
        else if (!mem_cmp(prop, "visibility", 11) && !mem_cmp(val, "hidden", 6)) c->hide = 1;
        else if (!mem_cmp(prop, "font-weight", 12) && (val[0] == 'b' || val[0] >= '6')) c->bold = 1;
    }
}
char html_refresh[HTML_LINK_LEN]; int html_refresh_delay, html_nframes, html_main_frame, html_frameset;
void html_field_show(char *text, int f) {
    HtmlField *d = &html_fields[f];
    if (d->type == FLD_CHECK || d->type == FLD_RADIO) { text[d->slot + 1] = d->checked ? (d->type == FLD_CHECK ? 'x' : '*') : ' '; return; }
    if (d->type == FLD_SELECT) {                            /* the chosen option's text, then a down arrow */
        const char *t = d->nopt && d->cur < d->nopt ? html_opts[d->opt0 + d->cur].text : "";
        int n = 0; while (t[n]) n++;
        for (int k = 0; k < HTML_SLOT - 2; k++) text[d->slot + k] = k < n ? t[k] : ' ';
        if (n > HTML_SLOT - 2) text[d->slot + HTML_SLOT - 3] = '.';
        text[d->slot + HTML_SLOT - 2] = ' '; text[d->slot + HTML_SLOT - 1] = 'v'; return;
    }
    int k = 0, n = strlen_(d->value), start = n > HTML_SLOT ? n - HTML_SLOT : 0;     /* the end of long text */
    for (; k < HTML_SLOT; k++) {
        char c = start + k < n ? d->value[start + k] : '_';
        if (d->type == FLD_PASSWORD && start + k < n) c = '*';
        text[d->slot + k] = c >= 32 && c < 127 ? c : '?';
    }
}
char html_title[64];

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

/* Read the value of attribute `name` inside a tag body [p, end). */
static int attr(const u8 *p, const u8 *end, const char *name, char *out, int max) {
    int nl = strlen_(name);
    for (const u8 *q = p; q + nl < end; q++) {
        int m = 1; for (int i = 0; i < nl; i++) if (lower(q[i]) != name[i]) { m = 0; break; }
        if (!m || (q > p && q[-1] != ' ' && q[-1] != '\t' && q[-1] != '\n' && q[-1] != '\r')) continue;
        const u8 *v = q + nl; while (v < end && (*v == ' ' || *v == '\t')) v++;
        if (v >= end || *v != '=') continue;
        v++; while (v < end && (*v == ' ' || *v == '\t')) v++;
        u8 quote = (v < end && (*v == '"' || *v == '\'')) ? *v++ : 0;
        int k = 0;
        while (v < end && k < max - 1 && (quote ? *v != quote : (*v != ' ' && *v != '>'))) {
            if (*v == '&' && v + 4 < end && v[1] == 'a' && v[2] == 'm' && v[3] == 'p' && v[4] == ';') { out[k++] = '&'; v += 5; continue; }
            out[k++] = (char)*v++;
        }
        out[k] = 0; return 1;
    }
    return 0;
}

/* Fold a Unicode code point to something the 5x8 ASCII font can show. */
static char fold(u32 cp) {
    if (cp >= 32 && cp < 127) return (char)cp;
    switch (cp) {
    case 0xA0: case 0x2002: case 0x2003: case 0x2009: return ' ';
    case 0x2018: case 0x2019: case 0x201A: case 0x2032: case 0xB4: return '\'';
    case 0x201C: case 0x201D: case 0x201E: case 0x2033: case 0xAB: case 0xBB: return '"';
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: case 0x2212: return '-';
    case 0x2022: case 0xB7: case 0x2026: return '.';
    case 0xD7: return 'x';
    }
    if ((cp >= 0xC0 && cp <= 0xC5) || cp == 0xE0 || (cp >= 0xE1 && cp <= 0xE5)) return cp < 0xE0 ? 'A' : 'a';
    if (cp == 0xC7) return 'C'; if (cp == 0xE7) return 'c';
    if (cp >= 0xC8 && cp <= 0xCB) return 'E'; if (cp >= 0xE8 && cp <= 0xEB) return 'e';
    if (cp >= 0xCC && cp <= 0xCF) return 'I'; if (cp >= 0xEC && cp <= 0xEF) return 'i';
    if (cp == 0xD1) return 'N'; if (cp == 0xF1) return 'n';
    if ((cp >= 0xD2 && cp <= 0xD6) || cp == 0xD8) return 'O'; if ((cp >= 0xF2 && cp <= 0xF6) || cp == 0xF8) return 'o';
    if (cp >= 0xD9 && cp <= 0xDC) return 'U'; if (cp >= 0xF9 && cp <= 0xFC) return 'u';
    if (cp == 0xDF) return 's';
    return '?';
}

u32 html_to_text(const u8 *h, u32 n, char *out, u32 max) {
    u32 o = 0, i = 0; int space = 0, skip = 0, in_title = 0, tl = 0, link_open = -1;
    html_nlinks = 0; html_title[0] = 0; html_nfields = 0; html_nforms = 0; html_nopts = 0; html_js_len = 0; html_onload = 0;
    html_refresh[0] = 0; html_refresh_delay = 0; html_nframes = 0; html_frameset = 0; html_main_frame = 0; int best_frame_score = -1; int in_object = 0;
    int cur_form = -1, btn_open = -1, sel_field = -1, opt_open = -1, opt_noval = 0;
    /* styled mode: open elements that pushed something (to undo at their end), tables, lists */
    enum { F_COL = 1, F_ALIGN = 2, F_IND = 4, F_PRE = 8, F_BIG = 16, F_BOLD = 32, F_HIDE = 64 };
    struct { char tag[12]; u8 fl; int count; } es[64]; int nes = 0, es_floor = 0, hide = 0, pre = 0;
    struct { int in_row, in_cell, floor; u32 tbg, rbg, cbg; } ts[8]; int td = 0;
    u32 page_bg = 0xFFFFFF;
    #define NONE_BG 0xFF000000u
    #define CUR_BG() ({ u32 b_ = page_bg; for (int q_ = 0; q_ < td; q_++) { if (ts[q_].tbg != NONE_BG) b_ = ts[q_].tbg; if (ts[q_].rbg != NONE_BG) b_ = ts[q_].rbg; if (ts[q_].cbg != NONE_BG) b_ = ts[q_].cbg; } b_; })
    #define NL() do { if (o && out[o - 1] != '\n') EMIT('\n'); } while (0)
    #define HEX6(v_) do { for (int s_ = 20; s_ >= 0; s_ -= 4) EMIT("0123456789ABCDEF"[((v_) >> s_) & 15]); } while (0)
    #define UNDO(fl_) do { u8 f_ = (fl_); if (f_ & F_BOLD) EMIT('\x04'); if (f_ & F_BIG) EMIT('\x02'); if (f_ & F_COL) EMIT('\x0f'); \
                           if (f_ & F_ALIGN) { NL(); EMIT('\x0c'); } if (f_ & F_IND) { NL(); EMIT('\x1d'); } if (f_ & F_PRE) { EMIT('\x18'); pre--; } if (f_ & F_HIDE) hide--; } while (0)
    #define PUSH(name_, fl_) do { if (nes < 64) { int k_ = 0; for (; (name_)[k_] && k_ < 11; k_++) es[nes].tag[k_] = (name_)[k_]; es[nes].tag[k_] = 0; es[nes].fl = (u8)(fl_); es[nes].count = 0; nes++; } } while (0)
    #define POPTO(name_) do { int k_ = nes - 1; while (k_ >= es_floor && mem_cmp(es[k_].tag, (name_), strlen_(name_) + 1)) k_--; \
                              if (k_ >= es_floor) while (nes > k_) { nes--; UNDO(es[nes].fl); } } while (0)
    #define POPALL(floor_) do { while (nes > (floor_)) { nes--; UNDO(es[nes].fl); } } while (0)
    #define CELL_END() do { if (td && ts[td - 1].in_cell) { POPALL(ts[td - 1].floor); NL(); EMIT('\x13'); ts[td - 1].in_cell = 0; ts[td - 1].cbg = NONE_BG; es_floor = ts[td - 1].floor; } } while (0)
    #define ROW_END() do { CELL_END(); if (td && ts[td - 1].in_row) { EMIT('\x14'); ts[td - 1].in_row = 0; ts[td - 1].rbg = NONE_BG; } } while (0)
    #define EMIT(c) do { if (o + 1 < max) out[o++] = (char)(c); } while (0)
    while (i < n && o + 2 < max) {
        u8 c = h[i];
        if (c == '<') {
            u32 j = i + 1; int close = 0; if (j < n && h[j] == '/') { close = 1; j++; }
            char tag[12]; int t = 0;
            while (j < n && t < 11 && ((lower(h[j]) >= 'a' && lower(h[j]) <= 'z') || (h[j] >= '0' && h[j] <= '9'))) tag[t++] = (char)lower(h[j++]);
            tag[t] = 0;
            const u8 *body = h + j;
            {   /* the tag ends at '>' - but not one inside a quoted attribute value (scripts: onclick="a>b") */
                u32 j0 = j, eq = 0; u8 q = 0; u32 qs = 0;
                while (j < n) {
                    u8 c2 = h[j];
                    if (q) { if (c2 == q) q = 0; else if (j - qs > 2000) { j = j0; while (j < n && h[j] != '>') j++; break; } }
                    else if (c2 == '>') break;
                    else if (c2 == '=') eq = 1;
                    else if ((c2 == '"' || c2 == '\'') && eq) { q = c2; qs = j; eq = 0; }
                    else if (c2 != ' ' && c2 != '\t' && c2 != '\n' && c2 != '\r') eq = 0;
                    j++;
                }
            }
            const u8 *body_end = h + j;
            i = j + 1;
            #define IS(s) (!mem_cmp(tag, s, (int)sizeof(s)))
            if (IS("script") || IS("style") || IS("noscript")) skip = !close;   /* (scripts run before this: see Web) */
            if (IS("body") && !close) { static char ol[1200]; if (attr(body, body_end, "onload", ol, sizeof ol) && ol[0]) html_onload = js_keep(ol, 0, 0); }
            if (html_styled && !skip) {
                char av[48]; u32 rgb; Css css; char stv[200];
                if (attr(body, body_end, "style", stv, sizeof stv)) parse_css(stv, &css); else memset(&css, 0, sizeof css);
                int block = IS("p") || IS("div") || IS("h1") || IS("h2") || IS("h3") || IS("h4") || IS("h5") || IS("h6") || IS("table") || IS("ul") || IS("ol") ||
                            IS("center") || IS("pre") || IS("hr") || IS("blockquote") || IS("form") || IS("dl");
                if (block && !close) POPTO("p");                      /* a new block ends an open paragraph */
                if (IS("body") && !close) {
                    #define SETK(k_, v_) do { EMIT('\x1a'); EMIT(k_); HEX6(v_); EMIT('\x1a'); } while (0)
                    if (attr(body, body_end, "bgcolor", av, sizeof av) && parse_color(av, &rgb)) { page_bg = rgb; SETK('B', rgb); }
                    else if (css.has_bg) { page_bg = css.bg; SETK('B', css.bg); }
                    if (attr(body, body_end, "text", av, sizeof av) && parse_color(av, &rgb)) SETK('T', rgb);
                    else if (css.has_color) SETK('T', css.color);
                    if (attr(body, body_end, "link", av, sizeof av) && parse_color(av, &rgb)) SETK('L', rgb);
                    char bgi[HTML_LINK_LEN];
                    if (attr(body, body_end, "background", bgi, sizeof bgi) && bgi[0] && html_nlinks < HTML_MAX_LINKS) {
                        int k = 0; while (bgi[k] && k < HTML_LINK_LEN - 1) { html_links[html_nlinks][k] = bgi[k]; k++; } html_links[html_nlinks][k] = 0;
                        html_link_pic[html_nlinks] = 2; html_link_field[html_nlinks] = 0; html_pic[html_nlinks].w = html_pic[html_nlinks].h = 0; html_pic[html_nlinks].bg = page_bg;
                        char nb[8]; itoa_(++html_nlinks, nb); EMIT('\x1a'); EMIT('I'); for (k = 0; nb[k]; k++) EMIT(nb[k]); EMIT('\x1a');
                    }
                }
                if ((IS("font") || IS("span") || IS("big") || IS("small") || IS("u") || IS("i") || IS("em") || IS("tt")) && !close) {
                    int fl = 0;
                    if (IS("font") && attr(body, body_end, "color", av, sizeof av) && parse_color(av, &rgb)) { EMIT('\x0e'); HEX6(rgb); fl |= F_COL; }
                    else if (css.has_color) { EMIT('\x0e'); HEX6(css.color); fl |= F_COL; }
                    if (IS("font") && attr(body, body_end, "size", av, sizeof av)) {
                        int rel = av[0] == '+' || av[0] == '-', v = 0; for (int q = rel; av[q] >= '0' && av[q] <= '9'; q++) v = v * 10 + (av[q] - '0');
                        if ((rel && av[0] == '+' && v >= 2) || (!rel && v >= 5)) { EMIT('\x01'); fl |= F_BIG; }
                    }
                    if (IS("big")) { EMIT('\x01'); fl |= F_BIG; }
                    if (css.bold) { EMIT('\x03'); fl |= F_BOLD; }
                    if (css.hide) { hide++; fl |= F_HIDE; }
                    PUSH(tag, fl);
                }
                if ((IS("font") || IS("span") || IS("big") || IS("small") || IS("u") || IS("i") || IS("em") || IS("tt")) && close) POPTO(tag);
                if ((IS("p") || IS("div") || IS("center") || IS("h1") || IS("h2") || IS("h3") || IS("h4") || IS("h5") || IS("h6")) && !close) {
                    int fl = 0; char a = IS("center") ? 'C' : 0;
                    if (attr(body, body_end, "align", av, sizeof av)) a = (av[0] | 32) == 'c' ? 'C' : (av[0] | 32) == 'r' ? 'R' : (av[0] | 32) == 'l' ? 'L' : a;
                    if (css.align) a = css.align;
                    if (a) { NL(); EMIT('\x0b'); EMIT(a); fl |= F_ALIGN; }
                    if (css.has_color) { EMIT('\x0e'); HEX6(css.color); fl |= F_COL; }
                    if (css.hide) { hide++; fl |= F_HIDE; }
                    PUSH(tag, fl);
                }
                if ((IS("p") || IS("div") || IS("center") || IS("h1") || IS("h2") || IS("h3") || IS("h4") || IS("h5") || IS("h6")) && close) POPTO(tag);
                if ((IS("ul") || IS("ol") || IS("blockquote") || IS("dl") || IS("dir") || IS("menu")) && !close) { NL(); EMIT('\x1c'); PUSH(tag, F_IND); }
                if ((IS("ul") || IS("ol") || IS("blockquote") || IS("dl") || IS("dir") || IS("menu")) && close) POPTO(tag);
                if (IS("pre") && !close) { NL(); EMIT('\x17'); pre++; PUSH("pre", F_PRE); }
                if (IS("pre") && close) { POPTO("pre"); NL(); }
                if (IS("hr") && !close) { NL(); EMIT('\x16'); EMIT('\n'); space = 0; }
                /* tables */
                if (IS("table") && !close && td < 8) {
                    if (td && !ts[td - 1].in_cell) { if (!ts[td - 1].in_row) { EMIT('\x11'); EMIT('\x1f'); ts[td - 1].in_row = 1; } EMIT('\x12'); EMIT('\x1f'); ts[td - 1].in_cell = 1; ts[td - 1].floor = nes; es_floor = nes; }
                    NL(); EMIT('\x10');
                    #define ATTR_OUT(name_, key_) do { if (attr(body, body_end, name_, av, sizeof av) && av[0]) { int v_ = 0, q_ = 0; while (av[q_] >= '0' && av[q_] <= '9' && q_ < 6) v_ = v_ * 10 + (av[q_++] - '0'); \
                        if (q_) { char nb_[8]; itoa_(v_, nb_); EMIT(key_); EMIT('='); for (int z_ = 0; nb_[z_]; z_++) EMIT(nb_[z_]); if (av[q_] == '%') EMIT('%'); EMIT(';'); } } } while (0)
                    ATTR_OUT("width", 'w'); ATTR_OUT("border", 'b'); ATTR_OUT("cellpadding", 'p'); ATTR_OUT("cellspacing", 's');
                    if (attr(body, body_end, "border", av, sizeof av) && !av[0]) { EMIT('b'); EMIT('='); EMIT('1'); EMIT(';'); }
                    u32 tb = NONE_BG;
                    if (attr(body, body_end, "bgcolor", av, sizeof av) && parse_color(av, &rgb)) tb = rgb; else if (css.has_bg) tb = css.bg;
                    if (tb != NONE_BG) { EMIT('c'); EMIT('='); HEX6(tb); EMIT(';'); }
                    if (attr(body, body_end, "align", av, sizeof av) && ((av[0] | 32) == 'c' || (av[0] | 32) == 'r')) { EMIT('a'); EMIT('='); EMIT((av[0] | 32) == 'c' ? 'C' : 'R'); EMIT(';'); }
                    EMIT('\x1f');
                    ts[td].in_row = ts[td].in_cell = 0; ts[td].floor = nes; ts[td].tbg = tb; ts[td].rbg = ts[td].cbg = NONE_BG; td++;
                    space = 0;
                }
                if (IS("tr") && !close && td) {
                    ROW_END(); EMIT('\x11');
                    u32 rb = NONE_BG; if (attr(body, body_end, "bgcolor", av, sizeof av) && parse_color(av, &rgb)) rb = rgb; else if (css.has_bg) rb = css.bg;
                    if (rb != NONE_BG) { EMIT('c'); EMIT('='); HEX6(rb); EMIT(';'); }
                    if (attr(body, body_end, "align", av, sizeof av)) { EMIT('a'); EMIT('='); EMIT((av[0] | 32) == 'c' ? 'C' : (av[0] | 32) == 'r' ? 'R' : 'L'); EMIT(';'); }
                    if (attr(body, body_end, "valign", av, sizeof av)) { EMIT('v'); EMIT('='); EMIT((av[0] | 32) == 't' ? 'T' : (av[0] | 32) == 'b' ? 'B' : 'M'); EMIT(';'); }
                    EMIT('\x1f'); ts[td - 1].in_row = 1; ts[td - 1].rbg = rb; space = 0;
                }
                if ((IS("td") || IS("th")) && !close && td) {
                    CELL_END();
                    if (!ts[td - 1].in_row) { EMIT('\x11'); EMIT('\x1f'); ts[td - 1].in_row = 1; }
                    EMIT('\x12');
                    ATTR_OUT("width", 'w'); ATTR_OUT("colspan", 'n');
                    u32 cb = NONE_BG; if (attr(body, body_end, "bgcolor", av, sizeof av) && parse_color(av, &rgb)) cb = rgb; else if (css.has_bg) cb = css.bg;
                    if (cb != NONE_BG) { EMIT('c'); EMIT('='); HEX6(cb); EMIT(';'); }
                    char al = IS("th") ? 'C' : 0;
                    if (attr(body, body_end, "align", av, sizeof av)) al = (av[0] | 32) == 'c' ? 'C' : (av[0] | 32) == 'r' ? 'R' : 'L';
                    if (css.align) al = css.align;
                    if (al) { EMIT('a'); EMIT('='); EMIT(al); EMIT(';'); }
                    if (attr(body, body_end, "valign", av, sizeof av)) { EMIT('v'); EMIT('='); EMIT((av[0] | 32) == 't' ? 'T' : (av[0] | 32) == 'b' ? 'B' : 'M'); EMIT(';'); }
                    if (IS("th")) { EMIT('h'); EMIT('='); EMIT('1'); EMIT(';'); }
                    EMIT('\x1f');
                    ts[td - 1].in_cell = 1; ts[td - 1].cbg = cb; ts[td - 1].floor = nes; es_floor = nes; space = 0;
                    if (css.has_color) { EMIT('\x0e'); HEX6(css.color); PUSH("cell", F_COL); }
                }
                if ((IS("td") || IS("th")) && close && td) CELL_END();
                if (IS("tr") && close && td) ROW_END();
                if (IS("table") && close && td) { ROW_END(); POPALL(ts[td - 1].floor); EMIT('\x15'); td--; es_floor = td ? ts[td - 1].floor : 0; EMIT('\n'); space = 0; }
            }
            if (IS("meta") && !close && !html_refresh[0]) {          /* <meta http-equiv="refresh" content="0; url=..."> */
                char he[16], ct[HTML_LINK_LEN];
                if (attr(body, body_end, "http-equiv", he, sizeof he) && (he[0] | 32) == 'r' && attr(body, body_end, "content", ct, sizeof ct)) {
                    int d = 0, k = 0; while (ct[k] >= '0' && ct[k] <= '9') d = d * 10 + (ct[k++] - '0');
                    while (ct[k] && ct[k] != '=') k++;
                    if (ct[k] == '=') { k++; while (ct[k] == ' ' || ct[k] == '\'' || ct[k] == '"') k++;
                        int q = 0; while (ct[k] && ct[k] != '\'' && ct[k] != '"' && q < HTML_LINK_LEN - 1) html_refresh[q++] = ct[k++]; html_refresh[q] = 0;
                        html_refresh_delay = d; }
                }
            }
            if (IS("frameset") && !close) html_frameset = 1;
            if ((IS("frame") || IS("iframe")) && !close && html_nlinks < HTML_MAX_LINKS) {   /* frames: a link to each */
                char src[HTML_LINK_LEN], nm[40] = "";
                if (attr(body, body_end, "src", src, sizeof src) && src[0] && mem_cmp(src, "javascript:", 11) && mem_cmp(src, "about:", 6)) {
                    attr(body, body_end, "name", nm, sizeof nm);
                    int k = 0; while (src[k] && k < HTML_LINK_LEN - 1) { html_links[html_nlinks][k] = src[k]; k++; } html_links[html_nlinks][k] = 0;
                    html_link_pic[html_nlinks] = 0; html_link_field[html_nlinks] = 0;
                    int n = ++html_nlinks; html_nframes++;
                    /* the frame to open first: named like main/content/body, else the last one (often the content) */
                    int score = 1; for (int q = 0; nm[q]; q++) { char a = (char)lower((u8)nm[q]);
                        if (a == 'm' && lower((u8)nm[q + 1]) == 'a' && lower((u8)nm[q + 2]) == 'i') score = 3;
                        if (a == 'c' && lower((u8)nm[q + 1]) == 'o' && lower((u8)nm[q + 2]) == 'n') score = 3;
                        if (a == 'b' && lower((u8)nm[q + 1]) == 'o' && lower((u8)nm[q + 2]) == 'd') score = 2; }
                    if (IS("frame") && score >= best_frame_score) { best_frame_score = score; html_main_frame = n; }
                    if (o && out[o - 1] != '\n') EMIT('\n');
                    if (html_styled) EMIT('\x05');
                    const char *lab = "Frame: "; for (k = 0; lab[k]; k++) EMIT(lab[k]);
                    const char *t = nm[0] ? nm : src; for (k = 0; t[k] && k < 40; k++) EMIT(t[k] >= 32 && t[k] < 127 ? t[k] : '?');
                    char nb[8]; itoa_(n, nb); EMIT(html_styled ? '\x06' : '['); for (k = 0; nb[k]; k++) EMIT(nb[k]); EMIT(html_styled ? '\x06' : ']');
                    EMIT('\n'); space = 0;
                }
            }
            /* Flash players (<object>, or <embed> outside one): a link the Web window turns into the video */
            if (IS("object") && close && in_object) in_object--;
            if ((IS("object") || (IS("embed") && !in_object)) && !close && !skip && html_nlinks < HTML_MAX_LINKS) {
                char v1[HTML_LINK_LEN] = "", v2[80] = "", v3[80] = "";
                attr(body, body_end, IS("embed") ? "src" : "data", v1, sizeof v1); attr(body, body_end, "type", v2, sizeof v2); attr(body, body_end, "classid", v3, sizeof v3);
                int flash = 0;
                for (int q = 0; v1[q]; q++) if (v1[q] == '.' && ((lower((u8)v1[q + 1]) == 's' && lower((u8)v1[q + 2]) == 'w' && lower((u8)v1[q + 3]) == 'f') || (lower((u8)v1[q + 1]) == 'f' && lower((u8)v1[q + 2]) == 'l' && lower((u8)v1[q + 3]) == 'v'))) flash = 1;
                for (int q = 0; v2[q]; q++) if (lower((u8)v2[q]) == 'f' && lower((u8)v2[q + 1]) == 'l' && lower((u8)v2[q + 2]) == 'a' && lower((u8)v2[q + 3]) == 's') flash = 1;
                for (int q = 0; v3[q]; q++) if (lower((u8)v3[q]) == 'd' && v3[q + 1] == '2' && v3[q + 2] == '7' && lower((u8)v3[q + 3]) == 'c') flash = 1;
                if (flash) {
                    if (IS("object")) in_object++;                    /* its <embed> needs no second link */
                    const char *hv = "halcyon:video"; int k = 0; while (hv[k]) { html_links[html_nlinks][k] = hv[k]; k++; } html_links[html_nlinks][k] = 0;
                    html_link_pic[html_nlinks] = 0; html_link_field[html_nlinks] = 0;
                    int ln = ++html_nlinks;
                    if (o && out[o - 1] != '\n') EMIT('\n');
                    if (html_styled) EMIT('\x05');
                    const char *lab = "[ > Play the video ]"; for (k = 0; lab[k]; k++) EMIT(lab[k]);
                    char nb[8]; itoa_(ln, nb); EMIT(html_styled ? '\x06' : '['); for (k = 0; nb[k]; k++) EMIT(nb[k]); EMIT(html_styled ? '\x06' : ']');
                    EMIT('\n'); space = 0;
                }
            }
            if (IS("title")) { in_title = !close; if (close) { html_title[tl] = 0; while (tl && html_title[tl - 1] == ' ') html_title[--tl] = 0; } }
            if (IS("a") && !close && !skip) {
                static char href[1200], onc[1200];
                int hh = attr(body, body_end, "href", href, sizeof href); if (!hh) href[0] = 0;
                if (!attr(body, body_end, "onclick", onc, sizeof onc)) onc[0] = 0;
                int is_js = !mem_cmp(href, "javascript:", 11);
                if ((onc[0] || (is_js && href[11])) && html_nlinks < HTML_MAX_LINKS) {      /* a script link: keep its code */
                    static char code[2700]; code[0] = 0;   /* onclick (it may cancel with "return false"), then the href */
                    if (onc[0]) { cat_(code, "if((function(){"); cat_(code, onc); cat_(code, "\n}).call(window)!==false){"); }
                    if (is_js) { cat_(code, "\n"); cat_(code, href + 11); }
                    else if (href[0] && href[0] != '#') {
                        cat_(code, "\nlocation.href=\""); int k = strlen_(code);
                        for (int q = 0; href[q] && k < 2680; q++) { if (href[q] == '"' || href[q] == '\\') code[k++] = '\\'; code[k++] = href[q]; }
                        code[k] = 0; cat_(code, "\"");
                    }
                    if (onc[0]) cat_(code, "\n}");
                    int h = js_keep(code, 0, 0);
                    js_link(href, HTML_LINK_LEN, h);
                }
                if (href[0] && href[0] != '#' && (mem_cmp(href, "javascript:", 11) || href[11] == '@') && mem_cmp(href, "mailto:", 7) && html_nlinks < HTML_MAX_LINKS) {
                    int k = 0; while (href[k] && k < HTML_LINK_LEN - 1) { html_links[html_nlinks][k] = href[k]; k++; }
                    html_links[html_nlinks][k] = 0; html_link_pic[html_nlinks] = 0; html_link_field[html_nlinks] = 0;
                    link_open = html_nlinks++;
                    if (html_styled) { if (space && o && out[o - 1] != '\n') EMIT(' '); space = 0; EMIT('\x05'); }
                }
            }
            if (IS("img") && !close && !skip && html_nlinks < HTML_MAX_LINKS) {      /* pictures: "[Picture: alt][n]" */
                char src[HTML_LINK_LEN], alt[40], wv[8], hv[8];
                int has = attr(body, body_end, "src", src, sizeof src) && src[0] && mem_cmp(src, "data:", 5);
                if (!has) has = attr(body, body_end, "data-src", src, sizeof src) && src[0];
                int sl = has ? strlen_(src) : 0;
                int has_w = attr(body, body_end, "width", wv, sizeof wv), has_h = attr(body, body_end, "height", hv, sizeof hv);
                int tw = 0, th = 0; for (int q = 0; has_w && wv[q] >= '0' && wv[q] <= '9' && q < 5; q++) tw = tw * 10 + (wv[q] - '0');
                for (int q = 0; has_h && hv[q] >= '0' && hv[q] <= '9' && q < 5; q++) th = th * 10 + (hv[q] - '0');
                if (has_w && wv[0] && wv[strlen_(wv) - 1] == '%') tw = 0;
                if (has_h && hv[0] && hv[strlen_(hv) - 1] == '%') th = 0;
                int tiny = html_styled ? (has_w && has_h && tw <= 2 && th <= 2) :          /* styled: keep spacers (they make layout) */
                           ((has_w && wv[0] >= '0' && wv[0] <= '2' && !wv[1]) || (has_h && hv[0] >= '0' && hv[0] <= '2' && !hv[1]));
                if (hide) tiny = 1;
                int svg = sl > 4 && !mem_cmp(src + sl - 4, ".svg", 4);
                if (has && !tiny && !svg) {
                    int k = 0; while (src[k] && k < HTML_LINK_LEN - 1) { html_links[html_nlinks][k] = src[k]; k++; } html_links[html_nlinks][k] = 0;
                    html_link_pic[html_nlinks] = 1; html_link_field[html_nlinks] = 0;
                    if (html_styled) {                         /* inline: "\x07n,w,h,a,f\x07alt\x08" */
                        html_pic[html_nlinks].w = (u16)(tw > 1000 ? 1000 : tw); html_pic[html_nlinks].h = (u16)(th > 1000 ? 1000 : th); html_pic[html_nlinks].bg = CUR_BG();
                        char fl = '-'; char av2[12];
                        if (attr(body, body_end, "align", av2, sizeof av2)) fl = (av2[0] | 32) == 'l' ? 'L' : (av2[0] | 32) == 'r' ? 'R' : '-';
                        if (space && o && out[o - 1] != '\n') EMIT(' ');
                        char num[8]; itoa_(++html_nlinks, num); EMIT('\x07'); for (k = 0; num[k]; k++) EMIT(num[k]);
                        #define NUMO(v_) do { char nb_[8]; itoa_((v_), nb_); EMIT(','); for (int z_ = 0; nb_[z_]; z_++) EMIT(nb_[z_]); } while (0)
                        NUMO(tw); NUMO(th); NUMO(link_open >= 0 ? link_open + 1 : 0); EMIT(','); EMIT(fl); EMIT('\x07');
                        const char *lab = ""; if (attr(body, body_end, "alt", alt, sizeof alt) && alt[0]) lab = alt;
                        for (k = 0; lab[k] && k < 36; k++) EMIT(lab[k] >= 32 && lab[k] < 127 ? lab[k] : '?');
                        EMIT('\x08'); space = 0; goto pic_done;
                    }
                    if (o && out[o - 1] != '\n') EMIT('\n');
                    const char *lab = "[Picture"; for (k = 0; lab[k]; k++) EMIT(lab[k]);
                    if (attr(body, body_end, "alt", alt, sizeof alt) && alt[0]) { EMIT(':'); EMIT(' '); for (k = 0; alt[k] && k < 30; k++) EMIT(alt[k] >= 32 && alt[k] < 127 ? alt[k] : '?'); }
                    EMIT(']');
                    char num[8]; itoa_(++html_nlinks, num); EMIT('['); for (k = 0; num[k]; k++) EMIT(num[k]); EMIT(']');
                    EMIT('\n'); space = 0;
                }
                pic_done:;
            }
            #define NEWLINK(fi) do { html_links[html_nlinks][0] = 0; html_link_pic[html_nlinks] = 0; html_link_field[html_nlinks] = (u8)((fi) + 1); html_nlinks++; } while (0)
            #define EMITS(str) do { for (const char *q_ = (str); *q_; q_++) EMIT(*q_); } while (0)
            #define ENDLINK(n_) do { char nb_[8]; itoa_((n_), nb_); EMIT(html_styled ? '\x06' : '['); EMITS(nb_); EMIT(html_styled ? '\x06' : ']'); } while (0)
            #define EMITN() ENDLINK(html_nlinks)
            #define LSTART() do { if (html_styled) EMIT('\x05'); } while (0)
            if (IS("form") && !close && html_nforms < HTML_MAX_FORMS) {
                HtmlForm *F = &html_forms[html_nforms]; char mth[8] = "";
                if (!attr(body, body_end, "action", F->action, sizeof F->action)) F->action[0] = 0;
                attr(body, body_end, "method", mth, sizeof mth); F->post = (mth[0] | 32) == 'p';
                cur_form = html_nforms++;
            }
            if (IS("form") && close) cur_form = -1;
            if ((IS("input") || IS("button")) && !close && !skip && html_nlinks < HTML_MAX_LINKS) {   /* script buttons: [ label ] links */
                char ty[12] = "", val[80] = ""; static char onc[1200];
                attr(body, body_end, "type", ty, sizeof ty); for (int q = 0; ty[q]; q++) ty[q] = (char)lower((u8)ty[q]);
                int btn = IS("button") ? (!ty[0] || !mem_cmp(ty, "button", 7)) : !mem_cmp(ty, "button", 7);
                if (btn && attr(body, body_end, "onclick", onc, sizeof onc) && onc[0]) {
                    int h = js_keep(onc, 0, 0);
                    if (h) {
                        js_link(html_links[html_nlinks], HTML_LINK_LEN, h); html_link_pic[html_nlinks] = 0; html_link_field[html_nlinks] = 0; html_nlinks++;
                        if (o && out[o - 1] != '\n' && out[o - 1] != ' ') EMIT(' ');
                        if (html_styled) EMIT('\x05');
                        if (IS("button")) { btn_open = html_nlinks; EMIT('['); EMIT(' '); }
                        else { attr(body, body_end, "value", val, sizeof val); EMIT('['); EMIT(' '); for (int q = 0; val[q] || !q; q++) { if (!val[q]) { const char *d = "Go"; for (int z = 0; d[z]; z++) EMIT(d[z]); break; } EMIT(val[q]); } EMIT(' '); EMIT(']');
                               char nb[8]; itoa_(html_nlinks, nb); EMIT(html_styled ? '\x06' : '['); for (int z = 0; nb[z]; z++) EMIT(nb[z]); EMIT(html_styled ? '\x06' : ']'); space = 1; }
                        goto after_fields;
                    }
                }
            }
            if ((IS("input") || IS("textarea") || IS("select") || IS("button")) && !close && !skip && cur_form >= 0 && html_nfields < HTML_MAX_FIELDS && html_nlinks < HTML_MAX_LINKS) {
                HtmlField *d = &html_fields[html_nfields]; memset(d, 0, sizeof *d); d->form = (u8)cur_form;
                char ty[12] = "", ph[40] = "";
                attr(body, body_end, "type", ty, sizeof ty); for (int q = 0; ty[q]; q++) ty[q] = (char)lower((u8)ty[q]);
                attr(body, body_end, "name", d->name, sizeof d->name);
                attr(body, body_end, "value", d->value, sizeof d->value);
                if (!attr(body, body_end, "placeholder", ph, sizeof ph) || !ph[0]) if (!attr(body, body_end, "aria-label", ph, sizeof ph) || !ph[0]) { int q = 0; for (; d->name[q] && q < 39; q++) ph[q] = d->name[q]; ph[q] = 0; }
                { int q = 0; for (; ph[q] && q < 39; q++) d->label[q] = ph[q]; d->label[q] = 0; }
                int has_checked = 0; { const u8 *q = body; for (; q + 7 <= body_end; q++) if (!mem_cmp(q, "checked", 7) || !mem_cmp(q, "selected", 8)) has_checked = 1; }
                if (IS("textarea")) d->type = FLD_TEXTAREA;
                else if (IS("select")) { d->type = FLD_SELECT; sel_field = html_nfields; d->opt0 = (u16)html_nopts; d->value[0] = 0;
                    static char oc[1200]; if (attr(body, body_end, "onchange", oc, sizeof oc) && oc[0]) d->onchange = (u16)js_keep(oc, 0, 0); }
                else if (IS("button")) { if (!mem_cmp(ty, "button", 7) || !mem_cmp(ty, "reset", 6)) goto no_field; d->type = FLD_SUBMIT; }
                else if (!ty[0] || !mem_cmp(ty, "text", 5) || !mem_cmp(ty, "search", 7) || !mem_cmp(ty, "email", 6) || !mem_cmp(ty, "url", 4) || !mem_cmp(ty, "tel", 4) || !mem_cmp(ty, "number", 7)) d->type = FLD_TEXT;
                else if (!mem_cmp(ty, "password", 9)) d->type = FLD_PASSWORD;
                else if (!mem_cmp(ty, "hidden", 7)) d->type = FLD_HIDDEN;
                else if (!mem_cmp(ty, "submit", 7) || !mem_cmp(ty, "image", 6)) d->type = FLD_SUBMIT;
                else if (!mem_cmp(ty, "checkbox", 9)) { d->type = FLD_CHECK; d->checked = (u8)has_checked; if (!d->value[0]) { d->value[0] = 'o'; d->value[1] = 'n'; d->value[2] = 0; } }
                else if (!mem_cmp(ty, "radio", 6)) { d->type = FLD_RADIO; d->checked = (u8)has_checked; }
                else goto no_field;                                    /* file, reset, ... */
                {
                    int f = html_nfields++;
                    if (d->type != FLD_HIDDEN && o && out[o - 1] != '\n' && out[o - 1] != ' ') EMIT(' ');
                    space = 0;
                    if (d->type == FLD_HIDDEN) { /* not shown */ }
                    else if (d->type == FLD_SUBMIT && IS("button")) { NEWLINK(f); btn_open = html_nlinks; LSTART(); EMITS("[ "); }
                    else if (d->type == FLD_SUBMIT) { NEWLINK(f); LSTART(); EMITS("[ "); EMITS(d->value[0] ? d->value : "Send"); EMITS(" ]"); EMITN(); space = 1; }
                    else if (d->type == FLD_CHECK || d->type == FLD_RADIO) { NEWLINK(f); LSTART(); d->slot = o; EMITS(d->type == FLD_CHECK ? "[ ]" : "( )"); if (o >= 3) html_field_show(out, f); EMITN(); space = 1; }
                    else {                                             /* text box or list: label, then a fixed-width slot */
                        NEWLINK(f);
                        if (d->label[0]) { EMITS(d->label); EMIT(':'); EMIT(' '); }
                        LSTART(); EMIT('['); d->slot = o; for (int q = 0; q < HTML_SLOT; q++) EMIT(d->type == FLD_SELECT ? ' ' : '_');
                        if (o + 2 < max && d->type != FLD_SELECT) html_field_show(out, f);
                        EMIT(']'); EMITN(); space = 1;
                    }
                }
                no_field:;
            }
            after_fields:;
            if (IS("button") && close && btn_open > 0) { EMITS(" ]"); ENDLINK(btn_open); btn_open = -1; space = 1; }
            if ((IS("option") || IS("select") || IS("optgroup")) && opt_open >= 0) {   /* an option's text ends */
                HtmlOpt *op = &html_opts[opt_open]; int k = strlen_(op->text); while (k && op->text[k - 1] == ' ') op->text[--k] = 0;
                if (opt_noval) { k = 0; for (; op->text[k] && k < 63; k++) op->value[k] = op->text[k]; op->value[k] = 0; }
                opt_open = -1;
            }
            if (IS("select") && close && sel_field >= 0) {             /* the list's choice goes into its slot */
                HtmlField *d = &html_fields[sel_field];
                if (d->nopt) { const HtmlOpt *op = &html_opts[d->opt0 + d->cur]; int k = 0; for (; op->value[k]; k++) d->value[k] = op->value[k]; d->value[k] = 0; }
                if (d->slot && d->slot + HTML_SLOT < o) html_field_show(out, sel_field);
                sel_field = -1;
            }
            if (IS("option") && !close && sel_field >= 0 && html_nopts < HTML_MAX_OPTS) {
                HtmlField *d = &html_fields[sel_field]; HtmlOpt *op = &html_opts[html_nopts]; memset(op, 0, sizeof *op);
                op->field = (u8)sel_field;
                int sel = 0; { const u8 *q = body; for (; q + 8 <= body_end; q++) if (!mem_cmp(q, "selected", 8)) sel = 1; }
                opt_noval = !attr(body, body_end, "value", op->value, sizeof op->value);
                if (sel && !d->checked) { d->cur = d->nopt; d->checked = 1; }
                opt_open = html_nopts++; d->nopt++;
            }
            if (IS("a") && close && link_open >= 0) {          /* mark the link right after its text */
                ENDLINK(link_open + 1);
                link_open = -1; space = 1;                   /* keep adjacent links apart */
            }
            int big = IS("h1") || IS("h2"), bold = IS("h3") || IS("h4") || IS("h5") || IS("h6") || IS("b") || IS("strong") || (IS("th") && !html_styled);   /* styled: the layout makes <th> bold */
            if (html_styled && close && !skip && (big || bold)) EMIT(big ? '\x02' : '\x04');
            if (IS("p") || IS("br") || IS("div") || IS("h5") || IS("h6") || IS("li") || IS("tr") || IS("h1") || IS("h2") || IS("h3") || IS("h4") || IS("title") || IS("ul") || IS("hr") || IS("form") || IS("table")) {
                if (o && out[o - 1] != '\n') EMIT('\n');
                if ((IS("p") || IS("h1") || IS("h2") || IS("h3") || IS("title")) && close && o > 1 && out[o - 2] != '\n') EMIT('\n');
                if (IS("li") && !close) {
                    int q = nes - 1; while (q >= es_floor && mem_cmp(es[q].tag, "ol", 3) && mem_cmp(es[q].tag, "ul", 3)) q--;
                    if (html_styled && q >= es_floor && !mem_cmp(es[q].tag, "ol", 3)) { char nb[8]; itoa_(++es[q].count, nb); for (int z = 0; nb[z]; z++) EMIT(nb[z]); EMIT('.'); EMIT(' '); }
                    else { EMIT(html_styled ? '*' : '-'); EMIT(' '); }
                }
                space = 0;
            }
            if (html_styled && !close && !skip && (big || bold)) { if (bold && !big && space && o && out[o - 1] != '\n') { EMIT(' '); space = 0; } EMIT(big ? '\x01' : '\x03'); }
            continue;
        }
        i++;
        if (skip) continue;
        u32 cp = c;
        if (c == '&' && i < n && h[i] == '#') {                       /* numeric entity */
            u32 j = i + 1, v = 0; int hexa = j < n && (h[j] | 32) == 'x', digits = 0;
            if (hexa) j++;
            while (j < n && digits < 7) {
                u8 d = h[j]; int x = (d >= '0' && d <= '9') ? d - '0' : (hexa && (d | 32) >= 'a' && (d | 32) <= 'f') ? (d | 32) - 'a' + 10 : -1;
                if (x < 0) break; v = v * (hexa ? 16u : 10u) + (u32)x; j++; digits++;
            }
            if (digits && j < n && h[j] == ';') { cp = v; i = j + 1; c = (u8)fold(cp); goto have_char; }
        }
        if (c >= 0xC0 && c < 0xF8) {                                   /* UTF-8 */
            int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1; u32 v = c & (0x3F >> more);
            int k = 0; for (; k < more && i < n && (h[i] & 0xC0) == 0x80; k++) v = v << 6 | (h[i++] & 0x3F);
            c = (u8)(k == more ? fold(v) : '?'); goto have_char;
        }
        if (c >= 0x80) { c = '?'; goto have_char; }
        if (c == '&') {
            static const struct { const char *e; char c; } ent[] = { {"amp;", '&'}, {"lt;", '<'}, {"gt;", '>'}, {"quot;", '"'}, {"#39;", '\''},
                {"apos;", '\''}, {"nbsp;", ' '}, {"eacute;", 'e'}, {"egrave;", 'e'}, {"aacute;", 'a'}, {"agrave;", 'a'}, {"ouml;", 'o'},
                {"uuml;", 'u'}, {"auml;", 'a'}, {"ccedil;", 'c'}, {"mdash;", '-'}, {"ndash;", '-'}, {"hellip;", '.'}, {"rsquo;", '\''},
                {"lsquo;", '\''}, {"rdquo;", '"'}, {"ldquo;", '"'}, {"copy;", 'c'}, {"middot;", '.'} };
            for (unsigned e = 0; e < sizeof ent / sizeof *ent; e++) {
                int l = strlen_(ent[e].e);
                if (i + (u32)l <= n && !mem_cmp(h + i, ent[e].e, l)) { c = (u8)ent[e].c; i += (u32)l; break; }
            }
        }
    have_char:
        if (sel_field >= 0) {                                          /* a list's option texts */
            if (opt_open >= 0) { HtmlOpt *op = &html_opts[opt_open]; int k = strlen_(op->text);
                char ch = (c == '\n' || c == '\r' || c == '\t') ? ' ' : (char)c;
                if (k < 39 && ch >= 32 && ch < 127 && !(ch == ' ' && (!k || op->text[k - 1] == ' '))) { op->text[k] = ch; op->text[k + 1] = 0; } }
            continue;
        }
        if (in_title) { if (tl < 63 && !(c == ' ' && (!tl || html_title[tl - 1] == ' ')) && c >= 32 && c < 127) html_title[tl++] = (char)(c == '\n' || c == '\t' || c == '\r' ? ' ' : c); continue; }
        if (html_styled) {
            if (hide || (td && !ts[td - 1].in_cell)) continue;               /* hidden, or stray text between table cells */
            if (pre) { if (c == '\n') { EMIT('\n'); space = 0; continue; } if (c == '\r') continue; if (c == ' ' || c == '\t') { EMIT(' '); space = 0; continue; } }
        }
        if (c == '\r' || c == '\n' || c == '\t' || c == ' ') { space = 1; continue; }
        if (space && o && out[o - 1] != '\n' && !((c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?' || c == ')') && (out[o - 1] == '\x06' || out[o - 1] == ']'))) EMIT(' ');
        space = 0;
        EMIT(c >= 32 && c < 127 ? c : '?');
    }
    if (html_styled) { while (td) { ROW_END(); POPALL(ts[td - 1].floor); EMIT('\x15'); td--; es_floor = td ? ts[td - 1].floor : 0; } POPALL(0); }
    html_title[tl] = 0;
    while (tl && html_title[tl - 1] == ' ') html_title[--tl] = 0;       /* trim */
    out[o] = 0; return o;
}

/* ---------------- URLs ---------------- */
int url_split(const char *url, char *host, int hmax, u16 *port, char *path, int pmax) {
    const char *u = url; *port = 80; int secure = 0;
    if (!mem_cmp(u, "http://", 7)) u += 7;
    else if (!mem_cmp(u, "https://", 8)) { u += 8; *port = 443; secure = 1; }
    int k = 0; while (*u && *u != '/' && *u != ':' && *u != '?' && k < hmax - 1) host[k++] = *u++;
    host[k] = 0;
    if (*u == ':') { u++; int p = 0; while (*u >= '0' && *u <= '9') p = p * 10 + (*u++ - '0'); if (p > 0 && p < 65536) *port = (u16)p; }
    k = 0; if (*u != '/') path[k++] = '/';
    while (*u && k < pmax - 1) path[k++] = *u++;
    path[k] = 0;
    if (!host[0]) return 0;
    return secure ? 2 : 1;
}
static void app(char *o, int max, const char *s) { int n = strlen_(o); while (*s && n < max - 1) o[n++] = *s++; o[n] = 0; }
void url_encode(const char *s, char *out, int max) {
    static const char hx[] = "0123456789ABCDEF"; int n = 0;
    for (; *s && n < max - 4; s++) {
        char c = *s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') out[n++] = c;
        else if (c == ' ') out[n++] = '+';
        else { out[n++] = '%'; out[n++] = hx[(u8)c >> 4]; out[n++] = hx[c & 15]; }
    }
    out[n] = 0;
}
/* Resolve href against base (an http:// URL). https:// targets go through FrogFind's reader. */
int url_resolve(const char *base, const char *href, char *out, int max) {
    out[0] = 0;
    if (!mem_cmp(href, "http://", 7)) { app(out, max, href); return 1; }
    if (!mem_cmp(href, "https://", 8)) { app(out, max, href); return 3; }
    char host[96], path[256]; u16 port;
    int sec = url_split(base, host, sizeof host, &port, path, sizeof path);
    if (!sec) return 0;
    if (href[0] == '/' && href[1] == '/') { out[0] = 0; app(out, max, sec == 2 ? "https:" : "http:"); app(out, max, href); return sec == 2 ? 3 : 1; }
    app(out, max, sec == 2 ? "https://" : "http://"); app(out, max, host);
    if (port != (sec == 2 ? 443 : 80)) { char t[8]; itoa_(port, t); app(out, max, ":"); app(out, max, t); }
    if (href[0] == '/') { app(out, max, href); return sec == 2 ? 3 : 1; }
    /* relative: keep the base path up to its last '/' (a query-only href keeps the whole path) */
    int cut = 0;
    if (href[0] == '?') { for (int i = 0; path[i] && path[i] != '?'; i++) cut = i + 1; }
    else for (int i = 0; path[i] && path[i] != '?'; i++) if (path[i] == '/') cut = i + 1;
    path[cut] = 0;
    app(out, max, path); app(out, max, href);
    return sec == 2 ? 3 : 1;
}
