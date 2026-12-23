/* Reversi: the classic board game (public domain), Halcyon's own look and players.
 * You are dark and move first. Against Halcyon (Easy, Medium, Hard) or two players on one 3DS.
 * Dots show where you may play; Undo takes back your last move (and Halcyon's answer). */
#include "ui.h"
#include "sound.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
void apps_save_look(void);

#define CELL 21
#define BX 4
#define BY 4
#define RW (BX * 2 + CELL * 8 + 84)
#define RH (BY * 2 + CELL * 8 + 2)
typedef struct { s8 b[64]; s8 turn; } Pos;            /* b: 0 empty, 1 dark, 2 light; turn: who moves */
static Pos P, undo[64]; static int nundo, over, hot = -1, last = -1, thinking;
static char msg[40];
static const s8 dirs[8] = { -9, -8, -7, -1, 1, 7, 8, 9 };
static int flips(const Pos *p, int sq, int who, int apply, Pos *out) {   /* stones turned by playing sq (0: not a move) */
    if (p->b[sq]) return 0;
    int n = 0, opp = 3 - who; if (out) *out = *p;
    for (int d = 0; d < 8; d++) {
        int s = sq, k = 0;
        for (;;) {
            int c = s % 8; s += dirs[d];
            if (s < 0 || s >= 64) { k = 0; break; }
            int c2 = s % 8; if ((c == 0 && c2 == 7) || (c == 7 && c2 == 0)) { k = 0; break; }   /* off the side */
            if (p->b[s] == opp) { k++; continue; }
            if (p->b[s] != who) k = 0;
            break;
        }
        if (k && apply && out) { int t = sq; for (int i = 0; i < k; i++) { t += dirs[d]; out->b[t] = (s8)who; } }
        n += k;
    }
    if (n && apply && out) { out->b[sq] = (s8)who; out->turn = (s8)opp; }
    return n;
}
static int moves(const Pos *p, int who, int *list) { int n = 0; for (int i = 0; i < 64; i++) if (flips(p, i, who, 0, 0)) { if (list) list[n] = i; n++; } return n; }
static void count(const Pos *p, int *d, int *l) { *d = *l = 0; for (int i = 0; i < 64; i++) { if (p->b[i] == 1) (*d)++; else if (p->b[i] == 2) (*l)++; } }
/* ---- Halcyon's play: corners are worth most, the squares next to them least ---- */
static const s8 W[64] = {
    100, -20, 10,  5,  5, 10, -20, 100,  -20, -40, -2, -2, -2, -2, -40, -20,
     10,  -2,  1,  1,  1,  1,  -2,  10,    5,  -2,  1,  0,  0,  1,  -2,   5,
      5,  -2,  1,  0,  0,  1,  -2,   5,   10,  -2,  1,  1,  1,  1,  -2,  10,
    -20, -40, -2, -2, -2, -2, -40, -20,  100, -20, 10,  5,  5, 10, -20, 100 };
static int eval(const Pos *p, int who) {
    int s = 0, opp = 3 - who, e = 0;
    for (int i = 0; i < 64; i++) { if (p->b[i] == who) s += W[i]; else if (p->b[i] == opp) s -= W[i]; else e++; }
    int m = moves(p, who, 0) - moves(p, opp, 0);
    if (e < 12) { int d, l; count(p, &d, &l); s += (who == 1 ? d - l : l - d) * 6; }   /* near the end, stones count */
    return s + m * 4;
}
static u32 rng = 12345;
static int rnd(int n) { rng = rng * 1103515245u + 12345u; return (int)((rng >> 16) % (u32)n); }
static int search(const Pos *p, int who, int depth, int a, int b) {
    int list[64], n = moves(p, who, list);
    if (!depth) return eval(p, who);
    if (!n) { if (!moves(p, 3 - who, 0)) { int d, l; count(p, &d, &l); int v = who == 1 ? d - l : l - d; return v * 1000; }
              return -search(p, 3 - who, depth - 1, -b, -a); }
    for (int i = 0; i < n; i++) { Pos q; flips(p, list[i], who, 1, &q); int v = -search(&q, 3 - who, depth - 1, -b, -a); if (v > a) a = v; if (a >= b) break; }
    return a;
}
static int ai_move(const Pos *p, int who) {
    int list[64], n = moves(p, who, list); if (!n) return -1;
    int lvl = ui_look.rv_level;
    if (lvl == 0) {                                     /* Easy: mostly whatever turns the most, sometimes anything */
        if (rnd(3) == 0) return list[rnd(n)];
        int best = list[0], bf = 0; for (int i = 0; i < n; i++) { int f = flips(p, list[i], who, 0, 0) + rnd(3); if (f > bf) { bf = f; best = list[i]; } } return best;
    }
    int best = list[0];
    for (int depth = lvl == 1 ? 2 : 4; depth <= (lvl == 1 ? 2 : 5); depth++) {   /* Hard: 4 moves ahead, then 5 if that was quick */
        u32 t0 = plat_ms(); int bv = -1 << 30, b2 = list[0];
        for (int i = 0; i < n; i++) { Pos q; flips(p, list[i], who, 1, &q); int v = -search(&q, 3 - who, depth - 1, -(1 << 30), 1 << 30) + rnd(2); if (v > bv) { bv = v; b2 = list[i]; } }
        best = b2;
        if (plat_ms() - t0 > 400) break;
    }
    return best;
}
/* ---- the game ---- */
static void new_game(void) {
    for (int i = 0; i < 64; i++) P.b[i] = 0;
    P.b[27] = P.b[36] = 2; P.b[28] = P.b[35] = 1; P.turn = 1; nundo = 0; over = 0; last = -1; msg[0] = 0;
    cat_(msg, ui_look.rv_level == 3 ? "Dark to play" : "Your move (dark)");
}
static int vs_halcyon(void) { return ui_look.rv_level != 3; }
static void after_move(void) {                          /* whose turn now: passes, and the end */
    const char *pass = 0;
    for (int k = 0; k < 2; k++) {
        if (moves(&P, P.turn, 0)) break;
        if (!moves(&P, 3 - P.turn, 0)) {
            over = 1; int d, l; count(&P, &d, &l); msg[0] = 0; char t[8];
            if (vs_halcyon()) cat_(msg, d > l ? "You win! " : d < l ? "Halcyon wins " : "A draw ");
            else cat_(msg, d > l ? "Dark wins " : d < l ? "Light wins " : "A draw ");
            itoa_(d, t); cat_(msg, t); cat_(msg, "-"); itoa_(l, t); cat_(msg, t);
            sound_play(vs_halcyon() && d < l ? SND_ERROR : SND_TADA); return;
        }
        pass = P.turn == 1 ? (vs_halcyon() ? "No move for you: pass" : "Dark passes") : (vs_halcyon() ? "Halcyon passes" : "Light passes");
        P.turn = (s8)(3 - P.turn);
    }
    msg[0] = 0;
    if (pass) cat_(msg, pass);
    else cat_(msg, P.turn == 1 ? (vs_halcyon() ? "Your move (dark)" : "Dark to play") : (vs_halcyon() ? "Halcyon is thinking" : "Light to play"));
}
static void play(int sq) {
    Pos q; if (!flips(&P, sq, P.turn, 1, &q)) return;
    if (nundo < 64) undo[nundo++] = P;
    P = q; last = sq; sound_play(SND_CLICK); after_move();
}
static void halcyon_turn(void) {
    while (!over && vs_halcyon() && P.turn == 2) {
        thinking = 1; ui_draw_now();
        int m = ai_move(&P, 2); thinking = 0;
        if (m < 0) break;
        Pos q; flips(&P, m, 2, 1, &q); P = q; last = m; sound_play(SND_CLICK); after_move();
        if (P.turn == 2 && !over) { ui_draw_now(); plat_sleep_ms(500); }   /* you passed: Halcyon again */
    }
    ui_dirty();
}
/* ---- drawing ---- */
static void stone(int x, int y, int who) {
    int r = CELL / 2 - 2;
    if (who == 1) { gfx_disc(x, y + 1, r, RGB(10, 12, 20)); gfx_disc(x, y, r, RGB(36, 40, 60)); gfx_disc(x - r / 3, y - r / 3, r / 3, RGB(90, 100, 140)); }
    else { gfx_disc(x, y + 1, r, RGB(120, 120, 130)); gfx_disc(x, y, r, RGB(240, 238, 228)); gfx_disc(x - r / 3, y - r / 3, r / 3, C_WHITE); }
}
static void rv_draw(int cx, int cy) {
    gfx_fill(cx, cy, RW, RH, C_FACE);
    int x0 = cx + BX, y0 = cy + BY;
    gfx_fill(x0 - 2, y0 - 2, CELL * 8 + 5, CELL * 8 + 5, RGB(60, 40, 20));             /* the frame */
    gfx_fill(x0, y0, CELL * 8 + 1, CELL * 8 + 1, RGB(20, 110, 100));
    for (int i = 0; i <= 8; i++) { gfx_hline(x0, y0 + i * CELL, CELL * 8 + 1, RGB(10, 70, 64)); gfx_vline(x0 + i * CELL, y0, CELL * 8 + 1, RGB(10, 70, 64)); }
    static const int dots[4] = { 2, 6, 2, 6 };
    for (int i = 0; i < 4; i++) gfx_disc(x0 + (i < 2 ? 2 : 6) * CELL, y0 + dots[i] * CELL, 1, RGB(10, 70, 64));
    int you = !over && (!vs_halcyon() || P.turn == 1);
    for (int i = 0; i < 64; i++) {
        int sx = x0 + (i % 8) * CELL + CELL / 2 + 1, sy = y0 + (i / 8) * CELL + CELL / 2 + 1;
        if (P.b[i]) stone(sx, sy, P.b[i]);
        else if (you && flips(&P, i, P.turn, 0, 0)) gfx_disc(sx, sy, 2, P.turn == 1 ? RGB(10, 50, 46) : RGB(170, 220, 210));
        if (i == last) gfx_rect(x0 + (i % 8) * CELL + 1, y0 + (i / 8) * CELL + 1, CELL - 1, CELL - 1, RGB(250, 200, 60));
    }
    /* the side: score, whose turn, buttons */
    int px = x0 + CELL * 8 + 8, d, l; count(&P, &d, &l); char t[16];
    stone(px + 10, y0 + 12, 1); itoa_(d, t); gfx_text2x(px + 24, y0 + 4, t, C_TEXT);
    stone(px + 10, y0 + 38, 2); itoa_(l, t); gfx_text2x(px + 24, y0 + 30, t, C_TEXT);
    if (!over) gfx_rect(px - 1, y0 + (P.turn == 1 ? 1 : 27) , 72, 23, RGB(250, 200, 60));
    static const char *const lv[4] = { "vs Easy", "vs Medium", "vs Hard", "2 players" };
    gfx_button(px, y0 + 58, 72, 16, hot == 0, "New game");
    gfx_button(px, y0 + 78, 72, 16, hot == 1, lv[ui_look.rv_level & 3]);
    gfx_button(px, y0 + 98, 72, 16, hot == 2, "Undo");
    /* the message, wrapped in two lines */
    int n = strlen_(msg), cut = n; if (n > 12) { cut = 12; while (cut > 0 && msg[cut] != ' ') cut--; if (!cut) cut = 12; }
    char a[16]; int k = 0; for (; k < cut && k < 15; k++) a[k] = msg[k]; a[k] = 0;
    gfx_text(px, y0 + 124, a, thinking ? RGB(40, 90, 180) : C_TEXT);
    const char *b = msg + cut; while (*b == ' ') b++; gfx_text(px, y0 + 136, b, thinking ? RGB(40, 90, 180) : C_TEXT);
}
static void rv_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    int px = BX + CELL * 8 + 8;
    if (in(x, y, px, BY + 58, 72, 16)) { hot = 0; new_game(); return; }
    if (in(x, y, px, BY + 78, 72, 16)) { hot = 1; ui_look.rv_level = (u8)((ui_look.rv_level + 1) & 3); apps_save_look(); new_game(); return; }
    if (in(x, y, px, BY + 98, 72, 16)) {
        hot = 2; if (!nundo) return;
        do { P = undo[--nundo]; } while (nundo && vs_halcyon() && P.turn != 1);   /* back to your turn */
        over = 0; last = -1; msg[0] = 0; cat_(msg, "Taken back"); return;
    }
    if (over || thinking) return;
    if (vs_halcyon() && P.turn != 1) return;
    if (!in(x, y, BX, BY, CELL * 8, CELL * 8)) return;
    int sq = (y - BY) / CELL * 8 + (x - BX) / CELL;
    if (!flips(&P, sq, P.turn, 0, 0)) { sound_play(SND_ERROR); return; }
    play(sq); ui_draw_now();
    if (vs_halcyon() && P.turn == 2 && !over) { plat_sleep_ms(250); halcyon_turn(); }
}
static void rv_release(void) { hot = -1; }
static void rv_open(int arg) { (void)arg; static int started; if (!started) { started = 1; rng ^= plat_ms(); new_game(); } }
const char *const icon_reversi[] = {
"................",".kkkkkkkkkkkkkk.",".kttttttkttttttk",".kttkkttktwwtttk",".ktkkkktkwwwwttk",".ktkkkktkwwwwttk",".kttkkttktwwtttk",".kkkkkkkkkkkkkkk",".ktwwtttkttkkttk",".kwwwwttktkkkktk",".kwwwwttktkkkktk",".ktwwtttkttkkttk",".kttttttkttttttk",".kkkkkkkkkkkkkkk","................","................"};
const App app_reversi = { "Reversi", icon_reversi, RW, RH, rv_open, rv_draw, rv_press, 0, rv_release, 0 };
