#ifndef HALCYON_DOM_H
#define HALCYON_DOM_H
#include "gfx.h"
/* A web page as a tree, for modern pages: dom_parse() reads the HTML, css.c works out each
 * element's style, and dom_emit() writes simpler HTML (for html.c) with the styles resolved, hidden
 * parts left out and side-by-side parts marked. reader_emit() writes only the page's article.
 * Everything lives in memory the caller lends. */
#define DOM_TAGS(X) X(html) X(head) X(body) X(title) X(meta) X(link) X(base) X(style) X(script) X(noscript) X(template) X(svg) \
    X(a) X(abbr) X(address) X(area) X(article) X(aside) X(audio) X(b) X(big) X(blockquote) X(br) X(button) X(canvas) X(caption) \
    X(center) X(cite) X(code) X(col) X(colgroup) X(dd) X(del) X(details) X(dialog) X(dir) X(div) X(dl) X(dt) X(em) X(embed) \
    X(fieldset) X(figcaption) X(figure) X(font) X(footer) X(form) X(frame) X(frameset) X(h1) X(h2) X(h3) X(h4) X(h5) X(h6) \
    X(header) X(hgroup) X(hr) X(i) X(iframe) X(img) X(input) X(ins) X(kbd) X(label) X(legend) X(li) X(main) X(map) X(mark) \
    X(menu) X(nav) X(object) X(ol) X(optgroup) X(option) X(p) X(param) X(picture) X(pre) X(q) X(s) X(samp) X(search) X(section) \
    X(select) X(small) X(source) X(span) X(strike) X(strong) X(sub) X(summary) X(sup) X(table) X(tbody) X(td) X(textarea) \
    X(tfoot) X(th) X(thead) X(time) X(tr) X(track) X(tt) X(u) X(ul) X(var) X(video) X(wbr) X(math)
enum { T_other,
#define X(n) T_##n,
    DOM_TAGS(X)
#undef X
    T_count };
enum { DN_TEXT = 1, DN_ELEM };
enum { DF_HIDE = 1, DF_ROW = 2, DF_INL = 4, DF_BLOCKS = 8, DF_LINK = 16, DF_DROP = 32, DF_BACK = 64 };      /* BACK: an empty box with a picture behind it: written as the picture */
typedef struct {
    u8 type, tag, flags, ncls;
    u32 name, id;                       /* hashes of the element's name and id (0: none) */
    u32 a, b;                           /* where its attributes are in the HTML - or the text itself */
    s32 parent, first, last, prev, next;/* -1: none */
    u32 cls;                            /* its classes: hashes in dom_cls */
    u32 tlen;                           /* letters of text shown inside */
} Node;
enum { CD_INLINE, CD_BLOCK, CD_NONE, CD_FLEX, CD_GRID, CD_ITEM };
typedef struct {
    u32 color, bg, bcol;                /* bg: 0xFF...... none; bcol: the border's colour */
    u8 disp, hidden, align, bold, big, upper, pre, nobullet;
    u8 bmask, fl, abs, wrap, just, cols, dircol, center;
    s16 font, w, maxw, gap;             /* CSS pixels; -1: not said */
    s16 pl, pr, pt, pb, mt, mb, h, minh;
    u8 has_color, clip, ovh, zero, span, grow, ownbg, spec_col;
    u8 lvl, rad, autom, nodeco, shadow, across, pill, inlf; /* lvl: text size 0-2; rad: round corners; autom: 1 left, 2 right margin takes what's left; pill: a coloured shape in a line of text */
    u8 bcover, brep, bcon, bdark, bclip, side;       /* the picture behind: covers, 1 doesn't repeat, contained, how strong the colour over it is; side: 1 room at its left, 2 at its right */
    u32 bg2, bimg, fill;                /* a gradient's second colour (0xFF...: none); the picture behind (its address in css_text, +1); an <svg>'s fill */
    u32 vars;                           /* top of the custom-property stack inside this element */
} Style;
extern const u8 *dom_src; extern u32 dom_len;
extern Node *dom_n; extern Style *dom_s; extern int dom_count, dom_max; extern u32 *dom_cls;
extern int dom_viewport;                /* the page says it suits small screens (<meta name=viewport>) */
u32  dom_hash(const char *s, u32 n);    /* a name, any case */
u32  dom_hash_cs(const char *s, u32 n); /* a class or id, as written */
int  dom_tag(u32 name_hash);
int  dom_parse(const u8 *html, u32 n, u8 *mem, u32 mem_size);     /* 1 ready, 0 no room */
int  dom_attr(const Node *e, const char *name, char *out, int max);   /* 1 present (value in out, cut to max) */
int  dom_attr_at(const Node *e, const char *name, u32 *a, u32 *b);    /* where the value is in the page */
u32  dom_emit(char *out, u32 max);
u32  reader_emit(char *out, u32 max, const char *host);  /* the article alone; 0: none found */
int  dom_inline_tag(int tag);
/* drawings and pictures written into the page itself (<svg>, data: addresses): "halcyon:pic-N" */
typedef struct { u32 off, len, sum, color; } DomArt;
extern DomArt dom_art[]; extern int dom_narts; extern u8 *dom_art_mem; extern u32 dom_art_max, dom_art_used;
void dom_art_begin(u8 *mem, u32 size);  /* before dom_emit; mem 0: none are kept */
u32 dom_art_open(int n, u8 *out, u32 max);   /* picture n as a file; 0: gone */
/* css.c */
void css_begin(u8 *mem, u32 size, int width);     /* size: 64 KB or more; width: the page area in CSS pixels, for @media */
void css_add(const char *text, u32 n);
extern const char *css_base;                      /* what the addresses in the sheet are relative to (0: the page) */
const char *css_text(u32 at);
int  css_import(int i, char *url, int max);       /* the i-th @import seen (0: no more) */
int  css_rules(void);
void css_compute(void);                           /* every element's Style */
int  css_luma(u32 rgb);
#endif
