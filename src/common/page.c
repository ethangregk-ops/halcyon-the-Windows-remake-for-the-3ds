/* Halcyon page view: a small layout engine for the styled page text made by html.c.
 * Blocks and inline text with colours, sizes and links; pictures inline or floating left/right;
 * alignment, indents, rules, preformatted text; and tables with real columns (sized from their
 * content and width attributes, colspan, padding, spacing, borders, cell colours, vertical
 * centring, nesting). Draws into a rectangle (the Web window's page area). */
#include "page.h"

static int RX, RY, RW, RH = 1;                     /* where the page was last drawn */
static int LW = 312;                               /* layout width */
static int scroll_x, total_w;                     /* sideways scrolling, when the page is wider than its window */
#define TXT_X (RX + 4 - scroll_x)
#define MAXL 9000
#define MAXR 30000
#define MAXP 400
#define MAXQ 3000
enum { ST_SIZE = 3, ST_BOLD = 4, ST_LINK = 8, ST_PILL = 16, ST_PLAIN = 32, ST_MONO = 64 };       /* size: 0 normal, 1 bigger, 2 biggest; pill: a coloured shape behind; plain: a link without a line */
typedef struct { u32 off : 20, len : 8, rad : 4; s16 x; u16 w, style, link, col, bg; } Run;       /* x: from the page's left; mono: letters of one width (program text) */
typedef struct { s32 y; u16 h, up; u32 run0; u16 nrun; } Line;                      /* text sits at the line's bottom, or up points higher */
typedef struct { s32 y; s16 x; u16 w, h, link, target; u32 alt; u8 altn, inl; } Pic;   /* a picture's box */
typedef struct { s32 y, h; s16 x, w; u16 col; u8 kind, rad; } PRect;                /* 0 fill, 1 raised, 2 sunken, 3 rule, 4 outline, 5 a picture (col: its link), 6/7 a colour going down/across into the next one's */
static Run runs[MAXR]; static Line lines[MAXL]; static Pic pics[MAXP]; static PRect rects[MAXQ];
static u32 hl_off, hl_len;                         /* the text Find found (hl_len 0: none) */
static u32 sl_a, sl_b;                              /* the selected text (sl_a == sl_b: none) */
static int nruns, nlines, npics, nrects, total_h, scroll;
static const char *T; static u32 TL;
static const PagePic *(*getpic)(int);
static u16 page_bg, text_col, link_col; static int bg_pic, modern;   /* modern: pictures shrink to fit instead of the page scrolling sideways */

/* ---- style state (the stream is linear, so it is global) ---- */
static struct { int big, bold, link, link_depth, ncol, pre; u16 col[24]; u8 kind[24], arg[24]; } S;   /* kind: 0 a colour, 'S' a size (arg), 'G' a shape behind (col, arg its corners), 'D' links without lines */
static u16 cur_col(void) { for (int i = S.ncol < 24 ? S.ncol : 24; i-- > 0;) { if (S.link && i < S.link_depth) return link_col; if (!S.kind[i]) return S.col[i]; } return S.link ? link_col : text_col; }
static int top_of(int k) { for (int i = S.ncol < 24 ? S.ncol : 24; i-- > 0;) if (S.kind[i] == k) return i; return -1; }
static int zbase = 1;                              /* the text size chosen in Setup: 0 small, 1 normal, 2 large */
static int level(void) { if (S.big) return 2; int i = top_of('S'); return i >= 0 ? S.arg[i] : 0; }
#define CW(l_) ((int)gfx_tw[zbase + (l_)])
static int smooth, smooth_ok;                      /* this page has smooth letters; the setting */
#define CH(l_) ((int)(smooth ? wf_lh[zbase + (l_)] : gfx_th[zbase + (l_)]))
static int gw(char c, int lv, int bold, int mono) { return smooth && !mono ? wf_width((u8)c, zbase + lv, bold) : CW(lv); }      /* one letter's width */
#define SPW(l_, b_) (smooth ? gw(' ', l_, b_, 0) : CW(l_))
#define NLH (CH(0) + (modern ? 2 : 0))              /* a line of normal text */
static int xoff(const Run *r, int k) { if (!smooth || (r->style & ST_MONO)) return k * CW(r->style & ST_SIZE); int x = 0; for (int i = 0; i < k; i++) x += wf_width((u8)T[r->off + (u32)i], zbase + (r->style & ST_SIZE), r->style & ST_BOLD); return x; }      /* where its k-th letter begins */
static u16 rgb565(u32 v);
u32 page_colour(u32 v) { u16 c = rgb565(v); return (u32)(c >> 11) << 19 | (u32)(c >> 5 & 63) << 10 | (u32)(c & 31) << 3; }      /* as the page shows it: what see-through pictures are laid on */
static u16 rgb565(u32 v) { int r = v >> 16 & 255, g = v >> 8 & 255, b = v & 255; if (r - g < 5 && g - r < 5 && b - g < 5 && g - b < 5) { int q = (r + g + b) / 3 * 31 + 127; q /= 255; return (u16)(q << 11 | (q * 2 + (q > 15)) << 5 | q); }      /* greys stay grey */
    return RGB((v >> 16) & 255, (v >> 8) & 255, v & 255); }
static u32 hex_at(u32 i, int n);
static void push(u32 i) {                           /* \x0e and six letters: a colour, or Sn (size), D (no lines), GRRRRr (a shape) */
    if (S.ncol >= 24) { S.ncol++; return; } char k = i < TL ? T[i] : 0; int n = S.ncol++; S.kind[n] = 0; S.col[n] = 0; S.arg[n] = 0;
    if (k == 'S') { S.kind[n] = 'S'; S.arg[n] = (u8)(T[i + 1] == '1' ? 1 : T[i + 1] == '2' ? 2 : 0); } else if (k == 'P') S.kind[n] = 'D'; else if (k == 'G') { S.kind[n] = 'G'; S.col[n] = (u16)hex_at(i + 1, 4); S.arg[n] = (u8)hex_at(i + 5, 1); } else S.col[n] = rgb565(hex_at(i, 6));
}
static u32 hex_at(u32 i, int n) { u32 v = 0; for (int k = 0; k < n && i + k < TL; k++) { char c = (char)(T[i + k] | 32); v = v << 4 | (u32)(c >= 'a' ? c - 'a' + 10 : c - '0'); } return v; }

/* ---- boxes: a column of lines (the page, or a table cell) ---- */
typedef struct {
    int x0, w, y, x, line_h, run0, pic0, has, indent;
    int last;                                    /* where the last thing in it ended (-1: nothing yet) */
    int fl_b, fl_w, fr_b, fr_w;                  /* floats on the left / right: bottom and width */
    char align[16]; int na;
} Box;
typedef struct { int x0, w, y, rect, pb, na, side, nl, np, last; } BoxOpen;   /* boxes with a background or border, open around what is being laid out */
static BoxOpen bxs[48]; static int nbx;
static int left_of(Box *b) { return b->x0 + b->indent + (b->y < b->fl_b ? b->fl_w : 0); }
static int right_of(Box *b) { return b->x0 + b->w - (b->y < b->fr_b ? b->fr_w : 0); }
static void line_start(Box *b) { b->x = left_of(b); b->line_h = NLH; b->run0 = nruns; b->pic0 = npics; b->has = 0; }
static void end_line(Box *b, int gap) {
    if (b->has) {
        int used = b->x - left_of(b), room = right_of(b) - left_of(b), sh = 0;
        char a = b->na ? b->align[b->na - 1] : 'L';
        if (a == 'C' && used < room) sh = (room - used) / 2; else if (a == 'R' && used < room) sh = room - used;
        for (int r = b->run0; r < nruns; r++) runs[r].x = (s16)(runs[r].x + sh);
        for (int p = b->pic0; p < npics; p++) if (pics[p].inl) pics[p].x = (s16)(pics[p].x + sh);
        int up = 0; if (modern) for (int p = b->pic0; p < npics; p++) if (pics[p].inl) { if (b->line_h <= 40 && pics[p].h < b->line_h) pics[p].y += (b->line_h - pics[p].h) / 2; if (pics[p].h == b->line_h && b->line_h > NLH && b->line_h <= 40) up = 1; }
        if (up) { int th = 0; for (int r = b->run0; r < nruns; r++) { int h = CH(runs[r].style & ST_SIZE); if (h > th) th = h; } up = th && th < b->line_h ? (b->line_h - th) / 2 : 0; } else if (modern) up = 1;
        if (nlines < MAXL) { Line *l = &lines[nlines++]; l->y = b->y; l->up = (u16)up; l->h = (u16)b->line_h; l->run0 = (u32)b->run0; l->nrun = (u16)(nruns - b->run0); }
        b->y += b->line_h; b->last = b->y;
    } else b->y += gap;
    line_start(b);
}
static void put_char(Box *b, u32 off, int w) {
    int lv = level(), g = top_of('G'); u16 st = (u16)(lv | (S.pre ? ST_MONO : 0) | (S.bold ? ST_BOLD : 0) | (S.link ? ST_LINK : 0) | (g >= 0 ? ST_PILL : 0) | (S.link && (g >= 0 || top_of('D') >= 0) ? ST_PLAIN : 0)); u16 col = cur_col();
    Run *r = nruns > b->run0 ? &runs[nruns - 1] : 0;
    if (r && r->style == st && r->link == (u16)S.link && r->col == col && r->off + r->len == off && r->len < 250 && r->x + r->w == b->x && (g < 0 || r->bg == S.col[g])) { r->len++; r->w = (u16)(r->w + w); }
    else if (nruns < MAXR) { r = &runs[nruns++]; r->off = off; r->len = 1; r->w = (u16)w; r->x = (s16)b->x; r->style = st; r->link = (u16)S.link; r->col = col; r->bg = g >= 0 ? S.col[g] : 0; r->rad = g >= 0 ? S.arg[g] & 15 : 0; }
    b->x += w; b->has = 1; { int lh = CH(lv) + (g >= 0 ? 6 : modern ? 2 : 0); if (b->line_h < lh) b->line_h = lh; }
}
static int num_until(u32 *i, char stop) {
    int v = 0; while (*i < TL && T[*i] != stop && T[*i] != ',') { if (T[*i] >= '0' && T[*i] <= '9' && v < 100000) v = v * 10 + (T[*i] - '0'); (*i)++; }
    return v;
}
/* a picture mark "\x07n,w,h,a,f\x07alt\x08": its box size */
typedef struct { int n, w, h, a; char f; u32 alt, altn, end; const PagePic *pp; } PicMark;
static void read_pic(u32 i, PicMark *m) {                /* i: just after the opening \x07 */
    m->n = num_until(&i, '\x07'); if (T[i] == ',') i++;
    m->w = num_until(&i, '\x07'); if (T[i] == ',') i++;
    m->h = num_until(&i, '\x07'); if (T[i] == ',') i++;
    m->a = num_until(&i, '\x07'); if (T[i] == ',') i++;
    m->f = i < TL && T[i] != '\x07' ? T[i] : '-'; while (i < TL && T[i] != '\x07') i++; i++;
    m->alt = i; while (i < TL && T[i] != '\x08') i++; m->altn = i - m->alt; m->end = i < TL ? i + 1 : i;
    m->pp = getpic ? getpic(m->n) : 0;
    if (m->pp) {                                        /* box: the attributes, else the picture itself */
        if (!m->w && !m->h) { m->w = m->pp->w; m->h = m->pp->h; }
        else if (!m->w) m->w = m->pp->h ? m->pp->w * m->h / m->pp->h : m->pp->w;
        else if (!m->h) m->h = m->pp->w ? m->pp->h * m->w / m->pp->w : m->pp->h;
        else if (modern && !m->pp->spacer && m->pp->w < m->w && m->pp->h < m->h) { m->w = m->pp->w; m->h = m->pp->h; }      /* no larger than it was decoded: no empty frame around it */
    }
    if (m->w > PAGE_TEXT_W) { if (m->h) m->h = m->h * PAGE_TEXT_W / m->w; m->w = PAGE_TEXT_W; }   /* wider than the window is fine: the page scrolls sideways */
}

static u32 attrs(u32 i, int *w, int *pct, int *b, int *p, int *s, u32 *c, int *has_c, char *a, char *v, int *n, int *h);
typedef struct { int l, r, t, d, k, has_bg, has_e, has_g, across, rad, pic, w, mid; u32 bg, e, g; } BoxAttr;
static u32 box_attrs(u32 i, BoxAttr *a) {                    /* i: after \x19 */
    memset(a, 0, sizeof *a);
    while (i < TL && T[i] != '\x1f') {
        char k = T[i++]; if (i < TL && T[i] == '=') i++;
        if (k == 'c') { a->bg = hex_at(i, 6); a->has_bg = 1; } else if (k == 'e') { a->e = hex_at(i, 6); a->has_e = 1; } else if (k == 'g' || k == 'h') { a->g = hex_at(i, 6); a->has_g = 1; a->across = k == 'h'; }
        else { int v = 0; for (u32 q = i; q < TL && T[q] >= '0' && T[q] <= '9' && v < 10000; q++) v = v * 10 + (T[q] - '0'); if (k == 'l') a->l = v; else if (k == 'r') a->r = v; else if (k == 't') a->t = v; else if (k == 'd') a->d = v; else if (k == 'k') a->k = v; else if (k == 'q') a->rad = v > 40 ? 40 : v; else if (k == 'i') a->pic = v; else if (k == 'x') a->w = v; else if (k == 'z') a->mid = v; }
        while (i < TL && T[i] != ';' && T[i] != '\x1f') i++; if (i < TL && T[i] == ';') i++;
    }
    if (a->l > 40) a->l = 40; if (a->r > 40) a->r = 40; if (a->t > 60) a->t = 60; if (a->d > 60) a->d = 60;
    return i < TL ? i + 1 : i;
}
static void rect_add(int x, int y, int w, int h, int kind, u16 col, int rad) { if (nrects < MAXQ) { PRect *r = &rects[nrects++]; r->rad = (u8)rad; r->x = (s16)x; r->y = y; r->w = (s16)w; r->h = h; r->kind = (u8)kind; r->col = col; } }
static void box_open(Box *b, const BoxAttr *a) {
    if (nbx >= 48) { nbx++; return; }
    if (b->y < b->fl_b) b->y = b->fl_b; if (b->y < b->fr_b) b->y = b->fr_b;
    BoxOpen *o = &bxs[nbx++]; o->x0 = b->x0; o->w = b->w; o->y = b->y; o->pb = a->d; o->na = b->na; o->rect = nrects; o->nl = nlines; o->np = npics; o->side = a->k | b->indent << 8;
    int x = b->x0 + b->indent, w = b->w - b->indent; if (a->w >= 40 && a->w < w) { if (a->mid) x += (w - a->w) / 2; w = a->w; }
    int show = a->has_bg || a->has_g || a->pic;                      /* the background, the second colour or picture, then the border (their height comes later) */
    rect_add(x, b->y, w, 0, a->has_g && a->has_bg ? (a->across ? 7 : 6) : a->has_bg ? 0 : 255, rgb565(a->bg), a->rad);
    rect_add(x, b->y, w, 0, a->pic ? 5 : 255, a->pic ? (u16)a->pic : rgb565(a->g), a->rad);
    rect_add(x, b->y, w, 0, 254, rgb565(a->e), a->rad);
    int l = a->l, r = a->r; if (w - l - r < 40) l = r = 0; if (show && l < 3 && w > 60) l = 3; if (show && r < 2 && w > 60 && modern) r = 2;
    b->x0 = x + l; b->w = w - l - r; b->indent = 0; b->y += a->t + (show ? 1 : 0); o->last = b->last; b->last = -1; b->fl_b = b->fr_b = 0; line_start(b);
}
static void box_close(Box *b) {
    if (nbx > 48) { nbx--; return; } if (!nbx) return;
    BoxOpen *o = &bxs[--nbx];
    if (b->fl_b > b->y) b->y = b->fl_b; if (b->fr_b > b->y) b->y = b->fr_b; b->fl_b = b->fr_b = 0; if (modern && b->last > 0 && b->y > b->last) b->y = b->last;
    b->y += o->pb + 1; int gap = modern ? 0 : 2;
    int h = b->y - o->y, k = o->side & 255; if (nlines == o->nl && npics == o->np) { h = 0; b->y = o->y - gap; }   /* nothing in it: not shown */
    if (o->rect + 2 < nrects) {
        PRect e = rects[o->rect + 2]; rects[o->rect].h = rects[o->rect + 1].h = h; rects[o->rect + 2].kind = 255; if (!h) rects[o->rect].kind = rects[o->rect + 1].kind = 255;
        if (h && k == 15) { rects[o->rect + 2].kind = 4; rects[o->rect + 2].h = h; }
        else if (h && k) { if (k & 1) rect_add(e.x, e.y, e.w, 1, 0, e.col, 0); if (k & 4) rect_add(e.x, e.y + h - 1, e.w, 1, 0, e.col, 0); if (k & 8) rect_add(e.x, e.y, 1, h, 0, e.col, 0); if (k & 2) rect_add(e.x + e.w - 1, e.y, 1, h, 0, e.col, 0); }
    }
    b->x0 = o->x0; b->w = o->w; b->na = o->na; b->indent = o->side >> 8; b->last = h ? b->y : o->last; b->y += gap; line_start(b);
}

/* ---- measuring (for table columns): narrowest and widest a run of content can be ---- */
static u32 table(u32 i, int x0, int avail, int *py, int measure, int *omin, int *omax);
static u32 measure(u32 i, int *mn, int *mx) {
    int big = S.big, bold = S.bold, sz = 0, line = 0, word = 0, pre = S.pre, ind = 0; u8 bin[16]; int nb = 0; u8 pk[24]; int np = 0; { int q = top_of('S'); if (q >= 0) sz = S.arg[q]; }
    *mn = 0; *mx = 0;
    #define FLUSH_LINE() do { if (line > *mx) *mx = line; line = ind; word = 0; } while (0)
    while (i < TL) {
        char c = T[i];
        if (c == '\x13' || c == '\x14' || c == '\x15' || c == '\x11' || c == '\x12') break;
        if (c == '\n') { FLUSH_LINE(); i++; continue; }
        if (c == '\x01') { big++; i++; continue; } if (c == '\x02') { if (big) big--; i++; continue; }
        if (c == '\x0f') { if (np) { np--; if (np < 24) { if (pk[np] >= 64) { line += 4; word += 4; } else if (pk[np]) sz = pk[np] - 1; } } i++; continue; }
        if (c == '\x03') { bold++; i++; continue; } if (c == '\x04') { if (bold) bold--; i++; continue; } if (c == '\x05' || c == '\x0c') { i++; continue; }
        if (c == '\x0e') { char k = i + 1 < TL ? T[i + 1] : 0; if (np < 24) pk[np] = (u8)(k == 'S' ? sz + 1 : k == 'G' ? 64 : 0); np++; if (k == 'S') sz = T[i + 2] == '1' ? 1 : T[i + 2] == '2' ? 2 : 0; else if (k == 'G') { line += 4; word += 4; } i += 7; continue; }
        if (c == '\x0b') { FLUSH_LINE(); i += 2; continue; }
        if (c == '\x06') { i++; while (i < TL && T[i] != '\x06') i++; i++; continue; }
        if (c == '\x1a') { i++; while (i < TL && T[i] != '\x1a') i++; i++; continue; }
        if (c == '\x1c') { ind += modern ? 12 : 24; FLUSH_LINE(); i++; continue; } if (c == '\x1d') { if (ind >= (modern ? 12 : 24)) ind -= modern ? 12 : 24; FLUSH_LINE(); i++; continue; }
        if (c == '\x16') { FLUSH_LINE(); if (*mn < 20) *mn = 20; i++; continue; }
        if (c == '\x19') { BoxAttr a; FLUSH_LINE(); i = box_attrs(i + 1, &a); if ((a.has_bg || a.pic) && a.l < 3) a.l = 3; if ((a.has_bg || a.pic) && a.r < 2 && modern) a.r = 2; if (nb < 16) bin[nb] = (u8)(a.l + a.r); if (nb++ < 16) ind += a.l + a.r; line = ind; continue; }
        if (c == '\x1b') { FLUSH_LINE(); if (nb) { nb--; if (nb < 16) ind -= bin[nb]; } line = ind; i++; continue; }
        if (c == '\x1e') { line += smooth ? 7 : 2 * CW(0); word = 0; i++; continue; }
        if (c == '\x17') { pre = 1; i++; continue; } if (c == '\x18') { pre = 0; i++; continue; }
        if (c == '\x10') {                                  /* a table inside: its own measure */
            FLUSH_LINE(); int tmn, tmx, y = 0; i = table(i + 1, 0, 30000, &y, 1, &tmn, &tmx);
            if (tmn + ind > *mn) *mn = tmn + ind; if (tmx + ind > *mx) *mx = tmx + ind; continue;
        }
        if (c == '\x07') {
            PicMark m; read_pic(i + 1, &m); int w = m.pp || m.w ? m.w : (int)m.altn * CW(0);
            if (modern) { int least = w > 48 ? 48 : w; if (least + ind > *mn) *mn = least + ind; line += w; word = 0; i = m.end; continue; }
            if (m.f == 'L' || m.f == 'R') { if (w > *mn) *mn = w; line += w; } else { word += w; line += w; if (word + ind > *mn) *mn = word + ind; }
            i = m.end; continue;
        }
        if (c == ' ' && !pre) { line += SPW(big ? 2 : sz, bold); word = 0; i++; continue; }
        if ((u8)c < 32) { i++; continue; }
        int cw = gw(c, big ? 2 : sz, bold, pre); word += cw; line += cw; if (pre && modern && word > 120) word = 120; if (word + ind > *mn) *mn = word + ind;
        i++;
    }
    FLUSH_LINE();
    if (*mx < *mn) *mx = *mn;
    return i;
}

/* ---- flowing content into a box ---- */
static u32 flow(u32 i, Box *b) {
    int pending = 0, bx0 = nbx; u32 space_off = 0;
    line_start(b);
    while (i < TL) {
        char c = T[i];
        if (c == '\x13' || c == '\x14' || c == '\x15' || c == '\x11' || c == '\x12') break;      /* end of a cell */
        if (c == '\n') { end_line(b, modern ? 0 : NLH / 2); pending = 0; i++; continue; }
        if (c == '\x01') { S.big++; i++; continue; }
        if (c == '\x02') { if (S.big) S.big--; i++; continue; }
        if (c == '\x03') { S.bold++; i++; continue; }
        if (c == '\x04') { if (S.bold) S.bold--; i++; continue; }
        if (c == '\x05') {                                  /* link: its number is ahead, after \x06 */
            u32 k = i + 1; while (k < TL && T[k] != '\x06' && T[k] != '\x05' && T[k] != '\x13') k++;
            int n = 0; if (k < TL && T[k] == '\x06') { k++; while (k < TL && T[k] != '\x06') { if (T[k] >= '0' && T[k] <= '9' && n < 100000) n = n * 10 + (T[k] - '0'); k++; } }
            S.link = n; S.link_depth = S.ncol; i++; continue;
        }
        if (c == '\x06') { i++; while (i < TL && T[i] != '\x06') i++; i++; S.link = 0; continue; }
        if (c == '\x0e') { push(i + 1); if (i + 1 < TL && T[i + 1] == 'G') { if (pending && b->x > left_of(b)) b->x += SPW(0, 0) * pending; pending = 0; u32 e = i + 7; int w = 8, z = level(); while (e < TL && (u8)T[e] >= 32 && w < 400) { w += gw(T[e], z, S.bold, S.pre); e++; } if (b->x > left_of(b) && b->x + w > right_of(b)) end_line(b, 0); b->x += 4; } i += 7; continue; }
        if (c == '\x0f') { if (S.ncol) { S.ncol--; if (S.ncol < 24 && S.kind[S.ncol] == 'G') b->x += 4; } i++; continue; }
        if (c == '\x0b') { if (b->has) end_line(b, 0); if (b->na < 16) b->align[b->na++] = i + 1 < TL ? T[i + 1] : 'L'; i += 2; continue; }
        if (c == '\x0c') { if (b->has) end_line(b, 0); if (b->na) b->na--; i++; continue; }
        if (c == '\x1c') { if (b->has) end_line(b, 0); b->indent += modern ? 12 : 24; line_start(b); i++; continue; }
        if (c == '\x1d') { if (b->has) end_line(b, 0); if (b->indent >= (modern ? 12 : 24)) b->indent -= modern ? 12 : 24; line_start(b); i++; continue; }
        if (c == '\x19') { if (b->has) end_line(b, 0); BoxAttr a; i = box_attrs(i + 1, &a); box_open(b, &a); pending = 0; continue; }
        if (c == '\x1b') { if (b->has) end_line(b, 0); if (nbx > bx0) box_close(b); pending = 0; i++; continue; }
        if (c == '\x1e') { pending = 2; space_off = i; i++; continue; }
        if (c == '\x17') { S.pre = 1; i++; continue; }
        if (c == '\x18') { S.pre = 0; i++; continue; }
        if (c == '\x1a') {                                  /* page settings */
            char k = i + 1 < TL ? T[i + 1] : 0; u32 v = 0;
            if (k == 'M') { modern = 1; smooth = smooth_ok; line_start(b); } else if (k == 'S') {             /* room above or below something: the larger of two that meet */
                u32 q = i + 2; while (q < TL && T[q] >= '0' && T[q] <= '9') { if (v < 1000) v = v * 10 + (u32)(T[q] - '0'); q++; }
                if (b->has) { end_line(b, 0); pending = 0; } if (b->last >= 0 && b->y < b->last + (int)v) { b->y = b->last + (int)v; line_start(b); }
            } else
            if (k == 'I') { u32 q = i + 2; while (q < TL && T[q] != '\x1a') { if (T[q] >= '0' && T[q] <= '9') v = v * 10 + (u32)(T[q] - '0'); q++; } bg_pic = (int)v; }
            else { v = hex_at(i + 2, 6); if (k == 'B') page_bg = rgb565(v); else if (k == 'T') text_col = rgb565(v); else if (k == 'L') link_col = rgb565(v); }
            i++; while (i < TL && T[i] != '\x1a') i++; i++; continue;
        }
        if (c == '\x16') {                                  /* horizontal rule */
            if (b->has) end_line(b, 0);
            if (nrects < MAXQ) { PRect *r = &rects[nrects++]; r->x = (s16)(b->x0 + b->indent); r->w = (s16)(b->w - b->indent); r->y = b->y + 4; r->h = 2; r->kind = 3; r->col = 0; }
            b->y += 10; b->last = b->y; line_start(b); i++; continue;
        }
        if (c == '\x10') {                                  /* a table */
            if (b->has) end_line(b, 0);
            if (b->y < b->fl_b) b->y = b->fl_b; if (b->y < b->fr_b) b->y = b->fr_b;   /* below floating pictures */
            int y = b->y, mn, mx;
            i = table(i + 1, b->x0 + b->indent, b->w - b->indent, &y, 0, &mn, &mx);
            b->y = b->last = y; line_start(b); continue;
        }
        if (c == '\x07') {                                  /* a picture */
            PicMark m; read_pic(i + 1, &m);
            if (modern) { int room = b->w - b->indent; if ((m.f == 'L' || m.f == 'R') && m.w > room / 2) m.f = '-'; if (room < 8) room = 8; if (m.w > room) { m.h = m.h * room / m.w; m.w = room; if (!m.h && m.pp) m.h = 1; } if (m.h > 180) { m.w = m.w * 180 / m.h; m.h = 180; if (m.w < 1) m.w = 1; } }
            int show = m.pp || (m.w && m.h);
            if (!show) {                                    /* not here (yet) and no size given: its description */
                if (m.altn && npics < MAXP) {
                    int w = 2 * CW(0); if (smooth) { w = 4; for (u32 k = 0; k < m.altn && k < 60; k++) w += gw(T[m.alt + k], 0, 0, 0); if (w > b->w - b->indent) w = b->w - b->indent; } else w += (int)m.altn * CW(0);
                    if (pending && b->x > left_of(b)) b->x += SPW(0, 0) * pending;
                    if (b->x > left_of(b) && b->x + w > right_of(b)) end_line(b, NLH);
                    Pic *p = &pics[npics++]; p->x = (s16)b->x; p->y = b->y; p->w = (u16)w; p->h = (u16)CH(0); if (b->line_h < CH(0) + 2) b->line_h = CH(0) + 2; p->link = (u16)m.n; p->target = (u16)m.a; p->alt = m.alt; p->altn = (u8)(m.altn > 255 ? 255 : m.altn); p->inl = 1;
                    b->x += w; b->has = 1;
                }
                pending = 0; i = m.end; continue;
            }
            if ((m.f == 'L' || m.f == 'R') && npics < MAXP) {   /* floating: text goes around it */
                int y = b->has ? b->y + b->line_h : b->y;
                if (m.f == 'L' && y < b->fl_b) y = b->fl_b; if (m.f == 'R' && y < b->fr_b) y = b->fr_b;
                Pic *p = &pics[npics++]; p->y = y + 1; p->w = (u16)m.w; p->h = (u16)m.h; p->link = (u16)m.n; p->target = (u16)m.a; p->alt = m.alt; p->altn = (u8)(m.altn > 255 ? 255 : m.altn); p->inl = 0;
                if (m.f == 'L') { p->x = (s16)(b->x0 + b->indent); b->fl_b = y + m.h + 3; b->fl_w = m.w + 4; }
                else { p->x = (s16)(b->x0 + b->w - m.w); b->fr_b = y + m.h + 3; b->fr_w = m.w + 4; }
                if (!b->has) b->x = left_of(b);
                i = m.end; continue;
            }
            if (pending && b->x > left_of(b)) b->x += SPW(0, 0) * pending;
            if (b->x > left_of(b) && b->x + m.w > right_of(b)) end_line(b, NLH);
            if (npics < MAXP) {
                Pic *p = &pics[npics++]; p->x = (s16)b->x; p->y = b->y; p->w = (u16)m.w; p->h = (u16)m.h; p->link = (u16)m.n; p->target = (u16)m.a; p->alt = m.alt; p->altn = (u8)(m.altn > 255 ? 255 : m.altn); p->inl = 1;
                b->x += m.w; b->has = 1; if (m.h > b->line_h) b->line_h = m.h;
            }
            pending = 0; i = m.end; continue;
        }
        if ((c == ' ' || c == '\t' || c == '\r') && !S.pre) { if (!pending) space_off = i; pending = 1; i++; continue; }
        if ((u8)c < 32 && c != ' ') { i++; continue; }
        /* a word: measure it, wrap before it if it doesn't fit */
        u32 e = i; int w = 0, big = S.big, sz0 = level(), bold = S.bold;
        while (e < TL && (S.pre ? T[e] != '\n' && T[e] != ' ' : T[e] != ' ' && T[e] != '\n' && T[e] != '\t' && T[e] != '\r') && T[e] != '\x07' && T[e] != '\x10' && T[e] != '\x13' && T[e] != '\x16' && T[e] != '\x19' && T[e] != '\x1b' && T[e] != '\x1e') {
            char d = T[e];
            if (d == '\x01') big++; else if (d == '\x02') { if (big) big--; } else if (d == '\x03') bold++; else if (d == '\x04') { if (bold) bold--; }
            else if (d == '\x06') { e++; while (e < TL && T[e] != '\x06') e++; }
            else if (d == '\x0e') e += 6;
            else if (d == '\x0b') e += 1;
            else if (d == '\x1a') { e++; while (e < TL && T[e] != '\x1a') e++; }
            else if ((u8)d >= 32) w += gw(d, big ? 2 : S.big ? 0 : sz0, bold, S.pre);
            e++;
        }
        int sp = pending && b->x > left_of(b) ? (pending == 2 ? smooth ? 7 : 2 * CW(0) : SPW(level(), S.bold)) : 0;
        if (b->x > left_of(b) && b->x + sp + w > right_of(b) && (!S.pre || modern)) { end_line(b, NLH); sp = 0; }
        if (sp && S.link && pending != 2 && nruns > b->run0 && runs[nruns - 1].link == (u16)S.link && runs[nruns - 1].off + runs[nruns - 1].len == space_off) put_char(b, space_off, sp);
        else b->x += sp;
        pending = 0;
        while (i < TL && (u8)T[i] >= 32 && !(T[i] == ' ' && !S.pre)) {
            int cw = gw(T[i], level(), S.bold, S.pre);
            if (b->x + cw > right_of(b) && b->x > left_of(b) && (!S.pre || modern)) end_line(b, NLH);
            put_char(b, i, cw); i++;
            if (i < TL && T[i] == ' ' && S.pre) { if (b->x + CW(level()) <= right_of(b) || !modern) put_char(b, i, CW(level())); i++; }
        }
    }
    if (b->has) end_line(b, 0);
    while (nbx > bx0) box_close(b);
    if (modern && b->last >= 0 && b->y > b->last) b->y = b->last;       /* the room after the last thing isn't the box's */
    int bot = b->y; if (b->fl_b > bot) bot = b->fl_b; if (b->fr_b > bot) bot = b->fr_b;
    b->y = bot;
    return i;
}

/* ---- tables ---- */
typedef struct { u32 start; int mn, mx, span, w, wpct, row, col; u16 bg; u8 has_bg, valign, align, head; } Cell;
typedef struct { u16 bg; u8 has_bg, valign, align; } Row;
#define MAXCELLS 3000
#define MAXROWS 1200
#define MAXCOLS 40
static Cell cells[MAXCELLS]; static Row rows[MAXROWS]; static int ncells_top, nrows_top;
static u32 attrs(u32 i, int *w, int *pct, int *b, int *p, int *s, u32 *c, int *has_c, char *a, char *v, int *n, int *h) {
    while (i < TL && T[i] != '\x1f') {
        char k = T[i]; i++; if (i < TL && T[i] == '=') i++;
        u32 st = i; while (i < TL && T[i] != ';' && T[i] != '\x1f') i++;
        int num = 0; for (u32 q = st; q < i && T[q] >= '0' && T[q] <= '9' && num < 10000; q++) num = num * 10 + (T[q] - '0');
        int is_pct = i > st && T[i - 1] == '%';
        if (k == 'w' && w) { *w = is_pct ? 0 : num; if (pct) *pct = is_pct ? num : 0; }
        else if (k == 'b' && b) *b = num; else if (k == 'p' && p) *p = num; else if (k == 's' && s) *s = num;
        else if (k == 'c' && c) { *c = hex_at(st, 6); if (has_c) *has_c = 1; }
        else if (k == 'a' && a) *a = T[st]; else if (k == 'v' && v) *v = T[st]; else if (k == 'n' && n) *n = num ? num : 1; else if (k == 'h' && h) *h = num;
        if (i < TL && T[i] == ';') i++;
    }
    return i < TL ? i + 1 : i;
}
static void shift_range(int r0, int r1, int l0, int l1, int p0, int p1, int q0, int q1, int dy) {
    (void)r0; (void)r1;
    for (int l = l0; l < l1; l++) lines[l].y += dy;
    for (int p = p0; p < p1; p++) pics[p].y += dy;
    for (int q = q0; q < q1; q++) rects[q].y += dy;
}
/* A row of cells from a flex or grid layout: side by side while they fit, and wrapping onto more rows
 * when they don't (kind 1), or in up to n equal columns (kind 2). */
static u32 hrow(u32 i, int x0, int avail, int *py, int measure_only, int *omin, int *omax) {
    int kind = 1, want = 1, gap = 0, wrap = 0, mid = 0; char just = 0;
    while (i < TL && T[i] != '\x1f') {
        char k = T[i++]; if (i < TL && T[i] == '=') i++; int v = 0; char c0 = i < TL ? T[i] : 0; for (u32 q = i; q < TL && T[q] >= '0' && T[q] <= '9' && v < 100; q++) v = v * 10 + (T[q] - '0');
        if (k == 'f') kind = v; else if (k == 'n') want = v; else if (k == 'g') gap = v; else if (k == 'w') wrap = 1; else if (k == 'v') mid = 1; else if (k == 'j') just = c0;
        while (i < TL && T[i] != ';' && T[i] != '\x1f') i++; if (i < TL && T[i] == ';') i++;
    }
    if (i < TL) i++; if (gap < 6) gap = 6; if (want < 1) want = 1;
    int base = ncells_top, rbase = nrows_top, nc = 0, smx = 0, smn = 0, top = 0, grow = 0, bigx = 0;
    while (i < TL) {
        char c = T[i]; if (c == '\x15') { i++; break; }
        if (c == '\x11') { while (i < TL && T[i] != '\x1f') i++; i++; continue; }
        if (c != '\x12') { i++; continue; }
        int n = 1, h = 0, mn, mx; i = attrs(i + 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, &n, &h);
        ncells_top = base + nc + 1; u32 e = measure(i, &mn, &mx);
        if (base + nc < MAXCELLS) { Cell *ce = &cells[base + nc++]; memset(ce, 0, sizeof *ce); ce->start = i; ce->mn = mn; ce->mx = mx; ce->span = n; ce->head = (u8)(h == 2); smx += mx; smn += mn; if (mn > top) top = mn; if (mx > bigx) bigx = mx; grow += h == 2; }
        i = e; if (i < TL && T[i] == '\x13') i++;
    }
    if (modern && nc > 1) { int k2 = 0; for (int k = 0; k < nc; k++) if (cells[base + k].mx > 0) cells[base + k2++] = cells[base + k]; if (k2 && k2 < nc) { if (want > k2 && (want >= nc || k2 == 1)) want = k2; nc = k2; } }      /* columns with nothing in them */
    ncells_top = base + nc; int gaps = nc > 1 ? gap * (nc - 1) : 0;
    if (measure_only) { *omin = top; *omax = (kind == 2 ? bigx * (nc < want ? nc : want) + gap * ((nc < want ? nc : want) - 1) : smx + gaps); if (*omax < *omin) *omax = *omin; ncells_top = base; nrows_top = rbase; return i; }
    *omin = top; *omax = smx + gaps;
    /* widths, and which row each is on */
    int cols = want < nc ? want : nc, one = 0;
    if (kind == 2) {
        while (cols > 1 && ((avail - gap * (cols - 1)) / cols < (bigx < 100 ? bigx : bigx > 2 * avail ? 160 : 100) || (avail - gap * (cols - 1)) / cols < top)) cols--;
        int w = cols ? (avail - gap * (cols - 1)) / cols : avail, r = 0, cl = 0;
        for (int k = 0; k < nc; k++) { Cell *ce = &cells[base + k]; int sp = ce->span * cols / want; if (sp < 1) sp = 1; if (sp > cols || ce->span >= want) sp = cols; if (cl + sp > cols) { r++; cl = 0; } ce->row = r; ce->col = cl * (w + gap); ce->w = w * sp + gap * (sp - 1); cl += sp; }
    } else {
        if (smx + gaps <= avail) one = 1;
        else if (!wrap && smn + gaps <= avail) {                /* squeeze, if everything stays readable */
            one = 2; int room = avail - gaps - smn, more = smx - smn;
            for (int k = 0; k < nc; k++) { Cell *ce = &cells[base + k]; ce->w = ce->mn + (more ? (int)((long long)(ce->mx - ce->mn) * room / more) : 0); if (ce->w < (ce->mx < 90 ? ce->mx : ce->mx > 2 * avail ? 160 : 90) * 9 / 10) one = 0; }
        }
        if (one) {
            int left = avail - gaps - smx, x = 0; if (one == 2) left = 0;
            if (left > 0 && !grow && just == 'R') x = left; if (left > 0 && !grow && just == 'C') x = left / 2;
            for (int k = 0; k < nc; k++) { Cell *ce = &cells[base + k]; if (one == 1) { ce->w = ce->mx; if (left > 0 && grow && ce->head) ce->w += left / grow; } ce->row = 0; ce->col = x; x += ce->w + gap; if (left > 0 && !grow && just == 'B' && nc > 1) x += left / (nc - 1); }
        } else {
            int x = 0, r = 0;
            for (int k = 0; k < nc; k++) { Cell *ce = &cells[base + k]; int w = ce->mx < avail ? ce->mx : avail; if (x && x + w > avail) { r++; x = 0; } ce->row = r; ce->col = x; ce->w = w; x += w + gap; }
        }
    }
    int y = *py;
    for (int k = 0; k < nc;) {
        int r = cells[base + k].row, k0 = k, rowh = 0, l0 = nlines, p0 = npics, q0 = nrects;
        struct { int h, l1, p1, q1; } at[MAXCOLS]; int nat = 0;
        for (; k < nc && cells[base + k].row == r; k++) {
            Cell *ce = &cells[base + k]; Box cb; memset(&cb, 0, sizeof cb); cb.last = -1; cb.x0 = x0 + ce->col; cb.w = ce->w; if (cb.w < 6) cb.w = 6; cb.y = y;
            typeof(S) saved = S; flow(ce->start, &cb); S = saved;
            int h = cb.y - y; if (h > rowh) rowh = h;
            if (nat < MAXCOLS) { at[nat].h = h; at[nat].l1 = nlines; at[nat].p1 = npics; at[nat].q1 = nrects; nat++; }
        }
        if (!mid && modern && k - k0 > 1) for (int a = 0; a < nat; a++) {        /* boxes side by side are as tall as the tallest */
            int qa = a ? at[a - 1].q1 : q0, qb = at[a].q1; if (qa >= qb || rects[qa].y != y) continue; int h0 = rects[qa].h; if (h0 < at[a].h - 3 || h0 >= rowh || h0 < 6) continue; s16 rx = rects[qa].x, rw = rects[qa].w;
            for (int q = qa; q < qb; q++) if (rects[q].x >= rx && rects[q].x + rects[q].w <= rx + rw) { if (rects[q].y == y && rects[q].h == h0) rects[q].h = rowh; else if (rects[q].h == 1 && rects[q].w == rw && rects[q].y == y + h0 - 1) rects[q].y = y + rowh - 1; }
        }
        if (mid && k - k0 > 1) for (int a = 0; a < nat; a++) { int off = (rowh - at[a].h) / 2; if (off > 0) shift_range(0, 0, a ? at[a - 1].l1 : l0, at[a].l1, a ? at[a - 1].p1 : p0, at[a].p1, a ? at[a - 1].q1 : q0, at[a].q1, off); }
        y += rowh; if (k < nc) y += gap > 10 ? 10 : gap > 6 ? 6 : 3;
    }
    *py = y; ncells_top = base; nrows_top = rbase;
    return i;
}
static u32 table(u32 i, int x0, int avail, int *py, int measure_only, int *omin, int *omax) {
    if (i + 1 < TL && T[i] == 'f' && T[i + 1] == '=') return hrow(i, x0, avail, py, measure_only, omin, omax);
    int tw = 0, tpct = 0, border = 0, pad = 1, sp = 2, has_tbg = 0; u32 tbg = 0; char talign = 'L';
    int pad_set = 0, sp_set = 0;
    { int p = -1, s = -1; i = attrs(i, &tw, &tpct, &border, &p, &s, &tbg, &has_tbg, &talign, 0, 0, 0); if (p >= 0) { pad = p; pad_set = 1; } if (s >= 0) { sp = s; sp_set = 1; } }
    (void)pad_set; (void)sp_set;
    if (pad > 20) pad = 20; if (sp > 20) sp = 20; if (border > 4) border = 4;
    int base = ncells_top, rbase = nrows_top, nc = 0, nr = 0;
    /* pass 1: rows and cells, each cell measured */
    int cur_row = -1, col = 0, ncols = 0;
    while (i < TL) {
        char c = T[i];
        if (c == '\x15') { i++; break; }
        if (c == '\x11') {
            int has = 0; u32 bg = 0; char a = 0, v = 0;
            i = attrs(i + 1, 0, 0, 0, 0, 0, &bg, &has, &a, &v, 0, 0);
            if (rbase + nr < MAXROWS) { Row *r = &rows[rbase + nr]; r->has_bg = (u8)has; r->bg = rgb565(bg); r->align = (u8)a; r->valign = (u8)v; }
            cur_row = nr++; col = 0; continue;
        }
        if (c == '\x14') { i++; continue; }
        if (c == '\x12') {
            if (cur_row < 0) { cur_row = nr++; col = 0; if (rbase + cur_row < MAXROWS) memset(&rows[rbase + cur_row], 0, sizeof(Row)); }
            int w = 0, pct = 0, has = 0, n = 1, h = 0; u32 bg = 0; char a = 0, v = 0;
            i = attrs(i + 1, &w, &pct, 0, 0, 0, &bg, &has, &a, &v, &n, &h);
            if (n > MAXCOLS) n = MAXCOLS;
            int mn, mx;
            ncells_top = base + nc + 1; nrows_top = rbase + nr;    /* keep this table's cells safe from tables inside */
            u32 e = measure(i, &mn, &mx);
            if (base + nc < MAXCELLS && col < MAXCOLS) {
                Cell *ce = &cells[base + nc++]; ce->start = i; ce->mn = mn; ce->mx = mx; ce->span = n; ce->w = w; ce->wpct = pct;
                ce->row = cur_row; ce->col = col; ce->bg = rgb565(bg); ce->has_bg = (u8)has; ce->valign = (u8)v; ce->align = (u8)a; ce->head = (u8)h;
            }
            col += n; if (col > ncols) ncols = col;
            i = e; if (i < TL && T[i] == '\x13') i++;
            continue;
        }
        i++;                                               /* anything else between cells */
    }
    if (ncols > MAXCOLS) ncols = MAXCOLS;
    ncells_top = base + nc; nrows_top = rbase + nr;
    int colmin[MAXCOLS], colmax[MAXCOLS], fixed[MAXCOLS];
    for (int k = 0; k < ncols; k++) { colmin[k] = 0; colmax[k] = 0; fixed[k] = 0; }
    int inner_w_guess = (tw ? tw : tpct ? avail * tpct / 100 : avail);
    for (int k = 0; k < nc; k++) {                         /* single-column cells first */
        Cell *ce = &cells[base + k]; if (ce->span != 1 || ce->col >= ncols) continue;
        int mn = ce->mn + 2 * pad, mx = ce->mx + 2 * pad;
        if (ce->w) { if (ce->w > mx) mx = ce->w; fixed[ce->col] = 1; if (mx > ce->w && ce->w >= mn) mx = ce->w; }
        else if (ce->wpct) { int d = inner_w_guess * ce->wpct / 100; if (d > mx) mx = d; fixed[ce->col] = 1; }
        if (mn > colmin[ce->col]) colmin[ce->col] = mn; if (mx > colmax[ce->col]) colmax[ce->col] = mx;
    }
    for (int k = 0; k < nc; k++) {                         /* spanning cells: share what they need */
        Cell *ce = &cells[base + k]; if (ce->span == 1) continue;
        int c0 = ce->col, c1 = ce->col + ce->span; if (c1 > ncols) c1 = ncols; if (c0 >= c1) continue;
        int smin = sp * (c1 - c0 - 1), smax = smin; for (int q = c0; q < c1; q++) { smin += colmin[q]; smax += colmax[q]; }
        int need = ce->mn + 2 * pad, needx = ce->mx + 2 * pad;
        if (need > smin) { int add = (need - smin + (c1 - c0) - 1) / (c1 - c0); for (int q = c0; q < c1; q++) { colmin[q] += add; if (colmax[q] < colmin[q]) colmax[q] = colmin[q]; } }
        if (needx > smax) { int add = (needx - smax + (c1 - c0) - 1) / (c1 - c0); for (int q = c0; q < c1; q++) colmax[q] += add; }
    }
    int extra = sp * (ncols + 1) + 2 * border, summin = extra, summax = extra;
    for (int k = 0; k < ncols; k++) { if (colmax[k] < colmin[k]) colmax[k] = colmin[k]; summin += colmin[k]; summax += colmax[k]; }
    if (measure_only) {
        *omin = summin; *omax = tw > summin ? tw : summax; if (*omax < *omin) *omax = *omin;
        ncells_top = base; nrows_top = rbase;
        return i;
    }
    /* table width and column widths */
    int W;
    if (tw) W = tw; else if (tpct) W = avail * tpct / 100; else W = summax;
    if (W > avail) W = avail; if (W < summin) W = summin;
    if (modern && W > avail && ncols > 1) {                  /* long words needn't keep it wider than the screen: they can be broken */
        int least = 0, more = 0; for (int k = 0; k < ncols; k++) { int m = colmin[k] < 46 ? colmin[k] : 46; least += m; more += colmin[k] - m; }
        if (least + extra <= avail && more) { int room = avail - extra - least, sum = 0; for (int k = 0; k < ncols; k++) { int m = colmin[k] < 46 ? colmin[k] : 46; colmin[k] = m + (int)((long long)(colmin[k] - m) * room / more); if (colmax[k] < colmin[k]) colmax[k] = colmin[k]; sum += colmin[k]; } summin = sum + extra; W = avail; }
    }
    int inner = W - extra, smin = summin - extra, smax = summax - extra, cw[MAXCOLS];
    for (int k = 0; k < ncols; k++) {
        if (inner >= smax) cw[k] = colmax[k];
        else if (inner <= smin || smax == smin) cw[k] = colmin[k];
        else cw[k] = colmin[k] + (int)((long long)(colmax[k] - colmin[k]) * (inner - smin) / (smax - smin));
    }
    { int used = 0, nf = 0; for (int k = 0; k < ncols; k++) { used += cw[k]; nf += !fixed[k]; }
      int left = inner - used;                             /* spare room: to columns without a set width */
      if (left > 0 && ncols) for (int k = 0; k < ncols; k++) if (!fixed[k] || !nf) { int add = left / (nf ? nf : ncols); cw[k] += add; } }
    int tx = x0 + (talign == 'C' && W < avail ? (avail - W) / 2 : talign == 'R' && W < avail ? avail - W : 0);
    int ty = *py, q_tbl = -1;
    if ((has_tbg || border) && nrects < MAXQ) { q_tbl = nrects++; PRect *r = &rects[q_tbl]; r->x = (s16)tx; r->w = (s16)W; r->y = ty; r->h = 0; r->kind = 0; r->col = rgb565(tbg); if (!has_tbg) r->kind = 255; }
    int y = ty + border + sp;
    /* pass 2: lay out row by row */
    for (int rr = 0; rr < nr; rr++) {
        Row *row = rbase + rr < MAXROWS ? &rows[rbase + rr] : 0;
        int rowh = 0, k0 = -1, k1 = -1;
        for (int k = 0; k < nc; k++) if (cells[base + k].row == rr) { if (k0 < 0) k0 = k; k1 = k + 1; }
        if (k0 < 0) continue;
        struct { int h, l0, l1, p0, p1, q0, q1, qbg; } cl[MAXCOLS];   /* per call: tables inside cells use their own */
        for (int k = k0; k < k1; k++) {
            Cell *ce = &cells[base + k]; int ci = k - k0; if (ci >= MAXCOLS || ce->col >= ncols) continue;
            int cx = tx + border + sp; for (int q = 0; q < ce->col; q++) cx += cw[q] + sp;
            int span = ce->col + ce->span > ncols ? ncols - ce->col : ce->span, cwid = sp * (span - 1); for (int q = ce->col; q < ce->col + span; q++) cwid += cw[q];
            cl[ci].qbg = -1;
            int has_bg = ce->has_bg || (row && row->has_bg); u16 bg = ce->has_bg ? ce->bg : row ? row->bg : 0;
            if ((has_bg || border) && nrects < MAXQ) { cl[ci].qbg = nrects++; PRect *r = &rects[cl[ci].qbg]; r->x = (s16)cx; r->w = (s16)cwid; r->y = y; r->h = 0; r->col = bg; r->kind = has_bg ? 0 : 255; }
            cl[ci].l0 = nlines; cl[ci].p0 = npics; cl[ci].q0 = nrects;
            Box cb; memset(&cb, 0, sizeof cb); cb.last = -1; cb.x0 = cx + pad; cb.w = cwid - 2 * pad; cb.y = y + pad;
            char al = ce->align ? (char)ce->align : row && row->align ? (char)row->align : 0; if (al) cb.align[cb.na++] = al;
            typeof(S) saved = S; if (ce->head) S.bold++;           /* a cell can't change the styles after it */
            flow(ce->start, &cb);
            S = saved;
            cl[ci].h = cb.y - y + pad; cl[ci].l1 = nlines; cl[ci].p1 = npics; cl[ci].q1 = nrects;
            if (cl[ci].h > rowh) rowh = cl[ci].h;
        }
        for (int k = k0; k < k1; k++) {                    /* vertical alignment (middle unless told), backgrounds */
            Cell *ce = &cells[base + k]; int ci = k - k0; if (ci >= MAXCOLS || ce->col >= ncols) continue;
            char v = ce->valign ? (char)ce->valign : row && row->valign ? (char)row->valign : 'M';
            int off = v == 'T' ? 0 : v == 'B' ? rowh - cl[ci].h : (rowh - cl[ci].h) / 2;
            if (off > 0) shift_range(0, 0, cl[ci].l0, cl[ci].l1, cl[ci].p0, cl[ci].p1, cl[ci].q0, cl[ci].q1, off);
            if (cl[ci].qbg >= 0) rects[cl[ci].qbg].h = rowh;
            if (border && nrects < MAXQ && cl[ci].qbg >= 0) { PRect *r = &rects[nrects++]; *r = rects[cl[ci].qbg]; r->kind = 2; }
        }
        y += rowh + sp;
    }
    int th = y - ty + border;
    if (q_tbl >= 0) {
        rects[q_tbl].h = th;
        if (border && nrects < MAXQ) { PRect *r = &rects[nrects++]; *r = rects[q_tbl]; r->kind = 1; }
    }
    *py = ty + th;
    ncells_top = base; nrows_top = rbase;
    *omin = summin; *omax = summax;
    return i;
}

static void layout(void) {
    nruns = nlines = npics = nrects = nbx = modern = smooth = 0; ncells_top = nrows_top = 0;
    memset(&S, 0, sizeof S); page_bg = C_WHITE; text_col = C_TEXT; link_col = RGB(24, 70, 190); bg_pic = 0;
    Box b; memset(&b, 0, sizeof b); b.last = -1; b.x0 = 0; b.w = LW; b.y = 6;
    u32 i = 0;
    while (i < TL) {
        i = flow(i, &b);
        if (i < TL) i++;                                   /* a stray table mark at the top level */
    }
    total_h = b.y + 10;
    total_w = LW + 8;                                    /* the widest thing laid out */
    for (int r = 0; r < nruns; r++) { int e = runs[r].x + runs[r].w + 8; if (e > total_w) total_w = e; }
    for (int p = 0; p < npics; p++) { int e = pics[p].x + pics[p].w + 8; if (e > total_w) total_w = e; }
    for (int q = 0; q < nrects; q++) { int e = rects[q].x + rects[q].w + 8; if (e > total_w) total_w = e; }
    if (modern && total_w <= LW + 24) total_w = LW + 8;       /* a few points aren't worth a slider */
}

void page_load(const char *text, u32 len, const PagePic *(*gp)(int), int width) { T = text; TL = len; getpic = gp; LW = width; scroll = 0; scroll_x = 0; hl_len = 0; sl_a = sl_b = 0; layout(); }
void page_set_width(int width) { if (width != LW) { LW = width; layout(); page_scroll(0); } }
int page_width(void) { return LW; }
void page_text_size(int z) { z = z < 0 ? 0 : z > 2 ? 2 : z; if (z != zbase) { int was = total_h > 0 ? scroll * 256 / total_h : 0; zbase = z; layout(); scroll = was * total_h / 256; page_scroll(0); } }
void page_smooth(int on) { if (on != smooth_ok) { smooth_ok = on; if (T) { layout(); page_scroll(0); } } }
void page_relayout(void) { layout(); page_scroll(0); }
int page_height(void) { return total_h; }
int page_scroll_pos(void) { return scroll; }
int page_total_width(void) { return total_w; }
int page_scroll_x(void) { return scroll_x; }
void page_hscroll(int dx) {
    scroll_x += dx;
    int mx = total_w - RW; if (mx < 0) mx = 0;
    if (scroll_x > mx) scroll_x = mx; if (scroll_x < 0) scroll_x = 0;
}
void page_set_scroll_x(int x) { scroll_x = x; page_hscroll(0); }
void page_scroll(int dy) {
    scroll += dy;
    int mx = total_h - RH; if (mx < 0) mx = 0;
    if (scroll > mx) scroll = mx; if (scroll < 0) scroll = 0;
}
void page_set_scroll(int y) { scroll = y; page_scroll(0); }

/* ---- drawing ---- */
static void draw_run(const Run *r, int y) {
    char buf[256]; int n = r->len, z = zbase + (r->style & ST_SIZE), sm = smooth && !(r->style & ST_MONO), ch = sm ? wf_lh[z] : gfx_th[z], up = 1; if (smooth && !sm) { y += wf_base[z] - (z < 1 ? 7 : 7 * gfx_th[z] / 10); }      /* (on the smooth letters' line) */
    const struct { u32 a, b; u16 c; } mk[2] = { { sl_a, sl_b, RGB(160, 200, 255) }, { hl_off, hl_off + hl_len, RGB(255, 230, 90) } };
    for (int q = 0; q < 2; q++) if (mk[q].a != mk[q].b && mk[q].a < (u32)r->off + r->len && mk[q].b > r->off) {      /* selected text: a blue band behind it; found text: a yellow one */
        int a = mk[q].a > r->off ? (int)(mk[q].a - r->off) : 0, b = (int)(mk[q].b - r->off); if (b > n) b = n; a = xoff(r, a); gfx_fill(TXT_X + r->x + a, y - up, xoff(r, b) - a, ch, mk[q].c);
    }
    for (int k = 0; k < n; k++) { char c2 = T[r->off + (u32)k]; buf[k] = (u8)c2 >= 32 ? c2 : c2 == '\x07' ? ' ' : '?'; } buf[n] = 0;
    int x = TXT_X + r->x;
    if (sm) { wf_text(x, y, buf, n, r->col, z, r->style & ST_BOLD); if ((r->style & ST_LINK) && !(r->style & ST_PLAIN)) gfx_hline(x, y + wf_base[z] + (z > 2 ? 2 : 1), r->w - 1, r->col); return; }
    gfx_textz(x, y, buf, r->col, z); if (r->style & ST_BOLD) gfx_textz(x + 1, y, buf, r->col, z);
    if ((r->style & ST_LINK) && !(r->style & ST_PLAIN)) gfx_hline(x, y + (z < 2 ? 8 : z == 2 ? 12 : z == 3 ? 17 : 21), r->w - 1, r->col);
}
static int lum(u16 c) { return ((c >> 11) * 8 * 3 + (c >> 5 & 63) * 4 * 6 + (c & 31) * 8) / 10; }
/* the coloured shapes behind buttons and labels: neighbouring runs share one */
static void draw_pills(const Line *l, int ly) {
    for (u32 r = l->run0; r < l->run0 + l->nrun; r++) {
        const Run *a = &runs[r]; if (!(a->style & ST_PILL)) continue;
        int x0 = a->x, x1 = a->x + a->w, h = CH(a->style & ST_SIZE); while (r + 1 < l->run0 + l->nrun && (runs[r + 1].style & ST_PILL) && runs[r + 1].bg == a->bg && runs[r + 1].link == a->link && runs[r + 1].x <= x1 + 2 * CW(0)) { r++; x1 = runs[r].x + runs[r].w; int h2 = CH(runs[r].style & ST_SIZE); if (h2 > h) h = h2; }
        int x = TXT_X + x0 - 4, y = ly + l->h - l->up - h - 3, my = y + h / 2; u16 u = x > 0 && x < VW && my >= 0 && my < VH ? gfx_fb[my * VW + x - 1] : page_bg;
        gfx_round(x, y, x1 - x0 + 7, h + 3, a->rad, a->bg, a->bg, 0); int d = lum(u) - lum(a->bg); if (d < 14 && d > -14) gfx_round_line(x, y, x1 - x0 + 7, h + 3, a->rad, gfx_mix(a->bg, lum(a->bg) < 90 ? 0xFFFF : 0, 6));      /* nearly the same colour as the page: an outline */
    }
}
/* a picture behind a box: it covers the box (its middle shows); a small one repeats */
static void draw_back(const PRect *r, int rx, int ry) {
    const PagePic *p = getpic ? getpic(r->col) : 0; if (!p || p->spacer || p->w < 1 || p->h < 1 || r->w < 1 || r->h < 1) return;
    int tile = p->w * 3 < r->w && p->h * 3 < r->h; u32 step = 65536, ox = 0, oy = 0;
    if (!tile) { u32 sx = ((u32)p->w << 16) / (u32)r->w, sy = ((u32)p->h << 16) / (u32)r->h; step = sx < sy ? sx : sy; if (!step) step = 1; ox = (((u32)p->w << 16) - step * (u32)r->w) / 2; oy = (((u32)p->h << 16) - step * (u32)r->h) / 2; }
    int y0 = ry < RY ? RY : ry, y1 = ry + r->h > RY + RH ? RY + RH : ry + r->h, x0 = rx < RX ? RX : rx, x1 = rx + r->w > RX + RW ? RX + RW : rx + r->w; if (y0 < 0) y0 = 0; if (y1 > VH) y1 = VH; if (x0 < 0) x0 = 0; if (x1 > VW) x1 = VW;
    for (int y = y0; y < y1; y++) {
        int in = 0, e = y - ry < r->rad ? y - ry : ry + r->h - 1 - y < r->rad ? ry + r->h - 1 - y : -1; if (e >= 0) { int a = 2 * (r->rad - e) - 1; while (in < r->rad) { int b = 2 * (r->rad - in) - 1; if (a * a + b * b <= 4 * r->rad * r->rad) break; in++; } }
        int a = x0 > rx + in ? x0 : rx + in, b = x1 < rx + r->w - in ? x1 : rx + r->w - in; u16 *d = gfx_fb + y * VW;
        if (tile) { const u16 *s = p->px + (y - ry) % p->h * p->w; for (int x = a; x < b; x++) d[x] = s[(x - rx) % p->w]; continue; }
        u32 sy = (oy + (u32)(y - ry) * step) >> 16; if (sy >= (u32)p->h) sy = (u32)p->h - 1; const u16 *s = p->px + sy * (u32)p->w; u32 u = ox + (u32)(a - rx) * step; for (int x = a; x < b; x++, u += step) { u32 q = u >> 16; d[x] = s[q < (u32)p->w ? q : (u32)p->w - 1]; }
    }
}
void page_draw(int x, int y, int w, int h) {
    RX = x; RY = y; RW = w; RH = h; page_scroll(0); page_hscroll(0);
    gfx_fill(x, y, w, h, page_bg);
    gfx_clip(x, y, w, h);
    const int px0 = x > 0 ? x : 0, px1 = x + w < VW ? x + w : VW, py0 = y > 0 ? y : 0, py1 = y + h < VH ? y + h : VH;     /* pictures: never past the screen */
    const PagePic *bp = bg_pic && getpic ? getpic(bg_pic) : 0;
    if (bp && bp->w > 0 && bp->h > 0 && !bp->spacer) {      /* tiled background picture */
        int oy = scroll % bp->h;
        for (int ty = y - oy; ty < y + h; ty += bp->h)
            for (int yy = 0; yy < bp->h; yy++) {
                int dy = ty + yy; if (dy < py0 || dy >= py1) continue;
                for (int tx = x; tx < px1; tx += bp->w) { int cw = bp->w, sk = tx < px0 ? px0 - tx : 0; if (tx + cw > px1) cw = px1 - tx; if (cw > sk) memcpy(gfx_fb + dy * VW + tx + sk, bp->px + yy * bp->w + sk, (u32)(cw - sk) * 2); }
            }
    }
    for (int q = 0; q < nrects; q++) {
        const PRect *r = &rects[q]; int ry = RY + r->y - scroll, rx = TXT_X + r->x;
        if (ry >= RY + RH || ry + r->h <= RY) continue;
        if (r->kind == 0) { if (r->rad) gfx_round(rx, ry, r->w, r->h, r->rad, r->col, r->col, 0); else gfx_fill(rx, ry, r->w, r->h, r->col); }
        else if (r->kind == 4) gfx_round_line(rx, ry, r->w, r->h, r->rad, r->col); else if (r->kind == 5) draw_back(r, rx, ry);
        else if (r->kind == 6 || r->kind == 7) gfx_round(rx, ry, r->w, r->h, r->rad, r->col, q + 1 < nrects ? rects[q + 1].col : r->col, r->kind == 7);
        else if (r->kind == 1) { gfx_hline(rx, ry, r->w, C_LIGHT); gfx_vline(rx, ry, r->h, C_LIGHT); gfx_hline(rx, ry + r->h - 1, r->w, C_SHADOW); gfx_vline(rx + r->w - 1, ry, r->h, C_SHADOW); }
        else if (r->kind == 2) { gfx_hline(rx, ry, r->w, C_SHADOW); gfx_vline(rx, ry, r->h, C_SHADOW); gfx_hline(rx, ry + r->h - 1, r->w, C_LIGHT); gfx_vline(rx + r->w - 1, ry, r->h, C_LIGHT); }
        else if (r->kind == 3) { gfx_hline(rx, ry, r->w, C_SHADOW); gfx_hline(rx, ry + 1, r->w, C_LIGHT); }
    }
    for (int p = 0; p < npics; p++) {
        const Pic *pc = &pics[p]; int y0 = RY + pc->y - scroll, x0 = TXT_X + pc->x;
        if (y0 >= RY + RH || y0 + pc->h <= RY) continue;
        const PagePic *pp = getpic ? getpic(pc->link) : 0;
        if (pp && !pp->spacer && modern && (pp->w > pc->w || pp->h > pc->h) && pc->w && pc->h) {   /* smaller than it was decoded: scaled */
            for (int yy = 0; yy < pc->h; yy++) {
                int dy = y0 + yy; if (dy < py0 || dy >= py1) continue; const u16 *sr = pp->px + yy * pp->h / pc->h * pp->w; u16 *d = gfx_fb + dy * VW;
                u32 st = ((u32)pp->w << 16) / pc->w, sx = 0; for (int xx = 0; xx < pc->w; xx++, sx += st) { int dx = x0 + xx; if (dx >= px0 && dx < px1) d[dx] = sr[sx >> 16]; }
            }
        } else if (pp && !pp->spacer) {
            int ox = pc->w > pp->w ? (pc->w - pp->w) / 2 : 0, oy = pc->h > pp->h ? (pc->h - pp->h) / 2 : 0;
            int cw = pp->w < pc->w ? pp->w : pc->w, chh = pp->h < pc->h ? pp->h : pc->h;
            int sx = 0, dx = x0 + ox;                       /* clip at the left (scrolled sideways) and right edges */
            if (dx < px0) { sx = px0 - dx; dx = px0; cw -= sx; }
            if (dx + cw > px1) cw = px1 - dx;
            for (int yy = 0; yy < chh && cw > 0; yy++) { int dy = y0 + oy + yy; if (dy < py0 || dy >= py1) continue; memcpy(gfx_fb + dy * VW + dx, pp->px + yy * pp->w + sx, (u32)cw * 2); }
        }
        if (pp && !pp->spacer && pp->rad) { int cw2 = modern && (pp->w > pc->w || pp->h > pc->h) ? pc->w : pp->w < pc->w ? pp->w : pc->w, ch2 = modern && (pp->w > pc->w || pp->h > pc->h) ? pc->h : pp->h < pc->h ? pp->h : pc->h; gfx_corners(x0 + (pc->w - cw2) / 2, y0 + (pc->h - ch2) / 2, cw2, ch2, pp->rad, pp->bg); }
        if (!pp) {                                   /* still loading (or unavailable): a frame with its description */
            if (modern && pc->h > CH(0)) gfx_round(x0, y0, pc->w, pc->h, 3, gfx_mix(page_bg, C_SHADOW, 6), gfx_mix(page_bg, C_SHADOW, 6), 0); else if (pc->h > CH(0)) gfx_rect(x0, y0, pc->w, pc->h, C_SHADOW);
            if (smooth) { char t[64]; int n = 0, w = 4; for (; n < 60 && n < pc->altn; n++) { char ch = T[pc->alt + (u32)n]; t[n] = (u8)ch >= 32 ? ch : '?'; w += gw(t[n], 0, 0, 0); if (w > pc->w + 1) break; } if (n) wf_text(x0 + 2, y0 + (pc->h > CH(0) ? 2 : 0), t, n, pc->target ? link_col : gfx_mix(page_bg, text_col, 18), zbase, 0); continue; }
            char t[64]; int n = pc->altn < 60 ? pc->altn : 60; if (modern && n > pc->w / CW(0) - 2) n = pc->w / CW(0) - 2; if (n < 0) n = 0; t[0] = '[';
            for (int k = 0; k < n; k++) { char ch = T[pc->alt + k]; t[1 + k] = (u8)ch >= 32 ? ch : '?'; }
            t[1 + n] = ']'; t[2 + n] = 0;
            if (n) gfx_textz(x0 + 2, y0 + (pc->h > CH(0) ? 2 : 0), t, pc->target ? link_col : C_SHADOW, zbase);
        }
    }
    for (int l = 0; l < nlines; l++) {
        int ly = RY + lines[l].y - scroll; if (ly >= RY + RH || ly + lines[l].h <= RY) continue;
        draw_pills(&lines[l], ly);
        for (u32 r = lines[l].run0; r < lines[l].run0 + lines[l].nrun; r++) draw_run(&runs[r], ly + lines[l].h - lines[l].up - CH(runs[r].style & ST_SIZE) - (modern && (runs[r].style & ST_PILL) ? 1 : 0));
    }
    gfx_noclip();
}

/* ---- Find: the next place the words appear (after the last one found), scrolled into view ---- */
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int page_find(const char *w, int next) {
    int n = 0; while (w[n]) n++;
    if (!n || !nruns) { hl_len = 0; return 0; }
    int start = 0;
    if (next && hl_len) { for (int r = 0; r < nruns; r++) if (hl_off >= runs[r].off && hl_off < runs[r].off + runs[r].len) { start = r; break; } }
    for (int pass = 0; pass < 2; pass++)
        for (int l = 0; l < nlines; l++) for (u32 r = lines[l].run0; r < lines[l].run0 + lines[l].nrun; r++) {
            if (pass == 0 && (int)r < start) continue;
            const Run *u = &runs[r];
            for (int k = 0; k < u->len; k++) {
                u32 o = u->off + (u32)k;
                if (pass == 0 && next && hl_len && o <= hl_off) continue;
                int j = 0; while (j < n && o + (u32)j < TL && lower((u8)T[o + j]) == lower((u8)w[j])) j++;
                if (j < n) continue;
                hl_off = o; hl_len = (u32)n;
                int want = lines[l].y - RH / 3; page_set_scroll(want);
                int px = u->x + xoff(u, k);          /* sideways too, on a wide page */
                if (px < scroll_x || px > scroll_x + RW - 20) page_set_scroll_x(px - RW / 3);
                return pass == 0 ? 1 : 2;                                     /* 2: found again from the top */
            }
        }
    hl_len = 0; return 0;
}
int page_goto(u32 off) {                            /* scroll to the first text at or after a place in the text */
    int best = -1; u32 bo = 0xFFFFFFFF;
    for (int l = 0; l < nlines; l++) for (u32 r = lines[l].run0; r < lines[l].run0 + lines[l].nrun; r++) if (runs[r].off >= off && runs[r].off < bo) { bo = runs[r].off; best = l; }
    if (best < 0) return 0; page_set_scroll(lines[best].y - 4); return 1;
}
void page_find_clear(void) { hl_len = 0; }
/* ---- selecting text: a point -> the text there; the selection; its text ---- */
int page_pos_at(int x, int y) {                     /* as drawn; -1 outside the text */
    if (x < RX || y < RY || x >= RX + RW || y >= RY + RH || !nlines) return -1;
    int py = y - RY + scroll, px = x - TXT_X, best = -1;
    for (int l = 0; l < nlines; l++) {
        if (py < lines[l].y || py >= lines[l].y + lines[l].h) continue;
        if (!lines[l].nrun) continue;
        for (u32 r = lines[l].run0; r < lines[l].run0 + lines[l].nrun; r++) {
            const Run *u = &runs[r];
            if (px < u->x) return best >= 0 ? best : (int)u->off;
            if (px < u->x + u->w) { int k = 0, a = 0; while (k < u->len) { int e = xoff(u, k + 1); if (px - u->x < (a + e) / 2) break; a = e; k++; } return (int)(u->off + (u32)k); }
            best = (int)(u->off + u->len);
        }
        return best;
    }
    return -1;
}
void page_select(u32 a, u32 b) { sl_a = a < b ? a : b; sl_b = a < b ? b : a; }
int page_selected(void) { return sl_a != sl_b; }
void page_select_word(u32 at) {                     /* the word around a point */
    u32 a = at, b = at;
    while (a > 0 && (u8)T[a - 1] > ' ') a--;
    while (b < TL && (u8)T[b] > ' ') b++;
    page_select(a, b);
}
u32 page_selection_text(char *out, u32 max) {       /* the selected text in reading order, a line break per line */
    u32 k = 0;
    for (int l = 0; l < nlines && k + 2 < max; l++) {
        int any = 0, end_x = -1000;
        for (u32 r = lines[l].run0; r < lines[l].run0 + lines[l].nrun; r++) {
            const Run *u = &runs[r];
            for (u32 i = 0; i < u->len && k + 2 < max; i++) {
                u32 o = u->off + i; if (o < sl_a || o >= sl_b) continue;
                int cx = u->x + xoff(u, (int)i), cw = xoff(u, (int)i + 1) - xoff(u, (int)i);
                if (any && cx > end_x + 1 && out[k - 1] != ' ') out[k++] = ' ';   /* spaces are gaps between runs */
                char ch = T[o]; out[k++] = (u8)ch >= 32 ? ch : ' '; any = 1; end_x = cx + cw;
            }
        }
        if (any && k + 2 < max) out[k++] = '\n';
    }
    while (k && (out[k - 1] == '\n' || out[k - 1] == ' ')) k--;
    out[k] = 0; return k;
}

/* ---- tapping ---- */
int page_hit(int x, int y) {
    if (x < RX || y < RY || x >= RX + RW || y >= RY + RH) return 0;
    int py = y - RY + scroll, px = x - TXT_X;
    for (int p = npics - 1; p >= 0; p--) {
        const Pic *pc = &pics[p];
        if (py >= pc->y && py < pc->y + pc->h && px >= pc->x && px < pc->x + pc->w) {
            const PagePic *pp = getpic ? getpic(pc->link) : 0;
            if (pc->target) return pc->target;                       /* a picture inside a link: the link */
            if (pp && pp->spacer) continue;
            return pc->link;
        }
    }
    int best = 0, bestd = 1 << 30;
    for (int l = 0; l < nlines; l++) {
        if (lines[l].y > py + 6 || lines[l].y + lines[l].h < py - 6) continue;
        int dyl = py < lines[l].y ? lines[l].y - py : py >= lines[l].y + lines[l].h ? py - lines[l].y - lines[l].h + 1 : 0;
        for (u32 r = lines[l].run0; r < lines[l].run0 + lines[l].nrun; r++) {
            const Run *rr = &runs[r]; if (!rr->link) continue;
            int w = rr->w;
            int dx = px < rr->x ? rr->x - px : px >= rr->x + w ? px - rr->x - w + 1 : 0;
            int d = dx + 2 * dyl;
            if (d < bestd) { bestd = d; best = rr->link; }
        }
    }
    return bestd <= 8 ? best : 0;
}
