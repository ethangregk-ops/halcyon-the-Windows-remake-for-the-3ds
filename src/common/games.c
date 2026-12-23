/* Games: Solitaire (Klondike patience) and Pinball. Both original designs for Halcyon. */
#include "platform.h"
#include "ui.h"
#include "sound.h"
#include "fat.h"

static int in_(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static u32 rnd_state = 0x1234567;
static u32 rnd(void) { if (rnd_state == 0x1234567) { u8 b[4]; plat_random(b, 4); rnd_state ^= b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24 | 1; }
                       rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 17; rnd_state ^= rnd_state << 5; return rnd_state; }

/* ============================== Solitaire ============================== */
/* piles: 0 stock, 1 waste, 2-5 foundations, 6-12 the seven columns.
 * a card: rank 0-12 (A..K) | suit << 4 (0 hearts, 1 diamonds, 2 clubs, 3 spades) | 0x80 face up */
#define CW 30
#define CH 42
#define SW 250
#define SH 200
typedef struct { u8 c[13][24]; u8 n[13]; int score, moves; } Deal;
static Deal D, undo_st[24]; static int nundo;
static int sel_pile = -1, sel_from, s_hot = -1, won, won_t, s_started;
static u32 s_t0;
#define RANK(c) ((c) & 15)
#define SUIT(c) (((c) >> 4) & 3)
#define UP(c) ((c) & 0x80)
#define RED(c) (SUIT(c) < 2)
static void push_undo(void) { if (nundo == 24) { for (int i = 1; i < 24; i++) undo_st[i - 1] = undo_st[i]; nundo--; } undo_st[nundo++] = D; }
static void deal(void) {
    u8 deck[52]; for (int i = 0; i < 52; i++) deck[i] = (u8)((i % 13) | (i / 13) << 4);
    for (int i = 51; i > 0; i--) { int j = (int)(rnd() % (u32)(i + 1)); u8 t = deck[i]; deck[i] = deck[j]; deck[j] = t; }
    memset(&D, 0, sizeof D); int k = 0;
    for (int col = 0; col < 7; col++) for (int r = 0; r <= col; r++) { u8 c = deck[k++]; if (r == col) c |= 0x80; D.c[6 + col][D.n[6 + col]++] = c; }
    while (k < 52) D.c[0][D.n[0]++] = deck[k++];
    nundo = 0; sel_pile = -1; won = 0; s_started = 0; s_t0 = plat_ms();
}
static int col_x(int i) { return 4 + i * 35; }
static int col_step_up(int p) {                       /* spacing of face-up cards, squeezed to fit */
    int down = 0, up = 0; for (int i = 0; i < D.n[p]; i++) { if (UP(D.c[p][i])) up++; else down++; }
    int room = SH - 52 - 14 - CH - down * 4; int st = up > 1 ? room / (up - 1) : 12; return st > 12 ? 12 : st < 3 ? 3 : st;
}
static int card_y(int p, int i) {                       /* tableau: y of card i */
    int y = 52, st = col_step_up(p); for (int k = 0; k < i; k++) y += UP(D.c[p][k]) ? st : 4; return y;
}
static void suit_icon(int x, int y, int s, u16 c) {    /* 7x7 */
    static const char *const art[4][7] = {
        { ".kk.kk.", "kkkkkkk", "kkkkkkk", ".kkkkk.", "..kkk..", "...k...", "......." },
        { "...k...", "..kkk..", ".kkkkk.", "kkkkkkk", ".kkkkk.", "..kkk..", "...k..." },
        { "..kkk..", "..kkk..", "kk.k.kk", "kkkkkkk", "kk.k.kk", "...k...", "..kkk.." },
        { "...k...", "..kkk..", ".kkkkk.", "kkkkkkk", "kkkkkkk", "...k...", "..kkk.." } };
    for (int j = 0; j < 7; j++) for (int i = 0; i < 7; i++) if (art[s][j][i] == 'k') gfx_pixel(x + i, y + j, c);
}
static void card_back(int x, int y) {
    gfx_fill(x, y, CW, CH, C_WHITE); gfx_rect(x, y, CW, CH, C_TEXT);
    gfx_fill(x + 2, y + 2, CW - 4, CH - 4, RGB(30, 70, 150));
    for (int j = 0; j < CH - 6; j += 4) for (int i = (j / 4) & 1 ? 2 : 0; i < CW - 6; i += 4) gfx_fill(x + 3 + i, y + 3 + j, 2, 2, RGB(90, 150, 220));
    gfx_disc(x + CW / 2, y + CH / 2, 5, RGB(250, 200, 90));                    /* Halcyon's sun */
}
static void card_face(int x, int y, u8 c, int hl) {
    static const char *const rk[13] = { "A", "2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K" };
    gfx_fill(x, y, CW, CH, hl ? RGB(255, 240, 160) : C_WHITE); gfx_rect(x, y, CW, CH, C_TEXT);
    u16 col = RED(c) ? RGB(200, 30, 30) : RGB(20, 20, 20);
    gfx_text(x + 2, y + 2, rk[RANK(c)], col); suit_icon(x + 2, y + 12, SUIT(c), col);
    if (RANK(c) >= 10) {                                           /* J Q K: a crown */
        int cx = x + CW / 2 + 2, cy = y + 24;
        gfx_fill(cx - 6, cy, 13, 5, RGB(230, 180, 40)); for (int i = 0; i < 3; i++) gfx_fill(cx - 6 + i * 6, cy - 4, 2, 4, RGB(230, 180, 40));
        gfx_text(cx - 2, cy + 7, rk[RANK(c)], col);
    } else { suit_icon(x + CW / 2 - 1, y + CH / 2 - 1, SUIT(c), col); suit_icon(x + CW / 2 - 1, y + CH / 2 + 8, SUIT(c), col); }
}
static void empty_slot(int x, int y, const char *t) { gfx_rect(x, y, CW, CH, RGB(30, 110, 50)); gfx_rect(x + 1, y + 1, CW - 2, CH - 2, RGB(30, 110, 50)); if (t) gfx_textc(x, y + CH / 2 - 4, CW, t, RGB(40, 140, 60)); }
static int pile_at(int x, int y, int *idx) {          /* which pile (and card) is under x,y */
    if (y >= 4 && y < 4 + CH) {
        if (in_(x, y, col_x(0), 4, CW, CH)) return 0;
        if (in_(x, y, col_x(1), 4, CW + (ui_look.sol_draw3 ? 18 : 0), CH)) { *idx = D.n[1] - 1; return 1; }
        for (int f = 0; f < 4; f++) if (in_(x, y, col_x(3 + f), 4, CW, CH)) { *idx = D.n[2 + f] - 1; return 2 + f; }
    }
    for (int c = 0; c < 7; c++) if (x >= col_x(c) && x < col_x(c) + CW && y >= 52) {
        int p = 6 + c; *idx = -1;
        for (int i = D.n[p] - 1; i >= 0; i--) { int cy = card_y(p, i); if (y >= cy && y < cy + (i == D.n[p] - 1 ? CH : (UP(D.c[p][i]) ? col_step_up(p) : 4))) { *idx = i; break; } }
        return p;
    }
    return -1;
}
static int can_put(int to, const u8 *cards, int n) {
    u8 c = cards[0];
    if (to >= 2 && to <= 5) {                          /* a foundation: one card, same suit, next rank */
        if (n != 1) return 0;
        if (!D.n[to]) return RANK(c) == 0;
        u8 t = D.c[to][D.n[to] - 1]; return SUIT(t) == SUIT(c) && RANK(c) == RANK(t) + 1;
    }
    if (to >= 6) {
        if (!D.n[to]) return RANK(c) == 12;            /* an empty column: a King */
        u8 t = D.c[to][D.n[to] - 1]; return UP(t) && RED(t) != RED(c) && RANK(c) + 1 == RANK(t);
    }
    return 0;
}
static void flip_tops(void) { for (int p = 6; p < 13; p++) if (D.n[p] && !UP(D.c[p][D.n[p] - 1])) { D.c[p][D.n[p] - 1] |= 0x80; D.score += 5; } }
static int do_move(int from, int idx, int to) {
    int n = D.n[from] - idx; if (n < 1 || idx < 0) return 0;
    if (!can_put(to, &D.c[from][idx], n)) return 0;
    push_undo();
    for (int i = 0; i < n; i++) D.c[to][D.n[to]++] = D.c[from][idx + i];
    D.n[from] = (u8)idx;
    if (to >= 2 && to <= 5) D.score += 10; else if (from == 1) D.score += 5; else if (from >= 2 && from <= 5) D.score -= 15;
    if (D.score < 0) D.score = 0;
    D.moves++; flip_tops(); s_started = 1;
    int all = 1; for (int f = 2; f < 6; f++) if (D.n[f] != 13) all = 0;
    if (all && !won) { won = 1; won_t = (int)plat_ms(); sound_play(SND_TADA); }
    return 1;
}
static int to_foundation(int from) {                   /* a card to its foundation, if it fits */
    if (!D.n[from]) return 0;
    for (int f = 2; f < 6; f++) if (do_move(from, D.n[from] - 1, f)) return 1;
    return 0;
}
static void sol_draw(int cx, int cy) {
    gfx_fill(cx, cy, SW, SH, RGB(0, 120, 60));
    /* stock, waste, foundations */
    if (D.n[0]) card_back(cx + col_x(0), cy + 4); else empty_slot(cx + col_x(0), cy + 4, "O");
    if (D.n[1]) {                                      /* the waste: in Draw 3, the top three fanned */
        int show = ui_look.sol_draw3 ? (D.n[1] < 3 ? D.n[1] : 3) : 1;
        for (int i = show - 1; i >= 0; i--) card_face(cx + col_x(1) + (show - 1 - i) * 9, cy + 4, D.c[1][D.n[1] - 1 - i], i == 0 && sel_pile == 1);
    } else empty_slot(cx + col_x(1), cy + 4, 0);
    for (int f = 0; f < 4; f++) { int p = 2 + f; if (D.n[p]) card_face(cx + col_x(3 + f), cy + 4, D.c[p][D.n[p] - 1], sel_pile == p); else empty_slot(cx + col_x(3 + f), cy + 4, "A"); }
    /* the seven columns */
    for (int c = 0; c < 7; c++) {
        int p = 6 + c; if (!D.n[p]) { empty_slot(cx + col_x(c), cy + 52, "K"); continue; }
        for (int i = 0; i < D.n[p]; i++) {
            int y = cy + card_y(p, i);
            if (UP(D.c[p][i])) card_face(cx + col_x(c), y, D.c[p][i], sel_pile == p && i >= sel_from); else card_back(cx + col_x(c), y);
        }
    }
    /* the bar */
    int by = cy + SH - 14; gfx_fill(cx, by, SW, 14, C_FACE);
    gfx_button(cx + 2, by + 1, 36, 12, s_hot == 0, "Deal"); gfx_button(cx + 40, by + 1, 36, 12, s_hot == 1 || !nundo, "Undo");
    gfx_button(cx + SW - 50, by + 1, 48, 12, s_hot == 2, ui_look.sol_draw3 ? "Draw 3" : "Draw 1");
    char t[48] = "Score "; char n[12]; itoa_(D.score, n); cat_(t, n);
    u32 secs = s_started ? (won ? (u32)(won_t - (int)s_t0) : plat_ms() - s_t0) / 1000 : 0;
    cat_(t, " Time "); itoa_((int)secs, n); cat_(t, n); gfx_text(cx + 80, by + 3, t, C_TEXT);
    if (won) {                                         /* a little celebration */
        u32 t2 = plat_ms() - (u32)won_t;
        for (int i = 0; i < 8; i++) { int x = (int)((t2 / 6 + (u32)i * 31) % (SW - CW)), y = 60 + (int)(((t2 / 9 + (u32)i * 17) % 80)); card_face(cx + x, cy + y, (u8)((12 - i % 13) | (i % 4) << 4 | 0x80), 0); }
        gfx_fill(cx + 50, cy + 70, 150, 24, C_FACE); gfx_bevel(cx + 50, cy + 70, 150, 24, 0);
        gfx_textc(cx + 50, cy + 78, 150, "You won! Tap Deal to play again", C_TEXT);
    }
}
static void sol_press(int x, int y, int btn, int dbl) {
    (void)btn;
    if (y >= SH - 14) {
        if (x < 38) { s_hot = 0; deal(); } else if (x < 76 && nundo) { s_hot = 1; D = undo_st[--nundo]; sel_pile = -1; won = 0; }
        else if (x >= SW - 50) { s_hot = 2; ui_look.sol_draw3 = !ui_look.sol_draw3; void apps_save_look(void); apps_save_look(); deal(); }   /* a new deal with the new rule */
        return;
    }
    if (won) return;
    int idx = -1, p = pile_at(x, y, &idx);
    if (p == 0) {                                      /* the stock: turn a card, or turn the pile over */
        if (!D.n[0] && !D.n[1]) return;                /* no cards left there */
        push_undo(); sel_pile = -1; s_started = 1;
        if (D.n[0]) { int k = ui_look.sol_draw3 ? 3 : 1; while (k-- && D.n[0]) D.c[1][D.n[1]++] = D.c[0][--D.n[0]] | 0x80; }
        else { while (D.n[1]) D.c[0][D.n[0]++] = D.c[1][--D.n[1]] & 0x7F; D.score = D.score > 100 ? D.score - 100 : 0; }
        sound_play(SND_CLICK); return;
    }
    if (p < 0) { sel_pile = -1; return; }
    if (sel_pile >= 0) {                               /* a card is picked up: put it here */
        int ok = sel_pile != p && do_move(sel_pile, sel_from, p);
        sel_pile = -1; if (ok) { sound_play(SND_CLICK); return; }
    }
    if (dbl && (p == 1 || p >= 6) && to_foundation(p)) { sound_play(SND_CLICK); sel_pile = -1; return; }   /* double tap: to its foundation */
    if (idx >= 0 && idx < D.n[p] && UP(D.c[p][idx])) { sel_pile = p; sel_from = (p == 1 || p <= 5) ? D.n[p] - 1 : idx; }
}
static void sol_release(void) { s_hot = -1; }
static void sol_open(int arg) { (void)arg; static int init; if (!init) { init = 1; deal(); } }
static void sol_tick(void) { if (s_started && !won) ui_dirty(); }
const App app_solitaire = { "Solitaire", icon_cards, SW, SH, sol_open, sol_draw, sol_press, 0, sol_release, sol_tick, 0, 0, 0 };

/* =============================== Pinball =============================== */
/* "Halcyon Nebula": a space table over both screens - x 0-320, y 0-480 (the top screen above, the
 * bottom one below). Bumpers, rollover lanes, a ramp and an orbit above; a ring of twelve star
 * lights, drop targets, slingshots and the flippers below. L / R (or LEFT / A) flip, hold DOWN (or B)
 * and let go to launch, START leaves. */
typedef struct { float x0, y0, x1, y1; } Seg;
static const Seg walls[] = {
    { 8, 330, 8, 76 }, { 8, 76, 26, 36 }, { 26, 36, 70, 14 }, { 70, 14, 250, 14 }, { 250, 14, 292, 34 }, { 292, 34, 314, 66 },
    { 314, 66, 314, 476 },                                 /* the right edge, outside the plunger lane */
    { 294, 150, 294, 476 },                                /* the plunger lane's wall */
    { 8, 330, 98, 416 }, { 294, 330, 202, 416 },           /* the guides down to the flippers' pivots */
    { 100, 46, 100, 62 }, { 140, 46, 140, 62 }, { 180, 46, 180, 62 }, { 220, 46, 220, 62 },   /* the lane barriers: low, so the ball can come down between them */
    { 54, 204, 54, 236 }, { 94, 204, 94, 236 },            /* the ramp's mouth */
    { 52, 290, 52, 330 }, { 52, 330, 78, 348 },            /* slingshots (their faces kick: see below) */
    { 250, 290, 250, 330 }, { 250, 330, 224, 348 },
    { 260, 120, 280, 150 },                                /* the orbit's inner guide (top right) */
};
#define NWALL (int)(sizeof walls / sizeof walls[0])
static const Seg slings[2] = { { 52, 290, 78, 348 }, { 250, 290, 224, 348 } };
typedef struct { float x, y, r; int lit; } Bump;
static Bump bumps[3] = { { 126, 112, 14, 0 }, { 214, 112, 14, 0 }, { 170, 158, 14, 0 } };
static int lanes[3], targets[3], ring, ring_flash, ramp_lit = 1, orbit_seen, msg_t; static const char *pmsg = "";
static float bx, by, bvx, bvy; static int ball_live, balls, in_lane, plunger, p_score, p_best, mult = 1, game_over = 1, sling_flash[2];
static float fl_a[2], fl_w[2];                            /* flipper angles (radians, from the pivot), angular speeds */
static const float fpx[2] = { 98, 202 }, fpy = 416, flen = 46;
/* the ramp: a raised track from its mouth, over the top left, down to the left inlane */
static const float ramp_px[8] = { 74, 74, 62, 40, 20, 18, 20, 34 }, ramp_py[8] = { 206, 140, 80, 50, 80, 180, 280, 334 };
static int on_ramp; static float ramp_t;
/* skill shot, missions, ranks, extra balls, ball save */
static int save_avail = 1, skill_lane = -1, skill_live, save_t, missions_done, rank, mission = -1, mis_count, mis_goal, mis_next;
static const char *const rank_name[8] = { "Stargazer", "Drifter", "Pilot", "Navigator", "Voyager", "Pathfinder", "Starwarden", "Nebula Master" };
static const char *const mis_name[5] = { "BUMPER STORM", "RAMP RUN", "ORBIT PATROL", "LANE SWEEP", "STAR HUNT" };
static const int mis_goals[5] = { 12, 3, 2, 2, 4 };
static char strip[64];
#define BR 5.0f
#define FL_REST 0.52f
#define FL_UP (-0.45f)
static float fsqrt(float v) { if (v <= 0) return 0; float r = v > 1 ? v : 1; for (int i = 0; i < 12; i++) r = 0.5f * (r + v / r); return r; }
static float fsin(float a) { float a2 = a * a; return a * (1 - a2 / 6 * (1 - a2 / 20 * (1 - a2 / 42))); }
static float fcos(float a) { float a2 = a * a; return 1 - a2 / 2 * (1 - a2 / 12 * (1 - a2 / 30)); }
static void flip_tip(int s, float *tx, float *ty) { float a = fl_a[s]; float d = s ? -1 : 1; *tx = fpx[s] + d * flen * fcos(a); *ty = fpy + flen * fsin(a); }
static void new_ball(void) { bx = 304; by = 460; bvx = bvy = 0; in_lane = 1; ball_live = 1; plunger = 0; on_ramp = 0; skill_live = 1; save_t = 0; }
static void psnd(int id) { if (!ui_look.pin_mute) sound_play(id); }
static void say(const char *m) { pmsg = m; msg_t = 90; }
static void new_game(void) { save_avail = 1; p_score = 0; balls = 3; mult = 1; game_over = 0; ring = 0; ramp_lit = 1; missions_done = 0; rank = 0; mission = -1; mis_next = 0; for (int i = 0; i < 3; i++) { lanes[i] = 0; targets[i] = 0; } new_ball(); fl_a[0] = fl_a[1] = FL_REST; say("LAUNCH: HOLD DOWN"); }
static int seg_hit(float x0, float y0, float x1, float y1, float r, float *nx, float *ny, float *pen, float *t_out) {
    float dx = x1 - x0, dy = y1 - y0, L2 = dx * dx + dy * dy;
    float t = L2 > 0 ? ((bx - x0) * dx + (by - y0) * dy) / L2 : 0; if (t < 0) t = 0; if (t > 1) t = 1;
    float px = x0 + t * dx - bx, py = y0 + t * dy - by, d2 = px * px + py * py;
    if (d2 >= r * r) return 0;
    float d = fsqrt(d2); if (d < 0.001f) { *nx = 0; *ny = -1; } else { *nx = -px / d; *ny = -py / d; }
    *pen = r - d; if (t_out) *t_out = t; return 1;
}
static void bounce(float nx, float ny, float pen, float rest, float svx, float svy) {
    bx += nx * pen; by += ny * pen;
    float rvx = bvx - svx, rvy = bvy - svy, vn = rvx * nx + rvy * ny;
    if (vn < 0) { rvx -= (1 + rest) * vn * nx; rvy -= (1 + rest) * vn * ny; bvx = rvx + svx; bvy = rvy + svy; }
}
static void hi_game_over(void);
static void add(int pts) { p_score += pts * mult; }
static void ring_step(void);
static void mission_progress(int which, int n) {           /* a mission's counter goes up */
    if (mission != which) return;
    mis_count += n; if (mis_count < mis_goal) return;
    int prize = 10000 * (rank + 1); add(prize); missions_done++; if (rank < 7) rank++;
    psnd(SND_TADA); mission = -1;
    if (missions_done % 2 == 0) { balls++; say("MISSION DONE - EXTRA BALL!"); } else say("MISSION COMPLETE!");
}
static void lane_hit(int k) {
    if (skill_live && k == skill_lane) { add(7500); say("SKILL SHOT 7,500"); psnd(SND_DING); }
    skill_live = 0;
    if (lanes[k]) return;
    lanes[k] = 1; add(250);
    if (lanes[0] && lanes[1] && lanes[2]) { lanes[0] = lanes[1] = lanes[2] = 0; ring_step(); add(2000); say("LANES 2,000"); psnd(SND_DING); mission_progress(3, 1); }
}
static void ring_step(void) {                             /* each feature lights the next star; all twelve: the bonus */
    if (ring < 12) ring++;
    mission_progress(4, 1);
    if (ring == 12) { add(25000); ring = 0; ring_flash = 120; if (mult < 8) mult++; say("NEBULA BONUS 25,000"); psnd(SND_TADA); }
}
static void ramp_pos(float t, float *x, float *y) {
    int i = (int)t; if (i > 6) i = 6; float f = t - (float)i;
    *x = ramp_px[i] + (ramp_px[i + 1] - ramp_px[i]) * f; *y = ramp_py[i] + (ramp_py[i + 1] - ramp_py[i]) * f;
}
static void pin_step(u32 held) {
    if (game_over) return;
    if (msg_t) msg_t--; if (ring_flash) ring_flash--; if (save_t && !in_lane) save_t--;
    for (int s = 0; s < 2; s++) {                         /* flippers */
        int up = s == 0 ? (held & (BTN_L | BTN_LEFT)) != 0 : (held & (BTN_R | BTN_A)) != 0;
        float want = up ? FL_UP : FL_REST, prev = fl_a[s], sp = up ? 0.28f : 0.14f;
        if (fl_a[s] > want) { fl_a[s] -= sp; if (fl_a[s] < want) fl_a[s] = want; } else if (fl_a[s] < want) { fl_a[s] += sp; if (fl_a[s] > want) fl_a[s] = want; }
        fl_w[s] = (fl_a[s] - prev) / 8;
    }
    if (in_lane && bvy == 0) {                            /* the plunger */
        if (held & (BTN_DOWN | BTN_B)) { if (plunger < 60) plunger++; }
        else if (plunger) { bvy = -(1.36f + plunger * 0.0062f); plunger = 0; psnd(SND_CLICK); save_t = save_avail ? 8 * 60 : 0; }
        if (!plunger || !(held & (BTN_DOWN | BTN_B))) { static int c; if (++c % 30 == 0) skill_lane = (skill_lane + 1) % 3; }   /* the skill lane moves while you wait */
    }
    if (on_ramp) {                                        /* riding the ramp */
        ramp_t += 0.09f; ramp_pos(ramp_t, &bx, &by);
        if (ramp_t >= 7) { on_ramp = 0; bvx = 0.25f; bvy = 0.9f; }
        return;
    }
    for (int sub = 0; sub < 8; sub++) {
        bvy += 0.0026f;
        bx += bvx; by += bvy;
        float nx, ny, pen, t;
        for (int i = 0; i < NWALL; i++) if (seg_hit(walls[i].x0, walls[i].y0, walls[i].x1, walls[i].y1, BR + 1, &nx, &ny, &pen, 0)) bounce(nx, ny, pen, 0.45f, 0, 0);
        for (int s = 0; s < 2; s++) if (seg_hit(slings[s].x0, slings[s].y0, slings[s].x1, slings[s].y1, BR + 1, &nx, &ny, &pen, 0) && (s ? nx < 0 : nx > 0)) {
            bounce(nx, ny, pen, 0.4f, 0, 0); bvx += nx * 0.9f; bvy += ny * 0.9f; sling_flash[s] = 8; add(50); }
        for (int k = 0; k < 3; k++) {
            float dx = bx - bumps[k].x, dy = by - bumps[k].y, d = fsqrt(dx * dx + dy * dy), r = bumps[k].r + BR;
            if (d < r && d > 0.01f) { nx = dx / d; ny = dy / d; bx = bumps[k].x + nx * r; by = bumps[k].y + ny * r;
                float v = fsqrt(bvx * bvx + bvy * bvy); if (v < 1.35f) v = 1.35f; bvx = nx * v; bvy = ny * v; bumps[k].lit = 8; add(100); skill_live = 0; mission_progress(0, 1); }
        }
        for (int s = 0; s < 2; s++) {                     /* flippers: a moving surface */
            float tx, ty; flip_tip(s, &tx, &ty);
            if (seg_hit(fpx[s], fpy, tx, ty, BR + 3, &nx, &ny, &pen, &t)) {
                float r = t * flen, d = s ? -1.0f : 1.0f;
                float svx = -fl_w[s] * r * fsin(fl_a[s]) * d, svy = fl_w[s] * r * fcos(fl_a[s]);
                if (ny > 0 && by < fpy) { nx = -nx; ny = -ny; }
                bounce(nx, ny, pen, 0.3f, svx * 1.6f, svy * 1.6f);
            }
        }
        /* the ramp's mouth: going up into it fast enough, the ball takes the ramp */
        if (bx > 58 && bx < 90 && by > 200 && by < 212 && bvy < -0.7f) {
            on_ramp = 1; ramp_t = 0; add(ramp_lit ? 3000 : 1000); if (ramp_lit) ring_step(); say("RAMP!"); psnd(SND_DING); mission_progress(1, 1); return;
        }
        /* drop targets: on the right, by the plunger lane */
        for (int k = 0; k < 3; k++) if (!targets[k] && bx > 294 - BR - 5 && by > 236 + k * 18 && by < 250 + k * 18 && !in_lane) { targets[k] = 1; bvx = -bvx - 0.3f; bx = 294 - BR - 6; add(500); }
        if (targets[0] && targets[1] && targets[2]) {        /* all three: 5,000, and a mission begins */
            add(5000); targets[0] = targets[1] = targets[2] = 0; ring_step(); psnd(SND_DING);
            if (mission < 0) { mission = mis_next; mis_next = (mis_next + 1) % 5; mis_count = 0; mis_goal = mis_goals[mission]; say("NEW MISSION!"); } else say("TARGETS 5,000");
        }
        if (by < 66 && by > 40) for (int k = 0; k < 3; k++) { float lx = 120 + k * 40; if (bx > lx - 16 && bx < lx + 16) lane_hit(k); }   /* through a lane, between the barriers */
        /* the orbit: across the top from right to left */
        if (by < 40 && bx > 240) orbit_seen = 1;
        if (orbit_seen && by < 60 && bx < 50) { orbit_seen = 0; add(1500); ring_step(); say("ORBIT 1,500"); mission_progress(2, 1); }
        if (by > 80) orbit_seen = 0;
        if (in_lane && bx < 294) in_lane = 0;
        if (in_lane && by > 460 && bvy > 0) { by = 460; bvy = 0; bvx = 0; }
        float v2 = bvx * bvx + bvy * bvy; if (v2 > 6.76f) { float v = fsqrt(v2); bvx = bvx * 2.6f / v; bvy = bvy * 2.6f / v; }
        if (by > 490) {                                   /* drained */
            if (save_t) { new_ball(); save_t = 0; save_avail = 0; skill_live = 0; say("BALL SAVED"); psnd(SND_DING); return; }   /* once a ball */
            balls--; psnd(SND_ERROR); mission = -1;
            if (balls <= 0) { game_over = 1; if (p_score > p_best) p_best = p_score; ball_live = 0; hi_game_over(); return; }
            mult = 1; new_ball(); save_avail = 1; say("BALL LOST"); return;
        }
    }
    for (int k = 0; k < 3; k++) if (bumps[k].lit) bumps[k].lit--;
    for (int s = 0; s < 2; s++) if (sling_flash[s]) sling_flash[s]--;
}
/* ---- high scores: the best ten, kept in PINBALL.HI next to LOOK.CFG ("score|name" lines) ---- */
#define NHI 10
typedef struct { int score; char name[13]; } HiScore;
static HiScore hi[NHI]; static int hi_loaded, hi_new = -1, hi_typing; static char hi_name[13];
static int hi_sd(void) { if (fat_mounted()) return 1; SdInfo info; char e[96]; return plat_sd_init(&info) && fat_mount(info.sectors, e, sizeof e); }
static const char *hi_dir(void) { FatEnt e; return fat_stat("/halcyon", &e) && e.dir ? "/halcyon" : "/"; }
static void hi_load(void) {
    int apps_sd_soon(void); if (!apps_sd_soon()) return;      /* no card yet: look again later */
    hi_loaded = 1; memset(hi, 0, sizeof hi);
    static char t[512]; u32 got = 0; char path[40];
    path[0] = 0; cat_(path, hi_dir()); if (path[1]) cat_(path, "/"); cat_(path, "PINBALL.HI");
    if (!fat_read(path, t, sizeof t - 1, &got)) { FatEnt e; if (fat_stat(path, &e)) hi_loaded = 0; return; }
    t[got] = 0; int n = 0;
    for (char *l = t; *l && n < NHI;) {
        char *e = l; while (*e && *e != '\n') e++; char sv = *e; *e = 0;
        int v = 0; char *q = l; while (*q >= '0' && *q <= '9') v = v * 10 + (*q++ - '0');
        if (*q == '|' && v > 0) { hi[n].score = v; int k = 0; for (q++; *q && *q != '\r' && k < 12; q++) hi[n].name[k++] = *q; hi[n].name[k] = 0; n++; }
        *e = sv; l = *e ? e + 1 : e;
    }
    if (hi[0].score > p_best) p_best = hi[0].score;
}
static void hi_save(void) {
    static char t[512]; t[0] = 0; char n[12];
    for (int i = 0; i < NHI && hi[i].score; i++) { itoa_(hi[i].score, n); cat_(t, n); cat_(t, "|"); cat_(t, hi[i].name); cat_(t, "\n"); }
    void fat_now(u16 *, u16 *); u16 fd, ft; fat_now(&fd, &ft);
    if (hi_loaded && hi_sd()) fat_save(hi_dir(), "PINBALL.HI", t, (u32)strlen_(t), fd, ft);
}
static int hi_rank(int score) { if (score <= 0) return -1; for (int i = 0; i < NHI; i++) if (score > hi[i].score) return i; return -1; }
static void hi_name_done(int ok) {
    hi_typing = 0;
    int r = hi_rank(p_score); if (r < 0) return;
    if (!ok || !hi_name[0]) { hi_name[0] = 0; cat_(hi_name, "Player"); }
    for (int i = NHI - 1; i > r; i--) hi[i] = hi[i - 1];
    hi[r].score = p_score; int k = 0; for (; hi_name[k] && k < 12; k++) hi[r].name[k] = hi_name[k]; hi[r].name[k] = 0;
    hi_new = r; hi_save(); psnd(SND_TADA);
}
static void hi_game_over(void) {                          /* a place on the table: ask for a name */
    if (!hi_loaded) hi_load();
    hi_new = -1;
    if (hi_rank(p_score) < 0) return;
    hi_name[0] = 0; { int k = 0; for (; ui_look.user[k] && k < 12; k++) hi_name[k] = ui_look.user[k]; hi_name[k] = 0; }
    hi_typing = 1; ui_keyboard("New high score! Your name:", hi_name, 12, 0, hi_name_done);
}
static void hi_draw(int x, int y, int w) {                /* the table */
    gfx_fill(x, y, w, 132, RGB(14, 10, 32)); gfx_rect(x, y, w, 132, RGB(180, 140, 255)); gfx_rect(x + 2, y + 2, w - 4, 128, RGB(70, 50, 130));
    gfx_textc(x, y + 6, w, "HIGH SCORES", RGB(255, 210, 90));
    for (int i = 0; i < NHI; i++) {
        int yy = y + 20 + i * 11; u16 c = i == hi_new ? RGB(255, 240, 140) : RGB(200, 200, 240);
        char t[16]; itoa_(i + 1, t); cat_(t, "."); gfx_text(x + 10, yy, t, c);
        if (hi[i].score) { gfx_text(x + 32, yy, hi[i].name, c); itoa_(hi[i].score, t); gfx_text(x + w - 10 - gfx_textw(t), yy, t, c); }
        else gfx_text(x + 32, yy, "-", RGB(90, 80, 130));
    }
}
static void thick(int x0, int y0, int x1, int y1, u16 c) { gfx_line(x0, y0, x1, y1, c); gfx_line(x0 + 1, y0, x1 + 1, y1, c); gfx_line(x0, y0 + 1, x1, y1 + 1, c); }
static void glow_line(int x0, int y0, int x1, int y1, u16 core, u16 halo) { gfx_line(x0 - 1, y0, x1 - 1, y1, halo); gfx_line(x0 + 2, y0, x1 + 2, y1, halo); thick(x0, y0, x1, y1, core); }
static void blend_disc(int cx, int cy, int r, int R, int G, int B, int a) {   /* a soft glow (a: 0-255) */
    for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) {
        int d2 = x * x + y * y; if (d2 > r * r) continue;
        int px = cx + x, py = cy + y; if (px < 0 || py < 0 || px >= VW || py >= VH) continue;
        int k = a * (r * r - d2) / (r * r); u16 c = gfx_fb[py * VW + px];
        int r0 = (c >> 11) << 3, g0 = ((c >> 5) & 63) << 2, b0 = (c & 31) << 3;
        gfx_fb[py * VW + px] = RGB(r0 + (R - r0) * k / 255, g0 + (G - g0) * k / 255, b0 + (B - b0) * k / 255);
    }
}
#define TX(x) (40 + (int)(x))
static u16 *pin_bg; static int pin_bg_ok;      /* in the heap, just below Video's part (39.5 MB) */
static void pin_background(void) {                          /* space: drawn once, then copied each frame */
    void recorder_forget(void); recorder_forget();
    u32 hs; u8 *h = plat_heap(&hs); pin_bg = (u16 *)(h + (79u << 19));
    u16 *save = gfx_fb; gfx_fb = pin_bg;
    for (int y = 0; y < 480; y++) for (int x = 0; x < 400; x++) gfx_fb[y * VW + x] = RGB(8 + y / 40, 6 + y / 60, 26 + y / 16);
    blend_disc(TX(220), 60, 70, 120, 60, 170, 110); blend_disc(TX(70), 210, 60, 40, 90, 200, 90);     /* nebulae */
    blend_disc(TX(250), 380, 80, 150, 50, 140, 80); blend_disc(TX(150), 300, 60, 60, 120, 220, 60);
    blend_disc(TX(40), 440, 26, 230, 140, 90, 120);                                                   /* a planet */
    u32 r = 12345; for (int i = 0; i < 420; i++) { r = r * 1103515245u + 12345u; int x = (int)(r >> 8) % 320, y = (int)(r >> 18) % 480;
        int b = 140 + (int)((r >> 4) % 115); gfx_fb[y * VW + TX(x)] = RGB(b, b, b + 20 > 255 ? 255 : b + 20); }
    for (int y = 0; y < 240; y++) { gfx_fill(0, y, 40, 1, RGB(22, 16, 36)); gfx_fill(360, y, 40, 1, RGB(22, 16, 36)); }
    for (int y = 240; y < 480; y++) { gfx_fill(0, y, 40, 1, C_BLACK); gfx_fill(360, y, 40, 1, C_BLACK); }
    gfx_fill(TX(295), 150, 19, 330, RGB(14, 10, 24));                                                 /* the plunger lane */
    gfx_fb = save; pin_bg_ok = 1;
}
static void arrow_up(int x, int y, u16 c) { for (int i = 0; i < 6; i++) gfx_hline(x - i, y + i, 2 * i + 1, c); }
static void pin_draw(void) {
    gfx_noclip();
    if (!pin_bg_ok) pin_background();
    memcpy(gfx_fb, pin_bg, 400 * 480 * 2);
    u32 tk = plat_ms() / 120;
    /* the ramp: a raised purple track with chevrons */
    for (int i = 0; i < 7; i++) for (int w = -6; w <= 6; w++) {
        float dx = ramp_px[i + 1] - ramp_px[i], dy = ramp_py[i + 1] - ramp_py[i], L = fsqrt(dx * dx + dy * dy), nx = -dy / L, ny = dx / L;
        u16 c = w == -6 || w == 6 ? RGB(230, 210, 255) : ((w + 6) / 2) & 1 ? RGB(120, 70, 190) : RGB(90, 50, 160);
        gfx_line(TX(ramp_px[i] + nx * w), (int)(ramp_py[i] + ny * w), TX(ramp_px[i + 1] + nx * w), (int)(ramp_py[i + 1] + ny * w), c);
    }
    for (int k = 0; k < 4; k++) arrow_up(TX(74), 228 + k * 12 + 0, ramp_lit && (tk + (u32)k) % 4 == 0 ? RGB(255, 240, 120) : RGB(110, 80, 40));
    /* walls: glowing rails */
    for (int i = 0; i < NWALL; i++) glow_line(TX(walls[i].x0), (int)walls[i].y0, TX(walls[i].x1), (int)walls[i].y1, RGB(210, 200, 255), RGB(70, 50, 140));
    for (int s = 0; s < 2; s++) {                                                    /* slingshots: lightning */
        u16 c = sling_flash[s] ? RGB(255, 255, 200) : RGB(120, 160, 255);
        float x0 = slings[s].x0, y0 = slings[s].y0, x1 = slings[s].x1, y1 = slings[s].y1;
        for (int k = 0; k < 6; k++) { float t0 = k / 6.0f, t1 = (k + 1) / 6.0f; int j = (k & 1) ? 3 : -3;
            gfx_line(TX(x0 + (x1 - x0) * t0) + j * (s ? -1 : 1), (int)(y0 + (y1 - y0) * t0), TX(x0 + (x1 - x0) * t1) - j * (s ? -1 : 1), (int)(y0 + (y1 - y0) * t1), c); }
        if (sling_flash[s]) blend_disc(TX((x0 + x1) / 2), (int)((y0 + y1) / 2), 16, 200, 220, 255, 120);
    }
    /* rollover lanes */
    for (int k = 0; k < 3; k++) {                                                   /* rollover buttons, arrows pointing in */
        int on = lanes[k] || (skill_lane == k && (tk & 2)), x = TX(120 + k * 40);
        if (on) blend_disc(x, 54, 12, 255, 230, 100, 170);
        gfx_disc(x, 54, 5, on ? RGB(255, 240, 120) : RGB(70, 60, 110)); gfx_disc(x, 54, 2, on ? RGB(255, 255, 220) : RGB(110, 100, 160));
        for (int i = 0; i < 4; i++) gfx_hline(x - 3 + i, 40 + i, 7 - 2 * i, on ? RGB(255, 220, 120) : RGB(90, 80, 140)); }
    /* bumpers: glowing caps */
    for (int k = 0; k < 3; k++) { Bump *b = &bumps[k]; int lit = b->lit;
        blend_disc(TX(b->x), (int)b->y, (int)b->r + 8, 255, lit ? 255 : 120, lit ? 200 : 60, lit ? 200 : 70);
        gfx_disc(TX(b->x), (int)b->y, (int)b->r, RGB(200, 210, 230)); gfx_disc(TX(b->x), (int)b->y, (int)b->r - 3, lit ? RGB(255, 255, 220) : RGB(230, 60, 70));
        gfx_disc(TX(b->x), (int)b->y, (int)b->r - 8, lit ? RGB(255, 255, 255) : RGB(250, 190, 90)); }
    /* the star ring */
    static const s8 ring_dx[12] = { 0, 17, 30, 34, 30, 17, 0, -17, -30, -34, -30, -17 }, ring_dy[12] = { -34, -30, -17, 0, 17, 30, 34, 30, 17, 0, -17, -30 };
    for (int k = 0; k < 12; k++) { int on = k < ring || (ring_flash && (tk & 1)); int x = TX(150 + ring_dx[k]), y = 300 + ring_dy[k];
        if (on) blend_disc(x, y, 7, 120, 200, 255, 170); gfx_disc(x, y, 4, on ? RGB(160, 230, 255) : RGB(40, 60, 100)); }
    gfx_textc(TX(110), 297, 80, "NEBULA", RGB(150, 140, 220));
    /* drop targets */
    for (int k = 0; k < 3; k++) if (!targets[k]) gfx_fill(TX(288), 238 + k * 18, 5, 12, RGB(90, 230, 140)); else gfx_fill(TX(291), 238 + k * 18, 2, 12, RGB(40, 80, 50));
    /* flippers */
    for (int s = 0; s < 2; s++) { float tx, ty; flip_tip(s, &tx, &ty);
        for (int w = -3; w <= 3; w++) gfx_line(TX(fpx[s]), (int)fpy + w, TX(tx), (int)ty + w / 2, w == -3 || w == 3 ? RGB(200, 40, 50) : RGB(245, 245, 250));
        gfx_disc(TX(fpx[s]), (int)fpy, 5, RGB(220, 40, 50)); gfx_disc(TX(fpx[s]), (int)fpy, 2, RGB(255, 200, 200)); }
    gfx_fill(TX(300), 466 + plunger / 6, 9, 14, RGB(160, 160, 180));                  /* plunger */
    if (ball_live) { gfx_disc(TX(bx), (int)by, (int)BR, RGB(205, 205, 215)); gfx_disc(TX(bx) - 2, (int)by - 2, 2, C_WHITE); }
    /* score on the top screen's sides; messages at the top of the bottom screen */
    /* the message strip across the top of the table */
    strip[0] = 0;
    if (msg_t && !game_over) cat_(strip, pmsg);
    else if (in_lane && !game_over) cat_(strip, "SKILL SHOT: LAUNCH INTO THE LIT LANE");
    else if (mission >= 0) { char n[8]; cat_(strip, "MISSION: "); cat_(strip, mis_name[mission]); cat_(strip, " "); itoa_(mis_count, n); cat_(strip, n); cat_(strip, "/"); itoa_(mis_goal, n); cat_(strip, n); }
    else if (!game_over && (plat_ms() / 3000) & 1) { cat_(strip, "RANK: "); const char *r = rank_name[rank]; char u[16]; int k = 0; for (; r[k] && k < 15; k++) u[k] = (char)(r[k] >= 'a' && r[k] <= 'z' ? r[k] - 32 : r[k]); u[k] = 0; cat_(strip, u); }
    else if (!game_over) cat_(strip, "KNOCK DOWN THE 3 TARGETS FOR A MISSION");
    gfx_fill(40, 0, 320, 11, RGB(10, 8, 24)); gfx_hline(40, 11, 320, RGB(110, 90, 200));
    gfx_textc(40, 2, 320, strip, msg_t ? ((tk & 1) ? RGB(255, 240, 140) : RGB(255, 180, 80)) : RGB(170, 200, 255));
    if (save_t && !game_over && (tk & 2)) gfx_textc(TX(110), 452, 80, "SAVE", RGB(120, 255, 140));
    char t[16]; gfx_text(2, 6, "SCORE", RGB(255, 210, 90));
    if (p_score > 999999) { itoa_(p_score / 1000, t); cat_(t, "k"); } else itoa_(p_score, t); gfx_text(2, 18, t, C_WHITE);
    gfx_text(2, 40, "BALL", RGB(255, 210, 90)); itoa_(game_over ? 0 : balls > 3 ? 1 : 4 - balls, t); gfx_text(2, 52, t, C_WHITE);
    gfx_text(362, 6, "BEST", RGB(255, 210, 90)); itoa_(p_best, t); gfx_text(362, 18, t, C_WHITE);
    gfx_text(362, 40, "x", RGB(255, 210, 90)); itoa_(mult, t); gfx_text(370, 40, t, C_WHITE);
    gfx_text(362, 62, "STARS", RGB(255, 210, 90)); itoa_(ring, t); cat_(t, "/12"); gfx_text(362, 74, t, C_WHITE);
    gfx_text(2, 74, "RANK", RGB(255, 210, 90));                                        /* the rank, a word a line */
    itoa_(rank + 1, t); cat_(t, "/8"); gfx_text(2, 86, t, C_WHITE);
    gfx_text(2, 108, "DONE", RGB(255, 210, 90)); itoa_(missions_done, t); gfx_text(2, 120, t, C_WHITE);
    if (game_over) {
        if (!hi_loaded) hi_load();
        hi_draw(TX(70), 42, 180);
        gfx_fill(TX(60), 180, 200, 52, RGB(16, 12, 36)); gfx_rect(TX(60), 180, 200, 52, RGB(180, 140, 255));
        gfx_textc(TX(60), 186, 200, p_score ? "GAME OVER" : "HALCYON NEBULA PINBALL", RGB(255, 210, 90));
        gfx_textc(TX(60), 200, 200, "A: play   START: leave", C_WHITE);
        gfx_textc(TX(60), 212, 200, "L / R flip, hold DOWN to launch", RGB(170, 170, 210));
        gfx_textc(TX(60), 222, 200, "SELECT: sound on / off", RGB(170, 170, 210));
    }
}
static void pin_keys(u32 down, u32 held, int cx, int cy) {
    (void)cx; (void)cy;
    if (down & BTN_START) { ui_fullscreen(0); return; }
    if (down & BTN_SELECT) { ui_look.pin_mute = !ui_look.pin_mute; void apps_save_look(void); apps_save_look(); say(ui_look.pin_mute ? "SOUND OFF" : "SOUND ON"); }
    if (game_over && (down & BTN_A) && !hi_typing) { hi_new = -1; new_game(); return; }
    pin_step(held);
}
static void pin_press(int x, int y) { (void)x; (void)y; if (game_over && !hi_typing) { hi_new = -1; new_game(); } }
static void pin_nop(int x, int y) { (void)x; (void)y; }
void pin_debug_aim(float x, float y, float vx, float vy) { bx = x; by = y; bvx = vx; bvy = vy; in_lane = 0; }
void pin_debug(int *x, int *y, int *sc, int *b) { *x = (int)bx; *y = (int)by; *sc = p_score; *b = balls; }
static const UiFull pin_full = { pin_draw, pin_press, pin_nop, pin_nop, pin_keys };
static void pin_win_draw(int cx, int cy) {
    if (!hi_loaded) hi_load();
    gfx_fill(cx, cy, 180, 170, C_FACE);
    gfx_text(cx + 8, cy + 6, "Halcyon Nebula Pinball", C_TEXT);
    gfx_button(cx + 120, cy + 2, 54, 16, 0, "Play");
    gfx_button(cx + 120, cy + 152, 54, 14, 0, ui_look.pin_mute ? "Sound off" : "Sound on");
    gfx_text(cx + 6, cy + 156, "SELECT in game", C_SHADOW);
    hi_draw(cx + 4, cy + 20, 172);
}
static void pin_win_press(int x, int y, int btn, int dbl) { (void)btn; (void)dbl;
    if (in_(x, y, 120, 152, 54, 14)) { ui_look.pin_mute = !ui_look.pin_mute; void apps_save_look(void); apps_save_look(); return; }
    if (in_(x, y, 120, 2, 54, 16)) { pin_bg_ok = 0; ui_fullscreen(&pin_full); } }
static void pin_open(int arg) { (void)arg; fl_a[0] = fl_a[1] = FL_REST; pin_bg_ok = 0; ui_fullscreen(&pin_full); }
const App app_pinball = { "Pinball", icon_pinball, 180, 170, pin_open, pin_win_draw, pin_win_press, 0, 0, 0, 0, 0, 0 };
