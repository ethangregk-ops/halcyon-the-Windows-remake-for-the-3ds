#ifndef HALCYON_HTML_H
#define HALCYON_HTML_H
#include "gfx.h"
#define HTML_MAX_LINKS 1200
#define HTML_LINK_LEN  512
extern char *html_links[HTML_MAX_LINKS];            /* (their text is packed in one pool) */
extern int  html_nlinks;
extern u8   html_link_pic[HTML_MAX_LINKS];   /* 1: the link is a picture, 2: the page's background picture, 3: one behind a box */
extern char html_title[64];
extern char html_refresh[HTML_LINK_LEN];         /* <meta http-equiv=refresh content="N; url=..."> target, or "" */
extern int  html_refresh_delay;
extern int  html_frameset;                       /* the page is a <frameset> */
extern int  html_nframes;                        /* <frame>/<iframe> pages (listed as links in the text) */
extern int  html_main_frame;                     /* link number of the frame to open first (0: none) */
/* Forms. Each visible field is also a numbered link: html_link_field[n-1] = field index + 1. */
#define HTML_MAX_FIELDS 80
#define HTML_MAX_FORMS  12
#define HTML_SLOT 18                                 /* width of a text box shown in the page */
#define HTML_NO_SLOT 0xFFFFFFFFu                /* a field whose place was cut off */
enum { FLD_TEXT = 1, FLD_PASSWORD, FLD_HIDDEN, FLD_SUBMIT, FLD_CHECK, FLD_RADIO, FLD_SELECT, FLD_TEXTAREA };
typedef struct { u8 form, type, checked; char name[48], value[200], label[40]; u32 slot; u16 opt0, nopt, cur, onchange, hj; u8 hint; } HtmlField;   /* opt*: a list's choices; hj: its number for the page's scripts (webjs.h), 0: none */
#define HTML_MAX_OPTS 600
typedef struct { u8 field; char value[64], text[40]; } HtmlOpt;
extern HtmlOpt html_opts[HTML_MAX_OPTS]; extern int html_nopts;   /* slot: offset of the box in the text */
typedef struct { char action[HTML_LINK_LEN]; u8 post; } HtmlForm;
extern HtmlField html_fields[HTML_MAX_FIELDS]; extern int html_nfields;
extern HtmlForm html_forms[HTML_MAX_FORMS];    extern int html_nforms;
extern u8 html_link_field[HTML_MAX_LINKS];
void html_field_show(char *text, int f);
/* Styled output (for the page view) instead of plain text: control characters mark
 *   \x01..\x02 large heading, \x03..\x04 bold, \x05 link start .. \x06<n>\x06 link end (n = link number),
 *   and a picture line "\x07<n>\x07description". */
extern int html_styled, html_modern;                          /* modern: the page was simplified by dom.c */
/* Styled mode also marks (for the page view's layout engine):
 *   \x0e<RRGGBB> push text colour, \x0f pop | \x0b<L|C|R> push alignment, \x0c pop | \x1c indent, \x1d unindent
 *   \x16 horizontal rule | \x17 .. \x18 preformatted text
 *   \x07<n>,<w>,<h>,<a>,<f>\x07<alt>\x08  picture n (attribute size w x h or 0, inside link a or 0, float L/R/-)
 *   \x1a<k><value>\x1a page setting: M a modern page, B background colour, T text colour, L link colour, I background picture n
 *   \x1aS<n>\x1a at least n points of room here (a modern page) | \x0eSn....: text size n, \x0eGRRRRr: a shape behind
 *     the words (colour as RGB565, its corners), \x0eP.....: links without a line - each ends with \x0f, like colours
 *   \x19<attrs>\x1f box, \x1b box end (c= background, e= border colour, k= its sides, l= r= t= d= space inside)
 *   \x10f=1;<attrs>\x1f a row whose cells wrap when they don't fit (f=2: a grid of n= columns), \x1e a wide space
 *   \x10<attrs>\x1f table, \x11<attrs>\x1f row, \x12<attrs>\x1f cell, \x13 cell end, \x14 row end, \x15 table end
 *     (attrs "w=300;" or "w=50%;", b= border, p= padding, s= spacing, c=RRGGBB, a=L/C/R, v=T/M/B, n= colspan, h=1 heading) */
typedef struct { u16 w, h; u32 bg; u8 rad, dark; } HtmlPicInfo;             /* a picture link's requested size and the colour behind it */
u32 html_state(u8 *m, u32 max, int load);                /* a page put aside and brought back (Web's tabs) */
extern HtmlPicInfo html_pic[HTML_MAX_LINKS];             /* rewrite field f's box in the page text after an edit */
/* HTML -> text; links are numbered "text[n]" with their targets in html_links[n-1]. */
/* places in the page an address can point to ("#name"): where in the text; -1 if there is none */
s32 html_anchor(const char *name);
u32 html_to_text(const u8 *h, u32 n, char *out, u32 max);
/* JavaScript event handlers, kept as text: a link "javascript:@N" runs the code at html_js + N;
 * a list's onchange is html_js + (field.onchange - 1); <body onload> is html_js + (html_onload - 1). */
#define HTML_JS_MAX 32768
extern char html_js[HTML_JS_MAX];
extern int html_onload;
int url_split(const char *url, char *host, int hmax, u16 *port, char *path, int pmax);   /* 1 http, 2 https, 0 bad */
int url_resolve(const char *base, const char *href, char *out, int max);              /* 1 http, 3 https, 0 bad */
void url_encode(const char *s, char *out, int max);
#endif
