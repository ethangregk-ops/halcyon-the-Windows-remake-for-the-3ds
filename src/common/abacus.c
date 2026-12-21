/* Abacus: a calculator with decimals, memory, and a scientific panel (Sci): trigonometry in
 * degrees or radians, roots, powers, logarithms, factorials. Its maths is its own (no library). */
#include "ui.h"
#include "sound.h"

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static void field(int x, int y, int w, int h, u16 bg) { gfx_fill(x, y, w, h, bg); gfx_bevel(x, y, w, h, 1); }

/* ---- maths ---- */
#define PI 3.14159265358979323846
#define LN2 0.69314718055994530942
#define LN10 2.30258509299404568402
static int bad(double x) { return x != x || x > 1e300 || x < -1e300; }
static double m_abs(double x) { return x < 0 ? -x : x; }
static double m_floor(double x) { if (m_abs(x) > 4e15) return x; long long i = (long long)x; double d = (double)i; return d > x ? d - 1 : d; }
static double m_sqrt(double x) { if (x <= 0) return x == 0 ? 0 : 0.0 / 0.0; double r = x > 1 ? x : 1; for (int i = 0; i < 80; i++) { double n = 0.5 * (r + x / r); if (n == r) break; r = n; } return r; }
static double m_exp(double x) {
    if (x > 709) return 1e308 * 10; if (x < -745) return 0;
    double k = m_floor(x / LN2 + 0.5); double r = x - k * LN2, t = 1, s = 1;   /* e^x = 2^k e^r, |r| <= ln2/2 */
    for (int i = 1; i < 30; i++) { t *= r / i; s += t; }
    while (k > 0) { s *= 2; k--; } while (k < 0) { s *= 0.5; k++; }
    return s;
}
static double m_ln(double x) {
    if (x <= 0) return 0.0 / 0.0;
    int k = 0; while (x > 1.5) { x *= 0.5; k++; } while (x < 0.75) { x *= 2; k--; }
    double y = (x - 1) / (x + 1), y2 = y * y, t = y, s = 0;               /* ln x = 2 atanh((x-1)/(x+1)) */
    for (int i = 1; i < 60; i += 2) { s += t / i; t *= y2; }
    return 2 * s + k * LN2;
}
static double m_sin(double x) {
    double n = m_floor(x / (2 * PI) + 0.5); x -= n * 2 * PI;               /* -pi .. pi */
    double t = x, s = x, x2 = x * x;
    for (int i = 1; i < 25; i++) { t *= -x2 / ((2 * i) * (2 * i + 1)); s += t; }
    return s;
}
static double m_cos(double x) { return m_sin(x + PI / 2); }
static double m_atan(double x) {
    int neg = x < 0; if (neg) x = -x;
    int inv = x > 1; if (inv) x = 1 / x;
    int half = x > 0.4142; if (half) x = (x - 0.41421356237309504880) / (1 + 0.41421356237309504880 * x);   /* tan(pi/8) */
    double x2 = x * x, t = x, s = 0;
    for (int i = 1; i < 80; i += 2) { s += t / i; t *= -x2; }
    if (half) s += PI / 8; if (inv) s = PI / 2 - s; return neg ? -s : s;
}
static double m_pow(double b, double e) {
    if (e == m_floor(e) && m_abs(e) < 1e9) {                              /* whole powers: exact by squaring */
        long long n = (long long)e; double r = 1, p = b; int neg = n < 0; if (neg) n = -n;
        while (n) { if (n & 1) r *= p; p *= p; n >>= 1; }
        return neg ? 1 / r : r;
    }
    if (b < 0) return 0.0 / 0.0; if (b == 0) return 0;
    return m_exp(e * m_ln(b));
}
/* ---- numbers to text: up to 10 significant digits, e-notation when too big or small ---- */
static void fmt(double v, char *o) {
    o[0] = 0;
    if (bad(v)) { cat_(o, "Error"); return; }
    if (v == 0) { cat_(o, "0"); return; }
    int neg = v < 0; if (neg) v = -v;
    int e = 0; double m = v; while (m >= 10) { m /= 10; e++; } while (m < 1) { m *= 10; e--; }
    long long dig = (long long)(m * 1e9 + 0.5);                          /* 10 digits */
    if (dig >= 10000000000LL) { dig /= 10; e++; }
    char d[12]; for (int i = 9; i >= 0; i--) { d[i] = (char)('0' + dig % 10); dig /= 10; } d[10] = 0;
    int last = 9; while (last > 0 && d[last] == '0') last--;
    char *p = o; if (neg) *p++ = '-';
    if (e >= 10 || e < -6) {                                             /* 1.234e+12 */
        *p++ = d[0]; if (last > 0) { *p++ = '.'; for (int i = 1; i <= last; i++) *p++ = d[i]; }
        *p++ = 'e'; *p++ = e < 0 ? '-' : '+'; *p = 0; char t[6]; itoa_(e < 0 ? -e : e, t); cat_(o, t); return;
    }
    if (e < 0) { *p++ = '0'; *p++ = '.'; for (int i = 0; i < -e - 1; i++) *p++ = '0'; for (int i = 0; i <= last; i++) *p++ = d[i]; *p = 0; return; }
    for (int i = 0; i <= e; i++) *p++ = d[i];
    if (last > e) { *p++ = '.'; for (int i = e + 1; i <= last; i++) *p++ = d[i]; }
    *p = 0;
}
static double parse(const char *s) {
    int neg = 0; if (*s == '-') { neg = 1; s++; }
    double v = 0, f = 0.1; int dot = 0;
    for (; *s; s++) { if (*s == '.') { dot = 1; continue; } if (!dot) v = v * 10 + (*s - '0'); else { v += (*s - '0') * f; f *= 0.1; } }
    return neg ? -v : v;
}

/* ---- the calculator ---- */
static double acc, cur, mem; static int op, fresh = 1, err, hot = -1, sci, deg = 1, have_mem;
static char ent[20];                                   /* the number being typed ("" = showing cur) */
static const char *const keys[20] = { "7", "8", "9", "/", "C", "4", "5", "6", "*", "+-", "1", "2", "3", "-", "%", "0", ".", "=", "+", "<" };
static const char *const mkeys[5] = { "MC", "MR", "M+", "M-", "Sci" };
static const char *const skeys[20] = { "sin", "cos", "tan", "Deg", "asin", "acos", "atan", "|x|", "sqrt", "x^2", "x^y", "1/x", "log", "ln", "e^x", "10^x", "pi", "e", "n!", "x^3" };
#define STD_W 150
#define SCI_W 136
#define AB_H 152
static void settle(void) { if (ent[0]) { cur = parse(ent); ent[0] = 0; } }
static void check(void) { if (bad(cur)) { err = 1; sound_play(SND_ERROR); } }
static void apply(void) {
    settle();
    double a = acc, b = cur, r = b;
    switch (op) {
    case '+': r = a + b; break; case '-': r = a - b; break; case '*': r = a * b; break;
    case '/': r = b == 0 ? 0.0 / 0.0 : a / b; break;
    case '^': r = m_pow(a, b); break;
    }
    cur = r; check();
}
static double rad(double x) { return deg ? x * PI / 180 : x; }
static double unrad(double x) { return deg ? x * 180 / PI : x; }
static void unary(const char *k) {
    settle(); double x = cur, r = x;
    if (!mem_cmp(k, "sin", 4)) r = m_sin(rad(x));
    else if (!mem_cmp(k, "cos", 4)) r = m_cos(rad(x));
    else if (!mem_cmp(k, "tan", 4)) { double c = m_cos(rad(x)); r = m_abs(c) < 1e-12 ? 0.0 / 0.0 : m_sin(rad(x)) / c; }
    else if (!mem_cmp(k, "asin", 5)) r = m_abs(x) > 1 ? 0.0 / 0.0 : unrad(m_abs(x) == 1 ? x * PI / 2 : m_atan(x / m_sqrt(1 - x * x)));
    else if (!mem_cmp(k, "acos", 5)) r = m_abs(x) > 1 ? 0.0 / 0.0 : unrad(PI / 2 - (m_abs(x) == 1 ? x * PI / 2 : m_atan(x / m_sqrt(1 - x * x))));
    else if (!mem_cmp(k, "atan", 5)) r = unrad(m_atan(x));
    else if (!mem_cmp(k, "|x|", 4)) r = m_abs(x);
    else if (!mem_cmp(k, "sqrt", 5)) r = x < 0 ? 0.0 / 0.0 : m_sqrt(x);
    else if (!mem_cmp(k, "x^2", 4)) r = x * x;
    else if (!mem_cmp(k, "x^3", 4)) r = x * x * x;
    else if (!mem_cmp(k, "1/x", 4)) r = x == 0 ? 0.0 / 0.0 : 1 / x;
    else if (!mem_cmp(k, "log", 4)) r = x <= 0 ? 0.0 / 0.0 : m_ln(x) / LN10;
    else if (!mem_cmp(k, "ln", 3)) r = x <= 0 ? 0.0 / 0.0 : m_ln(x);
    else if (!mem_cmp(k, "e^x", 4)) r = m_exp(x);
    else if (!mem_cmp(k, "10^x", 5)) r = m_pow(10, x);
    else if (!mem_cmp(k, "pi", 3)) r = PI;
    else if (!mem_cmp(k, "e", 2)) r = m_exp(1);
    else if (!mem_cmp(k, "n!", 3)) { if (x < 0 || x != m_floor(x) || x > 170) r = 0.0 / 0.0; else { r = 1; for (int i = 2; i <= (int)x; i++) r *= i; } }
    if (r != r || m_abs(r) < 1e-15) { if (r == r) r = 0; }               /* sin(180) is 0, not 1.2e-16 */
    cur = r; fresh = 1; check();
}
static void key(const char *k) {
    if (k[0] == 'C' && k[1] == 0) { acc = cur = 0; op = err = 0; fresh = 1; ent[0] = 0; return; }
    if (err) return;
    if ((k[0] >= '0' && k[0] <= '9') || (k[0] == '.' && !k[1])) {
        if (fresh) { ent[0] = 0; fresh = 0; }
        int n = strlen_(ent);
        if (k[0] == '.') { for (int i = 0; i < n; i++) if (ent[i] == '.') return; if (!n) { cat_(ent, "0"); n = 1; } }
        if (n == 1 && ent[0] == '0' && k[0] != '.') n = 0;
        if (n < 15) { ent[n] = k[0]; ent[n + 1] = 0; }
        return;
    }
    if (k[0] == '<') { int n = strlen_(ent); if (n) ent[n - 1] = 0; if (ent[0] == '-' && !ent[1]) ent[0] = 0; return; }
    if (k[0] == '+' && k[1] == '-') { if (ent[0]) { if (ent[0] == '-') { int i = 0; for (; ent[i + 1]; i++) ent[i] = ent[i + 1]; ent[i] = 0; } else if (strlen_(ent) < 16) { for (int i = strlen_(ent); i >= 0; i--) ent[i + 1] = ent[i]; ent[0] = '-'; } } else cur = -cur; return; }
    if (k[0] == '%') { settle(); cur = (op == '+' || op == '-') ? acc * cur / 100 : cur / 100; fresh = 1; return; }
    if (k[0] == '=') { apply(); op = 0; fresh = 1; return; }
    if (k[0] == 'M') {
        if (k[1] == 'C') { mem = 0; have_mem = 0; }
        else if (k[1] == 'R') { cur = mem; ent[0] = 0; fresh = 1; }
        else { settle(); mem += k[1] == '+' ? cur : -cur; have_mem = 1; fresh = 1; }
        return;
    }
    if (k[0] == 'D' && k[1] == 'e') { deg = !deg; return; }               /* Deg / Rad */
    if (k[0] == 'S' && k[1] == 'c') { sci = !sci; ui_set_client(APP_ABACUS, sci ? STD_W + SCI_W : STD_W, AB_H); return; }
    if (!mem_cmp(k, "x^y", 4)) { if (op && !fresh) apply(); else settle(); acc = cur; op = '^'; fresh = 1; return; }
    if (k[1] && k[0] != '+') { unary(k); return; }
    if (op && !fresh) apply(); else settle();                            /* + - * / */
    acc = cur; op = k[0]; fresh = 1;
}
static void ab_draw(int cx, int cy) {
    int w = sci ? STD_W + SCI_W : STD_W;
    gfx_fill(cx, cy, w, AB_H, C_FACE);
    field(cx + 4, cy + 4, w - 8, 20, C_PAPER);
    char t[32]; if (err) { t[0] = 0; cat_(t, "Error"); } else if (ent[0]) { t[0] = 0; cat_(t, ent); } else fmt(cur, t);
    gfx_text(cx + w - 8 - gfx_textw(t), cy + 10, t, C_TEXT);
    char ind[12] = ""; if (op) { char o[3] = { (char)(op == '^' ? '^' : op), 0 }; cat_(ind, o); } if (have_mem) cat_(ind, " M"); if (sci) cat_(ind, deg ? " deg" : " rad");
    gfx_text(cx + 8, cy + 10, ind, C_SHADOW);
    int kx = cx + (sci ? SCI_W : 0);
    for (int i = 0; i < 5; i++) gfx_button(kx + 4 + i * 29, cy + 28, 26, 16, hot == 40 + i || (i == 4 && sci), mkeys[i]);
    for (int i = 0; i < 20; i++) gfx_button(kx + 4 + (i % 5) * 29, cy + 48 + (i / 5) * 25, 26, 22, hot == i, keys[i]);
    if (sci) for (int i = 0; i < 20; i++) {
        const char *l = i == 3 ? (deg ? "Deg" : "Rad") : skeys[i];
        gfx_button(cx + 4 + (i % 4) * 32, cy + 28 + (i / 4) * 24, 30, 21, hot == 20 + i, l);
    }
}
static void ab_press(int x, int y, int btn, int dbl) {
    (void)btn; (void)dbl;
    int kx = sci ? SCI_W : 0;
    for (int i = 0; i < 5; i++) if (in(x, y, kx + 4 + i * 29, 28, 26, 16)) { hot = 40 + i; key(mkeys[i]); return; }
    for (int i = 0; i < 20; i++) if (in(x, y, kx + 4 + (i % 5) * 29, 48 + (i / 5) * 25, 26, 22)) { hot = i; key(keys[i]); return; }
    if (sci) for (int i = 0; i < 20; i++) if (in(x, y, 4 + (i % 4) * 32, 28 + (i / 4) * 24, 30, 21)) { hot = 20 + i; key(skeys[i]); return; }
}
static void ab_release(void) { hot = -1; }
static void ab_open(int arg) { (void)arg; if (sci) ui_set_client(APP_ABACUS, STD_W + SCI_W, AB_H); }
const App app_abacus = { "Abacus", icon_abacus, STD_W, AB_H, ab_open, ab_draw, ab_press, 0, ab_release, 0 };
/* tests (sim): the maths against known values */
int abacus_selftest(char *out) {
    struct { double got, want; const char *what; } t[] = {
        { m_sqrt(2), 1.41421356237309505, "sqrt 2" }, { m_exp(1), 2.71828182845904524, "e" }, { m_ln(10), LN10, "ln 10" },
        { m_sin(PI / 6), 0.5, "sin 30" }, { m_cos(PI / 3), 0.5, "cos 60" }, { m_atan(1), PI / 4, "atan 1" }, { m_atan(-3), -1.24904577239825442, "atan -3" },
        { m_pow(2, 10), 1024, "2^10" }, { m_pow(2, 0.5), 1.41421356237309505, "2^0.5" }, { m_ln(0.001) / LN10, -3, "log 0.001" },
        { m_sin(10), -0.54402111088936981, "sin 10 rad" }, { m_exp(-5), 0.00673794699908546, "e^-5" } };
    int bad_n = 0; out[0] = 0;
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        double d = t[i].got - t[i].want; if (d < 0) d = -d; double tol = 1e-12 * (m_abs(t[i].want) > 1 ? m_abs(t[i].want) : 1);
        if (d > tol) { bad_n++; cat_(out, t[i].what); cat_(out, " "); }
    }
    char f[32];
    static const struct { double v; const char *s; } fm[] = { { 0.1 + 0.2, "0.3" }, { 1e12, "1e+12" }, { 123456789, "123456789" }, { -0.5, "-0.5" }, { 1.0 / 3, "0.3333333333" }, { 2.5e-7, "2.5e-7" }, { 1234.5, "1234.5" } };
    for (unsigned i = 0; i < sizeof fm / sizeof *fm; i++) { fmt(fm[i].v, f); if (mem_cmp(f, fm[i].s, strlen_(fm[i].s) + 1)) { bad_n++; cat_(out, "fmt:"); cat_(out, f); cat_(out, " "); } }
    return bad_n;
}
