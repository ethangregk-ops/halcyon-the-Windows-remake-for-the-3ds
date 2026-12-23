/* H.264 (ITU-T Rec. H.264) decoder, Halcyon's own: see h264.h for what it covers.
 *
 * A picture is decoded in three steps for each macroblock - read (CAVLC or CABAC), predict (from the
 * picture itself or earlier ones), add what's left (the inverse transforms) - and deblocked as a whole
 * when all of it is there. Everything read from the stream is checked before it is used. */
#include "h264.h"
#include "h264_tables.h"

#define MAXREF 16
#define NFRAME 24
#define NSLICE 128                          /* different slice settings remembered in a picture (deblocking) */
#define INL static inline __attribute__((always_inline))

typedef struct {
    u8 *y, *u, *v; s16 *mv[2]; s8 *ridx[2]; s8 *rid[2];       /* vectors per 4x4 block (x, y); index and frame per 8x8 block (-1 none) */
    s32 poc; int num, lt; u8 ref, wait, used;                  /* ref: 1 short, 2 long; wait: to be shown */
    u32 pts;
} Frame;
typedef struct {
    int ok, profile, log2num, poctype, log2poc, delta0, offnon, offtb, ncyc, cyc[256], sumcyc, nref, mw, mh, inf8, cl, cr, ct, cb;
    u8 s4[6][16], s8[2][64]; int gaps, level, matrix;
} Sps;
typedef struct { int ok, sps, cabac, picpres, nr[2], wp, wbi, qp, cqo[2], dbf, cip, rpc, t8, matrix; u8 has[8]; u8 s4[6][16], s8[2][64]; } Pps;
typedef struct { s8 a, b, off; u8 cqb, cqr; } SlP;                   /* off: 1 no deblocking, 2 not across slices */

static u8 *mem; static u32 mem_n, mem_u; static const char *err = "";
static Sps sps[32]; static Pps pps[64]; static Sps *cs; static Pps *cp; static int cur_sps = -1, cur_w, cur_h;
static Frame fr[NFRAME]; static int nfr, shown = -1;
static Frame *cur; static int curi;
static int mw, mh, ys, cst, nlen = 4;
static u8 *rbsp; static u32 rbsp_max;
/* per macroblock */
enum { T_I4 = 1, T_I8 = 2, T_I16 = 4, T_PCM = 8, T_SKIP = 16, T_DIR = 32, T_INTER = 64, T_INTRA = 15 };
static u8 *typ, *cbpm, *cbfdc, *cpmode, *t8m, *dir8, *slp, *uni; static u16 *slm; static s8 *qpm, *ipm; static u8 *nnz, *mvd[2];
static u16 slnum; static SlP slps[NSLICE]; static int nslp;
static int mb_done, cur_bad;
/* the slice */
static struct {
    int type, idc, refidc, num, first, qp, nr[2], spatial, cabac_idc; s32 poc; u32 wl, wc; int wt, sp;
    int nmmco; struct { u8 op; u32 a, b; } mm[66]; int ltidr, adaptive;
} sl;
static s8 rl[2][33];
static s16 wgt[2][32][3][2]; static s16 imp[32][32];
static s16 dsf[32]; static s8 colmap[NFRAME];
static int prevnum, prevrefnum, prevoff, prevpocmsb, prevpoclsb, prev5;
static int have_key;

static int fail(const char *m) { err = m; return 0; }
const char *h264_error(void) { return err; }
INL int clip3(int a, int b, int v) { return v < a ? a : v > b ? b : v; }
INL int abs_(int v) { return v < 0 ? -v : v; }
INL u8 c8(int v) { return (u8)((unsigned)v > 255 ? (~v >> 31) & 255 : v); }
INL int med(int a, int b, int c) { int mn = a < b ? a : b, mx = a < b ? b : a; return c < mn ? mn : c > mx ? mx : c; }
static void *get_mem(u32 n) { n = (n + 31) & ~31u; if (n > mem_n - mem_u) return 0; void *p = mem + mem_u; mem_u += n; return p; }

/* ---------------- bits ---------------- */
static const u8 *bp; static u32 bn, bi;                       /* data, its bits, position */
INL u32 peek32(void) {
    u32 i = bi >> 3, s = bi & 7; const u8 *p = bp + i;         /* (8 zero bytes follow the data) */
    u32 v = (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; return s ? v << s | (u32)p[4] >> (8 - s) : v;
}
INL void skip(u32 n) { bi += n; if (bi > bn + 32) bi = bn + 32; }
INL u32 u(int n) { if (!n) return 0; u32 v = peek32() >> (32 - n); skip((u32)n); return v; }
INL u32 u1(void) { u32 v = (u32)(bp[bi >> 3] >> (7 - (bi & 7))) & 1; skip(1); return v; }
static u32 ue(void) { u32 v = peek32(); if (!v) { skip(32); return 0xFFFFFFFFu; } int z = __builtin_clz(v); if (z > 15) { skip((u32)z); u32 r = peek32() >> (31 - z); skip((u32)z + 1); return r - 1; } skip((u32)(2 * z + 1)); return (v >> (31 - 2 * z)) - 1; }
INL int se(void) { u32 v = ue(); return v & 1 ? (int)((v >> 1) + 1) : -(int)(v >> 1); }
static int more_data(void) { if (bi >= bn) return 0; u32 e = (bn + 7) / 8; while (e && !bp[e - 1]) e--; if (!e) return 0; u32 last = e * 8 - 1 - (u32)__builtin_ctz(bp[e - 1]); return bi < last; }

/* ---------------- parameter sets ---------------- */
static u8 zz4[16], zz8[64]; static int tables_ready;
static u8 ct_tab[3][16][8][2], cdc_tab[256][2], tz_tab[15][512][2], ctz_tab[3][8][2], run_tab[7][8][2];
static void vlc_put(u8 (*t)[2], int bits, int len, int code, int v) { for (int k = 0; k < 1 << (bits - len); k++) { t[(code << (bits - len)) + k][0] = (u8)v; t[(code << (bits - len)) + k][1] = (u8)len; } }
static void tables(void) {
    if (tables_ready) return;
    tables_ready = 1;
    int x = 0, y = 0; for (int i = 0; i < 16; i++) { zz4[i] = (u8)(y * 4 + x); if ((x + y) & 1) { if (y == 3) x++; else if (!x) y++; else { x--; y++; } } else { if (x == 3) y++; else if (!y) x++; else { x++; y--; } } }
    x = y = 0; for (int i = 0; i < 64; i++) { zz8[i] = (u8)(y * 8 + x); if ((x + y) & 1) { if (y == 7) x++; else if (!x) y++; else { x--; y++; } } else { if (x == 7) y++; else if (!y) x++; else { x++; y--; } } }
    for (int t = 0; t < 3; t++) for (int i = 0; i < 68; i++) {        /* by the number of zeros in front, then the 3 bits after the 1 */
        int l = ct_len[t * 68 + i], c = ct_bits[t * 68 + i]; if (!l) continue;
        int z = l - (32 - __builtin_clz((u32)(c | 0))), rest = l - z - 1;
        for (int k = 0; k < 1 << (3 - rest); k++) { int q = ((c & ((1 << rest) - 1)) << (3 - rest)) + k; ct_tab[t][z][q][0] = (u8)i; ct_tab[t][z][q][1] = (u8)l; }
    }
    for (int i = 0; i < 20; i++) if (cdc_len[i]) vlc_put(cdc_tab, 8, cdc_len[i], cdc_bits[i], i);
    for (int t = 0; t < 15; t++) for (int i = 0; i < 16; i++) if (tz_len[t * 16 + i]) vlc_put(tz_tab[t], 9, tz_len[t * 16 + i], tz_bits[t * 16 + i], i);
    for (int t = 0; t < 3; t++) for (int i = 0; i < 4; i++) if (ctz_len[t * 4 + i]) vlc_put(ctz_tab[t], 3, ctz_len[t * 4 + i], ctz_bits[t * 4 + i], i);
    for (int t = 0; t < 7; t++) for (int i = 0; i < 16; i++) if (run_len[t * 16 + i] && run_len[t * 16 + i] <= 3) vlc_put(run_tab[t], 3, run_len[t * 16 + i], run_bits[t * 16 + i], i);
}
static int scaling_list(u8 *o, int n, const u8 *zz, const u8 *fallback, const u8 *def) {     /* o: in raster order */
    if (!u1()) { memcpy(o, fallback, (u32)n); return 0; }
    int last = 8, next = 8;
    for (int i = 0; i < n; i++) {
        if (next) { next = (last + se()) & 255; if (!i && !next) { memcpy(o, def, (u32)n); return 1; } }
        if (next) last = next;
        o[zz[i]] = (u8)last;
    }
    return 1;
}
static void matrices(u8 s4[6][16], u8 s8_[2][64], int n8, const u8 *f0, const u8 *f3, const u8 *g0, const u8 *g1) {
    for (int i = 0; i < 6; i++) scaling_list(s4[i], 16, zz4, i == 0 ? f0 : i == 3 ? f3 : s4[i - 1], scale4_def + (i < 3 ? 0 : 16));
    for (int i = 0; i < n8; i++) scaling_list(s8_[i], 64, zz8, i ? g1 : g0, scale8_def + 64 * i);
}
static void read_sps(void) {
    static Sps s; memset(&s, 0, sizeof s);
    s.profile = (int)u(8); u(8); s.level = (int)u(8); u32 id = ue(); if (id > 31) return;
    memset(s.s4, 16, sizeof s.s4); memset(s.s8, 16, sizeof s.s8);
    if (s.profile == 100 || s.profile == 110 || s.profile == 122 || s.profile == 244 || s.profile == 44 || s.profile == 83 || s.profile == 86 || s.profile == 118 || s.profile == 128) {
        if (ue() != 1) { fail("its colours are stored in a way Halcyon can't read (not 4:2:0)"); return; }
        if (ue() | ue()) { fail("10-bit video"); return; }
        u1(); if (u1()) s.matrix = 1, matrices(s.s4, s.s8, 2, scale4_def, scale4_def + 16, scale8_def, scale8_def + 64);
    }
    u32 v = ue(); if (v > 12) return; s.log2num = (int)v + 4;
    v = ue(); if (v > 2) return; s.poctype = (int)v;
    if (!v) { v = ue(); if (v > 12) return; s.log2poc = (int)v + 4; }
    else if (v == 1) { s.delta0 = (int)u1(); s.offnon = se(); s.offtb = se(); v = ue(); if (v > 255) return; s.ncyc = (int)v; for (int i = 0; i < s.ncyc; i++) { s.cyc[i] = se(); s.sumcyc = (int)((u32)s.sumcyc + (u32)s.cyc[i]); } }
    v = ue(); if (v > 16) return; s.nref = (int)v; s.gaps = (int)u1();
    u32 w = ue() + 1, h = ue() + 1; if (!w || !h || w > 256 || h > 256) { fail("the picture is too big"); return; } s.mw = (int)w; s.mh = (int)h;
    if (!u1()) { fail("interlaced video"); return; }
    s.inf8 = (int)u1();
    if (u1()) { u32 a = ue(), b = ue(), c = ue(), d = ue(); if (a > 2048 || b > 2048 || c > 2048 || d > 2048 || (a + b) * 2 >= w * 16 || (c + d) * 2 >= h * 16) return; s.cl = (int)a * 2; s.cr = (int)b * 2; s.ct = (int)c * 2; s.cb = (int)d * 2; }
    if (bi > bn) return;
    s.ok = 1; if (cur_sps == (int)id && mem_cmp((const char *)&sps[id], (const char *)&s, sizeof s)) cur_sps = -1;
    sps[id] = s;
}
static void read_pps(void) {
    static Pps p; memset(&p, 0, sizeof p); u32 id = ue(), s = ue(); if (id > 63 || s > 31 || !sps[s].ok) return;
    p.sps = (int)s; p.cabac = (int)u1(); p.picpres = (int)u1(); if (ue()) { fail("slice groups"); return; }
    u32 a = ue(), b = ue(); if (a > 31 || b > 31) return; p.nr[0] = (int)a + 1; p.nr[1] = (int)b + 1;
    p.wp = (int)u1(); p.wbi = (int)u(2); p.qp = 26 + se(); se(); p.cqo[0] = p.cqo[1] = se(); p.dbf = (int)u1(); p.cip = (int)u1(); p.rpc = (int)u1();
    if (p.wbi > 2 || p.qp < 0 || p.qp > 51 || p.cqo[0] < -12 || p.cqo[0] > 12) return;
    memcpy(p.s4, sps[s].s4, sizeof p.s4); memcpy(p.s8, sps[s].s8, sizeof p.s8);
    if (more_data()) {
        p.t8 = (int)u1();
        if (u1()) { static u8 z4[6][16], z8[2][64]; memcpy(z4, sps[s].s4, sizeof z4); memcpy(z8, sps[s].s8, sizeof z8); if (sps[s].matrix) matrices(p.s4, p.s8, p.t8 ? 2 : 0, z4[0], z4[3], z8[0], z8[1]); else matrices(p.s4, p.s8, p.t8 ? 2 : 0, scale4_def, scale4_def + 16, scale8_def, scale8_def + 64); }
        p.cqo[1] = se(); if (p.cqo[1] < -12 || p.cqo[1] > 12) return;
    }
    p.ok = 1; pps[id] = p; if (cp == &pps[id]) cp = 0;
}

/* ---------------- memory for a size ---------------- */
static void clear_refs(void) { for (int i = 0; i < nfr; i++) fr[i].ref = 0; }
static int setup(int id) {
    Sps *s = &sps[id]; if (cur_sps == id && cs == s) return 1;
    int same = cur_sps >= 0 && mw == s->mw && mh == s->mh; (void)same;
    cs = s; mw = s->mw; mh = s->mh; int n = mw * mh; cur_sps = -1; mem_u = 0; nfr = 0; shown = -1; cur = 0; memset(fr, 0, sizeof fr);
    ys = mw * 16; cst = mw * 8; u32 N = (u32)n;
    rbsp_max = N * 400 + 4096; if (rbsp_max > (1u << 20)) rbsp_max = 1u << 20;
    if (!(rbsp = get_mem(rbsp_max + 16)) || !(typ = get_mem(N)) || !(cbpm = get_mem(N)) || !(cbfdc = get_mem(N)) || !(cpmode = get_mem(N)) || !(t8m = get_mem(N)) || !(dir8 = get_mem(N)) || !(slp = get_mem(N)) || !(uni = get_mem(N)) ||
        !(slm = get_mem(N * 2)) || !(qpm = get_mem(N)) || !(ipm = get_mem(N * 16)) || !(nnz = get_mem(N * 24)) || !(mvd[0] = get_mem(N * 32)) || !(mvd[1] = get_mem(N * 32))) return fail("the picture is too big");
    int want = s->nref + 6; if (want > NFRAME) want = NFRAME;
    for (int i = 0; i < want; i++) {
        Frame f; memset(&f, 0, sizeof f); u32 was = mem_u;
        if (!(f.y = get_mem(N * 256)) || !(f.u = get_mem(N * 64)) || !(f.v = get_mem(N * 64)) || !(f.mv[0] = get_mem(N * 64)) || !(f.mv[1] = get_mem(N * 64)) || !(f.ridx[0] = get_mem(N * 4)) || !(f.ridx[1] = get_mem(N * 4)) || !(f.rid[0] = get_mem(N * 4)) || !(f.rid[1] = get_mem(N * 4))) { mem_u = was; break; }
        memset(f.y, 16, N * 256); memset(f.u, 128, N * 64); memset(f.v, 128, N * 64); for (int l = 0; l < 2; l++) { memset(f.mv[l], 0, N * 64); memset(f.ridx[l], -1, N * 4); memset(f.rid[l], -1, N * 4); }
        fr[nfr++] = f;
    }
    if (nfr < s->nref + 2) { nfr = 0; return fail("the picture is too big"); }
    cur_sps = id; cur_w = mw * 16 - s->cl - s->cr; cur_h = mh * 16 - s->ct - s->cb; have_key = 0; return 1;
}
void h264_init(u8 *m, u32 n) { mem = m; mem_n = n; mem_u = 0; nfr = 0; cur_sps = -1; cs = 0; cp = 0; cur = 0; shown = -1; have_key = 0; memset(sps, 0, sizeof sps); memset(pps, 0, sizeof pps); err = ""; tables(); }
void h264_reset(void) { for (int i = 0; i < nfr; i++) { fr[i].ref = 0; fr[i].wait = 0; } cur = 0; have_key = 0; prevnum = prevrefnum = prevoff = prevpocmsb = prevpoclsb = prev5 = 0; }
int h264_size(int *w, int *h) { if (cur_sps < 0) { for (int i = 0; i < 32; i++) if (sps[i].ok) { *w = sps[i].mw * 16 - sps[i].cl - sps[i].cr; *h = sps[i].mh * 16 - sps[i].ct - sps[i].cb; return 1; } return 0; } *w = cur_w; *h = cur_h; return 1; }

/* ---------------- CABAC ---------------- */
static u8 st[460]; static u32 cr, cv; static int cn; static const u8 *cbase, *cq, *ce; static int last_dqp;
static void cabac_start(void) { cr = 510; cq = cbase; cv = 0; for (int i = 0; i < 3; i++) cv = cv << 8 | (cq < ce ? *cq : 0), cq++; cn = 24 - 9; }
static void cabac_ctx(int qp, int idc) { const s8 *t = cabac_mn + 920 * idc; for (int i = 0; i < 460; i++) { int p = clip3(1, 126, ((t[2 * i] * qp) >> 4) + t[2 * i + 1]); st[i] = (u8)(p <= 63 ? (63 - p) << 1 : (p - 64) << 1 | 1); } }
static void cabac_fill(void) { cv = cv << 16 | (u32)(cq < ce ? cq[0] : 0) << 8 | (cq + 1 < ce ? cq[1] : 0); cq += 2; cn += 16; if (cq > ce + 64) cq = ce + 64; }
/* cv: the offset with cn more bits behind it; cn >= 0 */
static int __attribute__((noinline)) dec(int c) {
    u32 s = st[c], lps = lps_range[(s >> 1) * 4 + ((cr >> 6) & 3)], r = cr - lps, sc = r << cn; int b = (int)(s & 1);
    if (cv < sc) { st[c] = next_mps[s]; if (r >= 256) { cr = r; return b; } cr = r << 1; if (--cn < 0) { cv <<= 0; cn++; cabac_fill(); cn--; } return b; }
    cv -= sc; st[c] = next_lps[s]; int sh = __builtin_clz(lps) - 23; cr = lps << sh; if (cn < sh) cabac_fill(); cn -= sh; return b ^ 1;
}
INL int byp(void) { if (cn < 1) cabac_fill(); cn--; u32 sc = cr << cn; if (cv >= sc) { cv -= sc; return 1; } return 0; }
static int term(void) { cr -= 2; u32 sc = cr << cn; if (cv >= sc) return 1; if (cr < 256) { cr <<= 1; if (cn < 1) cabac_fill(); cn--; } return 0; }

/* ---------------- the current macroblock ---------------- */
static int mx, my, mb, avA, avB, avC, avD;
static int mtype;                                             /* its flags (T_...) */
static s32 co[400] __attribute__((aligned(8)));               /* coefficients: 16 luma blocks, then 4+4 chroma; scaled */
static s32 dcl[16], dcc[2][4]; static u32 has;                /* has: blocks with something in them */
static int qpy, qpc[2];
static u32 dq4[6][6][16], dq8[2][6][64]; static Pps *dq_for;
static const u8 bx4[16] = { 0,1,0,1,2,3,2,3,0,1,0,1,2,3,2,3 }, by4[16] = { 0,0,1,1,0,0,1,1,2,2,3,3,2,2,3,3 };
static const u8 cqpt[52] = { 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,29,30,31,32,32,33,34,34,35,35,36,36,37,37,37,38,38,38,39,39,39,39 };
static void scales(Pps *p) {
    static const u8 v4[6][3] = { {10,13,16}, {11,14,18}, {13,16,20}, {14,18,23}, {16,20,25}, {18,23,29} };
    static const u8 v8[6][6] = { {20,18,32,19,25,24}, {22,19,35,21,28,26}, {26,23,42,24,33,31}, {28,25,45,26,35,33}, {32,28,51,30,40,38}, {36,32,58,34,46,43} };
    if (dq_for == p) return;
    dq_for = p;
    for (int l = 0; l < 6; l++) for (int q = 0; q < 6; q++) for (int i = 0; i < 16; i++) { int x = i & 3, y = i >> 2; dq4[l][q][i] = (u32)p->s4[l][i] * v4[q][(x & 1) + (y & 1)]; if ((x & 1) != (y & 1)) dq4[l][q][i] = (u32)p->s4[l][i] * v4[q][1]; else dq4[l][q][i] = (u32)p->s4[l][i] * v4[q][x & 1 ? 2 : 0]; }
    for (int l = 0; l < 2; l++) for (int q = 0; q < 6; q++) for (int i = 0; i < 64; i++) {
        int x = i & 7, y = i >> 3, k = !(x & 3) && !(y & 3) ? 0 : (x & 1) && (y & 1) ? 1 : (x & 3) == 2 && (y & 3) == 2 ? 2 : (!(x & 3) && (y & 1)) || ((x & 1) && !(y & 3)) ? 3 : (!(x & 3) && (y & 3) == 2) || ((x & 3) == 2 && !(y & 3)) ? 4 : 5;
        dq8[l][q][i] = (u32)p->s8[l][i] * v8[q][k]; }
}
INL s32 sc4(int lev, u32 m, int qd) { return qd >= 4 ? (s32)(((u32)lev * m) << (qd - 4)) : (s32)((u32)lev * m + (1u << (3 - qd))) >> (4 - qd); }
INL s32 sc8(int lev, u32 m, int qd) { return qd >= 6 ? (s32)(((u32)lev * m) << (qd - 6)) : (s32)((u32)lev * m + (1u << (5 - qd))) >> (6 - qd); }

/* the number of coefficients in the blocks beside (4x4 blocks in raster order; plane 0 luma, 1, 2 chroma): -1 = not there */
INL int nzA(int pl, int x, int y) { const u8 *p; if (x) return nnz[mb * 24 + (pl ? 12 + pl * 4 + y * 2 + x - 1 : y * 4 + x - 1)]; if (!avA) return -1; p = nnz + (mb - 1) * 24; return pl ? p[12 + pl * 4 + y * 2 + 1] : p[y * 4 + 3]; }
INL int nzB(int pl, int x, int y) { const u8 *p; if (y) return nnz[mb * 24 + (pl ? 12 + pl * 4 + (y - 1) * 2 + x : (y - 1) * 4 + x)]; if (!avB) return -1; p = nnz + (mb - mw) * 24; return pl ? p[12 + pl * 4 + 2 + x] : p[12 + x]; }

/* ---- CAVLC: up to max levels into lev[] at places pos[]; returns how many, -1 = damaged ---- */
static int rlev[64], rpos[64];
static int cavlc_block(int nc, int max) {
    int tc, t1; u32 v = peek32();
    if (nc < 0) { const u8 *t = cdc_tab[v >> 24]; if (!t[1]) return -1; skip(t[1]); tc = t[0] >> 2; t1 = t[0] & 3; }
    else if (nc >= 8) { int c = (int)(v >> 26); skip(6); if (c == 3) tc = t1 = 0; else { tc = (c >> 2) + 1; t1 = c & 3; } }
    else { int tb = nc < 2 ? 0 : nc < 4 ? 1 : 2; if (!(v >> 16)) return -1; int z = __builtin_clz(v); const u8 *t = ct_tab[tb][z][(v >> (28 - z)) & 7]; if (!t[1]) return -1; skip(t[1]); tc = t[0] >> 2; t1 = t[0] & 3; }
    if (!tc) return 0;
    if (tc > max || t1 > tc) return -1;
    int i = 0; for (; i < t1; i++) rlev[i] = u1() ? -1 : 1;
    int sl_ = tc > 10 && t1 < 3 ? 1 : 0;
    for (; i < tc; i++) {
        v = peek32(); if (!v) return -1;
        int pre = __builtin_clz(v); skip((u32)pre + 1); if (pre > 25) return -1;
        int code = (pre < 15 ? pre : 15) << sl_, ss = pre == 14 && !sl_ ? 4 : pre >= 15 ? pre - 3 : sl_;
        if (ss) code += (int)u(ss);
        if (pre >= 15 && !sl_) code += 15;
        if (pre >= 16) code += (1 << (pre - 3)) - 4096;
        if (i == t1 && t1 < 3) code += 2;
        rlev[i] = code & 1 ? -((code + 1) >> 1) : (code + 2) >> 1;
        if (!sl_) sl_ = 1;
        if (abs_(rlev[i]) > (3 << (sl_ - 1)) && sl_ < 6) sl_++;
    }
    int zl = 0;
    if (tc < max) { v = peek32(); const u8 *t = nc < 0 ? ctz_tab[tc - 1][v >> 29] : tz_tab[tc - 1][v >> 23]; if (!t[1]) return -1; skip(t[1]); zl = t[0]; }
    int p = zl + tc - 1; if (p >= max) return -1;
    for (i = 0; i < tc; i++) {
        rpos[i] = p; if (i == tc - 1) break;
        int r = 0;
        if (zl) { v = peek32(); const u8 *t = run_tab[zl > 6 ? 6 : zl - 1][v >> 29];
            if (zl > 6 && !(v >> 29)) { int z = __builtin_clz(v | 1); if (z > 10) return -1; r = z + 4; skip((u32)z + 1); } else { if (!t[1]) return -1; r = t[0]; skip(t[1]); }
            if (r > zl) return -1; zl -= r; }
        p -= r + 1;
    }
    return tc;
}
/* ---- CABAC: one block; cat as in the standard (0 DC, 1 AC, 2 4x4, 3 chroma DC, 4 chroma AC, 5 8x8) ---- */
static int cabac_block(int cat, int cbfinc, int max) {
    static const u16 osig[6] = { 105, 120, 134, 149, 152, 402 }, olast[6] = { 166, 181, 195, 210, 213, 417 }, oabs[6] = { 227, 237, 247, 257, 266, 426 };
    if (cat != 5 && !dec(85 + cat * 4 + cbfinc)) return 0;
    int n = 0, i = 0, sg = osig[cat], la = olast[cat]; static u8 idx[64];
    if (cat == 5) { for (; i < 63; i++) if (dec(sg + sig8_ctx[i])) { idx[n++] = (u8)i; if (dec(la + last8_ctx[i])) goto got; } }
    else for (; i < max - 1; i++) if (dec(sg + i)) { idx[n++] = (u8)i; if (dec(la + i)) goto got; }
    idx[n++] = (u8)i;
got:;
    int ab = oabs[cat], eq = 1, gt = 0, lim = cat == 3 ? 3 : 4;
    for (int k = 0; k < n; k++) {                              /* the last one first */
        int v = 1;
        if (dec(ab + (gt ? 0 : eq > 4 ? 4 : eq))) {
            int c = ab + 5 + (gt < lim ? gt : lim); v = 2; while (v < 15 && dec(c)) v++;
            if (v == 15) { int e = 0; while (byp()) { v += 1 << e; if (++e > 20) return -1; } while (e--) v += byp() << e; }
            gt++;
        } else eq++;
        rlev[k] = byp() ? -v : v; rpos[k] = idx[n - 1 - k];
    }
    return n;
}
static int cbf_inc(int a, int b) { if (a < 0) a = (mtype & T_INTRA) != 0; if (b < 0) b = (mtype & T_INTRA) != 0; return (a != 0) + 2 * (b != 0); }
static int nc_of(int a, int b) { return a >= 0 && b >= 0 ? (a + b + 1) >> 1 : a >= 0 ? a : b >= 0 ? b : 0; }
static int luma_blocks(int cbp) {                              /* 1 ok, 0 damaged */
    u8 *nz = nnz + mb * 24; int intra = (mtype & T_INTRA) != 0, qd = qpy / 6, qm = qpy % 6, n;
    if (mtype & T_I16) {
        if (cp->cabac) { int a = avA ? cbfdc[mb - 1] & 1 : -1, b = avB ? cbfdc[mb - mw] & 1 : -1; n = cabac_block(0, cbf_inc(a, b), 16); if (n > 0) cbfdc[mb] |= 1; }
        else n = cavlc_block(nc_of(nzA(0, 0, 0), nzB(0, 0, 0)), 16);
        if (n < 0) return 0;
        for (int k = 0; k < n; k++) dcl[zz4[rpos[k]]] = rlev[k];
        if (n) {                                               /* the 16 averages have a transform of their own */
            s32 t[16]; const s32 *d = dcl; for (int i = 0; i < 4; i++) { s32 a = d[i] + d[4 + i], b = d[i] - d[4 + i], c = d[8 + i] + d[12 + i], e = d[8 + i] - d[12 + i]; t[i] = a + c; t[4 + i] = a - c; t[8 + i] = b - e; t[12 + i] = b + e; }
            for (int i = 0; i < 4; i++) { s32 *q = t + i * 4, a = q[0] + q[1], b = q[0] - q[1], c = q[2] + q[3], e = q[2] - q[3]; s32 r[4] = { a + c, a - c, b - e, b + e };
                for (int j = 0; j < 4; j++) { static const u8 zi[16] = { 0,1,4,5,2,3,6,7,8,9,12,13,10,11,14,15 }; int bk = zi[i * 4 + j]; s32 v = sc8(r[j], dq4[0][qm][0], qd); co[bk * 16] = v; if (v) has |= 1u << bk; } }
        }
    }
    const u32 *m4 = dq4[intra ? 0 : 3][qm]; int first = mtype & T_I16 ? 1 : 0;
    for (int b8 = 0; b8 < 4; b8++) {
        int X = (b8 & 1) * 2, Y = b8 & 2;
        if (!(cbp >> b8 & 1)) { nz[Y * 4 + X] = nz[Y * 4 + X + 1] = nz[Y * 4 + X + 4] = nz[Y * 4 + X + 5] = 0; continue; }
        if (t8m[mb]) {
            const u32 *m8 = dq8[intra ? 0 : 1][qm]; s32 *o = co + b8 * 64; int any = 0;
            if (cp->cabac) { n = cabac_block(5, 0, 64); if (n < 0) return 0; for (int k = 0; k < n; k++) { int z = zz8[rpos[k]]; o[z] = sc8(rlev[k], m8[z], qd); } any = n; nz[Y * 4 + X] = nz[Y * 4 + X + 1] = nz[Y * 4 + X + 4] = nz[Y * 4 + X + 5] = (u8)n; }
            else for (int i = 0; i < 4; i++) { int x = X + (i & 1), y = Y + (i >> 1); n = cavlc_block(nc_of(nzA(0, x, y), nzB(0, x, y)), 16); if (n < 0) return 0; nz[y * 4 + x] = (u8)n; any |= n; for (int k = 0; k < n; k++) { int z = zz8[rpos[k] * 4 + i]; o[z] = sc8(rlev[k], m8[z], qd); } }
            if (any) has |= 1u << (b8 * 4);
            continue;
        }
        for (int i = 0; i < 4; i++) {
            int x = X + (i & 1), y = Y + (i >> 1), a = nzA(0, x, y), b = nzB(0, x, y), bk = b8 * 4 + i;
            n = cp->cabac ? cabac_block(first ? 1 : 2, cbf_inc(a, b), 16 - first) : cavlc_block(nc_of(a, b), 16 - first);
            if (n < 0) return 0;
            nz[y * 4 + x] = (u8)n; if (n) has |= 1u << bk;
            s32 *o = co + bk * 16; for (int k = 0; k < n; k++) { int z = zz4[rpos[k] + first]; o[z] = sc4(rlev[k], m4[z], qd); }
        }
    }
    return 1;
}
static int chroma_blocks(int cc) {
    u8 *nz = nnz + mb * 24 + 16; int intra = (mtype & T_INTRA) != 0, n; memset(nz, 0, 8);
    if (!cc) return 1;
    for (int c = 0; c < 2; c++) {
        if (cp->cabac) { int a = avA ? cbfdc[mb - 1] >> (1 + c) & 1 : -1, b = avB ? cbfdc[mb - mw] >> (1 + c) & 1 : -1; n = cabac_block(3, cbf_inc(a, b), 4); if (n > 0) cbfdc[mb] |= (u8)(2 << c); }
        else n = cavlc_block(-1, 4);
        if (n < 0) return 0;
        s32 *d = dcc[c]; for (int k = 0; k < n; k++) d[rpos[k]] = rlev[k];
        if (n) {
            s32 a = d[0] + d[1], b = d[0] - d[1], e = d[2] + d[3], f = d[2] - d[3], r[4] = { a + e, b + f, a - e, b - f }; u32 m = dq4[(intra ? 1 : 4) + c][qpc[c] % 6][0];
            for (int i = 0; i < 4; i++) { s32 v = (s32)(((u32)r[i] * m) << (qpc[c] / 6)) >> 5; co[256 + c * 64 + i * 16] = v; if (v) has |= 1u << (16 + c * 4 + i); }
        }
    }
    if (cc == 2) for (int c = 0; c < 2; c++) { const u32 *m = dq4[(intra ? 1 : 4) + c][qpc[c] % 6]; int qd = qpc[c] / 6;
        for (int i = 0; i < 4; i++) {
            int x = i & 1, y = i >> 1, a = nzA(1 + c, x, y), b = nzB(1 + c, x, y);
            n = cp->cabac ? cabac_block(4, cbf_inc(a, b), 15) : cavlc_block(nc_of(a, b), 15); if (n < 0) return 0;
            nz[c * 4 + i] = (u8)n; if (n) has |= 1u << (16 + c * 4 + i);
            s32 *o = co + 256 + c * 64 + i * 16; for (int k = 0; k < n; k++) { int z = zz4[rpos[k] + 1]; o[z] = sc4(rlev[k], m[z], qd); }
        } }
    return 1;
}

/* ---------------- inverse transforms: added to the picture, the coefficients cleared ---------------- */
static void add4(u8 *d, int s, s32 *c) {
    if (!(c[1] | c[2] | c[3] | c[4] | c[5] | c[6] | c[7] | c[8] | c[9] | c[10] | c[11] | c[12] | c[13] | c[14] | c[15])) {
        int v = (c[0] + 32) >> 6; c[0] = 0; for (int y = 0; y < 4; y++, d += s) { d[0] = c8(d[0] + v); d[1] = c8(d[1] + v); d[2] = c8(d[2] + v); d[3] = c8(d[3] + v); } return; }
    for (int i = 0; i < 4; i++) { s32 *p = c + i * 4, a = p[0] + p[2], b = p[0] - p[2], e = (p[1] >> 1) - p[3], f = p[1] + (p[3] >> 1); p[0] = a + f; p[1] = b + e; p[2] = b - e; p[3] = a - f; }
    for (int i = 0; i < 4; i++) { s32 *p = c + i, a = p[0] + p[8] + 32, b = p[0] - p[8] + 32, e = (p[4] >> 1) - p[12], f = p[4] + (p[12] >> 1); u8 *q = d + i;
        q[0] = c8(q[0] + ((a + f) >> 6)); q[s] = c8(q[s] + ((b + e) >> 6)); q[2 * s] = c8(q[2 * s] + ((b - e) >> 6)); q[3 * s] = c8(q[3 * s] + ((a - f) >> 6)); p[0] = p[4] = p[8] = p[12] = 0; }
}
INL void t8x(s32 *p, int k) {
    s32 a0 = p[0] + p[4 * k], a2 = p[0] - p[4 * k], a4 = (p[2 * k] >> 1) - p[6 * k], a6 = p[2 * k] + (p[6 * k] >> 1), b0 = a0 + a6, b2 = a2 + a4, b4 = a2 - a4, b6 = a0 - a6;
    s32 p1 = p[k], p3 = p[3 * k], p5 = p[5 * k], p7 = p[7 * k], a1 = p5 - p3 - p7 - (p7 >> 1), a3 = p1 + p7 - p3 - (p3 >> 1), a5 = p7 - p1 + p5 + (p5 >> 1), a7 = p3 + p5 + p1 + (p1 >> 1);
    s32 b1 = a1 + (a7 >> 2), b7 = a7 - (a1 >> 2), b3 = a3 + (a5 >> 2), b5 = (a3 >> 2) - a5;
    p[0] = b0 + b7; p[k] = b2 + b5; p[2 * k] = b4 + b3; p[3 * k] = b6 + b1; p[4 * k] = b6 - b1; p[5 * k] = b4 - b3; p[6 * k] = b2 - b5; p[7 * k] = b0 - b7;
}
static void add8(u8 *d, int s, s32 *c) {
    for (int i = 0; i < 8; i++) { s32 *p = c + i * 8; if (p[0] | p[1] | p[2] | p[3] | p[4] | p[5] | p[6] | p[7]) t8x(p, 1); }
    for (int i = 0; i < 8; i++) { c[i] += 32; t8x(c + i, 8); u8 *q = d + i; for (int y = 0; y < 8; y++) q[y * s] = c8(q[y * s] + (c[y * 8 + i] >> 6)); }
    memset(c, 0, 64 * sizeof *c);
}

/* ---------------- prediction inside the picture ---------------- */
static int pred4(u8 *d, int s, int mode, int L, int T, int TR, int TL) {
    int e_[13], *e = e_ + 4;                                   /* e[-1] corner, e[0..7] above, e[-2..-5] = left 0..3 */
    static const u8 need[9] = { 2, 1, 0, 2, 7, 7, 7, 2, 1 };   /* 1 left, 2 above, 4 corner */
    int hv = (L ? 1 : 0) | (T ? 2 : 0) | (TL ? 4 : 0); if ((hv & need[mode]) != need[mode]) return 0;
    int l0 = 0, l1 = 0, l2 = 0, l3 = 0; if (L) { l0 = d[-1]; l1 = d[s - 1]; l2 = d[2 * s - 1]; l3 = d[3 * s - 1]; }
    int *t = e; if (T) { for (int i = 0; i < 4; i++) t[i] = d[i - s]; if (TR) for (int i = 4; i < 8; i++) t[i] = d[i - s]; else t[4] = t[5] = t[6] = t[7] = t[3]; }
    int q = TL ? d[-s - 1] : 0;
#define P(x, y) d[(y) * s + (x)]
#define F3(a, b, c) (u8)(((a) + 2 * (b) + (c) + 2) >> 2)
#define F2(a, b) (u8)(((a) + (b) + 1) >> 1)
    switch (mode) {
    case 0: for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) P(x, y) = (u8)t[x]; break;
    case 1: for (int x = 0; x < 4; x++) { P(x, 0) = (u8)l0; P(x, 1) = (u8)l1; P(x, 2) = (u8)l2; P(x, 3) = (u8)l3; } break;
    case 2: { int v = L && T ? (l0 + l1 + l2 + l3 + t[0] + t[1] + t[2] + t[3] + 4) >> 3 : L ? (l0 + l1 + l2 + l3 + 2) >> 2 : T ? (t[0] + t[1] + t[2] + t[3] + 2) >> 2 : 128; for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) P(x, y) = (u8)v; break; }
    case 3: for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) { int i = x + y; P(x, y) = i == 6 ? F3(t[6], t[7], t[7]) : F3(t[i], t[i + 1], t[i + 2]); } break;
    case 4: { int r[9] = { l3, l2, l1, l0, q, t[0], t[1], t[2], t[3] }; for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) { int i = 4 + x - y; P(x, y) = F3(r[i - 1], r[i], r[i + 1]); } break; }
    case 5: P(0, 0) = P(1, 2) = F2(q, t[0]); P(1, 0) = P(2, 2) = F2(t[0], t[1]); P(2, 0) = P(3, 2) = F2(t[1], t[2]); P(3, 0) = F2(t[2], t[3]);
        P(0, 1) = P(1, 3) = F3(l0, q, t[0]); P(1, 1) = P(2, 3) = F3(q, t[0], t[1]); P(2, 1) = P(3, 3) = F3(t[0], t[1], t[2]); P(3, 1) = F3(t[1], t[2], t[3]); P(0, 2) = F3(q, l0, l1); P(0, 3) = F3(l0, l1, l2); break;
    case 6: P(0, 0) = P(2, 1) = F2(q, l0); P(1, 0) = P(3, 1) = F3(l0, q, t[0]); P(2, 0) = F3(q, t[0], t[1]); P(3, 0) = F3(t[0], t[1], t[2]); P(0, 1) = P(2, 2) = F2(l0, l1); P(1, 1) = P(3, 2) = F3(q, l0, l1);
        P(0, 2) = P(2, 3) = F2(l1, l2); P(1, 2) = P(3, 3) = F3(l0, l1, l2); P(0, 3) = F2(l2, l3); P(1, 3) = F3(l1, l2, l3); break;
    case 7: P(0, 0) = F2(t[0], t[1]); P(1, 0) = P(0, 2) = F2(t[1], t[2]); P(2, 0) = P(1, 2) = F2(t[2], t[3]); P(3, 0) = P(2, 2) = F2(t[3], t[4]); P(3, 2) = F2(t[4], t[5]);
        P(0, 1) = F3(t[0], t[1], t[2]); P(1, 1) = P(0, 3) = F3(t[1], t[2], t[3]); P(2, 1) = P(1, 3) = F3(t[2], t[3], t[4]); P(3, 1) = P(2, 3) = F3(t[3], t[4], t[5]); P(3, 3) = F3(t[4], t[5], t[6]); break;
    case 8: P(0, 0) = F2(l0, l1); P(1, 0) = F3(l0, l1, l2); P(2, 0) = P(0, 1) = F2(l1, l2); P(3, 0) = P(1, 1) = F3(l1, l2, l3); P(2, 1) = P(0, 2) = F2(l2, l3); P(3, 1) = P(1, 2) = F3(l2, l3, l3);
        P(2, 2) = P(3, 2) = P(0, 3) = P(1, 3) = P(2, 3) = P(3, 3) = (u8)l3; break;
    }
    return 1;
}
static int pred8(u8 *d, int s, int mode, int L, int T, int TR, int TL) {
    static const u8 need[9] = { 2, 1, 0, 2, 7, 7, 7, 2, 1 }; int hv = (L ? 1 : 0) | (T ? 2 : 0) | (TL ? 4 : 0); if ((hv & need[mode]) != need[mode]) return 0;
    int t[16] = { 0 }, l[8] = { 0 }, q = 0, r[16];
    if (T) { for (int i = 0; i < 8; i++) r[i] = d[i - s]; for (int i = 8; i < 16; i++) r[i] = TR ? d[i - s] : r[7];
        t[0] = TL ? F3(d[-s - 1], r[0], r[1]) : (3 * r[0] + r[1] + 2) >> 2; for (int i = 1; i < 15; i++) t[i] = F3(r[i - 1], r[i], r[i + 1]); t[15] = (r[14] + 3 * r[15] + 2) >> 2; }
    if (L) { for (int i = 0; i < 8; i++) r[i] = d[i * s - 1]; l[0] = TL ? F3(d[-s - 1], r[0], r[1]) : (3 * r[0] + r[1] + 2) >> 2; for (int i = 1; i < 7; i++) l[i] = F3(r[i - 1], r[i], r[i + 1]); l[7] = (r[6] + 3 * r[7] + 2) >> 2; }
    if (TL) { int c = d[-s - 1]; q = L && T ? F3(d[-1], c, d[-s]) : T ? (3 * c + d[-s] + 2) >> 2 : L ? (3 * c + d[-1] + 2) >> 2 : c; }
    int e_[17], *e = e_ + 8; if (hv == 7) { for (int i = 0; i < 8; i++) { e[1 + i] = t[i]; e[-1 - i] = l[i]; } e[0] = q; }     /* round the corner: left upwards, corner, above */
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
        int v = 0, i;
        switch (mode) {
        case 0: v = t[x]; break;
        case 1: v = l[y]; break;
        case 2: if (!x && !y) { int a = 0, b = 0; if (T) for (i = 0; i < 8; i++) a += t[i]; if (L) for (i = 0; i < 8; i++) b += l[i]; r[0] = L && T ? (a + b + 8) >> 4 : L ? (b + 4) >> 3 : T ? (a + 4) >> 3 : 128; } v = r[0]; break;
        case 3: i = x + y; v = i == 14 ? (t[14] + 3 * t[15] + 2) >> 2 : F3(t[i], t[i + 1], t[i + 2]); break;
        case 4: i = x - y; v = F3(e[i - 1 < -8 ? -8 : i - 1], e[i], e[i + 1]); break;
        case 5: i = 2 * x - y; { int k = x - (y >> 1); v = i >= 0 ? (i & 1 ? F3(e[k - 1], e[k], e[k + 1]) : F2(e[k], e[k + 1])) : i == -1 ? F3(e[-1], e[0], e[1]) : F3(e[-(y - 2 * x)], e[-(y - 2 * x) + 1], e[-(y - 2 * x) + 2]); } break;
        case 6: i = 2 * y - x; { int k = y - (x >> 1); v = i >= 0 ? (i & 1 ? F3(e[-(k - 1)], e[-k], e[-(k + 1)]) : F2(e[-k], e[-(k + 1)])) : i == -1 ? F3(e[-1], e[0], e[1]) : F3(e[x - 2 * y], e[x - 2 * y - 1], e[x - 2 * y - 2]); } break;
        case 7: i = x + (y >> 1); v = y & 1 ? F3(t[i], t[i + 1], t[i + 2]) : F2(t[i], t[i + 1]); break;
        case 8: i = x + 2 * y; { int k = y + (x >> 1); v = i > 13 ? l[7] : i == 13 ? (l[6] + 3 * l[7] + 2) >> 2 : i & 1 ? F3(l[k], l[k + 1], l[k + 2]) : F2(l[k], l[k + 1]); } break;
        }
        P(x, y) = (u8)v;
    }
    return 1;
}
static void plane(u8 *d, int s, int n) {                      /* 16: luma, 8: chroma */
    int h = 0, v = 0, m = n / 2; for (int i = 1; i <= m; i++) { h += i * (d[m - 1 + i - s] - d[m - 1 - i - s]); v += i * (d[(m - 1 + i) * s - 1] - d[(m - 1 - i) * s - 1]); }
    int b = n == 16 ? (5 * h + 32) >> 6 : (34 * h + 32) >> 6, c = n == 16 ? (5 * v + 32) >> 6 : (34 * v + 32) >> 6, a = 16 * (d[(n - 1) * s - 1] + d[n - 1 - s]);
    for (int y = 0; y < n; y++) { int k = a + b * (1 - m) + c * (y + 1 - m) + 16; for (int x = 0; x < n; x++, k += b) d[y * s + x] = c8(k >> 5); }
}
static int pred16(u8 *d, int s, int mode, int L, int T, int TL) {
    if ((mode == 0 && !T) || (mode == 1 && !L) || (mode == 3 && !(L && T && TL))) return 0;
    if (mode == 3) { plane(d, s, 16); return 1; }
    if (mode == 0) { for (int y = 0; y < 16; y++) memcpy(d + y * s, d - s, 16); return 1; }
    if (mode == 1) { for (int y = 0; y < 16; y++) memset(d + y * s, d[y * s - 1], 16); return 1; }
    int a = 0, b = 0; if (T) for (int i = 0; i < 16; i++) a += d[i - s]; if (L) for (int i = 0; i < 16; i++) b += d[i * s - 1];
    int v = L && T ? (a + b + 16) >> 5 : L || T ? (a + b + 8) >> 4 : 128; for (int y = 0; y < 16; y++) memset(d + y * s, v, 16); return 1;
}
static int predc(u8 *d, int s, int mode, int L, int T, int TL) {
    if ((mode == 2 && !T) || (mode == 1 && !L) || (mode == 3 && !(L && T && TL))) return 0;
    if (mode == 3) { plane(d, s, 8); return 1; }
    if (mode == 2) { for (int y = 0; y < 8; y++) memcpy(d + y * s, d - s, 8); return 1; }
    if (mode == 1) { for (int y = 0; y < 8; y++) memset(d + y * s, d[y * s - 1], 8); return 1; }
    for (int k = 0; k < 4; k++) { int X = (k & 1) * 4, Y = (k & 2) * 2, a = 0, b = 0; if (T) for (int i = 0; i < 4; i++) a += d[X + i - s]; if (L) for (int i = 0; i < 4; i++) b += d[(Y + i) * s - 1];
        int ut = T, ul = L; if (k == 1 && T) ul = 0; if (k == 2 && L) ut = 0;
        int v = ut && ul ? (a + b + 4) >> 3 : ut ? (a + 2) >> 2 : ul ? (b + 2) >> 2 : 128; for (int y = 0; y < 4; y++) memset(d + (Y + y) * s + X, v, 4); }
    return 1;
}

/* ---------------- prediction from other pictures ---------------- */
/* Two 16-bit lanes at a time. As one 32-bit number H * 65536 + L, sums and constant factors work on both lanes at
 * once (even with a lane below zero, once an offset makes both positive at the end). ARMv6 has the pieces; the C
 * versions are the same thing for other machines (and the tests). */
typedef u32 __attribute__((may_alias)) w32; typedef u16 __attribute__((may_alias)) w16;
#if defined(__arm__) && defined(__ARM_FEATURE_SIMD32)
INL u32 ev(u32 v) { u32 r; __asm__("uxtb16 %0, %1" : "=r"(r) : "r"(v)); return r; }
INL u32 od(u32 v) { u32 r; __asm__("uxtb16 %0, %1, ror #8" : "=r"(r) : "r"(v)); return r; }
INL u32 satb(u32 v, u32 bias) { u32 r; __asm__("uqsub16 %0, %1, %2\n\tusat16 %0, #13, %0" : "=r"(r) : "r"(v), "r"(bias)); return r; }
#else
INL u32 ev(u32 v) { return v & 0xFF00FF; }
INL u32 od(u32 v) { return v >> 8 & 0xFF00FF; }
INL u32 satb(u32 v, u32 bias) { u32 r = 0; for (int i = 0; i < 32; i += 16) { u32 a = v >> i & 0xFFFF, b = bias >> i & 0xFFFF; a = a < b ? 0 : a - b; if (a > 8191) a = 8191; r |= a << i; } return r; }
#endif
#define BIAS 0x0A000A00u
INL u32 six(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) { u32 t = ((c + d) << 2) - (b + e); t += t << 2; return satb(t + a + f + BIAS + 0x100010u, BIAS); }      /* still << 5 */
INL u32 join5(u32 e, u32 o) { return (e >> 5 & 0xFF00FF) | ((o << 3) & 0xFF00FF00u); }
INL u32 avg4(u32 p, u32 q) { return (p | q) - (((p ^ q) & 0xFEFEFEFEu) >> 1); }

#define TAP(a, b, c, d, e, f) ((a) - 5 * (b) + 20 * (c) + 20 * (d) - 5 * (e) + (f))
static u8 edge[24 * 24 + 16] __attribute__((aligned(8))), ebuf[2][16 * 16] __attribute__((aligned(8))), cbuf[2][2][8 * 8] __attribute__((aligned(8)));
static const u8 *fetch(const u8 *p, int s, int pw, int ph, int x, int y, int w, int h, int *os) {   /* the area, also where it reaches outside the picture */
    if (x >= 0 && y >= 0 && x + w <= pw && y + h <= ph) { *os = s; return p + y * s + x; }
    for (int j = 0; j < h; j++) { const u8 *r = p + clip3(0, ph - 1, y + j) * s; u8 *o = edge + j * 24; for (int i = 0; i < w; i++) o[i] = r[clip3(0, pw - 1, x + i)]; }
    *os = 24; return edge;
}
/* o: 4-byte aligned, w a multiple of 4; the source anywhere */
static void copy(u8 *o, int os, const u8 *p, int s, int w, int h) {
    int k = (int)((__UINTPTR_TYPE__)p & 3) * 8; w >>= 2;
    if (!k) { for (; h; h--, o += os, p += s) { w32 *d = (w32 *)(void *)o; const w32 *q = (const w32 *)(const void *)p; int n = w; do *d++ = *q++; while (--n); } return; }
    for (; h; h--, o += os, p += s) { w32 *d = (w32 *)(void *)o; const w32 *q = (const w32 *)(const void *)(p - (k >> 3)); u32 a = *q++; int n = w; do { u32 b = *q++; *d++ = a >> k | b << (32 - k); a = b; } while (--n); }
}
static void avgp(u8 *o, int os, const u8 *a, const u8 *p, int s, int w, int h) {           /* a: aligned, 16 wide */
    int k = (int)((__UINTPTR_TYPE__)p & 3) * 8; w >>= 2;
    if (!k) { for (; h; h--, o += os, a += 16, p += s) { w32 *d = (w32 *)(void *)o; const w32 *e = (const w32 *)(const void *)a, *q = (const w32 *)(const void *)p; int n = w; do *d++ = avg4(*e++, *q++); while (--n); } return; }
    for (; h; h--, o += os, a += 16, p += s) { w32 *d = (w32 *)(void *)o; const w32 *e = (const w32 *)(const void *)a, *q = (const w32 *)(const void *)(p - (k >> 3)); u32 t = *q++; int n = w; do { u32 b = *q++; *d++ = avg4(*e++, t >> k | b << (32 - k)); t = b; } while (--n); }
}
static void hpelh(u8 *o, int os, const u8 *p, int s, int w, int h) {
    p -= 2; int k = (int)((__UINTPTR_TYPE__)p & 3) * 8; w >>= 2;
    for (; h; h--, o += os, p += s) {
        w32 *d = (w32 *)(void *)o; const w32 *q = (const w32 *)(const void *)(p - (k >> 3)); u32 t = *q++, b, v; int n = w;
#define NEXT() (k ? (b = *q++, v = t >> k | b << (32 - k), t = b, v) : (v = t, t = *q++, v))
        v = NEXT(); u32 p0 = ev(v), p1 = od(v); v = NEXT(); u32 p4 = ev(v), p5 = od(v);
        for (;;) {
            u32 p2 = p0 >> 16 | p4 << 16, p3 = p1 >> 16 | p5 << 16; v = NEXT(); u32 q0 = ev(v), q1 = od(v), p6 = p4 >> 16 | q0 << 16;
            *d++ = join5(six(p0, p1, p2, p3, p4, p5), six(p1, p2, p3, p4, p5, p6)); if (!--n) break;
            p0 = p4; p1 = p5; p4 = q0; p5 = q1;
        }
    }
}
static void hpelv(u8 *o, int os, const u8 *p, int s, int w, int h) {
    static u8 t[21 * 16] __attribute__((aligned(8))); p -= 2 * s; if ((__UINTPTR_TYPE__)p & 3) { copy(t, 16, p, s, w, h + 5); p = t; s = 16; }
    int step = s / 4;
    for (int x = 0; x < w; x += 4) {
        const w32 *q = (const w32 *)(const void *)(p + x); u8 *d = o + x; u32 a = q[0], b = q[step], c = q[2 * step], e = q[3 * step], f = q[4 * step]; q += 5 * step;
        for (int n = h; n; n--, q += step, d += os) { u32 g = *q; *(w32 *)(void *)d = join5(six(ev(a), ev(b), ev(c), ev(e), ev(f), ev(g)), six(od(a), od(b), od(c), od(e), od(f), od(g))); a = b; b = c; c = e; e = f; f = g; }
    }
}
static void hpelc(u8 *o, int os, const u8 *p, int s, int w, int h) {
    static s16 t[21 * 16]; const u8 *q = p - 2 * s; for (int y = 0; y < h + 5; y++, q += s) { s16 *d = t + y * 16; int a = q[-2], b = q[-1], c = q[0], e = q[1], f = q[2]; for (int x = 0; x < w; x++) { int g = q[x + 3]; d[x] = (s16)TAP(a, b, c, e, f, g); a = b; b = c; c = e; e = f; f = g; } }
    for (int x = 0; x < w; x++) { const s16 *z = t + x; u8 *d = o + x; int a = z[0], b = z[16], c = z[32], e = z[48], f = z[64]; z += 80; for (int y = h; y; y--, z += 16, d += os) { int g = *z; *d = c8((TAP(a, b, c, e, f, g) + 512) >> 10); a = b; b = c; c = e; e = f; f = g; } }
}
static void mc_luma(u8 *o, int os, const Frame *f, int x, int y, int w, int h) {      /* x, y in quarters */
    static u8 a[16 * 16] __attribute__((aligned(8))), b[16 * 16] __attribute__((aligned(8))); int fx = x & 3, fy = y & 3, s; x >>= 2; y >>= 2;
    x = clip3(-40, ys + 24, x); y = clip3(-40, mh * 16 + 24, y);
    if (!(fx | fy)) { const u8 *p = fetch(f->y, ys, ys, mh * 16, x, y, w, h, &s); copy(o, os, p, s, w, h); return; }
    const u8 *p = fetch(f->y, ys, ys, mh * 16, x - 2, y - 2, w + 5, h + 5, &s) + 2 * s + 2;
    if (!fy) { if (fx == 2) hpelh(o, os, p, s, w, h); else { hpelh(a, 16, p, s, w, h); avgp(o, os, a, p + (fx == 3), s, w, h); } return; }
    if (!fx) { if (fy == 2) hpelv(o, os, p, s, w, h); else { hpelv(a, 16, p, s, w, h); avgp(o, os, a, p + (fy == 3 ? s : 0), s, w, h); } return; }
    if (fx == 2 && fy == 2) { hpelc(o, os, p, s, w, h); return; }
    if (fx == 2) { hpelc(a, 16, p, s, w, h); hpelh(b, 16, p + (fy == 3 ? s : 0), s, w, h); }
    else if (fy == 2) { hpelc(a, 16, p, s, w, h); hpelv(b, 16, p + (fx == 3), s, w, h); }
    else { hpelh(a, 16, p + (fy == 3 ? s : 0), s, w, h); hpelv(b, 16, p + (fx == 3), s, w, h); }
    avgp(o, os, a, b, 16, w, h);
}
static void mc_chroma(u8 *o, int os, const u8 *pl, int x, int y, int w, int h) {      /* in eighths */
    int fx = x & 7, fy = y & 7, s; x = clip3(-20, cst + 10, x >> 3); y = clip3(-20, mh * 8 + 10, y >> 3);
    const u8 *p = fetch(pl, cst, cst, mh * 8, x, y, w + 1, h + 1, &s); u32 A = (u32)((8 - fx) * (8 - fy)), B = (u32)(fx * (8 - fy)), C = (u32)((8 - fx) * fy), D = (u32)(fx * fy);
    if (w == 2) { for (; h; h--, p += s, o += os) { o[0] = (u8)((A * p[0] + B * p[1] + C * p[s] + D * p[s + 1] + 32) >> 6); o[1] = (u8)((A * p[1] + B * p[2] + C * p[s + 1] + D * p[s + 2] + 32) >> 6); } return; }
    if (!(fx | fy)) { copy(o, os, p, s, w, h); return; }
    static u8 t[9 * 12 + 8] __attribute__((aligned(8))); copy(t, 12, p, s, w + 4, h + 1);
#define PAIR(e, o_) (((e) + 0x200020u) >> 6 & 0xFF00FF) | (((o_) + 0x200020u) << 2 & 0xFF00FF00u)
    for (int j = 0; j < w; j += 4) {
        const w32 *q = (const w32 *)(const void *)(t + j); u8 *d = o + j; u32 v = q[0], n = q[1] & 255, p0 = ev(v), p1 = od(v), p2 = p0 >> 16 | n << 16;
        if (!fx) for (int i = h; i; i--, d += os) { q += 3; v = q[0]; u32 r0 = ev(v), r1 = od(v); *(w32 *)(void *)d = PAIR(A * p0 + C * r0, A * p1 + C * r1); p0 = r0; p1 = r1; }
        else { u32 e = (8 - (u32)fx) * p0 + (u32)fx * p1, g = (8 - (u32)fx) * p1 + (u32)fx * p2, F = (u32)fy, G = 8 - F;
            for (int i = h; i; i--, d += os) { q += 3; v = q[0]; n = q[1] & 255; p0 = ev(v); p1 = od(v); p2 = p0 >> 16 | n << 16; u32 e2 = (8 - (u32)fx) * p0 + (u32)fx * p1, g2 = (8 - (u32)fx) * p1 + (u32)fx * p2; *(w32 *)(void *)d = PAIR(G * e + F * e2, G * g + F * g2); e = e2; g = g2; } }
    }
}
static void put_w(u8 *d, int ds, const u8 *a, const u8 *b, int bs, int w, int h, int ld, int w0, int w1, int o0, int o1) {
    if (b && ld == 5 && !o0 && !o1 && w0 >= 0 && w1 >= 0 && w0 + w1 == 64 && !(w & 3)) {
        for (; h; h--, d += ds, a += bs, b += bs) for (int x = 0; x < w; x += 4) { u32 p = *(const w32 *)(const void *)(a + x), q = *(const w32 *)(const void *)(b + x); *(w32 *)(void *)(d + x) = PAIR((u32)w0 * ev(p) + (u32)w1 * ev(q), (u32)w0 * od(p) + (u32)w1 * od(q)); }
        return; }
    if (b) { int r = 1 << ld, o = (o0 + o1 + 1) >> 1; for (int y = 0; y < h; y++, d += ds, a += bs, b += bs) for (int x = 0; x < w; x++) d[x] = c8(((a[x] * w0 + b[x] * w1 + r) >> (ld + 1)) + o); }
    else { int r = ld ? 1 << (ld - 1) : 0; for (int y = 0; y < h; y++, d += ds, a += bs) for (int x = 0; x < w; x++) d[x] = c8(((a[x] * w0 + r) >> ld) + o0); }
}
static int mc_part(int bx, int by, int bw, int bh) {          /* 4x4 units inside the macroblock; one vector and reference each */
    int i4 = (my * 4 + by) * mw * 4 + mx * 4 + bx, i8 = (my * 2 + (by >> 1)) * mw * 2 + mx * 2 + (bx >> 1), w = bw * 4, h = bh * 4;
    int r[2] = { cur->ridx[0][i8], cur->ridx[1][i8] }, two = r[0] >= 0 && r[1] >= 0, n = 0, l0 = r[0] >= 0 ? 0 : 1; if (r[0] < 0 && r[1] < 0) return 0;
    u8 *dst[3] = { cur->y + (my * 16 + by * 4) * ys + mx * 16 + bx * 4, cur->u + (my * 8 + by * 2) * cst + mx * 8 + bx * 2, cur->v + (my * 8 + by * 2) * cst + mx * 8 + bx * 2 };
    int plain = !two && sl.wt != 1;
    for (int l = 0; l < 2; l++) if (r[l] >= 0) {
        if (r[l] >= sl.nr[l] || rl[l][r[l]] < 0) return 0;
        const Frame *f = &fr[rl[l][r[l]]]; int vx = cur->mv[l][i4 * 2] + (mx * 16 + bx * 4) * 4, vy = cur->mv[l][i4 * 2 + 1] + (my * 16 + by * 4) * 4;
        if (plain) { mc_luma(dst[0], ys, f, vx, vy, w, h); mc_chroma(dst[1], cst, f->u, vx, vy, w / 2, h / 2); mc_chroma(dst[2], cst, f->v, vx, vy, w / 2, h / 2); return 1; }
        mc_luma(ebuf[n], 16, f, vx, vy, w, h); mc_chroma(cbuf[n][0], 8, f->u, vx, vy, w / 2, h / 2); mc_chroma(cbuf[n][1], 8, f->v, vx, vy, w / 2, h / 2); n++;
    }
    if (sl.wt == 1) {
        const s16 (*wa)[2] = (const s16 (*)[2])wgt[l0][r[l0]], (*wb)[2] = two ? (const s16 (*)[2])wgt[1][r[1]] : wa;
        put_w(dst[0], ys, ebuf[0], two ? ebuf[1] : 0, 16, w, h, (int)sl.wl, wa[0][0], wb[0][0], wa[0][1], wb[0][1]);
        for (int c = 0; c < 2; c++) put_w(dst[1 + c], cst, cbuf[0][c], two ? cbuf[1][c] : 0, 8, w / 2, h / 2, (int)sl.wc, wa[1 + c][0], wb[1 + c][0], wa[1 + c][1], wb[1 + c][1]);
        return 1;
    }
    if (sl.wt == 2 && imp[r[0]][r[1]] != 32) {
        int w1 = imp[r[0]][r[1]], w0 = 64 - w1; put_w(dst[0], ys, ebuf[0], ebuf[1], 16, w, h, 5, w0, w1, 0, 0); for (int c = 0; c < 2; c++) put_w(dst[1 + c], cst, cbuf[0][c], cbuf[1][c], 8, w / 2, h / 2, 5, w0, w1, 0, 0); return 1;
    }
    avgp(dst[0], ys, ebuf[0], ebuf[1], 16, w, h);
    for (int c = 0; c < 2; c++) { u8 *d = dst[1 + c]; const u8 *a = cbuf[0][c], *b = cbuf[1][c]; for (int y = h / 2; y; y--, d += cst, a += 8, b += 8) { if (w == 4) { d[0] = (u8)((a[0] + b[0] + 1) >> 1); d[1] = (u8)((a[1] + b[1] + 1) >> 1); } else for (int x = 0; x < w / 2; x += 4) *(w32 *)(void *)(d + x) = avg4(*(const w32 *)(const void *)(a + x), *(const w32 *)(const void *)(b + x)); } }
    return 1;
}
INL u32 mvw(const s16 *m, int i) { return *(const w32 *)(const void *)(m + i * 2); }
static int same4(int bx, int by, int bw, int bh) {            /* one vector for all of it (in the lists it uses)? */
    int W = mw * 4, i0 = (my * 4 + by) * W + mx * 4 + bx, W8 = mw * 2, j0 = (my * 2 + (by >> 1)) * W8 + mx * 2 + (bx >> 1);
    for (int l = 0; l < 2; l++) {
        int r = cur->ridx[l][j0]; for (int y = 0; y < (bh + 1) >> 1; y++) for (int x = 0; x < (bw + 1) >> 1; x++) if (cur->ridx[l][j0 + y * W8 + x] != r) return 0;
        if (r < 0) continue;
        u32 v = mvw(cur->mv[l], i0); for (int y = 0; y < bh; y++) for (int x = 0; x < bw; x++) if (mvw(cur->mv[l], i0 + y * W + x) != v) return 0;
    }
    return 1;
}
static int inter_pred(void) {
    if (same4(0, 0, 4, 4)) { uni[mb] = 1; return mc_part(0, 0, 4, 4); }
    uni[mb] = 0;
    if (same4(0, 0, 4, 2) && same4(0, 2, 4, 2)) return mc_part(0, 0, 4, 2) && mc_part(0, 2, 4, 2);
    if (same4(0, 0, 2, 4) && same4(2, 0, 2, 4)) return mc_part(0, 0, 2, 4) && mc_part(2, 0, 2, 4);
    for (int k = 0; k < 4; k++) { int X = (k & 1) * 2, Y = k & 2; if (same4(X, Y, 2, 2)) { if (!mc_part(X, Y, 2, 2)) return 0; } else for (int i = 0; i < 4; i++) if (!mc_part(X + (i & 1), Y + (i >> 1), 1, 1)) return 0; }
    return 1;
}

/* ---------------- motion vectors ---------------- */
INL int nref(int l, int bx, int by) {                          /* the reference at a 4x4 block beside or in this macroblock; -2: not there */
    if (by < 0) { if (bx < 0) { if (!avD) return -2; } else if (bx > 3) { if (!avC) return -2; } else if (!avB) return -2; } else if (bx < 0) { if (!avA) return -2; } else if (bx > 3) return -2;
    return cur->ridx[l][((my * 4 + by) >> 1) * mw * 2 + ((mx * 4 + bx) >> 1)];
}
INL const s16 *nmv(int l, int bx, int by) { return cur->mv[l] + ((my * 4 + by) * mw * 4 + mx * 4 + bx) * 2; }
static int bidx(int x, int y) { static const u8 zi[16] = { 0,1,4,5,2,3,6,7,8,9,12,13,10,11,14,15 }; return zi[y * 4 + x]; }
static int refC(int l, int bx, int by, int w, const s16 **v) {
    int x = bx + w, y = by - 1, r = -2; if (y < 0) r = nref(l, x, y); else if (x < 4 && bidx(x, y) < bidx(bx, by)) r = nref(l, x, y);
    if (r == -2) { x = bx - 1; r = nref(l, x, y); }
    if (r >= 0) *v = nmv(l, x, y); return r;
}
static const s16 zmv[2];
static void mvpred(int l, int bx, int by, int w, int ref, int shape, int *px, int *py) {      /* shape: 1 upper, 2 lower half, 3 left, 4 right half */
    const s16 *a = zmv, *b = zmv, *c = zmv; int ra = nref(l, bx - 1, by), rb = nref(l, bx, by - 1), rc; if (ra >= 0) a = nmv(l, bx - 1, by); if (rb >= 0) b = nmv(l, bx, by - 1);
    rc = refC(l, bx, by, w, &c); const s16 *o = 0;
    if (shape == 1 && rb == ref) o = b; else if ((shape == 2 || shape == 3) && ra == ref) o = a; else if (shape == 4 && rc == ref) o = c;
    else if (rb == -2 && rc == -2 && ra != -2) o = a;
    else { int n = (ra == ref) + (rb == ref) + (rc == ref); if (n == 1) o = ra == ref ? a : rb == ref ? b : c; }
    if (o) { *px = o[0]; *py = o[1]; } else { *px = med(a[0], b[0], c[0]); *py = med(a[1], b[1], c[1]); }
}
static void set_mv(int l, int bx, int by, int w, int h, int x, int y) { w32 *p = (w32 *)(void *)cur->mv[l] + (my * 4 + by) * mw * 4 + mx * 4 + bx; u32 v = (u32)(x & 0xFFFF) | (u32)y << 16; for (; h; h--, p += mw * 4) for (int i = w; i--;) p[i] = v; }
static void set_ref(int l, int b8, int r) { int i = (my * 2 + (b8 >> 1)) * mw * 2 + mx * 2 + (b8 & 1); cur->ridx[l][i] = (s8)r; cur->rid[l][i] = (s8)(r < 0 || r > 32 ? -1 : rl[l][r]); }
static void set_mvd(int l, int bx, int by, int w, int h, int x, int y) { if (!cp->cabac) return; x = abs_(x); y = abs_(y); if (x > 100) x = 100; if (y > 100) y = 100; w16 *p = (w16 *)(void *)mvd[l] + (my * 4 + by) * mw * 4 + mx * 4 + bx; u32 v = (u32)x | (u32)y << 8; for (; h; h--, p += mw * 4) for (int i = w; i--;) p[i] = (u16)v; }
/* the vectors B pictures leave out: from the neighbours (spatial) or the picture after (temporal); for the 8x8 blocks in mask */
static int direct(int mask) {
    if (rl[1][0] < 0) return 0;
    const Frame *cf = &fr[rl[1][0]]; int W = mw * 4;
    int ref[2], pv[2][2] = { { 0, 0 }, { 0, 0 } };
    if (sl.spatial) {
        int zero = 0;
        for (int l = 0; l < 2; l++) { const s16 *t; int a = nref(l, -1, 0), b = nref(l, 0, -1), c = refC(l, 0, 0, 4, &t); unsigned m = (unsigned)a; if ((unsigned)b < m) m = (unsigned)b; if ((unsigned)c < m) m = (unsigned)c; ref[l] = (int)m < 0 ? -1 : (int)m; }
        if (ref[0] < 0 && ref[1] < 0) { ref[0] = ref[1] = 0; zero = 1; }
        if (!zero) for (int l = 0; l < 2; l++) if (ref[l] >= 0) mvpred(l, 0, 0, 4, ref[l], 0, &pv[l][0], &pv[l][1]);
    }
    for (int k = 0; k < 4; k++) if (mask >> k & 1) {
        int X = (k & 1) * 2, Y = k & 2, c8i = (my * 2 + (k >> 1)) * mw * 2 + mx * 2 + (k & 1), n = cs->inf8 ? 1 : 4, cl = 0, cref = cf->ridx[0][c8i]; if (cref < 0) { cref = cf->ridx[1][c8i]; cl = 1; }
        if (sl.spatial) {
            int st_ = cf->ref == 1; set_ref(0, k, ref[0]); set_ref(1, k, ref[1]);
            for (int i = 0; i < n; i++) {
                int x = X + (i & 1), y = Y + (i >> 1), ux = cs->inf8 ? (k & 1) * 3 : x, uy = cs->inf8 ? (k >> 1) * 3 : y; const s16 *v = cf->mv[cl] + ((my * 4 + uy) * W + mx * 4 + ux) * 2;
                int cz = st_ && cref == 0 && v[0] >= -1 && v[0] <= 1 && v[1] >= -1 && v[1] <= 1;
                for (int l = 0; l < 2; l++) { int z = ref[l] < 0 || (ref[l] == 0 && cz); set_mv(l, x, y, n == 1 ? 2 : 1, n == 1 ? 2 : 1, z ? 0 : pv[l][0], z ? 0 : pv[l][1]); }
            }
        } else {
            int r0 = 0; if (cref >= 0) { int id = cf->rid[cl][c8i]; r0 = id < 0 || id >= nfr ? -1 : colmap[id]; if (r0 < 0) r0 = 0; }
            set_ref(0, k, r0); set_ref(1, k, 0);
            for (int i = 0; i < n; i++) {
                int x = X + (i & 1), y = Y + (i >> 1), ux = cs->inf8 ? (k & 1) * 3 : x, uy = cs->inf8 ? (k >> 1) * 3 : y, vx = 0, vy = 0; if (cref >= 0) { const s16 *v = cf->mv[cl] + ((my * 4 + uy) * W + mx * 4 + ux) * 2; vx = v[0]; vy = v[1]; }
                int f = dsf[r0], ax = f == 9999 ? vx : (f * vx + 128) >> 8, ay = f == 9999 ? vy : (f * vy + 128) >> 8, sz = n == 1 ? 2 : 1;
                set_mv(0, x, y, sz, sz, ax, ay); set_mv(1, x, y, sz, sz, ax - vx, ay - vy);
            }
        }
        for (int l = 0; l < 2; l++) set_mvd(l, X, Y, 2, 2, 0, 0);
    }
    return 1;
}
static int read_ref(int l, int b8) {
    if (sl.nr[l] < 2) return 0;
    if (!cp->cabac) { if (sl.nr[l] == 2) return (int)!u1(); u32 v = ue(); return v < (u32)sl.nr[l] ? (int)v : -1; }
    int X = (b8 & 1) * 2, Y = b8 & 2, a = nref(l, X - 1, Y) > 0, b = nref(l, X, Y - 1) > 0;
    if (a && (X ? dir8[mb] >> (b8 - 1) & 1 : dir8[mb - 1] >> (b8 + 1) & 1)) a = 0;
    if (b && (Y ? dir8[mb] >> (b8 - 2) & 1 : dir8[mb - mw] >> (b8 + 2) & 1)) b = 0;
    int c = a + 2 * b, r = 0; while (dec(54 + c)) { r++; c = (c >> 2) + 4; if (r >= sl.nr[l]) return -1; } return r;
}
static int read_mvd(int l, int bx, int by, int k) {
    if (!cp->cabac) return clip3(-9000, 9000, se());
    const u8 *p = mvd[l] + ((my * 4 + by) * mw * 4 + mx * 4 + bx) * 2 + k; int s = 0; if (bx || avA) s += p[-2]; if (by || avB) s += p[-mw * 8];
    int b = k ? 47 : 40; if (!dec(b + (s > 2) + (s > 32))) return 0;
    int v = 1, c = b + 3; while (v < 9 && dec(c)) { if (v < 4) c++; v++; }
    if (v == 9) { int e = 3; while (byp()) { v += 1 << e; if (++e > 20) return 0; } while (e--) v += byp() << e; }
    return byp() ? -v : v;
}
static void read_mv(int l, int bx, int by, int w, int h, int ref, int shape) {
    int px, py; mvpred(l, bx, by, w, ref, shape, &px, &py); int dx = read_mvd(l, bx, by, 0), dy = read_mvd(l, bx, by, 1);
    set_mv(l, bx, by, w, h, px + dx, py + dy); set_mvd(l, bx, by, w, h, dx, dy);
}

/* ---------------- one macroblock ---------------- */
static int damaged(void) { return fail("a damaged picture"); }
static int cabac_intra_type(int c, int isl) {
    if (isl) { int k = (avA && !(typ[mb - 1] & (T_I4 | T_I8))) + (avB && !(typ[mb - mw] & (T_I4 | T_I8))); if (!dec(c + k)) return 0; c += 2; } else if (!dec(c)) return 0;
    if (term()) return 25;
    int t = 1 + 12 * dec(c + 1); if (dec(c + 2)) t += 4 + 4 * dec(c + 2 + isl); t += 2 * dec(c + 3 + isl); t += dec(c + 3 + 2 * isl); return t;
}
static void set_qp(int q) { qpy = q; for (int c = 0; c < 2; c++) qpc[c] = cqpt[clip3(0, 51, q + cp->cqo[c])]; }
static int pcm(void) {
    if (cp->cabac) { u32 pos = (u32)(cq - cbase) * 8 - (u32)cn; bp = cbase; bi = pos; }
    bi = (bi + 7) & ~7u; if (bi + 384 * 8 > bn) return damaged();
    const u8 *p = bp + bi / 8; for (int y = 0; y < 16; y++, p += 16) memcpy(cur->y + (my * 16 + y) * ys + mx * 16, p, 16);
    for (int y = 0; y < 8; y++, p += 8) memcpy(cur->u + (my * 8 + y) * cst + mx * 8, p, 8);
    for (int y = 0; y < 8; y++, p += 8) memcpy(cur->v + (my * 8 + y) * cst + mx * 8, p, 8);
    bi += 384 * 8; if (cp->cabac) { cbase = bp + bi / 8; cabac_start(); bn -= 0; }
    memset(nnz + mb * 24, 16, 24); cbfdc[mb] = 7; cbpm[mb] = 0x2F; qpm[mb] = 0; last_dqp = 0; return 1;
}
static void no_motion(void) { for (int l = 0; l < 2; l++) { for (int k = 0; k < 4; k++) set_ref(l, k, -1); set_mv(l, 0, 0, 4, 4, 0, 0); set_mvd(l, 0, 0, 4, 4, 0, 0); } }
static void start_mb(void) {
    mx = mb % mw; my = mb / mw; avA = mx && slm[mb - 1] == slnum; avB = my && slm[mb - mw] == slnum; avC = my && mx < mw - 1 && slm[mb - mw + 1] == slnum; avD = mx && my && slm[mb - mw - 1] == slnum;
    slm[mb] = slnum; slp[mb] = (u8)sl.sp; cbfdc[mb] = 0; cbpm[mb] = 0; cpmode[mb] = 0; t8m[mb] = 0; dir8[mb] = 0; qpm[mb] = (s8)qpy; memset(ipm + mb * 16, 2, 16);
}
static int skip_mb(void) {
    start_mb(); mtype = typ[mb] = T_SKIP | T_INTER | (sl.type == 1 ? T_DIR : 0); memset(nnz + mb * 24, 0, 24); last_dqp = 0;
    if (sl.type == 1) { dir8[mb] = 15; for (int l = 0; l < 2; l++) set_mvd(l, 0, 0, 4, 4, 0, 0); if (!direct(15)) return damaged(); }
    else {
        int px = 0, py = 0, a = nref(0, -1, 0), b = nref(0, 0, -1);
        for (int k = 0; k < 4; k++) { set_ref(0, k, 0); set_ref(1, k, -1); } set_mv(1, 0, 0, 4, 4, 0, 0); for (int l = 0; l < 2; l++) set_mvd(l, 0, 0, 4, 4, 0, 0);
        if (a != -2 && b != -2 && !(a == 0 && !mvw(nmv(0, -1, 0), 0)) && !(b == 0 && !mvw(nmv(0, 0, -1), 0))) mvpred(0, 0, 0, 4, 0, 0, &px, &py);
        set_mv(0, 0, 0, 4, 4, px, py);
    }
    return inter_pred() ? 1 : damaged();
}
static int read_cbp(void) {
    if (!cp->cabac) { u32 v = ue(); if (v > 47) return -1; return mtype & T_INTRA ? cbp_intra[v] : cbp_inter[v]; }
    int r = 0; int ca = avA ? cbpm[mb - 1] : 0x0F, cb = avB ? cbpm[mb - mw] : 0x0F;
    for (int k = 0; k < 4; k++) { int a = k & 1 ? r >> (k - 1) & 1 : ca >> (k + 1) & 1, b = k & 2 ? r >> (k - 2) & 1 : cb >> (k + 2) & 1; r |= dec(73 + !a + 2 * !b) << k; }
    int a = avA ? ca >> 4 : 0, b = avB ? cb >> 4 : 0; if (dec(77 + (a != 0) + 2 * (b != 0))) r |= (1 + dec(81 + (a == 2) + 2 * (b == 2))) << 4; return r;
}
static int one_mb(void) {
    start_mb(); int t, B = sl.type == 1, P_ = sl.type == 0, cab = cp->cabac, it = -1, i16m = 0, cbp = -1, cc; int allow8 = 1;
    if (cab) {
        if (sl.type == 2) it = cabac_intra_type(3, 1), t = 0;
        else if (P_) { if (!dec(14)) t = !dec(15) ? 3 * dec(16) : 2 - dec(17); else { t = 0; it = cabac_intra_type(17, 0); } }
        else { int c = (avA && !(typ[mb - 1] & T_DIR)) + (avB && !(typ[mb - mw] & T_DIR));
            if (!dec(27 + c)) t = 0; else if (!dec(30)) t = 1 + dec(32);
            else { int b = dec(31) << 3; b |= dec(32) << 2; b |= dec(32) << 1; b |= dec(32); if (b < 8) t = b + 3; else if (b == 13) { t = 0; it = cabac_intra_type(32, 0); } else if (b == 14) t = 11; else if (b == 15) t = 22; else t = (b << 1 | dec(32)) - 4; } }
    } else { u32 v = ue(); if (v > 60) return damaged(); t = (int)v; if (sl.type == 2) { it = t; t = 0; } else if (P_) { if (t >= 5) { it = t - 5; t = 0; } } else if (t >= 23) { it = t - 23; t = 0; } if (it > 25 || (P_ && it < 0 && t == 4)) { if (it > 25) return damaged(); } }
    if (it >= 0) {
        no_motion();
        if (it == 25) { mtype = typ[mb] = T_PCM; return pcm(); }
        if (!it) { mtype = T_I4; if (cp->t8 && (cab ? dec(399 + (avA && t8m[mb - 1]) + (avB && t8m[mb - mw])) : (int)u1())) { mtype = T_I8; t8m[mb] = 1; } }
        else { mtype = T_I16; i16m = (it - 1) & 3; cbp = ((it - 1) / 4 % 3) << 4 | (it > 12 ? 15 : 0); }
        typ[mb] = (u8)mtype; s8 *im = ipm + mb * 16;
        if (!it) for (int i = 0; i < 16; i += mtype == T_I8 ? 4 : 1) {
            int x = bx4[i], y = by4[i], a, b, na = 0;
            if (x) a = im[y * 4 + x - 1]; else if (!avA || (cp->cip && (typ[mb - 1] & T_INTER))) { na = 1; a = 2; } else a = ipm[(mb - 1) * 16 + y * 4 + 3];
            if (y) b = im[(y - 1) * 4 + x]; else if (!avB || (cp->cip && (typ[mb - mw] & T_INTER))) { na = 1; b = 2; } else b = ipm[(mb - mw) * 16 + 12 + x];
            int m = na ? 2 : a < b ? a : b; if (!(cab ? dec(68) : (int)u1())) { int r; if (cab) { r = dec(69); r |= dec(69) << 1; r |= dec(69) << 2; } else r = (int)u(3); m = r < m ? r : r + 1; }
            im[y * 4 + x] = (s8)m; if (mtype == T_I8) im[y * 4 + x + 1] = im[y * 4 + x + 4] = im[y * 4 + x + 5] = (s8)m;
        }
        if (cab) { cc = 0; if (dec(64 + (avA && cpmode[mb - 1]) + (avB && cpmode[mb - mw]))) { cc = 1; if (dec(67)) { cc = 2; if (dec(67)) cc = 3; } } } else { u32 v = ue(); if (v > 3) return damaged(); cc = (int)v; }
        cpmode[mb] = (u8)cc;
    } else {
        mtype = T_INTER;
        if (B && t == 0) { mtype |= T_DIR; dir8[mb] = 15; if (!direct(15)) return damaged(); allow8 = cs->inf8; }
        else if ((P_ && (t == 3 || t == 4)) || (B && t == 22)) {
            static const u8 subl[13] = { 0, 1, 2, 3, 1, 1, 2, 2, 3, 3, 1, 2, 3 }, subs[13] = { 0, 0, 0, 0, 1, 2, 1, 2, 1, 2, 3, 3, 3 };   /* lists used; shape: 0 8x8, 1 8x4, 2 4x8, 3 4x4 */
            int dm = 0, ls[4], sh[4];
            for (int k = 0; k < 4; k++) {
                int s;
                if (P_) { if (cab) s = dec(21) ? 0 : !dec(22) ? 1 : dec(23) ? 2 : 3; else { u32 v = ue(); if (v > 3) return damaged(); s = (int)v; } ls[k] = 1; sh[k] = s; }
                else {
                    if (cab) { if (!dec(36)) s = 0; else if (!dec(37)) s = 1 + dec(39); else { s = 3; if (dec(38)) { if (dec(39)) { s = 11 + dec(39); goto have; } s += 4; } s += 2 * dec(39); s += dec(39); } have:; } else { u32 v = ue(); if (v > 12) return damaged(); s = (int)v; }
                    if (!s) { dm |= 1 << k; if (!cs->inf8) allow8 = 0; } ls[k] = subl[s]; sh[k] = subs[s];
                }
                if (sh[k]) allow8 = 0;
            }
            dir8[mb] = (u8)dm; if (dm) { for (int l = 0; l < 2; l++) for (int k = 0; k < 4; k++) if (!(dm >> k & 1)) set_ref(l, k, -1); if (!direct(dm)) return damaged(); }
            static int rf[2][4];
            for (int l = 0; l < 2; l++) for (int k = 0; k < 4; k++) if (!(dm >> k & 1)) { int r = -1; if (ls[k] >> l & 1) { r = P_ && t == 4 ? 0 : read_ref(l, k); if (r < 0) return damaged(); } rf[l][k] = r; set_ref(l, k, r); }
            for (int l = 0; l < 2; l++) for (int k = 0; k < 4; k++) if (!(dm >> k & 1)) {
                int X = (k & 1) * 2, Y = k & 2, r = rf[l][k]; if (r < 0) { set_mv(l, X, Y, 2, 2, 0, 0); set_mvd(l, X, Y, 2, 2, 0, 0); continue; }
                switch (sh[k]) { case 0: read_mv(l, X, Y, 2, 2, r, 0); break; case 1: read_mv(l, X, Y, 2, 1, r, 0); read_mv(l, X, Y + 1, 2, 1, r, 0); break; case 2: read_mv(l, X, Y, 1, 2, r, 0); read_mv(l, X + 1, Y, 1, 2, r, 0); break;
                default: for (int i = 0; i < 4; i++) read_mv(l, X + (i & 1), Y + (i >> 1), 1, 1, r, 0); }
            }
        } else {
            /* B: 1-3 whole; then pairs. lists of the first and second part */
            static const u8 b0[22] = { 0, 1, 2, 3, 1, 1, 2, 2, 1, 1, 2, 2, 1, 1, 2, 2, 3, 3, 3, 3, 3, 3 }, b1[22] = { 0, 0, 0, 0, 1, 1, 2, 2, 2, 2, 1, 1, 3, 3, 3, 3, 1, 1, 2, 2, 3, 3 };
            int shp, l0, l1; if (P_) { shp = t; l0 = l1 = 1; } else { if (t > 21) return damaged(); shp = t < 4 ? 0 : t & 1 ? 2 : 1; l0 = b0[t]; l1 = b1[t]; }
            int np = shp ? 2 : 1, rf[2][2]; int lp[2] = { l0, l1 };
            for (int l = 0; l < 2; l++) for (int k = 0; k < 4; k++) set_ref(l, k, -1);
            for (int l = 0; l < 2; l++) for (int k = 0; k < np; k++) { int r = -1, b8 = !k ? 0 : shp == 1 ? 2 : 1; if (lp[k] >> l & 1) { r = read_ref(l, b8); if (r < 0) return damaged(); } rf[l][k] = r;
                if (!shp) { for (int q = 0; q < 4; q++) set_ref(l, q, r); } else { set_ref(l, b8, r); set_ref(l, b8 + (shp == 1 ? 1 : 2), r); } }
            for (int l = 0; l < 2; l++) for (int k = 0; k < np; k++) { int X = k && shp == 2 ? 2 : 0, Y = k && shp == 1 ? 2 : 0, w = shp == 2 ? 2 : 4, h = shp == 1 ? 2 : 4;
                if (rf[l][k] < 0) { set_mv(l, X, Y, w, h, 0, 0); set_mvd(l, X, Y, w, h, 0, 0); } else read_mv(l, X, Y, w, h, rf[l][k], !shp ? 0 : shp == 1 ? 1 + k : 3 + k); }
        }
        typ[mb] = (u8)mtype; if (!inter_pred()) return damaged();
    }
    if (cbp < 0) {
        cbp = read_cbp(); if (cbp < 0) return damaged();
        if ((cbp & 15) && cp->t8 && (mtype & T_INTER) && allow8) t8m[mb] = (u8)(cab ? dec(399 + (avA && t8m[mb - 1]) + (avB && t8m[mb - mw])) : (int)u1());
    }
    cbpm[mb] = (u8)cbp; has = 0;
    if (cbp || (mtype & T_I16)) {
        int d; if (cab) { int c = last_dqp != 0, v = 0; while (dec(60 + c)) { c = 2 + (c >> 1); if (++v > 104) return damaged(); } d = v & 1 ? (v + 1) >> 1 : -(v >> 1); } else d = se();
        last_dqp = d; if (d < -26 || d > 25) return damaged(); set_qp((qpy + d + 52) % 52); qpm[mb] = (s8)qpy;
        if (mtype & T_I16) memset(dcl, 0, sizeof dcl); memset(dcc, 0, sizeof dcc);
        if (!luma_blocks(cbp & 15) || !chroma_blocks(cbp >> 4)) { memset(co, 0, sizeof co); return damaged(); }
    } else { last_dqp = 0; memset(nnz + mb * 24, 0, 24); }

    /* put it together */
    u8 *dy = cur->y + my * 16 * ys + mx * 16, *d_[2] = { cur->u + my * 8 * cst + mx * 8, cur->v + my * 8 * cst + mx * 8 }; int ok = 1;
    if (mtype & T_INTRA) {
        int L = avA, T = avB, TR = avC, TL = avD;
        if (cp->cip) { L = L && !(typ[mb - 1] & T_INTER); T = T && !(typ[mb - mw] & T_INTER); TR = TR && !(typ[mb - mw + 1] & T_INTER); TL = TL && !(typ[mb - mw - 1] & T_INTER); }
        const s8 *im = ipm + mb * 16;
        if (mtype & T_I16) { ok = pred16(dy, ys, i16m, L, T, TL); }
        else if (mtype & T_I8) for (int k = 0; k < 4 && ok; k++) { int x = k & 1, y = k >> 1; u8 *d = dy + y * 8 * ys + x * 8; ok = pred8(d, ys, im[y * 8 + x * 2], x || L, y || T, k == 0 ? T : k == 1 ? TR : k == 2, k == 0 ? TL : k == 1 ? T : k == 2 ? L : 1); if (ok && (has >> (k * 4) & 1)) { add8(d, ys, co + k * 64); has &= ~(1u << (k * 4)); } }
        else for (int k = 0; k < 16 && ok; k++) {
            int x = bx4[k], y = by4[k], tr = !y ? (x < 3 ? T : TR) : x < 3 && bidx(x + 1, y - 1) < k; u8 *d = dy + y * 4 * ys + x * 4;
            ok = pred4(d, ys, im[y * 4 + x], x || L, y || T, tr, x && y ? 1 : x ? T : y ? L : TL); if (ok && (has >> k & 1)) { add4(d, ys, co + k * 16); has &= ~(1u << k); } }
        for (int c = 0; c < 2 && ok; c++) ok = predc(d_[c], cst, cpmode[mb], L, T, TL);
        if (!ok) { memset(co, 0, sizeof co); return damaged(); }
    }
    if (has & 0xFFFF) { if (t8m[mb]) { for (int k = 0; k < 4; k++) if (has >> (k * 4) & 1) add8(dy + (k >> 1) * 8 * ys + (k & 1) * 8, ys, co + k * 64); } else for (int k = 0; k < 16; k++) if (has >> k & 1) add4(dy + by4[k] * 4 * ys + bx4[k] * 4, ys, co + k * 16); }
    if (has >> 16) for (int c = 0; c < 2; c++) for (int k = 0; k < 4; k++) if (has >> (16 + c * 4 + k) & 1) add4(d_[c] + (k >> 1) * 4 * cst + (k & 1) * 4, cst, co + 256 + c * 64 + k * 16);
    return 1;
}

static int quick;                            /* late: pictures nothing else needs go without deblocking */
/* ---------------- deblocking ---------------- */
INL int absd(int a, int b) { a -= b; return a < 0 ? -a : a; }
static void edge_l(u8 *p, int a, int al, int s, int bs, int qp, const SlP *q) {     /* 4 samples along (s), across a */
    (void)al; int ia = clip3(0, 51, qp + q->a), ib = clip3(0, 51, qp + q->b), A = alpha_tab[ia], B = beta_tab[ib]; if (!A || !B) return;
    int tc0 = bs < 4 ? tc0_tab[ia * 3 + bs - 1] : 0;
    for (int i = 0; i < 4; i++, p += s) {
        int p0 = p[-a], p1 = p[-2 * a], q0 = p[0], q1 = p[a]; if (absd(p0, q0) >= A || absd(p1, p0) >= B || absd(q1, q0) >= B) continue;
        int p2 = p[-3 * a], q2 = p[2 * a], ap = absd(p2, p0) < B, aq = absd(q2, q0) < B;
        if (bs < 4) {
            int tc = tc0 + ap + aq, d = clip3(-tc, tc, (((q0 - p0) * 4) + (p1 - q1) + 4) >> 3);
            if (ap) p[-2 * a] = (u8)(p1 + clip3(-tc0, tc0, (p2 + ((p0 + q0 + 1) >> 1) - 2 * p1) >> 1)); if (aq) p[a] = (u8)(q1 + clip3(-tc0, tc0, (q2 + ((p0 + q0 + 1) >> 1) - 2 * q1) >> 1));
            p[-a] = c8(p0 + d); p[0] = c8(q0 - d);
        } else {
            int sm = absd(p0, q0) < (A >> 2) + 2;
            if (sm && ap) { int p3 = p[-4 * a]; p[-a] = (u8)((p2 + 2 * p1 + 2 * p0 + 2 * q0 + q1 + 4) >> 3); p[-2 * a] = (u8)((p2 + p1 + p0 + q0 + 2) >> 2); p[-3 * a] = (u8)((2 * p3 + 3 * p2 + p1 + p0 + q0 + 4) >> 3); } else p[-a] = (u8)((2 * p1 + p0 + q1 + 2) >> 2);
            if (sm && aq) { int q3 = p[3 * a]; p[0] = (u8)((p1 + 2 * p0 + 2 * q0 + 2 * q1 + q2 + 4) >> 3); p[a] = (u8)((p0 + q0 + q1 + q2 + 2) >> 2); p[2 * a] = (u8)((2 * q3 + 3 * q2 + q1 + q0 + p0 + 4) >> 3); } else p[0] = (u8)((2 * q1 + q0 + p1 + 2) >> 2);
        }
    }
}
static void edge_c(u8 *p, int a, int s, int bs, int qp, const SlP *q) {               /* 2 samples */
    int ia = clip3(0, 51, qp + q->a), ib = clip3(0, 51, qp + q->b), A = alpha_tab[ia], B = beta_tab[ib]; if (!A || !B) return;
    int tc = bs < 4 ? tc0_tab[ia * 3 + bs - 1] + 1 : 0;
    for (int i = 0; i < 2; i++, p += s) {
        int p0 = p[-a], p1 = p[-2 * a], q0 = p[0], q1 = p[a]; if (absd(p0, q0) >= A || absd(p1, p0) >= B || absd(q1, q0) >= B) continue;
        if (bs < 4) { int d = clip3(-tc, tc, (((q0 - p0) * 4) + (p1 - q1) + 4) >> 3); p[-a] = c8(p0 + d); p[0] = c8(q0 - d); } else { p[-a] = (u8)((2 * p1 + p0 + q1 + 2) >> 2); p[0] = (u8)((2 * q1 + q0 + p1 + 2) >> 2); }
    }
}
INL int mvfar(const s16 *a, const s16 *b) { return absd(a[0], b[0]) >= 4 || absd(a[1], b[1]) >= 4; }
static int motion_differs(int x, int y, int x2, int y2) {     /* 4x4 blocks in the picture */
    int i = (y * mw * 4 + x) * 2, j = (y2 * mw * 4 + x2) * 2, a = (y >> 1) * mw * 2 + (x >> 1), b = (y2 >> 1) * mw * 2 + (x2 >> 1);
    int a0 = cur->rid[0][a], a1 = cur->rid[1][a], b0 = cur->rid[0][b], b1 = cur->rid[1][b]; const s16 *m0 = cur->mv[0], *m1 = cur->mv[1];
    if (!((a0 == b0 && a1 == b1) || (a0 == b1 && a1 == b0))) return 1;
    if (a0 != a1) { if (a0 == b0) return (a0 >= 0 && mvfar(m0 + i, m0 + j)) || (a1 >= 0 && mvfar(m1 + i, m1 + j)); return (a0 >= 0 && mvfar(m0 + i, m1 + j)) || (a1 >= 0 && mvfar(m1 + i, m0 + j)); }
    if (a0 < 0) return 0;
    return (mvfar(m0 + i, m0 + j) || mvfar(m1 + i, m1 + j)) && (mvfar(m0 + i, m1 + j) || mvfar(m1 + i, m0 + j));
}
static u32 coded_bits(int m) { const u8 *z = nnz + m * 24; u32 r = 0; for (int i = 0; i < 16; i++) if (z[i]) r |= 1u << i; if (t8m[m]) { u32 q = 0; for (int k = 0; k < 4; k++) { u32 b = 0x33u << ((k & 1) * 2 + (k >> 1) * 8); if (r & b) q |= b; } r = q; } return r; }
static void deblock(void) {
    for (int m = 0; m < mw * mh; m++) {
        if (!slm[m]) continue;
        const SlP *q = &slps[slp[m]]; if (q->off == 1) continue;
        int X = m % mw, Y = m / mw, intra = typ[m] & T_INTRA, qp = qpm[m]; u32 nzm = coded_bits(m); u8 *y = cur->y + Y * 16 * ys + X * 16, *c[2] = { cur->u + Y * 8 * cst + X * 8, cur->v + Y * 8 * cst + X * 8 };
        int cqo[2] = { (s8)q->cqb, (s8)q->cqr }, still = !intra && uni[m];
        for (int dir = 0; dir < 2; dir++) for (int e = 0; e < 4; e++) {
            int n = m, qa = qp; u32 nn = nzm; int ni = intra;
            if (!e) { if (dir ? !Y : !X) continue; n = dir ? m - mw : m - 1; if (!slm[n] || (q->off == 2 && slm[n] != slm[m])) continue; nn = coded_bits(n); ni = typ[n] & T_INTRA; qa = (qp + qpm[n] + 1) >> 1; }
            else if (still && !nzm) break; else if (t8m[m] && (e & 1)) continue;
            int bs[4], any = 0, mot = -1;
            for (int i = 0; i < 4; i++) {
                int b;
                if (intra || ni) b = e ? 3 : 4;
                else { int x1 = dir ? i : e, y1 = dir ? e : i, x0 = dir ? i : (e ? e - 1 : 3), y0 = dir ? (e ? e - 1 : 3) : i;
                    if ((nzm >> (y1 * 4 + x1) & 1) || (nn >> (y0 * 4 + x0) & 1)) b = 2; else if (e && still) b = 0; else if (!e && mot >= 0 && still && uni[n]) b = mot; else mot = b = motion_differs(X * 4 + x1, Y * 4 + y1, X * 4 + (dir ? i : e - 1), Y * 4 + (dir ? e - 1 : i)); }
                bs[i] = b; any |= b;
            }
            if (!any) continue;
            int a = dir ? ys : 1, s = dir ? 1 : ys; u8 *p = y + e * 4 * a; for (int i = 0; i < 4; i++) if (bs[i]) edge_l(p + i * 4 * s, a, 0, s, bs[i], qa, q);
            if (!(e & 1)) for (int k = 0; k < 2; k++) { int qc = cqpt[clip3(0, 51, qp + cqo[k])]; if (!e) qc = (qc + cqpt[clip3(0, 51, qpm[n] + cqo[k])] + 1) >> 1;
                int ca = dir ? cst : 1, cs_ = dir ? 1 : cst; u8 *w = c[k] + e * 2 * ca; for (int i = 0; i < 4; i++) if (bs[i]) edge_c(w + i * 2 * cs_, ca, cs_, bs[i], qc, q); }
        }
    }
}

/* ---------------- pictures kept for others ---------------- */
static int pic_num(const Frame *f, int mask) { return f->num > sl.num ? f->num - mask : f->num; }
static void slide(void) { int n = 0, k = -1, b = 0x7FFFFFFF; int mask = 1 << cs->log2num; for (int i = 0; i < nfr; i++) if (fr[i].ref && &fr[i] != cur) { n++; if (fr[i].ref == 1 && pic_num(&fr[i], mask) < b) { b = pic_num(&fr[i], mask); k = i; } } if (n >= (cs->nref ? cs->nref : 1) && k >= 0) fr[k].ref = 0; }
static void mark(void) {
    if (!sl.refidc) return;
    if (sl.idc == 5) { for (int i = 0; i < nfr; i++) if (&fr[i] != cur) fr[i].ref = 0; cur->ref = sl.ltidr ? 2 : 1; cur->lt = 0; return; }
    int mask = 1 << cs->log2num, lng = 0;
    if (!sl.adaptive) slide();
    else for (int k = 0; k < sl.nmmco; k++) {
        u32 a = sl.mm[k].a, b = sl.mm[k].b; int pn = sl.num - (int)(a + 1);
        switch (sl.mm[k].op) {
        case 1: for (int i = 0; i < nfr; i++) if (fr[i].ref == 1 && &fr[i] != cur && pic_num(&fr[i], mask) == pn) fr[i].ref = 0; break;
        case 2: for (int i = 0; i < nfr; i++) if (fr[i].ref == 2 && fr[i].lt == (int)a) fr[i].ref = 0; break;
        case 3: for (int i = 0; i < nfr; i++) if (fr[i].ref == 2 && fr[i].lt == (int)b) fr[i].ref = 0; for (int i = 0; i < nfr; i++) if (fr[i].ref == 1 && &fr[i] != cur && pic_num(&fr[i], mask) == pn) { fr[i].ref = 2; fr[i].lt = (int)b; } break;
        case 4: for (int i = 0; i < nfr; i++) if (fr[i].ref == 2 && fr[i].lt >= (int)a) fr[i].ref = 0; break;
        case 5: for (int i = 0; i < nfr; i++) if (&fr[i] != cur) fr[i].ref = 0; prev5 = 1; break;
        case 6: for (int i = 0; i < nfr; i++) if (fr[i].ref == 2 && fr[i].lt == (int)a) fr[i].ref = 0; cur->lt = (int)a; lng = 1; break;
        }
    }
    cur->ref = lng ? 2 : 1;
    int n = 0; for (int i = 0; i < nfr; i++) n += fr[i].ref != 0; if (n > (cs->nref ? cs->nref : 1)) { u8 r = cur->ref; cur->ref = 0; slide(); cur->ref = r; }
    if (prev5) { cur->num = 0; cur->poc = 0; sl.num = 0; }
}
static int free_frame(void) {
    for (;;) {
        for (int i = 0; i < nfr; i++) if (!fr[i].ref && !fr[i].wait && i != shown) return i;
        int k = -1; for (int i = 0; i < nfr; i++) if (fr[i].wait && !fr[i].ref && i != shown && (k < 0 || fr[i].pts < fr[k].pts)) k = i;
        if (k < 0) for (int i = 0; i < nfr; i++) if (i != shown && (k < 0 || fr[i].poc < fr[k].poc)) k = i;
        if (k < 0) return 0;
        fr[k].wait = 0; fr[k].ref = 0;
    }
}
static void finish(void) {
    if (!cur) return;
    if (mb_done < mw * mh) {                                   /* some of it is missing: from the picture before */
        cur_bad = 1; Frame *o = 0; for (int i = 0; i < nfr; i++) if (&fr[i] != cur && fr[i].ref && (!o || absd(fr[i].poc, cur->poc) < absd(o->poc, cur->poc))) o = &fr[i];
        for (int m = 0; m < mw * mh; m++) if (!slm[m]) { int X = m % mw, Y = m / mw; mb = m; mx = X; my = Y; typ[m] = T_SKIP | T_INTER; no_motion();
            if (o) { for (int y = 0; y < 16; y++) memcpy(cur->y + (Y * 16 + y) * ys + X * 16, o->y + (Y * 16 + y) * ys + X * 16, 16); for (int y = 0; y < 8; y++) { memcpy(cur->u + (Y * 8 + y) * cst + X * 8, o->u + (Y * 8 + y) * cst + X * 8, 8); memcpy(cur->v + (Y * 8 + y) * cst + X * 8, o->v + (Y * 8 + y) * cst + X * 8, 8); } } }
    }
    if (!(quick && !sl.refidc)) deblock();
    mark(); cur->wait = 1; cur = 0;
}

/* ---------------- a slice ---------------- */
static s32 poc_of(u32 lsb, int dbot, int d0) {
    int maxnum = 1 << cs->log2num, off; (void)dbot;
    if (cs->poctype == 0) {
        if (sl.idc == 5) prevpocmsb = prevpoclsb = 0; else if (prev5) { prevpocmsb = 0; prevpoclsb = 0; }
        int mx_ = 1 << cs->log2poc, l = (int)lsb, msb = prevpocmsb; if (l < prevpoclsb && prevpoclsb - l >= mx_ / 2) msb += mx_; else if (l > prevpoclsb && l - prevpoclsb > mx_ / 2) msb -= mx_;
        if (sl.refidc) { prevpocmsb = msb; prevpoclsb = l; } int t = (int)((u32)msb + (u32)l), b = (int)((u32)t + (u32)dbot); return t < b ? t : b;
    }
    if (sl.idc == 5) off = 0; else { int po = prev5 ? 0 : prevoff, pn = prev5 ? 0 : prevnum; off = pn > sl.num ? (int)((u32)po + (u32)maxnum) : po; }
    prevoff = off; int n = (int)((u32)off + (u32)sl.num);
    if (cs->poctype == 2) return sl.idc == 5 ? 0 : sl.refidc ? (int)(2u * (u32)n) : (int)(2u * (u32)n - 1);
    if (!cs->ncyc) n = 0;
    if (!sl.refidc && n > 0) n--;
    u32 e = 0; if (n > 0) { int c = (n - 1) / cs->ncyc, k = (n - 1) % cs->ncyc; e = (u32)c * (u32)cs->sumcyc; for (int i = 0; i <= k; i++) e += (u32)cs->cyc[i]; }
    if (!sl.refidc) e += (u32)cs->offnon; int t = (int)(e + (u32)d0), b = (int)((u32)t + (u32)cs->offtb + (u32)dbot); return t < b ? t : b;
}
static void sort_in(s8 *l, int *n, int i, int key, int *keys) { int k = (*n)++; while (k && keys[k - 1] > key) { keys[k] = keys[k - 1]; l[k] = l[k - 1]; k--; } keys[k] = key; l[k] = (s8)i; }
static int build_lists(void) {
    int mask = 1 << cs->log2num, k[NFRAME + 1], n; memset(rl, -1, sizeof rl); s8 t[NFRAME + 8], lt[NFRAME]; int nl = 0;
    for (int i = 0; i < nfr; i++) if (fr[i].ref == 2 && &fr[i] != cur) sort_in(lt, &nl, i, fr[i].lt, k);
    int cnt = 0;
    if (sl.type == 0) { n = 0; for (int i = 0; i < nfr; i++) if (fr[i].ref == 1 && &fr[i] != cur) sort_in(t, &n, i, -pic_num(&fr[i], mask), k); for (int i = 0; i < nl; i++) t[n++] = lt[i]; cnt = n; for (int i = 0; i < n && i < 32; i++) rl[0][i] = t[i]; }
    else for (int l = 0; l < 2; l++) {
        n = 0; for (int i = 0; i < nfr; i++) if (fr[i].ref == 1 && &fr[i] != cur) { int d = fr[i].poc - cur->poc, before = d < 0; sort_in(t, &n, i, before == !l ? abs_(d) : 0x20000000 + (abs_(d) & 0x1FFFFFFF), k); }
        for (int i = 0; i < nl; i++) t[n++] = lt[i]; cnt = n; for (int i = 0; i < n && i < 32; i++) rl[l][i] = t[i];
        if (l && n > 1 && !mem_cmp((const char *)rl[0], (const char *)rl[1], n)) { s8 q = rl[1][0]; rl[1][0] = rl[1][1]; rl[1][1] = q; }
    }
    if (!cnt) return 0;
    for (int l = 0; l < (sl.type == 1 ? 2 : 1); l++) {
        for (int i = sl.nr[l]; i < 33; i++) rl[l][i] = -1;
        if (!u1()) continue;
        int pn = sl.num, at = 0;
        for (int g = 0; g < 67; g++) {
            u32 op = ue(); if (op == 3) break; if (op > 3 || at >= sl.nr[l]) return 0; u32 v = ue(); int f = -1;
            if (op < 2) { pn += op ? (int)(v + 1) : -(int)(v + 1); if (pn < 0) pn += mask; if (pn >= mask) pn -= mask; int want = pn > sl.num ? pn - mask : pn; for (int i = 0; i < nfr; i++) if (fr[i].ref == 1 && &fr[i] != cur && pic_num(&fr[i], mask) == want) f = i; }
            else for (int i = 0; i < nfr; i++) if (fr[i].ref == 2 && fr[i].lt == (int)v) f = i;
            if (f < 0) { f = rl[l][at]; if (f < 0) return 0; }                                                              /* missing: something, rather than nothing */
            s8 old[34]; memcpy(old, rl[l], 33); int w = at + 1; for (int i = at; i < sl.nr[l]; i++) if (old[i] != f && w < 33) rl[l][w++] = old[i]; rl[l][at++] = (s8)f; rl[l][sl.nr[l]] = -1; for (int i = sl.nr[l]; i < 33; i++) rl[l][i] = -1;
        }
    }
    for (int l = 0; l < (sl.type == 1 ? 2 : 1); l++) for (int i = 0; i < sl.nr[l]; i++) if (rl[l][i] < 0) rl[l][i] = rl[l][0];
    return rl[0][0] >= 0 && (sl.type != 1 || rl[1][0] >= 0);
}
static int dist(int p0, int p1, int *d) { int tb = clip3(-128, 127, cur->poc - p0), td = clip3(-128, 127, p1 - p0); if (!td) return 0; int tx = (16384 + abs_(td / 2)) / td; *d = clip3(-1024, 1023, (tb * tx + 32) >> 6); return 1; }
static int slice(int idc, int refidc, u32 pts, int skipb) {      /* 1 ok, 2 left out, 0 error */
    u32 first = ue(), ty = ue(), pid = ue(); if (ty > 9 || pid > 63 || !pps[pid].ok) return fail("a damaged picture"); ty %= 5; if (ty > 2) return fail("a kind of picture Halcyon can't read");
    Pps *p = &pps[pid]; if (!sps[p->sps].ok) return fail("a damaged picture");
    if (first && !cur) return cur_bad ? 0 : 2;
    if (!first) { finish(); if (!have_key && ty != 2) return fail("waiting for a key picture"); if (!setup(p->sps)) return 0; }
    else if (cur_sps != p->sps) return damaged();
    if (first >= (u32)(mw * mh)) return damaged();
    sl.type = (int)ty; sl.idc = idc; sl.refidc = refidc; sl.num = (int)u(cs->log2num); if (idc == 5) ue();
    u32 lsb = 0; int db = 0, d0 = 0; if (!cs->poctype) { lsb = u(cs->log2poc); if (p->picpres) db = se(); } else if (cs->poctype == 1 && !cs->delta0) { d0 = se(); if (p->picpres) db = se(); }
    if (p->rpc) ue();
    if (!first) {
        s32 poc = poc_of(lsb, db, d0); prev5 = 0; prevnum = sl.num;
        if (skipb && !refidc) { cur_bad = 0; return 2; }
        if (idc == 5) clear_refs();
        curi = free_frame(); cur = &fr[curi]; cur->ref = 0; cur->poc = poc; cur->num = sl.num; cur->pts = pts; mb_done = 0; slnum = 0; nslp = 0; cur_bad = 0; memset(slm, 0, (u32)(mw * mh) * 2); have_key = 1;
    }
    cp = p; sl.spatial = ty == 1 ? (int)u1() : 0; sl.nr[0] = p->nr[0]; sl.nr[1] = p->nr[1];
    if (ty != 2) { if (u1()) { u32 a = ue(); if (a > 31) return damaged(); sl.nr[0] = (int)a + 1; if (ty == 1) { a = ue(); if (a > 31) return damaged(); sl.nr[1] = (int)a + 1; } } if (ty == 0) sl.nr[1] = 0; if (!build_lists()) return fail("a picture it builds on is missing"); } else sl.nr[0] = sl.nr[1] = 0;
    sl.wt = 0;
    if ((p->wp && ty == 0) || (p->wbi == 1 && ty == 1)) {
        sl.wt = 1; sl.wl = ue(); sl.wc = ue(); if (sl.wl > 7 || sl.wc > 7) return damaged();
        for (int l = 0; l < (ty == 1 ? 2 : 1); l++) for (int i = 0; i < sl.nr[l]; i++) { s16 (*w)[2] = wgt[l][i]; w[0][0] = (s16)(1 << sl.wl); w[1][0] = w[2][0] = (s16)(1 << sl.wc); w[0][1] = w[1][1] = w[2][1] = 0; if (u1()) { w[0][0] = (s16)clip3(-128, 127, se()); w[0][1] = (s16)clip3(-128, 127, se()); } if (u1()) for (int c = 1; c < 3; c++) { w[c][0] = (s16)clip3(-128, 127, se()); w[c][1] = (s16)clip3(-128, 127, se()); } }
    }
    if (ty == 1) {
        if (p->wbi == 2) { sl.wt = 2; for (int a = 0; a < sl.nr[0]; a++) for (int b = 0; b < sl.nr[1]; b++) { const Frame *f = &fr[rl[0][a]], *g = &fr[rl[1][b]]; int d, w = 32; if (f->ref != 2 && g->ref != 2 && dist(f->poc, g->poc, &d)) { d >>= 2; if (d >= -64 && d <= 128) w = d; } imp[a][b] = (s16)w; } }
        if (!sl.spatial) { for (int i = 0; i < NFRAME; i++) colmap[i] = -1; for (int i = sl.nr[0] - 1; i >= 0; i--) { colmap[(int)rl[0][i]] = (s8)i; int d; dsf[i] = fr[rl[0][i]].ref != 2 && dist(fr[rl[0][i]].poc, fr[rl[1][0]].poc, &d) ? (s16)d : 9999; } }
    }
    sl.adaptive = sl.ltidr = sl.nmmco = 0;
    if (refidc) { if (idc == 5) { u1(); sl.ltidr = (int)u1(); } else if ((sl.adaptive = (int)u1())) for (;;) { u32 op = ue(); if (!op) break; if (op > 6 || sl.nmmco >= 64) return damaged(); sl.mm[sl.nmmco].op = (u8)op; if (op != 5) sl.mm[sl.nmmco].a = ue(); if (op == 3) sl.mm[sl.nmmco].b = ue(); sl.nmmco++; } }
    sl.cabac_idc = 0; if (p->cabac && ty != 2) { u32 v = ue(); if (v > 2) return damaged(); sl.cabac_idc = (int)v + 1; }
    int q = p->qp + se(); if (q < 0 || q > 51) return damaged(); set_qp(q);
    SlP sp = { 0, 0, 0, (u8)(s8)p->cqo[0], (u8)(s8)p->cqo[1] }; if (p->dbf) { u32 v = ue(); if (v > 2) return damaged(); sp.off = (s8)v; if (v != 1) { int a = se(), b = se(); if (a < -6 || a > 6 || b < -6 || b > 6) return damaged(); sp.a = (s8)(a * 2); sp.b = (s8)(b * 2); } }
    sl.sp = nslp < NSLICE ? nslp++ : NSLICE - 1; slps[sl.sp] = sp; slnum++; if (!slnum) slnum = 1; scales(p); last_dqp = 0;
    int all = mw * mh; mb = (int)first;
    if (p->cabac) {
        bi = (bi + 7) & ~7u; if (bi >= bn) return damaged(); cbase = bp + bi / 8; ce = bp + (bn + 7) / 8; cabac_ctx(qpy, sl.cabac_idc); cabac_start();
        for (; mb < all; mb++) {
            if (slm[mb]) return damaged();
            int sk = 0;
            if (ty != 2) { int X = mb % mw; int a = X && slm[mb - 1] == slnum && !(typ[mb - 1] & T_SKIP), b = mb >= mw && slm[mb - mw] == slnum && !(typ[mb - mw] & T_SKIP); sk = dec((ty == 1 ? 24 : 11) + a + b); }
            if (!(sk ? skip_mb() : one_mb())) { return 0; }
            mb_done++; if (cq > ce + 8) return damaged();
            if (term()) break;
        }
    } else for (; mb < all;) {
        if (ty != 2) { u32 r = ue(); if (r > (u32)(all - mb)) return damaged(); for (; r; r--, mb++) { if (slm[mb]) return damaged(); if (!skip_mb()) return 0; mb_done++; } if (!more_data()) break; if (mb >= all) break; }
        if (slm[mb]) return damaged(); if (!one_mb()) return 0; mb_done++; mb++; if (bi > bn) return damaged(); if (!more_data()) break;
    }
    return 1;
}
static int nal(const u8 *d, u32 n, u32 pts, int skipb) {
    static u8 small[4096 + 16]; if (n < 2) return 1;
    int type = d[0] & 31, refidc = d[0] >> 5 & 3; if (type != 1 && type != 5 && type != 7 && type != 8) return 1;
    u8 *o = small; u32 max = 4096; if (type == 1 || type == 5) { if (skipb && !refidc) { } if (cur_sps < 0 || !rbsp) { int id = -1; for (int i = 0; i < 64; i++) if (pps[i].ok) { id = pps[i].sps; break; } if (id < 0) return fail("no settings for the picture"); if (!setup(id)) return 0; } o = rbsp; max = rbsp_max; }
    u32 k = 0; int z = 0; for (u32 i = 1; i < n; i++) { if (z >= 2 && d[i] == 3) { z = 0; continue; } if (k >= max) return fail("a picture too big for its memory"); z = d[i] ? 0 : z + 1; o[k++] = d[i]; }
    memset(o + k, 0, 12); bp = o; bn = k * 8; bi = 0;
    if (type == 7) { read_sps(); return 1; } if (type == 8) { read_pps(); return 1; }
    /* the settings may have changed the memory: the data must survive setup() */
    { u32 sv = bi; ue(); ue(); u32 pid = ue(); bi = sv; if (pid < 64 && pps[pid].ok && !(cur_sps == pps[pid].sps && cs == &sps[pps[pid].sps])) { finish(); if (!setup(pps[pid].sps)) return 0; return nal(d, n, pts, skipb); } }
    return slice(type, refidc, pts, skipb);
}
int h264_config(const u8 *a, u32 n) {
    if (n < 7 || a[0] != 1) return fail("damaged settings"); nlen = (a[4] & 3) + 1; u32 i = 6; int c = a[5] & 31; err = "";
    for (int k = 0; k < 2; k++) { for (; c--;) { if (i + 2 > n) return fail("damaged settings"); u32 L = (u32)a[i] << 8 | a[i + 1]; i += 2; if (L > n - i) return fail("damaged settings"); nal(a + i, L, 0, 0); i += L; } if (!k) { if (i >= n) return fail("damaged settings"); c = a[i++]; } }
    for (int k = 0; k < 64; k++) if (pps[k].ok) return 1;
    if (!err[0]) err = "damaged settings"; return 0;
}
int h264_decode(const u8 *d, u32 n, u32 pts, int skipb) {
    quick = skipb >> 1 & 1; skipb &= 1;
    int r = 0, bad = 0; err = "";
    for (u32 i = 0; i + (u32)nlen < n;) { u32 L = 0; for (int k = 0; k < nlen; k++) L = L << 8 | d[i++]; if (L > n - i) { L = n - i; bad = 1; } int q = nal(d + i, L, pts, skipb); if (!q) bad = 1; else if ((d[i] & 31) == 1 || (d[i] & 31) == 5) r = q; i += L; if (skipb && r == 2) break; }
    if (cur) { finish(); return bad && !r ? 0 : 1; }
    return bad ? 0 : r;
}
int h264_show(u32 now, SparkFrame *f, u32 *pts) {
    int k = -1; for (int i = 0; i < nfr; i++) if (fr[i].wait && fr[i].pts <= now && (k < 0 || fr[i].pts > fr[k].pts)) k = i;
    if (k < 0) return 0;
    for (int i = 0; i < nfr; i++) if (fr[i].wait && fr[i].pts <= fr[k].pts) fr[i].wait = 0;
    shown = k; f->ystride = ys; f->cstride = cst; f->w = cur_w; f->h = cur_h; f->y = fr[k].y + cs->ct * ys + cs->cl; f->u = fr[k].u + cs->ct / 2 * cst + cs->cl / 2; f->v = fr[k].v + cs->ct / 2 * cst + cs->cl / 2; if (pts) *pts = fr[k].pts; return 1;
}
u32 h264_waiting(void) { u32 n = 0; for (int i = 0; i < nfr; i++) n += fr[i].wait; return n; }
