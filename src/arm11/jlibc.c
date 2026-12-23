/* The few C library functions QuickJS asks for (its mathematics come from newlib's libm). Memory comes from webjs.c;
 * nothing is ever printed. Lives with QuickJS in the extra memory of a New 3DS (link.ld, .jcode). */
#include "../common/bsod.h"
#include <stdarg.h>
typedef __SIZE_TYPE__ size_t;
double webjs_now(void);
static int jerr; int *__errno(void) { return &jerr; }
void abort(void) { halcyon_fatal(BSOD_TEST, "A web page's script stopped the script engine."); for (;;) {} }
void __assert_func(const char *f, int l, const char *fn, const char *e) { (void)f; (void)l; (void)fn; (void)e; abort(); }
void *malloc(size_t n) { (void)n; return 0; }
void *realloc(void *p, size_t n) { (void)p; (void)n; return 0; }
void free(void *p) { (void)p; }
size_t malloc_usable_size(void *p) { (void)p; return 0; }
int abs(int v) { return v < 0 ? -v : v; }
void *memchr(const void *a, int c, size_t n) { const u8 *p = a; for (; n; n--, p++) if (*p == (u8)c) return (void *)p; return 0; }
size_t strlen(const char *s) { const char *p = s; while (*p) p++; return (size_t)(p - s); }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (u8)*a - (u8)*b; }
char *strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; } }
char *strrchr(const char *s, int c) { const char *r = 0; for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; } }
int gettimeofday(void *t, void *z) {                          /* { long long seconds; long microseconds } */
    (void)z; double ms = webjs_now(); long long s = (long long)(ms / 1000.0); struct { long long s; long us; } *v = t; v->s = s; v->us = (long)((ms - (double)s * 1000.0) * 1000.0); return 0;
}
int fprintf(void *f, const char *m, ...) { (void)f; (void)m; return 0; }
/* %s %c %d %i %u %x %X %o %p %%, with width, .precision, 0, -, *, and the lengths l, ll, z, h */
int vsnprintf(char *out, size_t max, const char *m, va_list a) {
    size_t n = 0;
    #define P_(c) do { char c_ = (char)(c); if (n + 1 < max) out[n] = c_; n++; } while (0)
    for (; *m; m++) {
        if (*m != '%') { P_(*m); continue; }
        m++; int zero = 0, left = 0, plus = 0, w = 0, pr = -1, lng = 0;
        for (;; m++) { if (*m == '0') zero = 1; else if (*m == '-') left = 1; else if (*m == '+') plus = 1; else if (*m != ' ' && *m != '#') break; }
        if (*m == '*') { w = va_arg(a, int); m++; if (w < 0) { left = 1; w = -w; } } else while (*m >= '0' && *m <= '9') w = w * 10 + *m++ - '0';
        if (*m == '.') { m++; pr = 0; if (*m == '*') { pr = va_arg(a, int); m++; } else while (*m >= '0' && *m <= '9') pr = pr * 10 + *m++ - '0'; }
        for (;; m++) { if (*m == 'l') lng++; else if (*m != 'z' && *m != 'h' && *m != 't') break; }
        char num[24]; const char *s = num; int k = 0;
        if (*m == 's') { s = va_arg(a, const char *); if (!s) s = "(null)"; while ((pr < 0 || k < pr) && s[k]) k++; zero = 0; }
        else if (*m == 'c') { num[0] = (char)va_arg(a, int); k = 1; zero = 0; }
        else if (*m == '%') { P_('%'); continue; }
        else if (*m == 'd' || *m == 'i' || *m == 'u' || *m == 'x' || *m == 'X' || *m == 'o' || *m == 'p') {
            int sg = *m == 'd' || *m == 'i', neg = 0; unsigned long long v; unsigned b = *m == 'x' || *m == 'X' || *m == 'p' ? 16 : *m == 'o' ? 8 : 10;
            if (lng >= 2) v = va_arg(a, unsigned long long); else if (sg) v = (unsigned long long)(long long)va_arg(a, int); else v = va_arg(a, unsigned);
            if (sg && (long long)v < 0) { neg = 1; v = 0 - v; }
            char t[24]; int q = 0; do { unsigned d = (unsigned)(v % b); t[q++] = (char)(d < 10 ? '0' + d : (*m == 'X' ? 'A' : 'a') + d - 10); v /= b; } while (v);
            while (q < pr && q < 22) t[q++] = '0'; if (neg || plus) { if (zero && !left) { P_(neg ? '-' : '+'); w--; } else t[q++] = neg ? '-' : '+'; } while (q) num[k++] = t[--q]; if (pr >= 0) zero = 0;
        } else { if (!*m) break; P_(*m); continue; }
        int pad = w > k ? w - k : 0; if (!left) while (pad) { P_(zero ? '0' : ' '); pad--; } for (int i = 0; i < k; i++) P_(s[i]); while (pad) { P_(' '); pad--; }
    }
    if (max) out[n < max ? n : max - 1] = 0; return (int)n;
}
int snprintf(char *out, size_t max, const char *m, ...) { va_list a; va_start(a, m); int r = vsnprintf(out, max, m, a); va_end(a); return r; }
