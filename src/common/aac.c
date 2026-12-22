/* AAC-LC decoder for ADTS streams (internet radio), written from ISO/IEC 13818-7 / 14496-3.
 * Single and paired channels, M/S and intensity stereo, noise substitution (PNS), pulses,
 * TNS, sine and KBD windows, all four window sequences. HE-AAC streams play their AAC-LC
 * core (no SBR: the top octave is missing, but it plays); HE-AACv2 plays in mono.
 * Not supported (the frame plays as silence): coupling channels, main/LTP profiles. */
#include "gfx.h"
#include "aac.h"
#include "aac_tables.h"

/* ---------------- maths ---------------- */
static float fabs_(float x) { return x < 0 ? -x : x; }
static double sin_(double x) {                         /* range-reduced Taylor series: fine for tables */
    const double PI = 3.14159265358979323846;
    while (x > PI) x -= 2 * PI; while (x < -PI) x += 2 * PI;
    int neg = 0; if (x < 0) { x = -x; neg = 1; } if (x > PI / 2) x = PI - x;
    double x2 = x * x, t = x, s = x;
    for (int i = 1; i < 12; i++) { t *= -x2 / ((2 * i) * (2 * i + 1)); s += t; }
    return neg ? -s : s;
}
static double cos_(double x) { return sin_(x + 1.57079632679489661923); }
static double sqrt_(double x) { if (x <= 0) return 0; double r = x > 1 ? x : 1; for (int i = 0; i < 60; i++) r = 0.5 * (r + x / r); return r; }
static double exp2q(int q) {                           /* 2^(q/4) */
    static const double f[4] = { 1.0, 1.18920711500272106672, 1.41421356237309504880, 1.68179283050742908606 };
    int e = q >> 2; double v = f[q & 3];
    while (e > 0) { v *= 2; e--; } while (e < 0) { v *= 0.5; e++; }
    return v;
}
static float pow43[8192 + 16];                          /* |q|^(4/3) */
static double cbrt_(double x) { if (x <= 0) return 0; double r = x > 1 ? x / 3 : 1; for (int i = 0; i < 80; i++) r = r - (r * r * r - x) / (3 * r * r); return r; }

/* ---------------- bit reader ---------------- */
typedef struct { const u8 *p; u32 n, pos; int bad; } Bits;
static u32 gb(Bits *b, int k) {
    u32 v = 0;
    for (int i = 0; i < k; i++) {
        if (b->pos >= b->n * 8) { b->bad = 1; return 0; }
        v = v << 1 | ((b->p[b->pos >> 3] >> (7 - (b->pos & 7))) & 1); b->pos++;
    }
    return v;
}
static int gb1(Bits *b) { return (int)gb(b, 1); }

/* ---------------- Huffman: a binary tree per codebook ---------------- */
typedef struct { s16 next[2]; } Node;                   /* >= 0: node index; < 0: -(symbol + 1) */
static Node tree_mem[6000]; static int tree_used;
static int sf_tree, cb_tree[11];
static int tree_build(const u32 *code32, const u16 *code16, const u8 *bits, int n) {
    int root = tree_used++; tree_mem[root].next[0] = tree_mem[root].next[1] = 0;
    for (int s = 0; s < n; s++) {
        u32 c = code32 ? code32[s] : code16[s]; int L = bits[s], node = root;
        for (int i = L - 1; i >= 0; i--) {
            int bit = (c >> i) & 1;
            if (!i) { tree_mem[node].next[bit] = (s16)-(s + 1); break; }
            int nx = tree_mem[node].next[bit];
            if (nx <= 0) { nx = tree_used++; tree_mem[nx].next[0] = tree_mem[nx].next[1] = 0; tree_mem[node].next[bit] = (s16)nx; }
            node = nx;
        }
    }
    return root;
}
static int huff(Bits *b, int root) {
    int node = root;
    for (int i = 0; i < 20; i++) {
        int nx = tree_mem[node].next[gb1(b)];
        if (nx < 0) return -nx - 1;
        if (nx == 0 || b->bad) { b->bad = 1; return 0; }
        node = nx;
    }
    b->bad = 1; return 0;
}

/* ---------------- windows and the IMDCT ---------------- */
static float sine_long[1024], sine_short[128], kbd_long[1024], kbd_short[128];
static float tw_pre_l[512 * 2], tw_post_l[512 * 2], tw_pre_s[64 * 2], tw_post_s[64 * 2], fft_l[256 * 2], fft_s[32 * 2];
static double bessel_i0(double x) { double s = 1, t = 1; for (int k = 1; k < 50; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; }
static void kbd(float *w, int n, double alpha) {         /* the rising half, n values */
    static double tmp[1025]; double sum = 0; const double PI = 3.14159265358979323846;
    for (int i = 0; i <= n; i++) { double r = (4.0 * i / (2 * n)) - 1.0; tmp[i] = bessel_i0(PI * alpha * sqrt_(1.0 - r * r)); }
    double total = 0; for (int i = 0; i <= n; i++) total += tmp[i];
    for (int i = 0; i < n; i++) { sum += tmp[i]; w[i] = (float)sqrt_(sum / total); }
}
static void twiddles(float *pre, float *post, float *ft, int M) {   /* DCT-IV of size M through an M/2 FFT */
    const double PI = 3.14159265358979323846;
    for (int k = 0; k < M / 2; k++) {
        double a = -PI * (4 * k + 1) / (4.0 * M); pre[2 * k] = (float)cos_(a); pre[2 * k + 1] = (float)sin_(a);
        double c = -PI * k / M; post[2 * k] = (float)cos_(c); post[2 * k + 1] = (float)sin_(c);
    }
    for (int k = 0; k < M / 4; k++) { double a = -2 * PI * k / (M / 2); ft[2 * k] = (float)cos_(a); ft[2 * k + 1] = (float)sin_(a); }
}
static void fft(float *z, int n, const float *tw) {      /* in place, complex, forward */
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit;
        if (i < j) { float t = z[2 * i]; z[2 * i] = z[2 * j]; z[2 * j] = t; t = z[2 * i + 1]; z[2 * i + 1] = z[2 * j + 1]; z[2 * j + 1] = t; }
    }
    for (int len = 2; len <= n; len <<= 1) {
        int half = len >> 1, step = n / len;
        for (int i = 0; i < n; i += len) for (int k = 0; k < half; k++) {
            float wr = tw[2 * k * step], wi = tw[2 * k * step + 1];
            float *a = z + 2 * (i + k), *b = z + 2 * (i + k + half);
            float xr = b[0] * wr - b[1] * wi, xi = b[0] * wi + b[1] * wr;
            b[0] = a[0] - xr; b[1] = a[1] - xi; a[0] += xr; a[1] += xi;
        }
    }
}
/* IMDCT: M coefficients in, 2M samples out (n0 = (M + 1) / 2) */
static void imdct(const float *X, float *y, int M) {
    static float z[1024], v[1024];
    const float *pre = M == 1024 ? tw_pre_l : tw_pre_s, *post = M == 1024 ? tw_post_l : tw_post_s, *ft = M == 1024 ? fft_l : fft_s;
    int H = M / 2;
    for (int k = 0; k < H; k++) {
        float re = X[2 * k], im = X[M - 1 - 2 * k], c = pre[2 * k], s = pre[2 * k + 1];
        z[2 * k] = re * c - im * s; z[2 * k + 1] = re * s + im * c;
    }
    fft(z, H, ft);
    for (int k = 0; k < H; k++) {
        float re = z[2 * k], im = z[2 * k + 1], c = post[2 * k], s = post[2 * k + 1];
        v[2 * k] = re * c - im * s; v[M - 1 - 2 * k] = -(re * s + im * c);
    }
    for (int n = 0; n < H; n++) y[n] = v[H + n];
    for (int n = H; n < 3 * H; n++) y[n] = -v[3 * H - 1 - n];
    for (int n = 3 * H; n < 2 * M; n++) y[n] = -v[n - 3 * H];
}

/* ---------------- one channel's state ---------------- */
enum { ONLY_LONG = 0, LONG_START = 1, EIGHT_SHORT = 2, LONG_STOP = 3 };
enum { ZERO_HCB = 0, ESC_HCB = 11, NOISE_HCB = 13, INTENSITY_HCB2 = 14, INTENSITY_HCB = 15 };
typedef struct {
    int window_sequence, window_shape, max_sfb, num_window_groups, group_len[8], num_windows, num_swb;
    const u16 *swb;                                     /* band edges (per window) */
} IcsInfo;
typedef struct {
    IcsInfo info;
    int global_gain, sfb_cb[8][64], sf[8][64];
    int tns_present; int tns_nfilt[8], tns_len[8][4], tns_order[8][4], tns_dir[8][4]; float tns_lpc[8][4][21];
    float spec[1024];                                   /* dequantised, window order (short: 8 x 128) */
} Chan;
typedef struct { float overlap[1024]; int prev_shape; } Hist;
static Chan ch[2]; static Hist hist[2];
static int sr_index, inited;
static u32 rnd = 0x1F2E3D4C;
static u32 nrand(void) { rnd = rnd * 1664525u + 1013904223u; return rnd; }

static int ics_info(Bits *b, IcsInfo *in) {
    gb1(b);                                              /* reserved */
    in->window_sequence = (int)gb(b, 2); in->window_shape = gb1(b);
    if (in->window_sequence == EIGHT_SHORT) {
        in->max_sfb = (int)gb(b, 4); int grouping = (int)gb(b, 7);
        in->num_windows = 8; in->num_window_groups = 1; in->group_len[0] = 1;
        for (int i = 0; i < 7; i++) { if (grouping & (1 << (6 - i))) in->group_len[in->num_window_groups - 1]++; else in->group_len[in->num_window_groups++] = 1; }
        in->num_swb = aac_num_swb_128[sr_index]; in->swb = aac_swb128[sr_index];
    } else {
        in->max_sfb = (int)gb(b, 6);
        if (gb1(b)) return 0;                             /* predictor data: AAC Main / LTP, not here */
        in->num_windows = 1; in->num_window_groups = 1; in->group_len[0] = 1;
        in->num_swb = aac_num_swb_1024[sr_index]; in->swb = aac_swb1024[sr_index];
    }
    return in->max_sfb <= in->num_swb;
}
static int section_data(Bits *b, Chan *c) {
    IcsInfo *in = &c->info; int bits = in->window_sequence == EIGHT_SHORT ? 3 : 5, esc = (1 << bits) - 1;
    for (int g = 0; g < in->num_window_groups; g++) {
        int k = 0;
        while (k < in->max_sfb) {
            int cb = (int)gb(b, 4), len = 0, inc;
            if (cb == 12) return 0;
            while ((inc = (int)gb(b, bits)) == esc) { len += esc; if (b->bad) return 0; }
            len += inc;
            if (k + len > in->max_sfb || b->bad) return 0;
            for (int s = k; s < k + len; s++) c->sfb_cb[g][s] = cb;
            k += len;
        }
        for (int s = in->max_sfb; s < 64; s++) c->sfb_cb[g][s] = 0;
    }
    return 1;
}
static int scale_factors(Bits *b, Chan *c) {
    IcsInfo *in = &c->info; int gain = c->global_gain, is_pos = 0, noise = c->global_gain - 90, first_noise = 1;
    for (int g = 0; g < in->num_window_groups; g++) for (int s = 0; s < in->max_sfb; s++) {
        int cb = c->sfb_cb[g][s];
        if (cb == ZERO_HCB) c->sf[g][s] = 0;
        else if (cb == INTENSITY_HCB || cb == INTENSITY_HCB2) { is_pos += huff(b, sf_tree) - 60; c->sf[g][s] = is_pos; }
        else if (cb == NOISE_HCB) { if (first_noise) { noise += (int)gb(b, 9) - 256; first_noise = 0; } else noise += huff(b, sf_tree) - 60; c->sf[g][s] = noise; }
        else { gain += huff(b, sf_tree) - 60; if (gain < 0 || gain > 255) return 0; c->sf[g][s] = gain; }
        if (b->bad) return 0;
    }
    return 1;
}
static void tns_data(Bits *b, Chan *c) {
    IcsInfo *in = &c->info; int sh = in->window_sequence == EIGHT_SHORT;
    for (int w = 0; w < in->num_windows; w++) {
        c->tns_nfilt[w] = (int)gb(b, sh ? 1 : 2);
        if (!c->tns_nfilt[w]) continue;
        int coef_res = gb1(b);
        for (int f = 0; f < c->tns_nfilt[w]; f++) {
            c->tns_len[w][f] = (int)gb(b, sh ? 4 : 6); int order = (int)gb(b, sh ? 3 : 5); if (order > 20) { b->bad = 1; order = 0; } c->tns_order[w][f] = order;      /* 20 is the most there can be: a damaged file */
            if (!order) continue;
            c->tns_dir[w][f] = gb1(b); int compress = gb1(b), cbits = coef_res + 3 - compress;
            float parcor[20];
            double iq = ((1 << (coef_res + 2)) - 0.5) / (3.14159265358979323846 / 2), iqm = ((1 << (coef_res + 2)) + 0.5) / (3.14159265358979323846 / 2);
            for (int i = 0; i < order; i++) {
                int v = (int)gb(b, cbits); if (v & (1 << (cbits - 1))) v -= 1 << cbits;
                parcor[i] = (float)sin_(v / (v >= 0 ? iq : iqm));
            }
            float *a = c->tns_lpc[w][f], tmp[21]; a[0] = 1;
            for (int m = 1; m <= order; m++) {                   /* parcor -> LPC (step-up) */
                for (int i = 1; i < m; i++) tmp[i] = a[i] + parcor[m - 1] * a[m - i];
                for (int i = 1; i < m; i++) a[i] = tmp[i];
                a[m] = parcor[m - 1];
            }
        }
    }
}
static void tns_apply(Chan *c) {
    IcsInfo *in = &c->info; int sh = in->window_sequence == EIGHT_SHORT;
    int maxb = sh ? aac_tns_max_128[sr_index] : aac_tns_max_1024[sr_index];
    for (int w = 0; w < in->num_windows; w++) {
        int top = in->num_swb; float *x = c->spec + w * 128 * sh;
        for (int f = 0; f < c->tns_nfilt[w]; f++) {
            int bottom = top - c->tns_len[w][f]; if (bottom < 0) bottom = 0;
            int order = c->tns_order[w][f];
            if (order) {
                int lo = bottom < maxb ? bottom : maxb; if (lo > in->max_sfb) lo = in->max_sfb;
                int hi = top < maxb ? top : maxb; if (hi > in->max_sfb) hi = in->max_sfb;
                int start = in->swb[lo], end = in->swb[hi], size = end - start;
                if (size > 0) {
                    const float *a = c->tns_lpc[w][f]; float st[21] = { 0 };
                    int pos = c->tns_dir[w][f] ? end - 1 : start, inc = c->tns_dir[w][f] ? -1 : 1;
                    for (int n = 0; n < size; n++, pos += inc) {        /* all-pole filter */
                        float y = x[pos];
                        for (int i = 1; i <= order; i++) y -= a[i] * st[i - 1];
                        for (int i = order - 1; i > 0; i--) st[i] = st[i - 1];
                        st[0] = y; x[pos] = y;
                    }
                }
            }
            top = bottom;
        }
    }
}
/* the spectral data, dequantised and scaled, into c->spec in window order */
static int spectral(Bits *b, Chan *c, const int *pulse_pos, const int *pulse_amp, int npulse) {
    IcsInfo *in = &c->info; int sh = in->window_sequence == EIGHT_SHORT;
    static s16 q[1024]; for (int i = 0; i < 1024; i++) q[i] = 0;
    int win = 0;
    for (int g = 0; g < in->num_window_groups; g++) {
        for (int s = 0; s < in->max_sfb; s++) {
            int cb = c->sfb_cb[g][s];
            if (cb == ZERO_HCB || cb >= NOISE_HCB) continue;
            int unsig = cb >= 3 && cb != 5 && cb != 6, dim = cb < 5 ? 4 : 2, lav = cb < 3 ? 1 : cb < 5 ? 2 : cb < 7 ? 4 : cb < 9 ? 7 : cb < 11 ? 12 : 16;
            int mod = unsig ? lav + 1 : 2 * lav + 1, off = unsig ? 0 : lav;
            for (int w = 0; w < in->group_len[g]; w++) {
                s16 *qq = q + (win + w) * 128 * sh;
                for (int k = in->swb[s]; k < in->swb[s + 1]; k += dim) {
                    int idx = huff(b, cb_tree[cb - 1]), v[4];
                    if (b->bad) return 0;
                    if (dim == 4) { v[0] = idx / 27 - off; v[1] = idx / 9 % 3 - off; v[2] = idx / 3 % 3 - off; v[3] = idx % 3 - off; }   /* base 3 */
                    else { v[0] = idx / mod - off; v[1] = idx % mod - off; }
                    if (unsig) for (int i = 0; i < dim; i++) if (v[i] && gb1(b)) v[i] = -v[i];
                    if (cb == ESC_HCB) for (int i = 0; i < 2; i++) if (v[i] == 16 || v[i] == -16) {
                        int n = 0; while (gb1(b)) { if (++n > 8) { b->bad = 1; return 0; } }
                        int e = (int)((1u << (n + 4)) + gb(b, n + 4)); v[i] = v[i] < 0 ? -e : e;
                    }
                    for (int i = 0; i < dim; i++) qq[k + i] = (s16)v[i];
                }
            }
        }
        win += in->group_len[g];
    }
    for (int p = 0; p < npulse; p++) { int k = pulse_pos[p]; if (k < 1024) q[k] = (s16)(q[k] > 0 ? q[k] + pulse_amp[p] : q[k] - pulse_amp[p]); }
    /* dequantise: |q|^(4/3) * 2^((sf - 100) / 4); noise bands are filled here too */
    for (int i = 0; i < 1024; i++) c->spec[i] = 0;
    win = 0;
    for (int g = 0; g < in->num_window_groups; g++) {
        for (int s = 0; s < in->max_sfb; s++) {
            int cb = c->sfb_cb[g][s];
            for (int w = 0; w < in->group_len[g]; w++) {
                float *x = c->spec + (win + w) * 128 * sh; s16 *qq = q + (win + w) * 128 * sh;
                int a = in->swb[s], e = in->swb[s + 1];
                if (cb == NOISE_HCB) {
                    float en = 0; for (int k = a; k < e; k++) { float r = (float)(s32)nrand(); x[k] = r; en += r * r; }
                    float sc = (float)(exp2q(c->sf[g][s]) / sqrt_(en > 0 ? en : 1)); for (int k = a; k < e; k++) x[k] *= sc;
                } else if (cb && cb < NOISE_HCB) {
                    float sc = (float)exp2q(c->sf[g][s] - 100);
                    for (int k = a; k < e; k++) { int v = qq[k], m = v < 0 ? -v : v; if (m > 8191) m = 8191; float f = pow43[m] * sc; x[k] = v < 0 ? -f : f; }
                }
            }
        }
        win += in->group_len[g];
    }
    return 1;
}
static int ics(Bits *b, Chan *c, int common_window) {
    c->global_gain = (int)gb(b, 8);
    if (!common_window && !ics_info(b, &c->info)) return 0;
    if (!section_data(b, c) || !scale_factors(b, c)) return 0;
    int pulse_pos[4], pulse_amp[4], npulse = 0;
    if (gb1(b)) {                                            /* pulses */
        if (c->info.window_sequence == EIGHT_SHORT) return 0;
        npulse = (int)gb(b, 2) + 1; int start = (int)gb(b, 6); if (start >= c->info.num_swb) return 0;
        int k = c->info.swb[start];
        for (int i = 0; i < npulse; i++) { k += (int)gb(b, 5); pulse_pos[i] = k; pulse_amp[i] = (int)gb(b, 4); }
    }
    c->tns_present = gb1(b); if (c->tns_present) tns_data(b, c);
    if (gb1(b)) return 0;                                    /* gain control: AAC SSR */
    return !b->bad && spectral(b, c, pulse_pos, pulse_amp, npulse);
}
static void stereo(Chan *l, Chan *r, int ms_present, const u8 ms_used[8][64]) {
    IcsInfo *in = &l->info; int sh = in->window_sequence == EIGHT_SHORT, win = 0;
    for (int g = 0; g < in->num_window_groups; g++) {
        for (int s = 0; s < in->max_sfb; s++) {
            int rcb = r->sfb_cb[g][s], use = ms_present == 2 || (ms_present == 1 && ms_used[g][s]);
            for (int w = 0; w < in->group_len[g]; w++) {
                float *x = l->spec + (win + w) * 128 * sh, *y = r->spec + (win + w) * 128 * sh;
                int a = in->swb[s], e = in->swb[s + 1];
                if (rcb == INTENSITY_HCB || rcb == INTENSITY_HCB2) {
                    float sc = (float)exp2q(-r->sf[g][s]); if (rcb == INTENSITY_HCB2) sc = -sc; if (use) sc = -sc;                     /* M/S on an intensity band: the other phase */
                    for (int k = a; k < e; k++) y[k] = x[k] * sc;
                } else if (use && l->sfb_cb[g][s] != NOISE_HCB && rcb != NOISE_HCB) {
                    for (int k = a; k < e; k++) { float m = x[k], d = y[k]; x[k] = m + d; y[k] = m - d; }
                }
            }
        }
        win += in->group_len[g];
    }
}
/* the filterbank: windowing and overlap-add, 1024 samples out */
static void filterbank(Chan *c, Hist *h, float *out) {
    static float buf[2048], t[256];
    IcsInfo *in = &c->info; int seq = in->window_sequence, shape = in->window_shape;
    const float *ll = h->prev_shape ? kbd_long : sine_long, *ls = h->prev_shape ? kbd_short : sine_short;
    const float *cl = shape ? kbd_long : sine_long, *cs = shape ? kbd_short : sine_short;
    if (seq != EIGHT_SHORT) {
        imdct(c->spec, buf, 1024);
        if (seq == LONG_STOP) { for (int n = 0; n < 448; n++) buf[n] = 0; for (int n = 0; n < 128; n++) buf[448 + n] *= ls[n]; }
        else for (int n = 0; n < 1024; n++) buf[n] *= ll[n];
        if (seq == LONG_START) { for (int n = 0; n < 128; n++) buf[1472 + n] *= cs[127 - n]; for (int n = 1600; n < 2048; n++) buf[n] = 0; }
        else for (int n = 0; n < 1024; n++) buf[1024 + n] *= cl[1023 - n];
    } else {
        for (int n = 0; n < 2048; n++) buf[n] = 0;
        for (int w = 0; w < 8; w++) {
            imdct(c->spec + w * 128, t, 128);
            const float *rise = w ? cs : ls;
            for (int n = 0; n < 128; n++) { t[n] *= rise[n] * 8; t[128 + n] *= cs[127 - n] * 8; }   /* 2/N: N is 8 times smaller */
            for (int n = 0; n < 256; n++) buf[448 + w * 128 + n] += t[n];
        }
    }
    for (int n = 0; n < 1024; n++) { out[n] = buf[n] + h->overlap[n]; h->overlap[n] = buf[1024 + n]; }
    h->prev_shape = shape;
}

static void init(void) {
    for (int i = 0; i < 8192 + 16; i++) pow43[i] = (float)(i * cbrt_(i));
    tree_used = 0;
    sf_tree = tree_build(aac_sf_code, 0, aac_sf_bits, 121);
    for (int i = 0; i < 11; i++) cb_tree[i] = tree_build(0, aac_cb_code[i], aac_cb_bits[i], aac_cb_size[i]);
    const double PI = 3.14159265358979323846;
    for (int i = 0; i < 1024; i++) sine_long[i] = (float)sin_(PI / 2048 * (i + 0.5));
    for (int i = 0; i < 128; i++) sine_short[i] = (float)sin_(PI / 256 * (i + 0.5));
    kbd(kbd_long, 1024, 4); kbd(kbd_short, 128, 6);
    twiddles(tw_pre_l, tw_post_l, fft_l, 1024); twiddles(tw_pre_s, tw_post_s, fft_s, 128);
    inited = 1;
}
void aac_reset(void) {
    if (!inited) init();
    for (int c = 0; c < 2; c++) { for (int i = 0; i < 1024; i++) hist[c].overlap[i] = 0; hist[c].prev_shape = 0; }
}
static const int rates[13] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };
int aac_frame_length(const u8 *p, u32 n) {                /* an ADTS header here: its frame length; 0 if not */
    if (n < 7 || p[0] != 0xFF || (p[1] & 0xF6) != 0xF0) return 0;
    if (((p[2] >> 2) & 15) > 12) return 0;
    int len = ((p[3] & 3) << 11) | (p[4] << 3) | (p[5] >> 5);
    return len >= 7 ? len : 0;
}
/* one ADTS frame -> 1024 samples a channel (interleaved if stereo). Returns samples a channel, 0 on error. */
int aac_decode(const u8 *p, u32 n, s16 *pcm, int *channels, int *hz) {
    if (!inited) aac_reset();
    int flen = aac_frame_length(p, n); if (!flen || (u32)flen > n) return 0;
    int prot_absent = p[1] & 1, profile = p[2] >> 6, sri = (p[2] >> 2) & 15, chcfg = ((p[2] & 1) << 2) | (p[3] >> 6), blocks = p[6] & 3;
    if (profile != 1) return 0;                                 /* AAC-LC only (profile 1 = LC) */
    if (sri != sr_index) { sr_index = sri; aac_reset(); }
    *hz = rates[sri];
    Bits b = { p, (u32)flen, (u32)(prot_absent ? 7 : 9) * 8, 0 };
    if (!prot_absent && blocks) b.pos += 16 * (u32)blocks;
    static float out[2][1024]; int nch = 0, got = 0;
    static u8 ms_used[8][64];
    for (int blk = 0; blk <= blocks && !b.bad; blk++) {
        for (;;) {
            int id = (int)gb(&b, 3); if (b.bad) break;
            if (id == 7) break;                                      /* END */
            if (id == 0 || id == 3) {                                /* SCE, LFE */
                gb(&b, 4);
                if (!ics(&b, &ch[0], 0)) return 0;
                if (id == 0 && !got) { if (ch[0].tns_present) tns_apply(&ch[0]); filterbank(&ch[0], &hist[0], out[0]); nch = 1; got = 1; }
            } else if (id == 1) {                                    /* CPE */
                gb(&b, 4); int common = gb1(&b), msp = 0;
                if (common) {
                    if (!ics_info(&b, &ch[0].info)) return 0;
                    ch[1].info = ch[0].info;
                    msp = (int)gb(&b, 2);
                    if (msp == 1) for (int g = 0; g < ch[0].info.num_window_groups; g++) for (int s = 0; s < ch[0].info.max_sfb; s++) ms_used[g][s] = (u8)gb1(&b);
                    if (msp == 3) return 0;
                }
                if (!ics(&b, &ch[0], common) || !ics(&b, &ch[1], common)) return 0;
                if (!got) {
                    if (common) stereo(&ch[0], &ch[1], msp, ms_used);
                    for (int c = 0; c < 2; c++) { if (ch[c].tns_present) tns_apply(&ch[c]); filterbank(&ch[c], &hist[c], out[c]); }
                    nch = 2; got = 1;
                }
            } else if (id == 4) {                                    /* DSE */
                gb(&b, 4); int align = gb1(&b); int cnt = (int)gb(&b, 8); if (cnt == 255) cnt += (int)gb(&b, 8);
                if (align) b.pos = (b.pos + 7) & ~7u;
                b.pos += 8 * (u32)cnt;
            } else if (id == 6) {                                    /* FIL (SBR and the like: skipped) */
                int cnt = (int)gb(&b, 4); if (cnt == 15) cnt += (int)gb(&b, 8) - 1;
                b.pos += 8 * (u32)cnt;
            } else if (id == 5) {                                    /* PCE */
                gb(&b, 4 + 2 + 4); int nf = (int)gb(&b, 4), ns = (int)gb(&b, 4), nb = (int)gb(&b, 4), nl = (int)gb(&b, 2), na = (int)gb(&b, 3), nc = (int)gb(&b, 4);
                if (gb1(&b)) gb(&b, 4); if (gb1(&b)) gb(&b, 4); if (gb1(&b)) gb(&b, 3);
                b.pos += (u32)(5 * (nf + ns + nb) + 4 * (nl + na) + 5 * nc);
                b.pos = (b.pos + 7) & ~7u; int cl = (int)gb(&b, 8); b.pos += 8 * (u32)cl;
            } else return 0;                                         /* CCE: not supported */
            if (b.pos > b.n * 8) return 0;
        }
    }
    if (!got) return 0;
    (void)chcfg;
    const float scale = 1.0f / 1024.0f;
    for (int i = 0; i < 1024; i++) for (int c = 0; c < nch; c++) {
        float v = out[c][i] * scale; int s = (int)(v < 0 ? v - 0.5f : v + 0.5f);
        if (s > 32767) s = 32767; if (s < -32768) s = -32768;
        pcm[i * nch + c] = (s16)s;
    }
    (void)fabs_;
    *channels = nch;
    return 1024;
}
