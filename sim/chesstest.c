/* Checks Chess's move generator with perft: the number of positions after N moves from
 * well-known test positions (the figures every chess program is checked against). */
#include <stdio.h>
#include "../src/common/chess.c"
UiLook ui_look;
u32 plat_ms(void) { return 0; } void plat_sleep_ms(u32 m) { (void)m; } void sound_play(int s) { (void)s; } void apps_save_look(void) {}
void ui_draw_now(void) {} void ui_dirty(void) {}
int main(void) {
    static const struct { const char *fen; int d; u32 want; } t[] = {
        { "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 4, 197281 },
        { "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 3, 97862 },          /* "Kiwipete": castling, en passant, pins */
        { "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 5, 674624 },                                   /* en passant and discovered checks */
        { "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 4, 422333 },            /* promotions */
        { "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 3, 62379 },
    };
    int bad = 0;
    for (int i = 0; i < 5; i++) { u32 n = chess_perft(t[i].fen, t[i].d); int ok = n == t[i].want; bad += !ok; printf("perft %d at depth %d: %u (want %u) %s\n", i + 1, t[i].d, n, t[i].want, ok ? "PASS" : "FAIL"); }
    return bad ? 1 : 0;
}
