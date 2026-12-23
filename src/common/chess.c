/* Chess: the classic game (public domain rules), with Halcyon's own pieces and board.
 * You play white against Halcyon (Easy, Medium, Hard) or two players share the 3DS.
 * Tap a piece, then where it goes (dots show the moves). Castling, en passant, promotion
 * (to a queen), check, checkmate, stalemate and the usual draws. Undo takes a move back. */
#include "ui.h"
#include "sound.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
void apps_save_look(void);

/* ---------------- the rules ---------------- */
enum { EMPTY = 0, PAWN = 1, KNIGHT, BISHOP, ROOK, QUEEN, KING };    /* white > 0, black < 0 */
typedef struct { u8 from, to; s8 promo, flags; } Move;            /* flags: 1 capture, 2 en passant, 4 castle, 8 double step */
typedef struct { s8 b[64]; s8 side; u8 castle; s8 ep; u8 half; u16 full; } Board;   /* castle: 1 K, 2 Q, 4 k, 8 q */
static Board B;
static const s8 knight_d[8][2] = { { 1, 2 }, { 2, 1 }, { 2, -1 }, { 1, -2 }, { -1, -2 }, { -2, -1 }, { -2, 1 }, { -1, 2 } };
static const s8 king_d[8][2] = { { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 }, { 0, -1 }, { 1, -1 } };
static int on(int f, int r) { return f >= 0 && f < 8 && r >= 0 && r < 8; }
#define SQ(f, r) ((r) * 8 + (f))                                     /* rank 0 = white's first rank */
static int sgn(int v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }
static int abs_(int v) { return v < 0 ? -v : v; }

static int attacked(const Board *p, int sq, int by) {               /* is sq attacked by side `by` (+1 / -1)? */
    int f = sq % 8, r = sq / 8;
    int pr = r - by; if (on(f - 1, pr) && p->b[SQ(f - 1, pr)] == by * PAWN) return 1; if (on(f + 1, pr) && p->b[SQ(f + 1, pr)] == by * PAWN) return 1;
    for (int i = 0; i < 8; i++) { int ff = f + knight_d[i][0], rr = r + knight_d[i][1]; if (on(ff, rr) && p->b[SQ(ff, rr)] == by * KNIGHT) return 1; }
    for (int i = 0; i < 8; i++) { int ff = f + king_d[i][0], rr = r + king_d[i][1]; if (on(ff, rr) && p->b[SQ(ff, rr)] == by * KING) return 1; }
    for (int i = 0; i < 8; i++) {
        int df = king_d[i][0], dr = king_d[i][1], diag = df && dr, ff = f + df, rr = r + dr;
        while (on(ff, rr)) {
            int v = p->b[SQ(ff, rr)];
            if (v) { if (sgn(v) == by && (abs_(v) == QUEEN || abs_(v) == (diag ? BISHOP : ROOK))) return 1; break; }
            ff += df; rr += dr;
        }
    }
    return 0;
}
static int king_sq(const Board *p, int side) { for (int i = 0; i < 64; i++) if (p->b[i] == side * KING) return i; return -1; }
static int in_check(const Board *p, int side) { int k = king_sq(p, side); return k >= 0 && attacked(p, k, -side); }

static int add(Move *m, int n, int from, int to, int flags, int promo) {
    if (promo) { static const s8 pp[4] = { QUEEN, KNIGHT, ROOK, BISHOP }; for (int i = 0; i < 4; i++) { m[n].from = (u8)from; m[n].to = (u8)to; m[n].flags = (s8)flags; m[n].promo = pp[i]; n++; } return n; }
    m[n].from = (u8)from; m[n].to = (u8)to; m[n].flags = (s8)flags; m[n].promo = 0; return n + 1;
}
static int gen(const Board *p, Move *m, int captures_only) {         /* pseudo-legal moves */
    int n = 0, s = p->side;
    for (int sq = 0; sq < 64; sq++) {
        int v = p->b[sq]; if (sgn(v) != s) continue;
        int f = sq % 8, r = sq / 8, t = abs_(v);
        if (t == PAWN) {
            int r1 = r + s, last = s > 0 ? 7 : 0;
            if (on(f, r1) && !p->b[SQ(f, r1)] && (!captures_only || r1 == last)) {
                n = add(m, n, sq, SQ(f, r1), 0, r1 == last ? QUEEN : 0);
                int start = s > 0 ? 1 : 6, r2 = r + 2 * s;
                if (r == start && !p->b[SQ(f, r2)] && !captures_only) n = add(m, n, sq, SQ(f, r2), 8, 0);
            }
            for (int df = -1; df <= 1; df += 2) {
                int ff = f + df; if (!on(ff, r1)) continue;
                int to = SQ(ff, r1);
                if (p->b[to] && sgn(p->b[to]) == -s) n = add(m, n, sq, to, 1, r1 == last ? QUEEN : 0);
                else if (to == p->ep) n = add(m, n, sq, to, 3, 0);
            }
        } else if (t == KNIGHT || t == KING) {
            const s8 (*d)[2] = t == KNIGHT ? knight_d : king_d;
            for (int i = 0; i < 8; i++) {
                int ff = f + d[i][0], rr = r + d[i][1]; if (!on(ff, rr)) continue;
                int to = SQ(ff, rr), w = p->b[to];
                if (!w) { if (!captures_only) n = add(m, n, sq, to, 0, 0); } else if (sgn(w) == -s) n = add(m, n, sq, to, 1, 0);
            }
            if (t == KING && !captures_only) {                       /* castling: not out of, through or into check */
                int home = s > 0 ? 0 : 56, ks = s > 0 ? 1 : 4, qs = s > 0 ? 2 : 8;
                if (sq == home + 4 && !attacked(p, sq, -s)) {
                    if ((p->castle & ks) && !p->b[home + 5] && !p->b[home + 6] && p->b[home + 7] == s * ROOK && !attacked(p, home + 5, -s) && !attacked(p, home + 6, -s)) n = add(m, n, sq, home + 6, 4, 0);
                    if ((p->castle & qs) && !p->b[home + 3] && !p->b[home + 2] && !p->b[home + 1] && p->b[home] == s * ROOK && !attacked(p, home + 3, -s) && !attacked(p, home + 2, -s)) n = add(m, n, sq, home + 2, 4, 0);
                }
            }
        } else {
            for (int i = 0; i < 8; i++) {
                int df = king_d[i][0], dr = king_d[i][1], diag = df && dr;
                if ((t == BISHOP && !diag) || (t == ROOK && diag)) continue;
                int ff = f + df, rr = r + dr;
                while (on(ff, rr)) {
                    int to = SQ(ff, rr), w = p->b[to];
                    if (!w) { if (!captures_only) n = add(m, n, sq, to, 0, 0); }
                    else { if (sgn(w) == -s) n = add(m, n, sq, to, 1, 0); break; }
                    ff += df; rr += dr;
                }
            }
        }
    }
    return n;
}
static void make(Board *p, const Move *m) {
    int s = p->side, v = p->b[m->from];
    if (m->flags & 2) p->b[m->to - 8 * s] = 0;                      /* en passant: the pawn beside */
    if (abs_(v) == PAWN || p->b[m->to]) p->half = 0; else p->half++;
    p->b[m->to] = (s8)(m->promo ? s * m->promo : v); p->b[m->from] = 0;
    if (m->flags & 4) {                                              /* castling: the rook too */
        int home = s > 0 ? 0 : 56;
        if (m->to == home + 6) { p->b[home + 5] = p->b[home + 7]; p->b[home + 7] = 0; } else { p->b[home + 3] = p->b[home]; p->b[home] = 0; }
    }
    if (abs_(v) == KING) p->castle &= (u8)(s > 0 ? ~3 : ~12);
    if (m->from == 0 || m->to == 0) p->castle &= (u8)~2; if (m->from == 7 || m->to == 7) p->castle &= (u8)~1;
    if (m->from == 56 || m->to == 56) p->castle &= (u8)~8; if (m->from == 63 || m->to == 63) p->castle &= (u8)~4;
    p->ep = (s8)((m->flags & 8) ? (m->from + m->to) / 2 : -1);
    if (s < 0) p->full++;
    p->side = (s8)-s;
}
static int legal(const Board *p, Move *out) {                       /* legal moves */
    Move m[256]; int n = gen(p, m, 0), k = 0;
    for (int i = 0; i < n; i++) { Board q = *p; make(&q, &m[i]); if (!in_check(&q, p->side)) out[k++] = m[i]; }
    return k;
}
static int insufficient(const Board *p) {                            /* kings alone, or with one minor piece */
    int minor = 0;
    for (int i = 0; i < 64; i++) { int t = abs_(p->b[i]); if (t == PAWN || t == ROOK || t == QUEEN) return 0; if (t == KNIGHT || t == BISHOP) minor++; }
    return minor <= 1;
}

/* ---------------- Halcyon's play ---------------- */
static const s16 val[7] = { 0, 100, 310, 325, 500, 920, 0 };
static const s8 pst_pawn[64] = {
    0, 0, 0, 0, 0, 0, 0, 0,   4, 6, 6, -8, -8, 6, 6, 4,   2, 0, 2, 6, 6, 2, 0, 2,   0, 0, 6, 16, 16, 6, 0, 0,
    4, 4, 10, 20, 20, 10, 4, 4,   10, 12, 18, 26, 26, 18, 12, 10,   40, 40, 40, 44, 44, 40, 40, 40,   0, 0, 0, 0, 0, 0, 0, 0 };
static const s8 pst_knight[64] = {
    -40, -24, -16, -14, -14, -16, -24, -40,   -24, -8, 0, 4, 4, 0, -8, -24,   -16, 2, 8, 12, 12, 8, 2, -16,   -14, 4, 12, 18, 18, 12, 4, -14,
    -14, 4, 12, 18, 18, 12, 4, -14,   -16, 2, 8, 12, 12, 8, 2, -16,   -24, -8, 0, 4, 4, 0, -8, -24,   -40, -24, -16, -14, -14, -16, -24, -40 };
static const s8 pst_bishop[64] = {
    -12, -6, -8, -6, -6, -8, -6, -12,   -6, 8, 2, 4, 4, 2, 8, -6,   -6, 6, 6, 6, 6, 6, 6, -6,   -6, 2, 8, 10, 10, 8, 2, -6,
    -6, 4, 8, 10, 10, 8, 4, -6,   -6, 2, 6, 6, 6, 6, 2, -6,   -6, 0, 0, 0, 0, 0, 0, -6,   -12, -6, -6, -6, -6, -6, -6, -12 };
static const s8 pst_rook[64] = {
    0, 0, 2, 6, 6, 4, 0, 0,   -4, 0, 0, 0, 0, 0, 0, -4,   -4, 0, 0, 0, 0, 0, 0, -4,   -4, 0, 0, 0, 0, 0, 0, -4,
    -4, 0, 0, 0, 0, 0, 0, -4,   -4, 0, 0, 0, 0, 0, 0, -4,   10, 14, 14, 14, 14, 14, 14, 10,   4, 4, 4, 4, 4, 4, 4, 4 };
static const s8 pst_king_mid[64] = {
    18, 26, 8, -4, 0, 6, 28, 18,   10, 10, -6, -12, -12, -6, 10, 10,   -10, -16, -18, -22, -22, -18, -16, -10,   -20, -26, -30, -36, -36, -30, -26, -20,
    -28, -32, -36, -40, -40, -36, -32, -28,   -30, -34, -38, -40, -40, -38, -34, -30,   -30, -34, -38, -40, -40, -38, -34, -30,   -30, -34, -38, -40, -40, -38, -34, -30 };
static const s8 pst_king_end[64] = {
    -30, -20, -14, -10, -10, -14, -20, -30,   -20, -8, 0, 4, 4, 0, -8, -20,   -14, 0, 12, 16, 16, 12, 0, -14,   -10, 4, 16, 22, 22, 16, 4, -10,
    -10, 4, 16, 22, 22, 16, 4, -10,   -14, 0, 12, 16, 16, 12, 0, -14,   -20, -8, 0, 4, 4, 0, -8, -20,   -30, -20, -14, -10, -10, -14, -20, -30 };
static int eval(const Board *p) {                                    /* from the side to move */
    int score = 0, heavy = 0;
    for (int i = 0; i < 64; i++) { int t = abs_(p->b[i]); if (t == QUEEN) heavy += 2; else if (t == ROOK || t == BISHOP || t == KNIGHT) heavy++; }
    int endgame = heavy <= 6;
    for (int i = 0; i < 64; i++) {
        int v = p->b[i]; if (!v) continue;
        int t = abs_(v), s = sgn(v), k = s > 0 ? i : (7 - i / 8) * 8 + i % 8, e = val[t];
        switch (t) { case PAWN: e += pst_pawn[k]; break; case KNIGHT: e += pst_knight[k]; break; case BISHOP: e += pst_bishop[k]; break;
                     case ROOK: e += pst_rook[k]; break; case QUEEN: e += pst_bishop[k] / 2; break; case KING: e += endgame ? pst_king_end[k] : pst_king_mid[k]; break; }
        score += s * e;
    }
    return score * p->side;
}
static u32 nodes, t_end; static int stop, level;
static u32 rng = 0x1234567;
static u32 rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static int order_score(const Board *p, const Move *m) { if (m->flags & 1) return 1000 + val[abs_(p->b[m->to])] * 10 - val[abs_(p->b[m->from])] / 10; return m->promo ? 900 : 0; }
static void sort_moves(const Board *p, Move *m, int n, const Move *first) {
    int sc[256]; for (int i = 0; i < n; i++) { sc[i] = order_score(p, &m[i]); if (first && m[i].from == first->from && m[i].to == first->to) sc[i] = 1 << 20; }
    for (int i = 1; i < n; i++) { Move t = m[i]; int s = sc[i], j = i - 1; while (j >= 0 && sc[j] < s) { m[j + 1] = m[j]; sc[j + 1] = sc[j]; j--; } m[j + 1] = t; sc[j + 1] = s; }
}
static int quiesce(const Board *p, int a, int b, int depth) {
    if ((++nodes & 1023) == 0 && t_end && (s32)(plat_ms() - t_end) > 0) stop = 1;
    if (stop) return 0;
    int stand = eval(p); if (stand >= b) return stand; if (stand > a) a = stand;
    if (depth > 6) return stand;
    Move m[256]; int n = gen(p, m, 1); sort_moves(p, m, n, 0);
    for (int i = 0; i < n; i++) {
        Board q = *p; make(&q, &m[i]); if (in_check(&q, p->side)) continue;
        int v = -quiesce(&q, -b, -a, depth + 1); if (stop) return 0;
        if (v >= b) return v; if (v > a) a = v;
    }
    return a;
}
static int search(const Board *p, int depth, int a, int b, int ply) {
    if ((++nodes & 1023) == 0 && t_end && (s32)(plat_ms() - t_end) > 0) stop = 1;
    if (stop) return 0;
    if (p->half >= 100) return 0;
    if (ply >= 24) return eval(p);                                  /* far enough (each step takes a little of the stack) */
    int chk = in_check(p, p->side); if (chk) depth++;              /* look further when in check */
    if (depth <= 0) return quiesce(p, a, b, 0);
    Move m[256]; int n = gen(p, m, 0); sort_moves(p, m, n, 0); int any = 0;
    for (int i = 0; i < n; i++) {
        Board q = *p; make(&q, &m[i]); if (in_check(&q, p->side)) continue;
        any = 1;
        int v = -search(&q, depth - 1, -b, -a, ply + 1); if (stop) return 0;
        if (v >= b) return v; if (v > a) a = v;
    }
    if (!any) return chk ? -30000 + ply : 0;                         /* checkmate, or stalemate */
    return a;
}
static int think(const Board *p, Move *best) {                       /* level 0 Easy, 1 Medium, 2 Hard */
    Move m[256]; int n = legal(p, m); if (!n) return 0;
    nodes = 0; stop = 0;
    int maxd = level == 0 ? 1 : level == 1 ? 3 : 30;
    t_end = level == 2 ? plat_ms() + 1500 : 0;
    Move bm = m[0];
    for (int d = 1; d <= maxd; d++) {
        sort_moves(p, m, n, &bm);
        int a = -32000, bi = -1; Move cur = m[0];
        for (int i = 0; i < n; i++) {
            Board q = *p; make(&q, &m[i]);
            int v = -search(&q, d - 1, -32000, -a, 1);
            if (stop) break;
            if (level == 0) v += (int)(rnd() % 90) - 45;            /* Easy: not always the best */
            if (v > a || bi < 0) { a = v; bi = i; cur = m[i]; }
        }
        if (stop) { if (bi >= 0) bm = cur; break; }
        bm = cur;
        if (a > 29000 || a < -29000) break;                          /* a mate is certain */
        if (level == 2 && (s32)(plat_ms() - t_end) > -500) break;    /* not enough time for another round */
    }
    *best = bm; t_end = 0; return 1;
}

/* ---------------- the game and the window ---------------- */
#define CELL 21
#define BX 4
#define BY 4
#define CW (BX * 2 + CELL * 8 + 84)
#define CHH (BY * 2 + CELL * 8 + 2)
static Board hist[300]; static Move hmove[300]; static int nh;      /* positions before each move (Undo, repetition) */
static int sel = -1, over, hot = -1, thinking, last_from = -1, last_to = -1; static char msg[48];
static Move lmoves[256]; static int nl;
static int vs_halcyon(void) { return ui_look.ch_level != 3; }
static int same_pos(const Board *a, const Board *b) { for (int i = 0; i < 64; i++) if (a->b[i] != b->b[i]) return 0; return a->side == b->side && a->castle == b->castle && a->ep == b->ep; }
static void status(void) {
    nl = legal(&B, lmoves); over = 0; msg[0] = 0;
    int chk = in_check(&B, B.side), reps = 0;
    for (int i = 0; i < nh; i++) if (same_pos(&hist[i], &B)) reps++;
    const char *who = B.side > 0 ? "White" : "Black";
    if (!nl) {
        over = 1;
        if (chk) { cat_(msg, "Checkmate! "); cat_(msg, vs_halcyon() ? (B.side > 0 ? "Halcyon wins" : "You win") : (B.side > 0 ? "Black wins" : "White wins"));
                   sound_play(vs_halcyon() && B.side > 0 ? SND_ERROR : SND_TADA); }
        else { cat_(msg, "Stalemate: a draw"); sound_play(SND_DING); }
        return;
    }
    if (B.half >= 100) { over = 1; cat_(msg, "Draw (50 moves without a capture)"); return; }
    if (reps >= 2) { over = 1; cat_(msg, "Draw (the same position 3 times)"); return; }
    if (insufficient(&B)) { over = 1; cat_(msg, "Draw (not enough pieces to mate)"); return; }
    if (vs_halcyon()) cat_(msg, B.side > 0 ? (chk ? "Check! Your move" : "Your move (white)") : "Halcyon is thinking");
    else { cat_(msg, who); cat_(msg, chk ? " is in check" : " to move"); }
}
static void new_game(void) {
    static const s8 back[8] = { ROOK, KNIGHT, BISHOP, QUEEN, KING, BISHOP, KNIGHT, ROOK };
    for (int i = 0; i < 64; i++) B.b[i] = 0;
    for (int f = 0; f < 8; f++) { B.b[f] = back[f]; B.b[8 + f] = PAWN; B.b[48 + f] = -PAWN; B.b[56 + f] = (s8)-back[f]; }
    B.side = 1; B.castle = 15; B.ep = -1; B.half = 0; B.full = 1;
    nh = 0; sel = -1; last_from = last_to = -1; status();
}
static void do_move(const Move *m) {
    if (nh == 300) { for (int i = 1; i < 300; i++) { hist[i - 1] = hist[i]; hmove[i - 1] = hmove[i]; } nh--; }      /* a very long game: forget the first move */
    if (nh < 300) { hist[nh] = B; hmove[nh] = *m; nh++; }
    int cap = (m->flags & 1) != 0;
    make(&B, m); last_from = m->from; last_to = m->to; sel = -1;
    status();
    if (!over) sound_play(in_check(&B, B.side) ? SND_DING : cap ? SND_CLICK : SND_CLICK);
}
static void halcyon_turn(void) {
    if (over || !vs_halcyon() || B.side > 0) return;
    thinking = 1; ui_draw_now();
    level = ui_look.ch_level; Move m;
    if (think(&B, &m)) do_move(&m);
    thinking = 0; ui_dirty();
}
/* the pieces: Halcyon's own 15 x 15 drawings ('#' outline, 'o' body, '.' clear) */
static const char *const art[7][15] = {
    { 0 },
    { "...............", "...............", "...............", "......###......", ".....#ooo#.....", ".....#ooo#.....", "......#o#......", ".....#ooo#.....", "......#o#......",
      ".....#ooo#.....", "....#ooooo#....", "...#ooooooo#...", "...#########...", "...............", "..............." },
    { "...............", "......##.......", ".....#oo##.....", "....#ooooo#....", "...#oo#oooo#...", "..#ooooooooo#..", "..#oo##ooooo#..", "...##.#oooo#...", ".....#ooooo#...",
      "....#ooooo#....", "....#ooooo#....", "...#ooooooo#...", "..#ooooooooo#..", "..###########..", "..............." },
    { "...............", ".......#.......", "......#o#......", ".....#oo#o.....", "....#oo#oo#....", "....#o#ooo#....", "....#ooooo#....", ".....#ooo#.....", "......#o#......",
      ".....#ooo#.....", "....#ooooo#....", "...#ooooooo#...", "..#ooooooooo#..", "..###########..", "..............." },
    { "...............", "...##.###.##...", "...#o#ooo#o#...", "...#ooooooo#...", "....#ooooo#....", "....#ooooo#....", "....#ooooo#....", "....#ooooo#....", "....#ooooo#....",
      "....#ooooo#....", "...#ooooooo#...", "..#ooooooooo#..", "..#ooooooooo#..", "..###########..", "..............." },
    { ".......#.......", "..#..#.o.#..#..", ".#o##o###o##o#.", ".#ooooooooooo#.", "..#ooooooooo#..", "..#ooooooooo#..", "...#ooooooo#...", "....#ooooo#....", "....#ooooo#....",
      "....#ooooo#....", "...#ooooooo#...", "..#ooooooooo#..", "..#ooooooooo#..", "..###########..", "..............." },
    { ".......#.......", "......#o#......", ".......#.......", "...###.#.###...", "..#ooo#o#ooo#..", ".#ooooo#ooooo#.", ".#ooooooooooo#.", "..#ooooooooo#..", "...#ooooooo#...",
      "....#ooooo#....", "...#ooooooo#...", "..#ooooooooo#..", "..#ooooooooo#..", "..###########..", "..............." },
};
static void piece(int x, int y, int v) {
    int t = abs_(v); if (!t) return;
    u16 body = v > 0 ? RGB(248, 242, 226) : RGB(46, 50, 76), line = v > 0 ? RGB(60, 48, 36) : RGB(200, 206, 230);
    u16 shade = v > 0 ? RGB(214, 200, 170) : RGB(30, 32, 52);
    for (int r = 0; r < 15; r++) for (int c = 0; c < 15; c++) {
        char ch = art[t][r][c];
        if (ch == '#') gfx_pixel(x + c, y + r, line);
        else if (ch == 'o') gfx_pixel(x + c, y + r, c > 8 && r > 6 ? shade : body);
    }
}
static void ch_draw(int cx, int cy) {
    gfx_fill(cx, cy, CW, CHH, C_FACE);
    int x0 = cx + BX, y0 = cy + BY;
    gfx_fill(x0 - 2, y0 - 2, CELL * 8 + 4, CELL * 8 + 4, RGB(70, 52, 40));
    int chk_k = in_check(&B, B.side) ? king_sq(&B, B.side) : -1;
    for (int r = 0; r < 8; r++) for (int f = 0; f < 8; f++) {
        int sq = SQ(f, 7 - r), x = x0 + f * CELL, y = y0 + r * CELL;
        u16 c = (f + r) & 1 ? RGB(118, 146, 168) : RGB(226, 220, 196);       /* slate and sand */
        if (sq == last_from || sq == last_to) c = (f + r) & 1 ? RGB(150, 160, 110) : RGB(232, 226, 150);
        if (sq == sel) c = RGB(250, 200, 80);
        if (sq == chk_k) c = RGB(220, 90, 70);
        gfx_fill(x, y, CELL, CELL, c);
        piece(x + 3, y + 3, B.b[sq]);
        if (sel >= 0) for (int i = 0; i < nl; i++) if (lmoves[i].from == sel && lmoves[i].to == sq) {
            if (B.b[sq] || (lmoves[i].flags & 2)) gfx_rect(x + 1, y + 1, CELL - 2, CELL - 2, RGB(40, 90, 180));
            else gfx_disc(x + CELL / 2, y + CELL / 2, 3, RGB(40, 90, 180));
        }
    }
    /* the side: whose turn, captured material, buttons */
    int px = x0 + CELL * 8 + 8;
    int mat = 0; for (int i = 0; i < 64; i++) mat += sgn(B.b[i]) * val[abs_(B.b[i])];
    gfx_text(px, y0 + 2, "White", C_TEXT); gfx_text(px, y0 + 14, "Black", C_TEXT);
    if (!over) gfx_rect(px - 2, y0 + (B.side > 0 ? 0 : 12), 72, 12, RGB(250, 200, 60));
    char t[16] = ""; if (mat) { cat_(t, mat > 0 ? "+" : "-"); char n[8]; itoa_(abs_(mat) / 100 ? abs_(mat) / 100 : 1, n); cat_(t, n); }
    gfx_text(px + 44, y0 + (mat > 0 ? 2 : 14), t, RGB(40, 120, 60));
    static const char *const lv[4] = { "vs Easy", "vs Medium", "vs Hard", "2 players" };
    gfx_button(px, y0 + 32, 72, 16, hot == 0, "New game");
    gfx_button(px, y0 + 52, 72, 16, hot == 1, lv[ui_look.ch_level & 3]);
    gfx_button(px, y0 + 72, 72, 16, hot == 2, "Undo");
    char mv[12] = "Move "; char n[8]; itoa_(B.full, n); cat_(mv, n); gfx_text(px, y0 + 96, mv, C_SHADOW);
    /* the message, wrapped */
    const char *s = msg; int line = 0;
    while (*s && line < 4) {
        int len = strlen_(s), cut = len; if (len > 12) { cut = 12; while (cut > 0 && s[cut] != ' ') cut--; if (!cut) cut = 12; }
        char a[16]; int k = 0; for (; k < cut && k < 15; k++) a[k] = s[k]; a[k] = 0;
        gfx_text(px, y0 + 112 + line * 12, a, thinking ? RGB(40, 90, 180) : C_TEXT);
        s += cut; while (*s == ' ') s++; line++;
    }
}
static void ch_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    int px = BX + CELL * 8 + 8;
    if (in(x, y, px, BY + 32, 72, 16)) { hot = 0; new_game(); return; }
    if (in(x, y, px, BY + 52, 72, 16)) { hot = 1; ui_look.ch_level = (u8)((ui_look.ch_level + 1) & 3); apps_save_look(); new_game(); return; }
    if (in(x, y, px, BY + 72, 72, 16)) {
        hot = 2; if (!nh || thinking) return;
        do { B = hist[--nh]; } while (nh && vs_halcyon() && B.side < 0);   /* back to your turn */
        last_from = last_to = -1; sel = -1; status(); msg[0] = 0; cat_(msg, "Taken back"); return;
    }
    if (over || thinking) return;
    if (vs_halcyon() && B.side < 0) return;
    if (!in(x, y, BX, BY, CELL * 8, CELL * 8)) { sel = -1; return; }
    int f = (x - BX) / CELL, r = 7 - (y - BY) / CELL, sq = SQ(f, r);
    if (sel >= 0) for (int i = 0; i < nl; i++) if (lmoves[i].from == sel && lmoves[i].to == sq) {
        do_move(&lmoves[i]); ui_draw_now();
        if (vs_halcyon() && !over) { plat_sleep_ms(200); halcyon_turn(); }
        return;
    }
    if (sgn(B.b[sq]) == B.side) { sel = sq; sound_play(SND_CLICK); }
    else { if (sel >= 0) sound_play(SND_ERROR); sel = -1; }
}
static void ch_release(void) { hot = -1; }
static void ch_open(int arg) { (void)arg; static int started; if (!started) { started = 1; rng ^= plat_ms(); new_game(); } }
const char *const icon_chess[] = {
"................","......kkkk......",".....kwwwwk.....","....kwwkwwwk....","...kwwwwwwwwk...","..kwwkkwwwwwk...","..kwkk.kwwwwk...","...kk.kwwwwk....",".....kwwwwwk....",
"....kwwwwwk.....","....kwwwwwk.....","...kwwwwwwwk....","..kwwwwwwwwwk...","..kkkkkkkkkkk...","................","................"};
const App app_chess = { "Chess", icon_chess, CW, CHH, ch_open, ch_draw, ch_press, 0, ch_release, 0 };

/* the simulator's check of the rules: move counts from known positions (perft) */
static u32 perft(Board *p, int d) {
    Move m[256]; int n = legal(p, m); if (d == 1) return (u32)n;
    u32 t = 0; for (int i = 0; i < n; i++) { Board q = *p; make(&q, &m[i]); t += perft(&q, d - 1); }
    return t;
}
static void parse_fen(Board *pp, const char *fen) {
    Board p; for (int i = 0; i < 64; i++) p.b[i] = 0;
    int r = 7, f = 0; const char *c = fen;
    for (; *c && *c != ' '; c++) {
        if (*c == '/') { r--; f = 0; continue; }
        if (*c >= '1' && *c <= '8') { f += *c - '0'; continue; }
        int t = 0; switch (*c | 32) { case 'p': t = PAWN; break; case 'n': t = KNIGHT; break; case 'b': t = BISHOP; break; case 'r': t = ROOK; break; case 'q': t = QUEEN; break; case 'k': t = KING; break; }
        p.b[SQ(f, r)] = (s8)(*c >= 'a' ? -t : t); f++;
    }
    if (*c) c++;
    p.side = *c == 'b' ? -1 : 1; c += 2;
    p.castle = 0; for (; *c && *c != ' '; c++) p.castle |= (u8)(*c == 'K' ? 1 : *c == 'Q' ? 2 : *c == 'k' ? 4 : *c == 'q' ? 8 : 0);
    if (*c) c++;
    p.ep = -1; if (*c && *c != '-') { p.ep = (s8)SQ(c[0] - 'a', c[1] - '1'); c += 2; } else if (*c) c++;
    p.half = 0; p.full = 1; *pp = p;
}
u32 chess_perft(const char *fen, int depth) { Board p; parse_fen(&p, fen); return perft(&p, depth); }
u32 chess_bench(const char *fen, int lvl, int *from, int *to) {        /* Halcyon's move at a level: nodes searched */
    Board p; parse_fen(&p, fen); level = lvl; Move m; if (!think(&p, &m)) return 0; *from = m.from; *to = m.to; return nodes;
}
