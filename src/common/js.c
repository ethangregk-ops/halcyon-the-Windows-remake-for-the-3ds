/* Halcyon's JavaScript: a tree-walking interpreter for the scripts of 1990s/2000s web pages.
 * Lexer -> recursive-descent parser -> AST -> evaluator. Memory comes from one arena per page
 * (no garbage collector: a page's scripts are small and short-lived). Errors and `throw` unwind
 * with __builtin_setjmp/longjmp. On the 3DS this file is built for the VFP unit (numbers are
 * doubles). */
#include "js.h"
#include "platform.h"

void *memset(void *d, int v, __SIZE_TYPE__ n);
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n);

/* ------------------------------------------------------------------ memory */
#define ARENA (1u << 20)
static u8 arena[ARENA] __attribute__((aligned(8)));
static u32 used;
static const char *err_msg = "";
static void **jb;                                  /* the innermost catcher */
static void fail(const char *m);
static void deep(void);
#define STACK_MOST (224u << 10)                    /* of the 256 KB stack scripts run on */
static void *alloc(u32 n) {
    n = (n + 7) & ~7u;
    if (used + n > ARENA) fail("out of memory");
    void *p = arena + used; used += n; memset(p, 0, n); return p;
}

/* ------------------------------------------------------------------ values */
enum { T_UNDEF, T_NULL, T_BOOL, T_NUM, T_STR, T_OBJ };
typedef struct Str { u32 len; char s[]; } Str;
struct Obj;
typedef struct { u8 t; union { double n; int b; Str *s; struct Obj *o; }; } Val;
typedef struct Prop { struct Prop *next; Str *key; Val v; } Prop;
struct Node; struct Env;
enum { K_PLAIN, K_ARRAY, K_FUNC, K_NATIVE, K_DATE, K_REGEX, K_ERROR, K_BOOLOBJ };
typedef Val (*Native)(Val self, Val *a, int n);
typedef struct Obj {
    u8 kind, host;                         /* host: 1 location, 2 window, 3 document */
    Prop *props; struct Obj *proto;
    Val *arr; u32 alen, acap;              /* arrays */
    struct Node *fn; struct Env *env;      /* script functions */
    Native nat;                            /* built-ins */
    double num;                            /* Date: ms since 1970; RegExp: flags */
    Str *src;                              /* RegExp source */
} Obj;
static const Val UNDEF = { T_UNDEF, { 0 } };
static Val vnum(double d) { Val v; v.t = T_NUM; v.n = d; return v; }
static Val vbool(int b) { Val v; v.t = T_BOOL; v.b = b != 0; return v; }
static Val vstr(Str *s) { Val v; v.t = T_STR; v.s = s; return v; }
static Val vobj(Obj *o) { Val v; v.t = T_OBJ; v.o = o; return v; }
static Val vnull(void) { Val v; v.t = T_NULL; v.o = 0; return v; }

static Str *str_n(const char *s, u32 n) { Str *r = alloc(sizeof(Str) + n + 1); r->len = n; memcpy(r->s, s, n); r->s[n] = 0; return r; }
static u32 clen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static Str *str_c(const char *s) { return str_n(s, clen(s)); }
static int str_eq(const Str *a, const char *b) { u32 n = clen(b); return a->len == n && !mem_cmp(a->s, b, (int)n); }
static int str_same(const Str *a, const Str *b) { return a->len == b->len && !mem_cmp(a->s, b->s, (int)a->len); }
static Str *str_cat(Str *a, Str *b) { Str *r = alloc(sizeof(Str) + a->len + b->len + 1); r->len = a->len + b->len; memcpy(r->s, a->s, a->len); memcpy(r->s + a->len, b->s, b->len); r->s[r->len] = 0; return r; }

/* numbers */
static double fl(double x) { if (x != x || x > 9e15 || x < -9e15) return x; long long i = (long long)x; double d = (double)i; return d > x ? d - 1 : d; }
static double js_sqrt(double x) { if (x <= 0) return x == 0 ? 0 : 0.0 / 0.0; if (x != x || x > 1.7e308) return x; double r = x > 1 ? x : 1; for (int i = 0; i < 600; i++) { double q = 0.5 * (r + x / r); if (q == r) break; r = q; } return r; }
static double js_exp(double x) {
    if (x != x) return x;
    if (x > 700) return 1.0 / 0.0; if (x < -700) return 0;
    int k = (int)fl(x / 0.6931471805599453); double r = x - k * 0.6931471805599453, s = 1, t = 1;
    for (int i = 1; i < 30; i++) { t *= r / i; s += t; }
    while (k > 0) { s *= 2; k--; } while (k < 0) { s /= 2; k++; }
    return s;
}
static double js_log(double x) {
    if (x <= 0) return x == 0 ? -1.0 / 0.0 : 0.0 / 0.0;
    if (x > 1.7e308) return x;
    int k = 0; while (x > 2) { x /= 2; k++; } while (x < 1) { x *= 2; k--; }
    double y = (x - 1) / (x + 1), y2 = y * y, s = 0, t = y;
    for (int i = 1; i < 60; i += 2) { s += t / i; t *= y2; }
    return 2 * s + k * 0.6931471805599453;
}
static double js_pow(double b, double e) {
    if (e == fl(e) && e > -1e9 && e < 1e9) { long long n = (long long)(e < 0 ? -e : e); double r = 1, x = b; while (n) { if (n & 1) r *= x; x *= x; n >>= 1; } return e < 0 ? 1 / r : r; }
    if (b == 0 && e == e) return e > 0 ? 0 : 1.0 / 0.0;
    if (b <= 0) return 0.0 / 0.0;
    return js_exp(e * js_log(b));
}
static double js_sin(double x) {                       /* rarely needed; Taylor after range reduction */
    double pi2 = 6.283185307179586; x -= fl(x / pi2) * pi2; if (x > 3.141592653589793) x -= pi2;
    double t = x, s = x; for (int i = 1; i < 12; i++) { t *= -x * x / ((2 * i) * (2 * i + 1)); s += t; } return s;
}
static Str *num_str(double d) {
    char b[40]; int k = 0;
    if (d != d) return str_c("NaN");
    if (d > 1.7e308) return str_c("Infinity"); if (d < -1.7e308) return str_c("-Infinity");
    if (d == 0) return str_c("0");
    if (d < 0) { b[k++] = '-'; d = -d; }
    if (d == fl(d) && d < 1e21) {                       /* whole numbers */
        char t[24]; int n = 0; double x = d;
        while (x >= 1 && n < 22) { double q = fl(x / 10); int dg = (int)(x - q * 10); if (dg < 0) dg = 0; if (dg > 9) dg = 9; t[n++] = (char)('0' + dg); x = q; }
        while (n) b[k++] = t[--n];
        return str_n(b, (u32)k);
    }
    int e10 = 0; double x = d;                          /* 15 significant digits, trailing zeros dropped */
    while (x >= 10) { x /= 10; e10++; } while (x < 1) { x *= 10; e10--; }
    char dg[16]; for (int i = 0; i < 15; i++) { int v = (int)x; if (v > 9) v = 9; dg[i] = (char)('0' + v); x = (x - v) * 10; }
    if (x >= 5) { int i = 14; while (i >= 0 && dg[i] == '9') dg[i--] = '0'; if (i >= 0) dg[i]++; else { dg[0] = '1'; e10++; } }
    int nd = 15; while (nd > 1 && dg[nd - 1] == '0') nd--;
    if (e10 >= 21 || e10 < -6) {
        b[k++] = dg[0]; if (nd > 1) { b[k++] = '.'; for (int i = 1; i < nd; i++) b[k++] = dg[i]; }
        b[k++] = 'e'; b[k++] = e10 < 0 ? '-' : '+'; int e = e10 < 0 ? -e10 : e10; char t[4]; int n = 0; do { t[n++] = (char)('0' + e % 10); e /= 10; } while (e); while (n) b[k++] = t[--n];
    } else if (e10 < 0) {
        b[k++] = '0'; b[k++] = '.'; for (int i = 0; i < -e10 - 1; i++) b[k++] = '0'; for (int i = 0; i < nd; i++) b[k++] = dg[i];
    } else {
        for (int i = 0; i <= e10; i++) b[k++] = i < nd ? dg[i] : '0';
        if (nd > e10 + 1) { b[k++] = '.'; for (int i = e10 + 1; i < nd; i++) b[k++] = dg[i]; }
    }
    return str_n(b, (u32)k);
}
static double str_num(const char *s, u32 n, int whole) {   /* whole: the entire string must be a number */
    u32 i = 0; while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
    if (i == n) return whole ? 0 : 0.0 / 0.0;
    int neg = 0; if (s[i] == '-' || s[i] == '+') neg = s[i++] == '-';
    double v = 0; int any = 0;
    if (i + 1 < n && s[i] == '0' && (s[i + 1] | 32) == 'x') {
        i += 2; while (i < n) { int c = s[i] | 32, h = s[i] >= '0' && s[i] <= '9' ? s[i] - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (h < 0) break; v = v * 16 + h; i++; any = 1; }
    } else if (i + 8 <= n && !mem_cmp(s + i, "Infinity", 8)) { v = 1.0 / 0.0; i += 8; any = 1; }
    else {
        while (i < n && s[i] >= '0' && s[i] <= '9') { v = v * 10 + (s[i++] - '0'); any = 1; }
        if (i < n && s[i] == '.') { i++; double f = 0.1; while (i < n && s[i] >= '0' && s[i] <= '9') { v += (s[i++] - '0') * f; f /= 10; any = 1; } }
        if (any && i < n && (s[i] | 32) == 'e') {
            u32 j = i + 1; int en = 0; if (j < n && (s[j] == '-' || s[j] == '+')) en = s[j++] == '-';
            if (j < n && s[j] >= '0' && s[j] <= '9') { int e = 0; while (j < n && s[j] >= '0' && s[j] <= '9') { if (e < 10000) e = e * 10 + (s[j] - '0'); j++; } v *= js_pow(10, en ? -e : e); i = j; }
        }
    }
    if (!any) return 0.0 / 0.0;
    if (whole) { while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++; if (i != n) return 0.0 / 0.0; }
    return neg ? -v : v;
}

/* ------------------------------------------------------------------ objects */
static Obj *obj_new(Obj *proto) { Obj *o = alloc(sizeof(Obj)); o->proto = proto; return o; }
static Obj *P_obj, *P_func, *P_arr, *P_str, *P_num, *P_date, *P_re, *P_err, *G;   /* prototypes, the global object */
static Obj *O_loc, *O_doc;
static int same_ci(const Str *a, const Str *b) {
    if (a->len != b->len) return 0;
    for (u32 i = 0; i < a->len; i++) { char x = a->s[i], y = b->s[i]; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y) return 0; }
    return 1;
}
/* names typed on a 3DS keyboard often come out in the wrong case: when a name isn't found, one
 * that differs only in capitals is used instead (date -> Date, ALERT -> alert) */
static Prop *own_ci(Obj *o, const Str *k) { for (Prop *p = o->props; p; p = p->next) if (same_ci(p->key, k)) return p; return 0; }
static Prop *own(Obj *o, const Str *k) { for (Prop *p = o->props; p; p = p->next) if (str_same(p->key, k)) return p; return 0; }
static Prop *ownc(Obj *o, const char *k) { for (Prop *p = o->props; p; p = p->next) if (str_eq(p->key, k)) return p; return 0; }
static void set_own(Obj *o, Str *k, Val v) {
    Prop *p = own(o, k);
    if (!p) { p = alloc(sizeof(Prop)); p->key = k; p->next = o->props; o->props = p; }
    p->v = v;
}
static void setc(Obj *o, const char *k, Val v) { set_own(o, str_c(k), v); }
static Obj *native(Native f) { Obj *o = obj_new(P_func); o->kind = K_NATIVE; o->nat = f; return o; }
static void method(Obj *o, const char *k, Native f) { setc(o, k, vobj(native(f))); }
static void arr_push(Obj *a, Val v) {
    if (a->alen == a->acap) { u32 nc = a->acap ? a->acap * 2 : 8; Val *na = alloc(nc * sizeof(Val)); if (a->alen) memcpy(na, a->arr, a->alen * sizeof(Val)); a->arr = na; a->acap = nc; }
    a->arr[a->alen++] = v;
}
static Obj *arr_new(void) { Obj *a = obj_new(P_arr); a->kind = K_ARRAY; return a; }

/* conversions */
static Val call(Val f, Val self, Val *a, int n);
static Val get(Val base, Str *k);
static Str *to_str(Val v);
static double to_num(Val v) {
    switch (v.t) {
    case T_NUM: return v.n; case T_BOOL: return v.b; case T_NULL: return 0; case T_UNDEF: return 0.0 / 0.0;
    case T_STR: return str_num(v.s->s, v.s->len, 1);
    default: if (v.o->kind == K_DATE) return v.o->num; { Str *s = to_str(v); return str_num(s->s, s->len, 1); }
    }
}
static int truthy(Val v) {
    switch (v.t) { case T_BOOL: return v.b; case T_NUM: return v.n == v.n && v.n != 0; case T_STR: return v.s->len != 0; case T_OBJ: return 1; default: return 0; }
}
static Str *date_str(double ms);
static Str *to_str(Val v) {
    deep();
    switch (v.t) {
    case T_STR: return v.s; case T_NUM: return num_str(v.n); case T_BOOL: return str_c(v.b ? "true" : "false");
    case T_NULL: return str_c("null"); case T_UNDEF: return str_c("undefined");
    default: break;
    }
    Obj *o = v.o;
    if (o->kind == K_ARRAY) {
        Str *r = str_c("");
        for (u32 i = 0; i < o->alen; i++) { if (i) r = str_cat(r, str_c(",")); if (o->arr[i].t > T_NULL) r = str_cat(r, to_str(o->arr[i])); }
        return r;
    }
    if (o->kind == K_FUNC || o->kind == K_NATIVE) return str_c("function () { [code] }");
    if (o->kind == K_DATE) return date_str(o->num);
    if (o->host == 1) { Prop *p = ownc(o, "href"); if (p) return to_str(p->v); }
    if (o->kind == K_ERROR) { Prop *m = ownc(o, "message"); return str_cat(str_c("Error: "), m ? to_str(m->v) : str_c("")); }
    Val ts = get(v, str_c("toString"));
    if (ts.t == T_OBJ && ts.o->kind == K_FUNC) { Val r = call(ts, v, 0, 0); if (r.t != T_OBJ) return to_str(r); }
    return str_c("[object Object]");
}
static Val to_prim(Val v) { return v.t == T_OBJ ? vstr(to_str(v)) : v; }

/* errors */
static void fail(const char *m) { err_msg = m; __builtin_longjmp(jb, 1); }
static Val thrown;
static void throw_val(Val v) { thrown = v; err_msg = "uncaught exception"; __builtin_longjmp(jb, 1); }
static void throw_err(const char *m) {
    if (!P_err) fail(m);
    Obj *e = obj_new(P_err); e->kind = K_ERROR; setc(e, "message", vstr(str_c(m))); setc(e, "name", vstr(str_c("Error")));
    err_msg = m; thrown = vobj(e); __builtin_longjmp(jb, 1);
}

/* property access */
static int arr_index(const Str *k, u32 *idx) {
    if (!k->len || k->len > 9) return 0; u32 v = 0;
    for (u32 i = 0; i < k->len; i++) { if (k->s[i] < '0' || k->s[i] > '9') return 0; v = v * 10 + (u32)(k->s[i] - '0'); }
    if (k->len > 1 && k->s[0] == '0') return 0;
    *idx = v; return 1;
}
static int d_ci_ok(const Str *k) { return k->len > 1; }
static Val get(Val base, Str *k) {
    Obj *o;
    if (base.t == T_STR) {
        if (str_eq(k, "length")) return vnum(base.s->len);
        u32 i; if (arr_index(k, &i)) return i < base.s->len ? vstr(str_n(base.s->s + i, 1)) : UNDEF;
        o = P_str;
    } else if (base.t == T_NUM || base.t == T_BOOL) o = P_num;
    else if (base.t != T_OBJ) { Str *m = str_cat(str_c("can't read a property of "), to_str(base)); throw_err(m->s); return UNDEF; }
    else {
        o = base.o;
        if (o->kind == K_ARRAY) { if (str_eq(k, "length")) return vnum(o->alen); u32 i; if (arr_index(k, &i)) return i < o->alen ? o->arr[i] : UNDEF; }
    }
    Obj *o0 = o;
    for (int d = 0; o && d < 32; o = o->proto, d++) { Prop *p = own(o, k); if (p) return p->v; }
    for (o = o0; o && d_ci_ok(k); o = o->proto) { Prop *p = own_ci(o, k); if (p) return p->v; }   /* doc.Write -> write */
    return UNDEF;
}
static void nav_to(Str *u);
static void put(Val base, Str *k, Val v) {
    if (base.t != T_OBJ) { if (base.t <= T_NULL) throw_err("can't set a property of null or undefined"); return; }
    Obj *o = base.o;
    if (o->kind == K_ARRAY) {
        u32 i;
        if (arr_index(k, &i)) { if (i > 1000000) throw_err("array too long"); while (o->alen <= i) arr_push(o, UNDEF); o->arr[i] = v; return; }
        if (str_eq(k, "length")) { double n = to_num(v); if (n >= 0 && n < 1000000) { u32 L = (u32)n; while (o->alen < L) arr_push(o, UNDEF); o->alen = L; } return; }
    }
    if ((o->host == 1 && str_eq(k, "href")) || ((o->host == 2 || o->host == 3) && str_eq(k, "location"))) { nav_to(to_str(v)); return; }
    set_own(o, k, v);
}

/* ------------------------------------------------------------------ lexer */
enum { L_EOF, L_NUM, L_STR, L_ID, L_PUNC, L_REGEX };
static const char *src; static u32 sn, sp, line_start;
static struct { int t; u32 a, b; double n; Str *s; int nl; char p[5]; } tok, peek_tok;
static int have_peek, last_sig;                    /* last_sig: last token could end an expression */
static int is_id(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$' || c >= 128; }
static void lex(void) {
    int nl = 0;
    for (;;) {                                           /* spaces and comments (and HTML comment markers) */
        if (sp >= sn) break;
        char c = src[sp];
        if (c == '\n') { nl = 1; sp++; line_start = sp; continue; }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') { sp++; continue; }
        if (c == '/' && sp + 1 < sn && src[sp + 1] == '/') { while (sp < sn && src[sp] != '\n') sp++; continue; }
        if (c == '/' && sp + 1 < sn && src[sp + 1] == '*') { sp += 2; while (sp + 1 < sn && !(src[sp] == '*' && src[sp + 1] == '/')) { if (src[sp] == '\n') nl = 1; sp++; } sp += 2; continue; }
        if (c == '<' && sp + 3 < sn && !mem_cmp(src + sp, "<!--", 4)) { while (sp < sn && src[sp] != '\n') sp++; continue; }
        if (c == '-' && sp + 2 < sn && !mem_cmp(src + sp, "-->", 3)) { u32 q = line_start; int only = 1; while (q < sp) { if (src[q] != ' ' && src[q] != '\t') only = 0; q++; } if (only || nl) { while (sp < sn && src[sp] != '\n') sp++; continue; } }
        break;
    }
    tok.nl = nl; tok.a = sp;
    if (sp >= sn) { tok.t = L_EOF; return; }
    char c = src[sp];
    if ((c >= '0' && c <= '9') || (c == '.' && sp + 1 < sn && src[sp + 1] >= '0' && src[sp + 1] <= '9')) {
        u32 e = sp;
        if (c == '0' && e + 1 < sn && (src[e + 1] | 32) == 'x') { e += 2; while (e < sn && is_id(src[e])) e++; }
        else { while (e < sn && ((src[e] >= '0' && src[e] <= '9') || src[e] == '.')) e++;
               if (e < sn && (src[e] | 32) == 'e') { e++; if (e < sn && (src[e] == '+' || src[e] == '-')) e++; while (e < sn && src[e] >= '0' && src[e] <= '9') e++; } }
        tok.t = L_NUM; tok.n = str_num(src + sp, e - sp, 1); sp = e; last_sig = 1; return;
    }
    if (is_id((u8)c)) { u32 e = sp; while (e < sn && is_id((u8)src[e])) e++; tok.t = L_ID; tok.s = str_n(src + sp, e - sp); sp = e;
        last_sig = !(str_eq(tok.s, "return") || str_eq(tok.s, "typeof") || str_eq(tok.s, "case") || str_eq(tok.s, "in") || str_eq(tok.s, "new") || str_eq(tok.s, "delete") || str_eq(tok.s, "void") || str_eq(tok.s, "throw") || str_eq(tok.s, "else") || str_eq(tok.s, "do"));
        return; }
    if (c == '"' || c == '\'') {
        u32 e = sp + 1, end = sp + 1;
        while (end < sn && src[end] != c && src[end] != '\n') { if (src[end] == '\\' && end + 1 < sn) end++; end++; }
        char *b = alloc((end - sp) * 3 + 1); u32 k = 0;
        while (e < sn && src[e] != c && src[e] != '\n') {
            char d = src[e++];
            if (d == '\\' && e < sn) {
                d = src[e++];
                switch (d) {
                case 'n': d = '\n'; break; case 't': d = '\t'; break; case 'r': d = '\r'; break; case 'b': d = '\b'; break; case 'f': d = '\f'; break; case 'v': d = '\v'; break;
                case '0': d = 0; break; case '\n': continue;
                case 'x': case 'u': {
                    int len = d == 'x' ? 2 : 4; u32 v = 0; int ok = 1;
                    for (int q = 0; q < len; q++) { if (e >= sn) { ok = 0; break; } int h = src[e] | 32; h = src[e] >= '0' && src[e] <= '9' ? src[e] - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : -1; if (h < 0) { ok = 0; break; } v = v * 16 + (u32)h; e++; }
                    if (!ok) { d = len == 2 ? 'x' : 'u'; break; }
                    if (v < 0x80) d = (char)v;
                    else if (v < 0x800) { b[k++] = (char)(0xC0 | (v >> 6)); d = (char)(0x80 | (v & 63)); }
                    else { b[k++] = (char)(0xE0 | (v >> 12)); b[k++] = (char)(0x80 | ((v >> 6) & 63)); d = (char)(0x80 | (v & 63)); }
                    break; }
                default: break;
                }
            }
            b[k++] = d;
        }
        tok.t = L_STR; tok.s = str_n(b, k); sp = e < sn ? e + 1 : e; last_sig = 1; return;
    }
    if (c == '/' && !last_sig) {                         /* a regular expression literal */
        u32 e = sp + 1; int cls = 0;
        while (e < sn && src[e] != '\n' && (cls || src[e] != '/')) { if (src[e] == '\\') e++; else if (src[e] == '[') cls = 1; else if (src[e] == ']') cls = 0; e++; }
        tok.t = L_REGEX; tok.s = str_n(src + sp + 1, e > sp + 1 && e <= sn ? e - sp - 1 : 0); e++;
        u32 f = e; while (e < sn && is_id((u8)src[e])) e++;
        tok.n = 0; for (u32 q = f; q < e && q < sn; q++) { if (src[q] == 'g') tok.n += 1; if (src[q] == 'i') tok.n += 2; }
        sp = e; last_sig = 1; return;
    }
    static const char *const puncs[] = { ">>>=", "===", "!==", ">>>", "<<=", ">>=", "==", "!=", "<=", ">=", "&&", "||", "++", "--", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<", ">>", 0 };
    for (int i = 0; puncs[i]; i++) { u32 L = clen(puncs[i]); if (sp + L <= sn && !mem_cmp(src + sp, puncs[i], (int)L)) { tok.t = L_PUNC; memcpy(tok.p, puncs[i], L + 1); sp += L; last_sig = !mem_cmp(puncs[i], "++", 3) || !mem_cmp(puncs[i], "--", 3); return; } }
    tok.t = L_PUNC; tok.p[0] = c; tok.p[1] = 0; sp++;
    last_sig = c == ')' || c == ']' || c == '}';
}
static u32 save_sp, save_ls; static int save_sig;
static void next(void) { if (have_peek) { tok = peek_tok; have_peek = 0; sp = save_sp; line_start = save_ls; last_sig = save_sig; return; } lex(); }
static int is_p(const char *p) { return tok.t == L_PUNC && !mem_cmp(tok.p, p, (int)clen(p) + 1); }
static int is_kw(const char *k) { return tok.t == L_ID && str_eq(tok.s, k); }
static void expect(const char *p) { if (!is_p(p)) { static char m[40] = "expected "; m[9] = 0; cat_(m, p); fail(m); } next(); }
static int peek_is(const char *p) {                       /* one token of look-ahead */
    typeof(tok) cur = tok; u32 s0 = sp, l0 = line_start; int g0 = last_sig;
    lex(); peek_tok = tok; save_sp = sp; save_ls = line_start; save_sig = last_sig; have_peek = 1;
    int r = peek_tok.t == L_PUNC && !mem_cmp(peek_tok.p, p, (int)clen(p) + 1);
    tok = cur; sp = s0; line_start = l0; last_sig = g0;
    return r;
}

/* ------------------------------------------------------------------ parser */
enum { N_NUM, N_STR, N_ID, N_THIS, N_ARR, N_OBJ, N_FUNC, N_MEMBER, N_INDEX, N_CALL, N_NEW, N_UNARY, N_PRE, N_POST,
       N_BIN, N_AND, N_OR, N_COND, N_ASSIGN, N_COMMA, N_REGEX, N_TRUE, N_FALSE, N_NULL,
       S_VAR, S_EXPR, S_BLOCK, S_IF, S_FOR, S_FORIN, S_WHILE, S_DO, S_RET, S_BREAK, S_CONT, S_FUNC, S_SWITCH, S_TRY, S_THROW, S_EMPTY, S_CASE };
typedef struct Node { u8 t; char op[5]; struct Node *a, *b, *c, *d, *next; Str *s; double n; } Node;
static Node *mk(int t) { Node *x = alloc(sizeof(Node)); x->t = (u8)t; return x; }
static int depth;
static Node *expr(void); static Node *assign_expr(int no_in); static Node *stmt(void); static Node *func_rest(Str *name);
static int no_in_flag;
static Node *primary(void) {
    Node *x;
    if (tok.t == L_NUM) { x = mk(N_NUM); x->n = tok.n; next(); return x; }
    if (tok.t == L_STR) { x = mk(N_STR); x->s = tok.s; next(); return x; }
    if (tok.t == L_REGEX) { x = mk(N_REGEX); x->s = tok.s; x->n = tok.n; next(); return x; }
    if (tok.t == L_ID) {
        if (is_kw("function")) { next(); Str *nm = 0; if (tok.t == L_ID) { nm = tok.s; next(); } return func_rest(nm); }
        if (is_kw("this")) { next(); return mk(N_THIS); }
        if (is_kw("true")) { next(); return mk(N_TRUE); }
        if (is_kw("false")) { next(); return mk(N_FALSE); }
        if (is_kw("null")) { next(); return mk(N_NULL); }
        x = mk(N_ID); x->s = tok.s; next(); return x;
    }
    if (is_p("(")) { next(); x = expr(); expect(")"); return x; }
    if (is_p("[")) {
        next(); x = mk(N_ARR); Node **tail = &x->a;
        while (!is_p("]")) {
            if (tok.t == L_EOF) fail("unfinished array");
            Node *e = is_p(",") ? mk(S_EMPTY) : assign_expr(0);
            *tail = e; tail = &e->next;
            if (is_p(",")) next(); else break;
        }
        expect("]"); return x;
    }
    if (is_p("{")) {
        next(); x = mk(N_OBJ); Node **tail = &x->a;
        while (!is_p("}")) {
            Node *k = mk(N_STR);
            if (tok.t == L_ID || tok.t == L_STR) k->s = tok.s; else if (tok.t == L_NUM) k->s = num_str(tok.n); else fail("bad object key");
            next(); expect(":"); k->a = assign_expr(0);
            *tail = k; tail = &k->next;
            if (is_p(",")) next(); else break;
        }
        expect("}"); return x;
    }
    fail("unexpected token"); return 0;
}
static Node *args(void) {                                  /* after "(" */
    Node *first = 0, **tail = &first;
    while (!is_p(")")) { Node *e = assign_expr(0); *tail = e; tail = &e->next; if (is_p(",")) next(); else break; }
    expect(")"); return first;
}
static Node *new_target(void) {                          /* after "new": a name and its . / [ ] parts */
    Node *x; deep();
    if (is_kw("new")) { next(); x = mk(N_NEW); x->a = new_target(); if (is_p("(")) { next(); x->b = args(); } return x; }
    x = primary();
    for (;;) {
        if (is_p(".")) { next(); if (tok.t != L_ID) fail("expected a name after ."); Node *m = mk(N_MEMBER); m->a = x; m->s = tok.s; next(); x = m; }
        else if (is_p("[")) { next(); Node *m = mk(N_INDEX); m->a = x; m->b = expr(); expect("]"); x = m; }
        else return x;
    }
}
static Node *member(void) {
    Node *x;
    if (is_kw("new")) { next(); x = mk(N_NEW); x->a = new_target(); if (is_p("(")) { next(); x->b = args(); } }
    else x = primary();
    for (;;) {
        if (is_p(".")) { next(); if (tok.t != L_ID) fail("expected a name after ."); Node *m = mk(N_MEMBER); m->a = x; m->s = tok.s; next(); x = m; }
        else if (is_p("[")) { next(); Node *m = mk(N_INDEX); m->a = x; m->b = expr(); expect("]"); x = m; }
        else if (is_p("(")) { next(); Node *c = mk(N_CALL); c->a = x; c->b = args(); x = c; }
        else return x;
    }
}
static Node *postfix(void) {
    Node *x = member();
    if ((is_p("++") || is_p("--")) && !tok.nl) { Node *p = mk(N_POST); memcpy(p->op, tok.p, 3); p->a = x; next(); return p; }
    return x;
}
static Node *unary(void) {
    if (++depth > 120) fail("too deeply nested");
    Node *x;
    if (is_p("!") || is_p("-") || is_p("+") || is_p("~") || is_kw("typeof") || is_kw("void") || is_kw("delete")) {
        x = mk(N_UNARY); if (tok.t == L_ID) { memcpy(x->op, tok.s->s, tok.s->len > 4 ? 4 : tok.s->len); } else memcpy(x->op, tok.p, 2);
        next(); x->a = unary();
    } else if (is_p("++") || is_p("--")) { x = mk(N_PRE); memcpy(x->op, tok.p, 3); next(); x->a = unary(); }
    else x = postfix();
    depth--; return x;
}
static int prec(void) {
    if (tok.t == L_ID) { if (str_eq(tok.s, "instanceof")) return 7; if (str_eq(tok.s, "in") && !no_in_flag) return 7; return 0; }
    if (tok.t != L_PUNC) return 0;
    static const char *const ops[] = { "*", "/", "%", "+", "-", "<<", ">>", ">>>", "<", ">", "<=", ">=", "==", "!=", "===", "!==", "&", "^", "|", "&&", "||", 0 };
    static const u8 pr[] = { 10, 10, 10, 9, 9, 8, 8, 8, 7, 7, 7, 7, 6, 6, 6, 6, 5, 4, 3, 2, 1 };
    for (int i = 0; ops[i]; i++) if (!mem_cmp(tok.p, ops[i], (int)clen(ops[i]) + 1)) return pr[i];
    return 0;
}
static Node *binary(int min) {
    Node *x = unary();
    for (;;) {
        int p = prec(); if (!p || p < min) return x;
        Node *b; char op[5] = { 0 };
        if (tok.t == L_ID) { memcpy(op, tok.s->s, tok.s->len > 4 ? 4 : tok.s->len); if (str_eq(tok.s, "instanceof")) memcpy(op, "inst", 5); } else memcpy(op, tok.p, 5);
        next();
        Node *r = binary(p + 1);
        b = mk(!mem_cmp(op, "&&", 3) ? N_AND : !mem_cmp(op, "||", 3) ? N_OR : N_BIN); memcpy(b->op, op, 5); b->a = x; b->b = r; x = b;
    }
}
static Node *cond_expr(void) {
    Node *c = binary(1);
    if (!is_p("?")) return c;
    next(); Node *x = mk(N_COND); x->a = c; x->b = assign_expr(0); expect(":"); x->c = assign_expr(no_in_flag); return x;
}
static Node *assign_expr(int no_in) {
    int keep = no_in_flag; no_in_flag = no_in;
    if (++depth > 120) fail("too deeply nested");
    Node *l = cond_expr();
    static const char *const aops[] = { "=", "+=", "-=", "*=", "/=", "%=", "<<=", ">>=", ">>>=", "&=", "|=", "^=", 0 };
    for (int i = 0; aops[i]; i++) if (is_p(aops[i])) {
        if (l->t != N_ID && l->t != N_MEMBER && l->t != N_INDEX) fail("can't assign to that");
        Node *x = mk(N_ASSIGN); memcpy(x->op, tok.p, 5); next(); x->a = l; x->b = assign_expr(no_in); l = x; break;
    }
    depth--; no_in_flag = keep; return l;
}
static Node *expr(void) {
    Node *x = assign_expr(no_in_flag);
    while (is_p(",")) { next(); Node *c = mk(N_COMMA); c->a = x; c->b = assign_expr(no_in_flag); x = c; }
    return x;
}
static void semi(void) { if (is_p(";")) next(); }      /* semicolons are optional where a line or block ends */
static Node *block(void) {                               /* after "{" */
    Node *b = mk(S_BLOCK), **tail = &b->a;
    while (!is_p("}")) { if (tok.t == L_EOF) fail("missing }"); Node *s = stmt(); *tail = s; tail = &s->next; }
    next(); return b;
}
static Node *func_rest(Str *name) {
    Node *f = mk(N_FUNC); f->s = name; expect("(");
    Node **tail = &f->a;
    while (!is_p(")")) { if (tok.t != L_ID) fail("expected a parameter name"); Node *p = mk(N_ID); p->s = tok.s; *tail = p; tail = &p->next; next(); if (is_p(",")) next(); else break; }
    expect(")"); expect("{"); f->b = block(); return f;
}
static Node *var_list(void) {                             /* after "var" */
    Node *v = mk(S_VAR), **tail = &v->a;
    do {
        if (is_p(",")) next();
        if (tok.t != L_ID) fail("expected a variable name");
        Node *d = mk(N_ID); d->s = tok.s; next();
        if (is_p("=")) { next(); d->a = assign_expr(no_in_flag); }
        *tail = d; tail = &d->next;
    } while (is_p(","));
    return v;
}
static Node *stmt(void) {
    if (++depth > 120) fail("too deeply nested");
    Node *x;
    if (is_p("{")) { next(); x = block(); }
    else if (is_p(";")) { next(); x = mk(S_EMPTY); }
    else if (is_kw("var")) { next(); x = var_list(); semi(); }
    else if (is_kw("function") && !peek_is("(")) { next(); if (tok.t != L_ID) fail("expected a function name"); Str *nm = tok.s; next(); x = mk(S_FUNC); x->a = func_rest(nm); x->s = nm; }
    else if (is_kw("if")) { next(); expect("("); x = mk(S_IF); x->a = expr(); expect(")"); x->b = stmt(); if (is_kw("else")) { next(); x->c = stmt(); } }
    else if (is_kw("while")) { next(); expect("("); x = mk(S_WHILE); x->a = expr(); expect(")"); x->b = stmt(); }
    else if (is_kw("do")) { next(); x = mk(S_DO); x->b = stmt(); if (!is_kw("while")) fail("expected while"); next(); expect("("); x->a = expr(); expect(")"); semi(); }
    else if (is_kw("for")) {
        next(); expect("(");
        Node *init = 0;
        no_in_flag = 1;
        if (is_kw("var")) { next(); init = var_list(); } else if (!is_p(";")) init = expr();
        no_in_flag = 0;
        if (is_kw("in")) {
            if (!init || (init->t != S_VAR && init->t != N_ID && init->t != N_MEMBER && init->t != N_INDEX)) fail("unexpected in");
            next(); x = mk(S_FORIN); x->a = init; x->b = expr(); expect(")"); x->c = stmt();
        } else {
            x = mk(S_FOR); x->a = init; expect(";"); if (!is_p(";")) x->b = expr(); expect(";"); if (!is_p(")")) x->c = expr(); expect(")"); x->d = stmt();
        }
    }
    else if (is_kw("return")) { next(); x = mk(S_RET); if (!is_p(";") && !is_p("}") && !tok.nl && tok.t != L_EOF) x->a = expr(); semi(); }
    else if (is_kw("break")) { next(); x = mk(S_BREAK); if (tok.t == L_ID && !tok.nl) next(); semi(); }
    else if (is_kw("continue")) { next(); x = mk(S_CONT); if (tok.t == L_ID && !tok.nl) next(); semi(); }
    else if (is_kw("throw")) { next(); x = mk(S_THROW); x->a = expr(); semi(); }
    else if (is_kw("try")) {
        next(); expect("{"); x = mk(S_TRY); x->a = block();
        if (is_kw("catch")) { next(); expect("("); if (tok.t != L_ID) fail("expected a name"); x->s = tok.s; next(); expect(")"); expect("{"); x->b = block(); }
        if (is_kw("finally")) { next(); expect("{"); x->c = block(); }
    }
    else if (is_kw("switch")) {
        next(); expect("("); x = mk(S_SWITCH); x->a = expr(); expect(")"); expect("{");
        Node **tail = &x->b;
        while (!is_p("}")) {
            Node *c = mk(S_CASE);
            if (is_kw("case")) { next(); c->a = expr(); } else if (is_kw("default")) next(); else fail("expected case");
            expect(":");
            Node **st = &c->b;
            while (!is_kw("case") && !is_kw("default") && !is_p("}")) { if (tok.t == L_EOF) fail("missing }"); Node *s = stmt(); *st = s; st = &s->next; }
            *tail = c; tail = &c->next;
        }
        next();
    }
    else if (tok.t == L_ID && peek_is(":") && !is_kw("default")) { next(); next(); x = stmt(); }   /* labels are ignored */
    else { x = mk(S_EXPR); x->a = expr(); semi(); }
    depth--; return x;
}

/* ------------------------------------------------------------------ the evaluator */
typedef struct Env { struct Env *up; Obj *vars; } Env;
static Env *genv;
static long steps;
static int call_depth;
static __UINTPTR_TYPE__ stack_top;                    /* where the scripts' stack began */
enum { C_NORMAL, C_RETURN, C_BREAK, C_CONT };
static Val ret_val;
static void deep(void) { __UINTPTR_TYPE__ p = (__UINTPTR_TYPE__)__builtin_frame_address(0); if (stack_top - p > STACK_MOST && stack_top > p) { call_depth = 0; fail("too much recursion"); } }
static void tick(void) { if (++steps > 4000000) fail("the script ran too long"); deep(); }
static Prop *lookup(Env *e, Str *k) { for (; e; e = e->up) { Prop *p = own(e->vars, k); if (p) return p; } return 0; }
static Val *ref_var(Env *e, Str *k) { Prop *p = lookup(e, k); return p ? &p->v : 0; }
static Val eval(Node *x, Env *e);
static int exec(Node *x, Env *e);
static Val make_func(Node *f, Env *e) {
    Obj *o = obj_new(P_func); o->kind = K_FUNC; o->fn = f; o->env = e;
    Obj *proto = obj_new(P_obj); setc(proto, "constructor", vobj(o)); setc(o, "prototype", vobj(proto));
    return vobj(o);
}
static void hoist(Node *s, Env *e) {                       /* function declarations and vars, before running */
    for (; s; s = s->next) {
        if (s->t == S_FUNC) set_own(e->vars, s->s, make_func(s->a, e));
        else if (s->t == S_VAR) { for (Node *d = s->a; d; d = d->next) if (!own(e->vars, d->s)) set_own(e->vars, d->s, UNDEF); }
        else if (s->t == S_BLOCK) hoist(s->a, e);
        else if (s->t == S_IF) { hoist(s->b, e); if (s->c) hoist(s->c, e); }
        else if (s->t == S_FOR || s->t == S_FORIN) { if (s->a && s->a->t == S_VAR) hoist(s->a, e); hoist(s->t == S_FOR ? s->d : s->c, e); }
        else if (s->t == S_WHILE || s->t == S_DO) hoist(s->b, e);
        else if (s->t == S_TRY) { if (s->a) hoist(s->a->a, e); if (s->b) hoist(s->b->a, e); if (s->c) hoist(s->c->a, e); }
    }
}
/* hoist() looks one level into a statement's body only through ->next chains it is given:
 * statement bodies that are single statements are passed directly (their ->next is 0). */
static Val call(Val f, Val self, Val *a, int n) {
    if (f.t != T_OBJ || (f.o->kind != K_FUNC && f.o->kind != K_NATIVE)) throw_err("not a function");
    if (f.o->kind == K_NATIVE) return f.o->nat(self, a, n);
    if (++call_depth > 64) { call_depth = 0; fail("too much recursion"); }
    Node *fn = f.o->fn;
    Env *ne = alloc(sizeof(Env)); ne->up = f.o->env; ne->vars = obj_new(0);
    Obj *argo = arr_new(); for (int i = 0; i < n; i++) arr_push(argo, a[i]);
    setc(ne->vars, "arguments", vobj(argo));
    int i = 0; for (Node *p = fn->a; p; p = p->next, i++) set_own(ne->vars, p->s, i < n ? a[i] : UNDEF);
    if (fn->s && !own(ne->vars, fn->s)) set_own(ne->vars, fn->s, f);   /* a named function expression sees itself */
    setc(ne->vars, "this", self.t == T_OBJ ? self : self.t <= T_NULL ? vobj(G) : self);
    hoist(fn->b->a, ne);
    Val r = UNDEF;
    for (Node *s = fn->b->a; s; s = s->next) { int c = exec(s, ne); if (c == C_RETURN) { r = ret_val; break; } }
    call_depth--;
    return r;
}
static Val construct(Val f, Val *a, int n) {
    if (f.t != T_OBJ || (f.o->kind != K_FUNC && f.o->kind != K_NATIVE)) throw_err("not a constructor");
    Val pr = get(f, str_c("prototype"));
    Obj *o = obj_new(pr.t == T_OBJ ? pr.o : P_obj);
    if (f.o->kind == K_NATIVE) { Val r = f.o->nat(vobj(o), a, n); if (r.t == T_OBJ) return r; return vobj(o); }
    Val r = call(f, vobj(o), a, n);
    return r.t == T_OBJ ? r : vobj(o);
}
static int loose_eq(Val a, Val b) {
    if (a.t == b.t) {
        switch (a.t) { case T_UNDEF: case T_NULL: return 1; case T_NUM: return a.n == b.n; case T_BOOL: return a.b == b.b;
                       case T_STR: return str_same(a.s, b.s); default: return a.o == b.o; }
    }
    if (a.t <= T_NULL && b.t <= T_NULL) return 1;
    if (a.t <= T_NULL || b.t <= T_NULL) return 0;
    if (a.t == T_OBJ) a = to_prim(a); if (b.t == T_OBJ) b = to_prim(b);
    if (a.t == T_STR && b.t == T_STR) return str_same(a.s, b.s);
    return to_num(a) == to_num(b);
}
static int strict_eq(Val a, Val b) { if (a.t != b.t) return 0; return loose_eq(a, b); }
static int cmp_str(Str *a, Str *b) { u32 n = a->len < b->len ? a->len : b->len; for (u32 i = 0; i < n; i++) if (a->s[i] != b->s[i]) return (u8)a->s[i] < (u8)b->s[i] ? -1 : 1; return a->len < b->len ? -1 : a->len > b->len; }
static s32 to_i32(Val v) { double d = to_num(v); if (d != d || d > 1e300 || d < -1e300) return 0; d = d < 0 ? -fl(-d) : fl(d); double m = 4294967296.0; d -= fl(d / m) * m; return (s32)(u32)d; }
static Val binop(const char *op, Val a, Val b) {
    if (op[0] == '+' && !op[1]) {
        a = to_prim(a); b = to_prim(b);
        if (a.t == T_STR || b.t == T_STR) return vstr(str_cat(to_str(a), to_str(b)));
        return vnum(to_num(a) + to_num(b));
    }
    if (!mem_cmp(op, "==", 3)) return vbool(loose_eq(a, b));
    if (!mem_cmp(op, "!=", 3)) return vbool(!loose_eq(a, b));
    if (!mem_cmp(op, "===", 4)) return vbool(strict_eq(a, b));
    if (!mem_cmp(op, "!==", 4)) return vbool(!strict_eq(a, b));
    if (op[0] == '<' || op[0] == '>') {
        if (op[1] == op[0]) {                                /* shifts */
            s32 x = to_i32(a); u32 s = (u32)to_i32(b) & 31;
            if (op[0] == '<') return vnum((double)(s32)((u32)x << s));
            if (op[2] == '>') return vnum((double)((u32)x >> s));
            return vnum((double)(x >> s));
        }
        a = to_prim(a); b = to_prim(b);
        int r;                                               /* -1 less, 0 equal, 1 greater, 2 unordered */
        if (a.t == T_STR && b.t == T_STR) r = cmp_str(a.s, b.s);
        else { double x = to_num(a), y = to_num(b); r = x != x || y != y ? 2 : x < y ? -1 : x > y; }
        if (r == 2) return vbool(0);
        if (!mem_cmp(op, "<", 2)) return vbool(r < 0); if (!mem_cmp(op, ">", 2)) return vbool(r > 0);
        if (!mem_cmp(op, "<=", 3)) return vbool(r <= 0); return vbool(r >= 0);
    }
    if (!mem_cmp(op, "in", 3)) { if (b.t != T_OBJ) throw_err("'in' needs an object"); Val v = get(b, to_str(a)); return vbool(v.t != T_UNDEF || own(b.o, to_str(a))); }
    if (!mem_cmp(op, "inst", 5)) {
        if (a.t != T_OBJ || b.t != T_OBJ) return vbool(0);
        Val pr = get(b, str_c("prototype")); if (pr.t != T_OBJ) return vbool(0);
        for (Obj *o = a.o->proto; o; o = o->proto) if (o == pr.o) return vbool(1);
        return vbool(0);
    }
    if (op[0] == '&' || op[0] == '|' || op[0] == '^') { s32 x = to_i32(a), y = to_i32(b); return vnum(op[0] == '&' ? x & y : op[0] == '|' ? x | y : x ^ y); }
    double x = to_num(a), y = to_num(b);
    switch (op[0]) {
    case '-': return vnum(x - y); case '*': return vnum(x * y); case '/': return vnum(x / y);
    case '%': { if (y == 0 || x != x || y != y) return vnum(0.0 / 0.0); double q = x / y; q = q < 0 ? -fl(-q) : fl(q); return vnum(x - q * y); }
    }
    return UNDEF;
}
static Val regex_new(Str *src, double flags);
static Val eval_ref_get(Node *x, Env *e, Val *base, Str **key) {   /* a member's object and key */
    *base = eval(x->a, e);
    *key = x->t == N_MEMBER ? x->s : to_str(eval(x->b, e));
    return get(*base, *key);
}
static void assign_to(Node *t, Env *e, Val v) {
    if (t->t == N_ID) {
        if (str_eq(t->s, "location")) { Prop *p = lookup(e, t->s); if (!p || p == own(G, t->s)) { nav_to(to_str(v)); return; } }
        Val *r = ref_var(e, t->s);
        if (r) *r = v; else set_own(G, t->s, v);           /* undeclared: a global */
        return;
    }
    if (t->t != N_MEMBER && t->t != N_INDEX) throw_err("can't assign to that");
    Val base = eval(t->a, e); Str *k = t->t == N_MEMBER ? t->s : to_str(eval(t->b, e));
    put(base, k, v);
}
static Val *eval_args(Node *a, Env *e, int *n) {           /* a call's arguments, all of them */
    int k = 0; for (Node *q = a; q; q = q->next) k++;
    Val *v = alloc((u32)(k ? k : 1) * sizeof(Val)); *n = k;
    for (k = 0; a; a = a->next) { Val x = eval(a, e); v[k++] = x; } return v;
}
static Val eval(Node *x, Env *e) {
    tick();
    switch (x->t) {
    case N_NUM: return vnum(x->n);
    case N_STR: return vstr(x->s);
    case N_REGEX: return regex_new(x->s, x->n);
    case N_TRUE: return vbool(1);
    case N_FALSE: return vbool(0);
    case N_NULL: return vnull();
    case N_THIS: { Prop *p = lookup(e, str_c("this")); return p ? p->v : vobj(G); }
    case N_ID: {
        Prop *p = lookup(e, x->s);
        if (!p) {
            if (str_eq(x->s, "undefined")) return UNDEF;
            for (Env *f = e; f && !p; f = f->up) p = own_ci(f->vars, x->s);      /* date -> Date */
            if (p) return p->v;
            Str *m = str_cat(str_cat(str_c("'"), x->s), str_c("' is not defined")); throw_err(m->s);
        }
        return p->v;
    }
    case N_ARR: { Obj *a = arr_new(); for (Node *n = x->a; n; n = n->next) arr_push(a, n->t == S_EMPTY ? UNDEF : eval(n, e)); return vobj(a); }
    case N_OBJ: { Obj *o = obj_new(P_obj); for (Node *n = x->a; n; n = n->next) set_own(o, n->s, eval(n->a, e)); return vobj(o); }
    case N_FUNC: {
        if (x->s) { Env *ne = alloc(sizeof(Env)); ne->up = e; ne->vars = obj_new(0); Val f = make_func(x, ne); set_own(ne->vars, x->s, f); return f; }
        return make_func(x, e);
    }
    case N_MEMBER: case N_INDEX: { Val b; Str *k; return eval_ref_get(x, e, &b, &k); }
    case N_CALL: {
        Val self = UNDEF, f;
        if (x->a->t == N_MEMBER || x->a->t == N_INDEX) { Str *k; f = eval_ref_get(x->a, e, &self, &k);
            if (f.t != T_OBJ) { Str *m = str_cat(k, str_c(" is not a function")); throw_err(m->s); } }
        else { f = eval(x->a, e); if (f.t != T_OBJ && x->a->t == N_ID) { Str *m = str_cat(x->a->s, str_c(" is not a function")); throw_err(m->s); } }
        int n; Val *ap = eval_args(x->b, e, &n);
        return call(f, self, ap, n);
    }
    case N_NEW: {
        Val f = eval(x->a, e); int n; Val *ap = eval_args(x->b, e, &n);
        return construct(f, ap, n);
    }
    case N_UNARY: {
        const char *op = x->op;
        if (op[0] == 't') {                                  /* typeof */
            if (x->a->t == N_ID && !lookup(e, x->a->s)) { Prop *p = 0; for (Env *f = e; f && !p; f = f->up) p = own_ci(f->vars, x->a->s); if (!p) return vstr(str_c("undefined")); }
            Val v = eval(x->a, e);
            static const char *const nm[] = { "undefined", "object", "boolean", "number", "string" };
            if (v.t != T_OBJ) return vstr(str_c(nm[v.t]));
            return vstr(str_c(v.o->kind == K_FUNC || v.o->kind == K_NATIVE ? "function" : "object"));
        }
        if (op[0] == 'd') {                                  /* delete */
            if (x->a->t == N_MEMBER || x->a->t == N_INDEX) {
                Val b = eval(x->a->a, e); Str *k = x->a->t == N_MEMBER ? x->a->s : to_str(eval(x->a->b, e));
                if (b.t == T_OBJ) { Prop **pp = &b.o->props; while (*pp) { if (str_same((*pp)->key, k)) { *pp = (*pp)->next; break; } pp = &(*pp)->next; } }
            }
            return vbool(1);
        }
        Val v = eval(x->a, e);
        switch (op[0]) { case '!': return vbool(!truthy(v)); case '-': return vnum(-to_num(v)); case '+': return vnum(to_num(v)); case '~': return vnum(~to_i32(v)); case 'v': return UNDEF; }
        return UNDEF;
    }
    case N_PRE: case N_POST: {
        Val old = eval(x->a, e); double o = to_num(old), nv = x->op[0] == '+' ? o + 1 : o - 1;
        assign_to(x->a, e, vnum(nv));
        return vnum(x->t == N_PRE ? nv : o);
    }
    case N_BIN: return binop(x->op, eval(x->a, e), eval(x->b, e));
    case N_AND: { Val a = eval(x->a, e); return truthy(a) ? eval(x->b, e) : a; }
    case N_OR: { Val a = eval(x->a, e); return truthy(a) ? a : eval(x->b, e); }
    case N_COND: return truthy(eval(x->a, e)) ? eval(x->b, e) : eval(x->c, e);
    case N_COMMA: eval(x->a, e); return eval(x->b, e);
    case N_ASSIGN: {
        Val v;
        if (x->op[0] == '=') v = eval(x->b, e);
        else { char op[5] = { 0 }; int L = (int)clen(x->op) - 1; memcpy(op, x->op, (u32)L); v = binop(op, eval(x->a, e), eval(x->b, e)); }
        assign_to(x->a, e, v);
        return v;
    }
    default: fail("unknown expression"); return UNDEF;
    }
}
static int exec_list(Node *s, Env *e) { for (; s; s = s->next) { int c = exec(s, e); if (c != C_NORMAL) return c; } return C_NORMAL; }
static int exec(Node *x, Env *e) {
    tick();
    switch (x->t) {
    case S_EMPTY: case S_FUNC: return C_NORMAL;
    case S_EXPR: eval(x->a, e); return C_NORMAL;
    case S_VAR:
        for (Node *d = x->a; d; d = d->next) {
            if (!d->a) { if (!lookup(e, d->s)) set_own(e->vars, d->s, UNDEF); continue; }
            Val v = eval(d->a, e);
            Env *f = e; while (f && !own(f->vars, d->s)) f = f->up;
            set_own(f ? f->vars : e->vars, d->s, v);
        }
        return C_NORMAL;
    case S_BLOCK: return exec_list(x->a, e);
    case S_IF: if (truthy(eval(x->a, e))) return exec(x->b, e); return x->c ? exec(x->c, e) : C_NORMAL;
    case S_WHILE: case S_DO: {
        int first = x->t == S_DO;
        while (first || truthy(eval(x->a, e))) {
            first = 0;
            int c = exec(x->b, e);
            if (c == C_BREAK) break; if (c == C_RETURN) return c;
        }
        return C_NORMAL;
    }
    case S_FOR: {
        if (x->a) { if (x->a->t == S_VAR) exec(x->a, e); else eval(x->a, e); }
        while (!x->b || truthy(eval(x->b, e))) {
            int c = exec(x->d, e);
            if (c == C_BREAK) break; if (c == C_RETURN) return c;
            if (x->c) eval(x->c, e);
        }
        return C_NORMAL;
    }
    case S_FORIN: {
        Val o = eval(x->b, e);
        if (o.t != T_OBJ && o.t != T_STR) return C_NORMAL;
        Node *target = x->a->t == S_VAR ? x->a->a : x->a;
        if (x->a->t == S_VAR) exec(x->a, e);
        Obj *keys = arr_new();
        if (o.t == T_STR) { for (u32 i = 0; i < o.s->len; i++) arr_push(keys, vstr(num_str(i))); }
        else {
            if (o.o->kind == K_ARRAY) for (u32 i = 0; i < o.o->alen; i++) arr_push(keys, vstr(num_str(i)));
            Prop *ps[512]; int np = 0;                       /* properties in the order they were made */
            for (Prop *p = o.o->props; p && np < 512; p = p->next) if (!str_eq(p->key, "prototype")) ps[np++] = p;
            while (np) arr_push(keys, vstr(ps[--np]->key));
        }
        for (u32 i = 0; i < keys->alen; i++) {
            assign_to(target->t == N_ID ? target : target, e, keys->arr[i]);
            int c = exec(x->c, e);
            if (c == C_BREAK) break; if (c == C_RETURN) return c;
        }
        return C_NORMAL;
    }
    case S_RET: ret_val = x->a ? eval(x->a, e) : UNDEF; return C_RETURN;
    case S_BREAK: return C_BREAK;
    case S_CONT: return C_CONT;
    case S_THROW: throw_val(eval(x->a, e)); return C_NORMAL;
    case S_SWITCH: {
        Val v = eval(x->a, e); Node *start = 0, *def = 0;
        for (Node *c = x->b; c; c = c->next) { if (!c->a) { def = c; continue; } if (strict_eq(v, eval(c->a, e))) { start = c; break; } }
        if (!start) start = def;
        for (Node *c = start; c; c = c->next) { int r = exec_list(c->b, e); if (r == C_BREAK) break; if (r != C_NORMAL) return r; }
        return C_NORMAL;
    }
    case S_TRY: {
        void *buf[5]; void **outer = jb; int depth0 = call_depth, r = C_NORMAL;
        jb = buf;
        if (__builtin_setjmp(buf) == 0) { r = exec(x->a, e); jb = outer; }
        else {
            jb = outer; call_depth = depth0;
            if (!x->b) { if (x->c) exec(x->c, e); __builtin_longjmp(jb, 1); }
            Val ex = thrown; if (ex.t == T_UNDEF) { Obj *er = obj_new(P_err); er->kind = K_ERROR; setc(er, "message", vstr(str_c(err_msg))); ex = vobj(er); }
            if (!mem_cmp(err_msg, "the script ran too long", 23) || !mem_cmp(err_msg, "out of memory", 13)) __builtin_longjmp(jb, 1);   /* not catchable */
            thrown = UNDEF;
            Env *ce = alloc(sizeof(Env)); ce->up = e; ce->vars = obj_new(0); set_own(ce->vars, x->s, ex);
            r = exec(x->b, ce);
        }
        if (x->c) { int f = exec(x->c, e); if (f != C_NORMAL) return f; }
        return r;
    }
    default: eval(x, e); return C_NORMAL;
    }
}

/* ------------------------------------------------------------------ regular expressions
 * Backtracking matcher: literals, ., [...] and [^...] with ranges, \d \w \s \D \W \S \b, ^ $,
 * * + ? {n,m} (greedy), groups (...) and (?:...) with alternation |; flags g and i. */
static int re_icase;
static const char *re_end;
static int re_class(const char *p, char c, const char **after) {   /* p after '[' */
    int neg = 0, ok = 0; if (*p == '^') { neg = 1; p++; }
    int first = 1;
    while (*p && (*p != ']' || first)) {
        first = 0;
        char a = *p++, lo, hi;
        if (a == '\\' && *p) {
            char k = *p++;
            int m = k == 'd' ? (c >= '0' && c <= '9') : k == 'w' ? is_id((u8)c) && c != '$' : k == 's' ? (c == ' ' || c == '\t' || c == '\n' || c == '\r') :
                    k == 'D' ? !(c >= '0' && c <= '9') : k == 'W' ? !(is_id((u8)c) && c != '$') : k == 'S' ? !(c == ' ' || c == '\t' || c == '\n' || c == '\r') : -1;
            if (m >= 0) { if (m) ok = 1; continue; }
            a = k == 'n' ? '\n' : k == 't' ? '\t' : k;
        }
        lo = a; hi = a;
        if (*p == '-' && p[1] && p[1] != ']') { hi = p[1]; p += 2; if (hi == '\\' && *p) hi = *p++; }
        char cc = c, l2 = lo, h2 = hi;
        if (re_icase) { if (cc >= 'A' && cc <= 'Z') cc += 32; if (l2 >= 'A' && l2 <= 'Z' && h2 >= 'A' && h2 <= 'Z') { l2 += 32; h2 += 32; } }
        if ((c >= lo && c <= hi) || (cc >= l2 && cc <= h2)) ok = 1;
    }
    *after = *p ? p + 1 : p;
    return ok != neg;
}
static const char *re_atom_end(const char *p) {             /* the end of one atom */
    if (*p == '\\') return p[1] ? p + 2 : p + 1;
    if (*p == '[') { p++; if (*p == '^') p++; if (*p == ']') p++; while (*p && *p != ']') { if (*p == '\\' && p[1]) p++; p++; } return *p ? p + 1 : p; }
    if (*p == '(') { int d = 1; p++; while (*p && d) { if (*p == '\\' && p[1]) p++; else if (*p == '(') d++; else if (*p == ')') d--; p++; } return p; }
    return p + 1;
}
static const char *re_s0, *re_send;
static int re_match_here(const char *p, const char *pe, const char *s, const char **out, int lvl);
static int re_one(const char *p, const char *ae, const char *s, const char **next_s) {   /* one atom at s */
    if (s >= re_send) return 0;
    char c = *s;
    if (*p == '.') { if (c == '\n') return 0; *next_s = s + 1; return 1; }
    if (*p == '[') { const char *a; if (!re_class(p + 1, c, &a)) return 0; *next_s = s + 1; return 1; }
    char want = *p;
    if (*p == '\\') {
        char k = p[1];
        int m = k == 'd' ? (c >= '0' && c <= '9') : k == 'w' ? (is_id((u8)c) && c != '$') : k == 's' ? (c == ' ' || c == '\t' || c == '\n' || c == '\r') :
                k == 'D' ? !(c >= '0' && c <= '9') : k == 'W' ? !(is_id((u8)c) && c != '$') : k == 'S' ? !(c == ' ' || c == '\t' || c == '\n' || c == '\r') : -1;
        if (m >= 0) { if (!m) return 0; *next_s = s + 1; return 1; }
        want = k == 'n' ? '\n' : k == 't' ? '\t' : k == 'r' ? '\r' : k;
    }
    (void)ae;
    char a = c, b = want; if (re_icase) { if (a >= 'A' && a <= 'Z') a += 32; if (b >= 'A' && b <= 'Z') b += 32; }
    if (a != b) return 0;
    *next_s = s + 1; return 1;
}
static int re_alt(const char *p, const char *pe, const char *s, const char **out, int lvl);
static int re_match_here(const char *p, const char *pe, const char *s, const char **out, int lvl) {
    if (lvl > 400) return 0;
    tick();
    if (p >= pe) { *out = s; return 1; }
    if (*p == '^') return s == re_s0 && re_match_here(p + 1, pe, s, out, lvl + 1);
    if (*p == '$' && p + 1 == pe) { if (s == re_send) { *out = s; return 1; } return 0; }
    if (*p == '\\' && p[1] == 'b') {
        int bw = s > re_s0 && is_id((u8)s[-1]) && s[-1] != '$', aw = s < re_send && is_id((u8)*s) && *s != '$';
        return bw != aw && re_match_here(p + 2, pe, s, out, lvl + 1);
    }
    const char *ae = re_atom_end(p), *q = ae;
    int mn = 1, mx = 1;
    if (q < pe && (*q == '*' || *q == '+' || *q == '?')) { mn = *q == '+'; mx = *q == '?' ? 1 : 1 << 30; q++; }
    else if (q < pe && *q == '{') {
        const char *r = q + 1; int a = 0, b = -1, ok = 0;
        while (r < pe && *r >= '0' && *r <= '9') { if (a < 100000) a = a * 10 + (*r - '0'); r++; ok = 1; }
        if (r < pe && *r == ',') { r++; if (r < pe && *r >= '0' && *r <= '9') { b = 0; while (r < pe && *r >= '0' && *r <= '9') { if (b < 100000) b = b * 10 + (*r - '0'); r++; } } else b = 1 << 30; } else b = a;
        if (ok && r < pe && *r == '}') { mn = a; mx = b; q = r + 1; }
    }
    if (q < pe && *q == '?') q++;                            /* lazy marks: treated as greedy */
    if (*p == '(') {                                         /* a group: try each count, longest first */
        const char *gp = p + 1, *ge = ae - 1; if (gp + 1 < ge && gp[0] == '?' && gp[1] == ':') gp += 2;
        const char *pos[64]; int n = 0; pos[0] = s;
        while (n < mx && n < 63) { const char *o; if (!re_alt(gp, ge, pos[n], &o, lvl + 1) || o == pos[n]) break; pos[++n] = o; }
        for (; n >= mn; n--) if (re_match_here(q, pe, pos[n], out, lvl + 1)) return 1;
        return 0;
    }
    const char *t = s; int n = 0;
    while (n < mx) { const char *nx; if (!re_one(p, ae, t, &nx)) break; t = nx; n++; }
    for (; n >= mn; n--) { if (re_match_here(q, pe, s + n, out, lvl + 1)) return 1; }
    return 0;
}
static int re_alt(const char *p, const char *pe, const char *s, const char **out, int lvl) {
    const char *a = p;
    for (;;) {                                               /* split at top-level '|' */
        const char *b = a; int d = 0;
        while (b < pe) { if (*b == '\\' && b + 1 < pe) { b += 2; continue; } if (*b == '[') { b = re_atom_end(b); continue; } if (*b == '(') d++; else if (*b == ')') d--; else if (*b == '|' && !d) break; b++; }
        if (re_match_here(a, b, s, out, lvl)) return 1;
        if (b >= pe) return 0;
        a = b + 1;
    }
}
static int re_search(Str *re, int icase, const char *s, u32 n, u32 from, u32 *ms, u32 *me) {
    re_icase = icase; re_s0 = s; re_send = s + n; re_end = re->s + re->len;
    for (u32 i = from; i <= n; i++) { const char *o; if (re_alt(re->s, re->s + re->len, s + i, &o, 0)) { *ms = i; *me = (u32)(o - s); return 1; } }
    return 0;
}

/* ------------------------------------------------------------------ built-ins */
#define ARG(i) ((i) < n ? a[i] : UNDEF)
static Str *this_str(Val self) { return to_str(self); }
static Val regex_new(Str *s, double flags) { Obj *o = obj_new(P_re); o->kind = K_REGEX; o->src = s; o->num = flags; setc(o, "source", vstr(s)); setc(o, "global", vbool((int)flags & 1)); setc(o, "lastIndex", vnum(0)); return vobj(o); }
static int is_re(Val v) { return v.t == T_OBJ && v.o->kind == K_REGEX; }
/* String */
static Val s_charAt(Val self, Val *a, int n) { Str *s = this_str(self); double i = to_num(ARG(0)); if (i != i) i = 0; return (i >= 0 && i < s->len) ? vstr(str_n(s->s + (u32)i, 1)) : vstr(str_c("")); }
static Val s_charCodeAt(Val self, Val *a, int n) { Str *s = this_str(self); double i = to_num(ARG(0)); if (i != i) i = 0; return (i >= 0 && i < s->len) ? vnum((u8)s->s[(u32)i]) : vnum(0.0 / 0.0); }
static Val s_indexOf(Val self, Val *a, int n) {
    Str *s = this_str(self), *f = to_str(ARG(0)); double st = n > 1 ? to_num(a[1]) : 0; if (st != st || st < 0) st = 0;
    for (u32 i = (u32)st; i + f->len <= s->len; i++) if (!mem_cmp(s->s + i, f->s, (int)f->len)) return vnum(i);
    return vnum(-1);
}
static Val s_lastIndexOf(Val self, Val *a, int n) {
    Str *s = this_str(self), *f = to_str(ARG(0)); (void)n;
    for (int i = (int)s->len - (int)f->len; i >= 0; i--) if (!mem_cmp(s->s + i, f->s, (int)f->len)) return vnum(i);
    return vnum(-1);
}
static int clampi(double d, int lo, int hi) { if (d != d) return lo; if (d < lo) return lo; if (d > hi) return hi; return (int)d; }
static Val s_substring(Val self, Val *a, int n) {
    Str *s = this_str(self); int L = (int)s->len, x = clampi(to_num(ARG(0)), 0, L), y = n > 1 && a[1].t != T_UNDEF ? clampi(to_num(a[1]), 0, L) : L;
    if (x > y) { int t = x; x = y; y = t; }
    return vstr(str_n(s->s + x, (u32)(y - x)));
}
static Val s_substr(Val self, Val *a, int n) {
    Str *s = this_str(self); int L = (int)s->len; double st = to_num(ARG(0)); if (st < 0) st += L;
    int x = clampi(st, 0, L), cnt = n > 1 && a[1].t != T_UNDEF ? clampi(to_num(a[1]), 0, L - x) : L - x;
    return vstr(str_n(s->s + x, (u32)cnt));
}
static Val s_slice(Val self, Val *a, int n) {
    Str *s = this_str(self); int L = (int)s->len; double x = to_num(ARG(0)), y = n > 1 && a[1].t != T_UNDEF ? to_num(a[1]) : L;
    if (x < 0) x += L; if (y < 0) y += L; int i = clampi(x, 0, L), j = clampi(y, 0, L);
    return vstr(str_n(s->s + i, (u32)(j > i ? j - i : 0)));
}
static Val s_case(Val self, int up) { Str *s = this_str(self), *r = str_n(s->s, s->len); for (u32 i = 0; i < r->len; i++) { char c = r->s[i]; if (up && c >= 'a' && c <= 'z') r->s[i] = c - 32; if (!up && c >= 'A' && c <= 'Z') r->s[i] = c + 32; } return vstr(r); }
static Val s_lower(Val self, Val *a, int n) { (void)a; (void)n; return s_case(self, 0); }
static Val s_upper(Val self, Val *a, int n) { (void)a; (void)n; return s_case(self, 1); }
static Val s_split(Val self, Val *a, int n) {
    Str *s = this_str(self); Obj *r = arr_new();
    if (!n || a[0].t == T_UNDEF) { arr_push(r, vstr(s)); return vobj(r); }
    if (is_re(a[0])) {
        u32 from = 0, ms, me, last = 0;
        while (from <= s->len && re_search(a[0].o->src, ((int)a[0].o->num & 2) != 0, s->s, s->len, from, &ms, &me)) {
            if (me == ms) { if (ms >= s->len) break; if (ms == 0 && last == 0) { from = 1; continue; } }
            arr_push(r, vstr(str_n(s->s + last, ms - last))); last = me; from = me > ms ? me : ms + 1;
        }
        arr_push(r, vstr(str_n(s->s + last, s->len - last))); return vobj(r);
    }
    Str *d = to_str(a[0]);
    if (!d->len) { for (u32 i = 0; i < s->len; i++) arr_push(r, vstr(str_n(s->s + i, 1))); return vobj(r); }
    u32 st = 0;
    for (u32 i = 0; i + d->len <= s->len;) { if (!mem_cmp(s->s + i, d->s, (int)d->len)) { arr_push(r, vstr(str_n(s->s + st, i - st))); i += d->len; st = i; } else i++; }
    arr_push(r, vstr(str_n(s->s + st, s->len - st)));
    return vobj(r);
}
static Str *repl_text(Val with, Str *s, u32 ms, u32 me) {
    if (with.t == T_OBJ && (with.o->kind == K_FUNC || with.o->kind == K_NATIVE)) { Val arg[3] = { vstr(str_n(s->s + ms, me - ms)), vnum(ms), vstr(s) }; return to_str(call(with, UNDEF, arg, 3)); }
    Str *w = to_str(with);
    for (u32 i = 0; i + 1 < w->len; i++) if (w->s[i] == '$' && w->s[i + 1] == '&') { Str *r = str_cat(str_n(w->s, i), str_cat(str_n(s->s + ms, me - ms), str_n(w->s + i + 2, w->len - i - 2))); return r; }
    return w;
}
static Val s_replace(Val self, Val *a, int n) {
    Str *s = this_str(self); Val with = ARG(1);
    if (is_re(ARG(0))) {
        int g = (int)a[0].o->num & 1, ic = ((int)a[0].o->num & 2) != 0; Str *r = str_c(""); u32 from = 0, last = 0, ms, me;
        while (from <= s->len && re_search(a[0].o->src, ic, s->s, s->len, from, &ms, &me)) {
            r = str_cat(r, str_n(s->s + last, ms - last)); r = str_cat(r, repl_text(with, s, ms, me)); last = me;
            from = me > ms ? me : ms + 1; if (me == ms && ms < s->len) { r = str_cat(r, str_n(s->s + ms, 1)); last = ms + 1; }
            if (!g) break;
        }
        return vstr(str_cat(r, str_n(s->s + (last < s->len ? last : s->len), last < s->len ? s->len - last : 0)));
    }
    Str *f = to_str(ARG(0));
    for (u32 i = 0; i + f->len <= s->len; i++) if (!mem_cmp(s->s + i, f->s, (int)f->len))
        return vstr(str_cat(str_cat(str_n(s->s, i), repl_text(with, s, i, i + f->len)), str_n(s->s + i + f->len, s->len - i - f->len)));
    return vstr(s);
}
static Val s_match(Val self, Val *a, int n) {
    Str *s = this_str(self); (void)n; u32 ms, me;
    Val re = is_re(ARG(0)) ? a[0] : regex_new(to_str(ARG(0)), 0);
    int g = (int)re.o->num & 1, ic = ((int)re.o->num & 2) != 0;
    Obj *r = arr_new(); u32 from = 0;
    while (from <= s->len && re_search(re.o->src, ic, s->s, s->len, from, &ms, &me)) { arr_push(r, vstr(str_n(s->s + ms, me - ms))); if (!g) { setc(r, "index", vnum(ms)); break; } from = me > ms ? me : ms + 1; }
    return r->alen ? vobj(r) : vnull();
}
static Val s_search(Val self, Val *a, int n) { Str *s = this_str(self); (void)n; u32 ms, me; Val re = is_re(ARG(0)) ? a[0] : regex_new(to_str(ARG(0)), 0); return vnum(re_search(re.o->src, ((int)re.o->num & 2) != 0, s->s, s->len, 0, &ms, &me) ? (double)ms : -1); }
static Val s_toString(Val self, Val *a, int n) {
    (void)a; (void)n;
    if (self.t == T_NUM && n && a[0].t == T_NUM && a[0].n >= 2 && a[0].n <= 36 && a[0].n != 10) {
        int base = (int)a[0].n; double v = self.n; int neg = v < 0; if (neg) v = -v; v = fl(v);
        char b[70]; int k = 0; do { double q = fl(v / base); int d = (int)(v - q * base); b[k++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v = q; } while (v >= 1 && k < 66);
        if (neg) b[k++] = '-'; char o[70]; for (int i = 0; i < k; i++) o[i] = b[k - 1 - i]; return vstr(str_n(o, (u32)k));
    }
    return vstr(to_str(self));
}
static Val s_concat(Val self, Val *a, int n) { Str *r = this_str(self); for (int i = 0; i < n; i++) r = str_cat(r, to_str(a[i])); return vstr(r); }
static Val s_tag(Val self, const char *open, const char *close) { return vstr(str_cat(str_cat(str_c(open), this_str(self)), str_c(close))); }
static Val s_bold(Val self, Val *a, int n) { (void)a; (void)n; return s_tag(self, "<b>", "</b>"); }
static Val s_italics(Val self, Val *a, int n) { (void)a; (void)n; return s_tag(self, "<i>", "</i>"); }
static Val s_link(Val self, Val *a, int n) { Str *u = to_str(ARG(0)); return vstr(str_cat(str_cat(str_cat(str_c("<a href=\""), u), str_c("\">")), str_cat(this_str(self), str_c("</a>")))); }
static Val s_fontcolor(Val self, Val *a, int n) { Str *c = to_str(ARG(0)); return vstr(str_cat(str_cat(str_cat(str_c("<font color=\""), c), str_c("\">")), str_cat(this_str(self), str_c("</font>")))); }
static Val s_toFixed(Val self, Val *a, int n) {
    double v = to_num(self); int d = clampi(to_num(ARG(0)), 0, 15); double m = js_pow(10, d);
    double r = fl(v * m + 0.5) / m; Str *s = num_str(r);
    if (!d) return vstr(s);
    u32 dot = 0; while (dot < s->len && s->s[dot] != '.') dot++;
    Str *o = s; if (dot == s->len) o = str_cat(o, str_c("."));
    int have = dot == s->len ? 0 : (int)(s->len - dot - 1);
    while (have < d) { o = str_cat(o, str_c("0")); have++; }
    return vstr(o);
}
static Val f_fromCharCode(Val self, Val *a, int n) { (void)self; char b[64]; int k = 0; for (int i = 0; i < n && k < 60; i++) { u32 c = (u32)to_num(a[i]); if (c < 0x80) b[k++] = (char)c; else if (c < 0x800) { b[k++] = (char)(0xC0 | (c >> 6)); b[k++] = (char)(0x80 | (c & 63)); } else { b[k++] = (char)(0xE0 | (c >> 12)); b[k++] = (char)(0x80 | ((c >> 6) & 63)); b[k++] = (char)(0x80 | (c & 63)); } } return vstr(str_n(b, (u32)k)); }
static Val f_String(Val self, Val *a, int n) { (void)self; return vstr(n ? to_str(a[0]) : str_c("")); }
/* Array */
static Obj *this_arr(Val self) { if (self.t != T_OBJ || self.o->kind != K_ARRAY) throw_err("not an array"); return self.o; }
static Val a_push(Val self, Val *a, int n) { Obj *o = this_arr(self); for (int i = 0; i < n; i++) arr_push(o, a[i]); return vnum(o->alen); }
static Val a_pop(Val self, Val *a, int n) { (void)a; (void)n; Obj *o = this_arr(self); if (!o->alen) return UNDEF; return o->arr[--o->alen]; }
static Val a_shift(Val self, Val *a, int n) { (void)a; (void)n; Obj *o = this_arr(self); if (!o->alen) return UNDEF; Val v = o->arr[0]; for (u32 i = 1; i < o->alen; i++) o->arr[i - 1] = o->arr[i]; o->alen--; return v; }
static Val a_unshift(Val self, Val *a, int n) { Obj *o = this_arr(self); for (int k = n - 1; k >= 0; k--) { arr_push(o, UNDEF); for (u32 i = o->alen - 1; i > 0; i--) o->arr[i] = o->arr[i - 1]; o->arr[0] = a[k]; } return vnum(o->alen); }
static Val a_join(Val self, Val *a, int n) {
    Obj *o = this_arr(self); Str *sep = n && a[0].t != T_UNDEF ? to_str(a[0]) : str_c(","), *r = str_c("");
    for (u32 i = 0; i < o->alen; i++) { if (i) r = str_cat(r, sep); if (o->arr[i].t > T_NULL) r = str_cat(r, to_str(o->arr[i])); }
    return vstr(r);
}
static Val a_reverse(Val self, Val *a, int n) { (void)a; (void)n; Obj *o = this_arr(self); for (u32 i = 0; i < o->alen / 2; i++) { Val t = o->arr[i]; o->arr[i] = o->arr[o->alen - 1 - i]; o->arr[o->alen - 1 - i] = t; } return self; }
static Val a_slice(Val self, Val *a, int n) {
    Obj *o = this_arr(self), *r = arr_new(); int L = (int)o->alen; double x = to_num(ARG(0)), y = n > 1 && a[1].t != T_UNDEF ? to_num(a[1]) : L;
    if (x < 0) x += L; if (y < 0) y += L; for (int i = clampi(x, 0, L); i < clampi(y, 0, L); i++) arr_push(r, o->arr[i]); return vobj(r);
}
static Val a_concat(Val self, Val *a, int n) {
    Obj *o = this_arr(self), *r = arr_new(); for (u32 i = 0; i < o->alen; i++) arr_push(r, o->arr[i]);
    for (int k = 0; k < n; k++) { if (a[k].t == T_OBJ && a[k].o->kind == K_ARRAY) for (u32 i = 0; i < a[k].o->alen; i++) arr_push(r, a[k].o->arr[i]); else arr_push(r, a[k]); }
    return vobj(r);
}
static Val a_splice(Val self, Val *a, int n) {
    Obj *o = this_arr(self), *r = arr_new(); int L = (int)o->alen; double s0 = to_num(ARG(0)); if (s0 < 0) s0 += L;
    int st = clampi(s0, 0, L), cnt = n > 1 ? clampi(to_num(a[1]), 0, L - st) : L - st;
    for (int i = 0; i < cnt; i++) arr_push(r, o->arr[st + i]);
    Obj *t = arr_new(); for (int i = 0; i < st; i++) arr_push(t, o->arr[i]); for (int i = 2; i < n; i++) arr_push(t, a[i]); for (int i = st + cnt; i < L; i++) arr_push(t, o->arr[i]);
    o->arr = t->arr; o->alen = t->alen; o->acap = t->acap; return vobj(r);
}
static Val sort_fn;
static int sort_less(Val x, Val y) {
    tick();
    if (x.t == T_UNDEF) return 0; if (y.t == T_UNDEF) return 1;
    if (sort_fn.t == T_OBJ) { Val ar[2] = { x, y }; return to_num(call(sort_fn, UNDEF, ar, 2)) < 0; }
    return cmp_str(to_str(x), to_str(y)) < 0;
}
static Val a_sort(Val self, Val *a, int n) {
    Obj *o = this_arr(self); sort_fn = ARG(0); (void)n;
    for (u32 i = 1; i < o->alen; i++) { Val v = o->arr[i]; u32 j = i; while (j > 0 && sort_less(v, o->arr[j - 1])) { o->arr[j] = o->arr[j - 1]; j--; } o->arr[j] = v; }   /* stable insertion sort */
    return self;
}
static Val a_indexOf(Val self, Val *a, int n) { Obj *o = this_arr(self); for (u32 i = 0; i < o->alen; i++) if (strict_eq(o->arr[i], ARG(0))) return vnum(i); (void)n; return vnum(-1); }
static Val f_Array(Val self, Val *a, int n) {
    (void)self; Obj *r = arr_new();
    if (n == 1 && a[0].t == T_NUM) { u32 L = (u32)clampi(a[0].n, 0, 1000000); for (u32 i = 0; i < L; i++) arr_push(r, UNDEF); }
    else for (int i = 0; i < n; i++) arr_push(r, a[i]);
    return vobj(r);
}
/* Object, Number, Boolean, Function */
static Val f_Object(Val self, Val *a, int n) { (void)self; if (n && a[0].t == T_OBJ) return a[0]; return vobj(obj_new(P_obj)); }
static Val f_Number(Val self, Val *a, int n) { (void)self; return vnum(n ? to_num(a[0]) : 0); }
static Val f_Boolean(Val self, Val *a, int n) { (void)self; return vbool(n && truthy(a[0])); }
static Val o_hasOwn(Val self, Val *a, int n) { (void)n; if (self.t != T_OBJ) return vbool(0); Str *k = to_str(ARG(0)); if (self.o->kind == K_ARRAY) { u32 i; if (arr_index(k, &i)) return vbool(i < self.o->alen); } return vbool(own(self.o, k) != 0); }
static Val o_toString(Val self, Val *a, int n) { (void)a; (void)n; if (self.t == T_OBJ && self.o->kind == K_PLAIN) return vstr(str_c("[object Object]")); return vstr(to_str(self)); }
static Val fn_call(Val self, Val *a, int n) { return call(self, ARG(0), n > 1 ? a + 1 : 0, n > 1 ? n - 1 : 0); }
static Val fn_apply(Val self, Val *a, int n) {
    Val arr = n > 1 ? a[1] : UNDEF; Val av[32]; int k = 0;
    if (arr.t == T_OBJ && arr.o->kind == K_ARRAY) for (u32 i = 0; i < arr.o->alen && k < 32; i++) av[k++] = arr.o->arr[i];
    Val *ap = alloc((u32)(k ? k : 1) * sizeof(Val)); memcpy(ap, av, (u32)k * sizeof(Val));
    return call(self, ARG(0), ap, k);
}
static Val f_Error(Val self, Val *a, int n) { Obj *e = self.t == T_OBJ && self.o->proto == P_err ? self.o : obj_new(P_err); e->kind = K_ERROR; setc(e, "message", vstr(n ? to_str(a[0]) : str_c(""))); return vobj(e); }
static Val f_RegExp(Val self, Val *a, int n) { (void)self; Str *fl_ = n > 1 ? to_str(a[1]) : str_c(""); double f = 0; for (u32 i = 0; i < fl_->len; i++) { if (fl_->s[i] == 'g') f += 1; if (fl_->s[i] == 'i') f += 2; } return regex_new(is_re(ARG(0)) ? a[0].o->src : to_str(ARG(0)), f); }
static Val re_test(Val self, Val *a, int n) { (void)n; if (!is_re(self)) return vbool(0); Str *s = to_str(ARG(0)); u32 ms, me; return vbool(re_search(self.o->src, ((int)self.o->num & 2) != 0, s->s, s->len, 0, &ms, &me)); }
static Val re_exec(Val self, Val *a, int n) { if (!is_re(self)) return vnull(); Val re = self; Val arg[1] = { re }; (void)n; return s_match(vstr(to_str(ARG(0))), arg, 1); }
/* globals */
static Val g_parseInt(Val self, Val *a, int n) {
    (void)self; Str *s = to_str(ARG(0)); int base = n > 1 && a[1].t != T_UNDEF ? (int)to_num(a[1]) : 0; u32 i = 0;
    while (i < s->len && (s->s[i] == ' ' || s->s[i] == '\t' || s->s[i] == '\n')) i++;
    int neg = 0; if (i < s->len && (s->s[i] == '-' || s->s[i] == '+')) neg = s->s[i++] == '-';
    if ((base == 0 || base == 16) && i + 1 < s->len && s->s[i] == '0' && (s->s[i + 1] | 32) == 'x') { i += 2; base = 16; }
    if (base < 2 || base > 36) base = 10;   /* (0: decimal unless it starts 0x) */
    double v = 0; int any = 0;
    for (; i < s->len; i++) { int c = s->s[i] | 32, d = s->s[i] >= '0' && s->s[i] <= '9' ? s->s[i] - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : 99; if (d >= base) break; v = v * base + d; any = 1; }
    return vnum(any ? (neg ? -v : v) : 0.0 / 0.0);
}
static Val g_parseFloat(Val self, Val *a, int n) { (void)self; (void)n; Str *s = to_str(ARG(0)); return vnum(str_num(s->s, s->len, 0)); }
static Val g_isNaN(Val self, Val *a, int n) { (void)self; (void)n; double d = to_num(ARG(0)); return vbool(d != d); }
static Val g_isFinite(Val self, Val *a, int n) { (void)self; (void)n; double d = to_num(ARG(0)); return vbool(d == d && d < 1.7e308 && d > -1.7e308); }
static Val g_escape(Val self, Val *a, int n, const char *keep) {
    (void)self; (void)n; Str *s = to_str(ARG(0)); char *b = alloc(s->len * 3 + 1); u32 k = 0;
    for (u32 i = 0; i < s->len; i++) { u8 c = (u8)s->s[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); for (const char *q = keep; *q && !ok; q++) if (c == (u8)*q) ok = 1;
        if (ok) b[k++] = (char)c; else { b[k++] = '%'; b[k++] = "0123456789ABCDEF"[c >> 4]; b[k++] = "0123456789ABCDEF"[c & 15]; } }
    return vstr(str_n(b, k));
}
static Val g_esc(Val self, Val *a, int n) { return g_escape(self, a, n, "@*_+-./"); }
static Val g_encURIc(Val self, Val *a, int n) { return g_escape(self, a, n, "-_.!~*'()"); }
static Val g_encURI(Val self, Val *a, int n) { return g_escape(self, a, n, "-_.!~*'();/?:@&=+$,#"); }
static Val g_unescape(Val self, Val *a, int n) {
    (void)self; (void)n; Str *s = to_str(ARG(0)); char *b = alloc(s->len + 1); u32 k = 0;
    for (u32 i = 0; i < s->len; i++) {
        if (s->s[i] == '%' && i + 2 < s->len) { int h1 = s->s[i + 1] | 32, h2 = s->s[i + 2] | 32; h1 = s->s[i + 1] <= '9' ? s->s[i + 1] - '0' : h1 - 'a' + 10; h2 = s->s[i + 2] <= '9' ? s->s[i + 2] - '0' : h2 - 'a' + 10;
            if (h1 >= 0 && h1 < 16 && h2 >= 0 && h2 < 16) { b[k++] = (char)(h1 * 16 + h2); i += 2; continue; } }
        b[k++] = s->s[i] == '+' && 0 ? ' ' : s->s[i];
    }
    return vstr(str_n(b, k));
}
/* Math */
static u32 rnd_state = 2463534242u;
static Val m_floor(Val s, Val *a, int n) { (void)s; (void)n; return vnum(fl(to_num(ARG(0)))); }
static Val m_ceil(Val s, Val *a, int n) { (void)s; (void)n; double x = to_num(ARG(0)); double f = fl(x); return vnum(f == x ? x : f + 1); }
static Val m_round(Val s, Val *a, int n) { (void)s; (void)n; return vnum(fl(to_num(ARG(0)) + 0.5)); }
static Val m_abs(Val s, Val *a, int n) { (void)s; (void)n; double x = to_num(ARG(0)); return vnum(x < 0 ? -x : x); }
static Val m_sqrt(Val s, Val *a, int n) { (void)s; (void)n; return vnum(js_sqrt(to_num(ARG(0)))); }
static Val m_pow(Val s, Val *a, int n) { (void)s; (void)n; return vnum(js_pow(to_num(ARG(0)), to_num(ARG(1)))); }
static Val m_random(Val s, Val *a, int n) { (void)s; (void)a; (void)n; rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 17; rnd_state ^= rnd_state << 5; return vnum((rnd_state >> 8) / 16777216.0); }
static Val m_max(Val s, Val *a, int n) { (void)s; double r = -1.0 / 0.0; for (int i = 0; i < n; i++) { double x = to_num(a[i]); if (x != x) return vnum(x); if (x > r) r = x; } return vnum(r); }
static Val m_min(Val s, Val *a, int n) { (void)s; double r = 1.0 / 0.0; for (int i = 0; i < n; i++) { double x = to_num(a[i]); if (x != x) return vnum(x); if (x < r) r = x; } return vnum(r); }
static Val m_sin(Val s, Val *a, int n) { (void)s; (void)n; return vnum(js_sin(to_num(ARG(0)))); }
static Val m_cos(Val s, Val *a, int n) { (void)s; (void)n; return vnum(js_sin(to_num(ARG(0)) + 1.5707963267948966)); }
static Val m_log(Val s, Val *a, int n) { (void)s; (void)n; return vnum(js_log(to_num(ARG(0)))); }
static Val m_exp(Val s, Val *a, int n) { (void)s; (void)n; return vnum(js_exp(to_num(ARG(0)))); }
/* Date (local time is the 3DS clock; no time zones) */
static s32 days_civil(int y, int m, int d) { y -= m <= 2; s32 era = (y >= 0 ? y : y - 399) / 400; u32 yoe = (u32)(y - era * 400); u32 doy = (153 * (u32)(m + (m > 2 ? -3 : 9)) + 2) / 5 + (u32)d - 1; u32 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy; return era * 146097 + (s32)doe - 719468; }
static void civil(s32 z, int *y, int *m, int *d) { z += 719468; s32 era = (z >= 0 ? z : z - 146096) / 146097; u32 doe = (u32)(z - era * 146097); u32 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; int yy = (int)yoe + era * 400; u32 doy = doe - (365 * yoe + yoe / 4 - yoe / 100); u32 mp = (5 * doy + 2) / 153; *d = (int)(doy - (153 * mp + 2) / 5 + 1); *m = (int)(mp < 10 ? mp + 3 : mp - 9); *y = yy + (*m <= 2); }
static double now_ms(void) { RtcTime r; plat_rtc(&r); if (!r.ok) return 0; return ((double)days_civil(r.year, r.month, r.day) * 86400.0 + r.hour * 3600 + r.min * 60 + r.sec) * 1000.0 + plat_ms() % 1000; }
static void parts(double ms, int *y, int *mo, int *d, int *h, int *mi, int *s, int *wd) {
    if (!(ms > -8.64e15 && ms < 8.64e15)) ms = 0;
    double days = fl(ms / 86400000.0); s32 z = (s32)days; double rem = ms - days * 86400000.0; int sec = (int)(rem / 1000);
    civil(z, y, mo, d); *h = sec / 3600; *mi = sec / 60 % 60; *s = sec % 60; *wd = (int)(((z % 7) + 11) % 7);
}
static const char *const MON[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
static const char *const WDAY[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static Str *date_str(double ms) {
    int y, mo, d, h, mi, s, wd; parts(ms, &y, &mo, &d, &h, &mi, &s, &wd); char b[48] = "";
    char t[12]; cat_(b, WDAY[wd]); cat_(b, " "); cat_(b, MON[mo - 1]); cat_(b, " "); itoa_(d, t); cat_(b, t); cat_(b, " ");
    itoa_(y, t); cat_(b, t); cat_(b, " "); if (h < 10) cat_(b, "0"); itoa_(h, t); cat_(b, t); cat_(b, ":"); if (mi < 10) cat_(b, "0"); itoa_(mi, t); cat_(b, t); cat_(b, ":"); if (s < 10) cat_(b, "0"); itoa_(s, t); cat_(b, t);
    return str_c(b);
}
static double this_date(Val self) { if (self.t != T_OBJ || self.o->kind != K_DATE) throw_err("not a Date"); return self.o->num; }
static Val f_Date(Val self, Val *a, int n) {
    double ms = now_ms();
    if (n == 1) ms = a[0].t == T_STR ? now_ms() : to_num(a[0]);
    else if (n >= 2) { int v[7] = { 1970, 0, 1, 0, 0, 0, 0 }; for (int i = 0; i < n && i < 7; i++) v[i] = clampi(to_num(a[i]), -100000000, 100000000); if (v[0] >= 0 && v[0] < 100) v[0] += 1900;
        int yy = clampi(v[0], -200000, 200000), mm = clampi(v[1], -1200000, 1200000), my = mm < 0 ? -((11 - mm) / 12) : mm / 12;      /* month -1: last December */
        ms = ((double)days_civil(yy + my, mm - my * 12 + 1, 1) + v[2] - 1) * 86400000.0 + v[3] * 3600000.0 + v[4] * 60000.0 + v[5] * 1000.0 + v[6]; }
    if (self.t != T_OBJ || self.o->proto != P_date) return vstr(date_str(ms));   /* Date() called plainly: a string */
    self.o->kind = K_DATE; self.o->num = ms; return self;
}
#define DATE_GET(nm, expr) static Val nm(Val self, Val *a, int n) { (void)a; (void)n; int y, mo, d, h, mi, s, wd; double ms = this_date(self); parts(ms, &y, &mo, &d, &h, &mi, &s, &wd); (void)y; (void)mo; (void)d; (void)h; (void)mi; (void)s; (void)wd; return vnum(expr); }
DATE_GET(d_year, y) DATE_GET(d_yy, y - 1900) DATE_GET(d_month, mo - 1) DATE_GET(d_date, d) DATE_GET(d_day, wd)
DATE_GET(d_hours, h) DATE_GET(d_minutes, mi) DATE_GET(d_seconds, s)
static Val d_ms(Val self, Val *a, int n) { (void)a; (void)n; double ms = this_date(self); return vnum(ms - fl(ms / 1000) * 1000); }
static Val d_time(Val self, Val *a, int n) { (void)a; (void)n; return vnum(this_date(self)); }
static Val d_tz(Val self, Val *a, int n) { (void)self; (void)a; (void)n; return vnum(0); }
static Val d_str(Val self, Val *a, int n) { (void)a; (void)n; return vstr(date_str(this_date(self))); }
static Val d_settime(Val self, Val *a, int n) { (void)n; this_date(self); self.o->num = to_num(ARG(0)); return vnum(self.o->num); }

/* ------------------------------------------------------------------ the browser */
static char *out_buf; static u32 *out_len, out_max;
static char nav_url[256]; static int nav_back_flag;
static char alerts[512];
static Obj *timers; static Str *page_url;
static void out_put(Str *s) { if (!out_buf) return; for (u32 i = 0; i < s->len && *out_len < out_max; i++) out_buf[(*out_len)++] = s->s[i]; }
static void nav_to(Str *u) { u32 k = 0; for (; k < u->len && k < 255; k++) nav_url[k] = u->s[k]; nav_url[k] = 0; }
static Val b_write(Val self, Val *a, int n) { (void)self; for (int i = 0; i < n; i++) out_put(to_str(a[i])); return UNDEF; }
static Val b_writeln(Val self, Val *a, int n) { b_write(self, a, n); out_put(str_c("\n")); return UNDEF; }
static Val b_alert(Val self, Val *a, int n) {
    (void)self; (void)n; Str *s = to_str(ARG(0)); int k = (int)clen(alerts);
    for (u32 i = 0; i < s->len && k < (int)sizeof alerts - 2; i++) alerts[k++] = s->s[i] == '\n' ? ' ' : s->s[i];
    if (k < (int)sizeof alerts - 1) alerts[k++] = '\n'; alerts[k] = 0; return UNDEF;
}
static Val b_confirm(Val self, Val *a, int n) { b_alert(self, a, n); return vbool(1); }
static Val b_prompt(Val self, Val *a, int n) { (void)self; return n > 1 ? a[1] : vnull(); }
static Val b_open(Val self, Val *a, int n) { (void)self; (void)n; if (ARG(0).t != T_UNDEF) nav_to(to_str(a[0])); return vobj(G); }
static Val b_nothing(Val self, Val *a, int n) { (void)self; (void)a; (void)n; return UNDEF; }
static Val b_false(Val self, Val *a, int n) { (void)self; (void)a; (void)n; return vbool(0); }
static Val b_back(Val self, Val *a, int n) { (void)self; (void)a; (void)n; nav_back_flag = 1; return UNDEF; }
static Val b_go(Val self, Val *a, int n) { (void)self; (void)n; if (to_num(ARG(0)) < 0) nav_back_flag = 1; return UNDEF; }
static Val b_loc_set(Val self, Val *a, int n) { (void)self; (void)n; nav_to(to_str(ARG(0))); return UNDEF; }
static Val b_reload(Val self, Val *a, int n) { (void)self; (void)a; (void)n; nav_to(page_url); return UNDEF; }
static Val b_setTimeout(Val self, Val *a, int n) { (void)self; (void)n; arr_push(timers, ARG(0)); return vnum(timers->alen); }
static Val b_element(Val self, Val *a, int n);
static Val b_eval(Val self, Val *a, int n);
static Val b_elements(Val self, Val *a, int n) { (void)self; (void)a; (void)n; return vobj(arr_new()); }
static Val b_element(Val self, Val *a, int n) {                /* a stand-in element: settable, harmless */
    (void)self; (void)a; (void)n;
    Obj *el = obj_new(P_obj); setc(el, "style", vobj(obj_new(P_obj))); setc(el, "innerHTML", vstr(str_c(""))); setc(el, "value", vstr(str_c("")));
    method(el, "appendChild", b_nothing); method(el, "setAttribute", b_nothing); method(el, "getAttribute", b_nothing); method(el, "focus", b_nothing); method(el, "submit", b_nothing);
    return vobj(el);
}
static Obj *sel_obj;
void js_set_select(const char *const *values, int n, int selected) {
    if (!G) return;
    void *buf[5]; void **outer = jb; jb = buf; stack_top = 0; if (__builtin_setjmp(buf)) { jb = outer; sel_obj = 0; return; }      /* no memory left */
    sel_obj = obj_new(P_obj); Obj *opts = arr_new();
    for (int i = 0; i < n; i++) { Obj *o = obj_new(P_obj); setc(o, "value", vstr(str_c(values[i]))); setc(o, "text", vstr(str_c(values[i]))); arr_push(opts, vobj(o)); }
    setc(sel_obj, "options", vobj(opts)); setc(sel_obj, "selectedIndex", vnum(selected));
    setc(sel_obj, "value", vstr(str_c(selected >= 0 && selected < n ? values[selected] : "")));
    jb = outer;
}
static void url_part(Obj *loc, Str *u) {                      /* location.href and its pieces */
    setc(loc, "href", vstr(u));
    u32 i = 0; Str *proto = str_c("http:"), *host = str_c(""), *path = str_c("/"), *search = str_c(""), *hash = str_c("");
    for (u32 k = 0; k + 2 < u->len; k++) if (u->s[k] == ':' && u->s[k + 1] == '/' && u->s[k + 2] == '/') { proto = str_n(u->s, k + 1); i = k + 3; break; }
    u32 h0 = i; while (i < u->len && u->s[i] != '/' && u->s[i] != '?' && u->s[i] != '#') i++; host = str_n(u->s + h0, i - h0);
    u32 p0 = i; while (i < u->len && u->s[i] != '?' && u->s[i] != '#') i++; if (i > p0) path = str_n(u->s + p0, i - p0);
    u32 q0 = i; while (i < u->len && u->s[i] != '#') i++; if (i > q0) search = str_n(u->s + q0, i - q0);
    if (i < u->len) hash = str_n(u->s + i, u->len - i);
    setc(loc, "protocol", vstr(proto)); setc(loc, "host", vstr(host)); setc(loc, "hostname", vstr(host)); setc(loc, "pathname", vstr(path));
    setc(loc, "search", vstr(search)); setc(loc, "hash", vstr(hash)); setc(loc, "port", vstr(str_c("")));
}
static Obj *ctor(const char *name, Native f, Obj *proto) { Obj *c = native(f); setc(c, "prototype", vobj(proto)); setc(proto, "constructor", vobj(c)); setc(G, name, vobj(c)); return c; }
void js_page(const char *url, const char *title) {
    used = 0; err_msg = ""; nav_url[0] = 0; nav_back_flag = 0; alerts[0] = 0; steps = 0; call_depth = 0; sel_obj = 0; timers = 0; thrown = UNDEF; stack_top = 0;
    void *buf[5]; void **outer = jb; jb = buf;
    if (__builtin_setjmp(buf)) { jb = outer; G = 0; return; }
    P_obj = obj_new(0); P_func = obj_new(P_obj); P_arr = obj_new(P_obj); P_str = obj_new(P_obj); P_num = obj_new(P_obj);
    P_date = obj_new(P_obj); P_re = obj_new(P_obj); P_err = obj_new(P_obj);
    G = obj_new(P_obj); G->host = 2;
    genv = alloc(sizeof(Env)); genv->vars = G;
    page_url = str_c(url ? url : "");
    method(P_obj, "hasOwnProperty", o_hasOwn); method(P_obj, "toString", o_toString);
    method(P_func, "call", fn_call); method(P_func, "apply", fn_apply);
    static const struct { const char *n; Native f; } sm[] = {
        { "charAt", s_charAt }, { "charCodeAt", s_charCodeAt }, { "indexOf", s_indexOf }, { "lastIndexOf", s_lastIndexOf }, { "substring", s_substring },
        { "substr", s_substr }, { "slice", s_slice }, { "toLowerCase", s_lower }, { "toUpperCase", s_upper }, { "split", s_split }, { "replace", s_replace },
        { "match", s_match }, { "search", s_search }, { "toString", s_toString }, { "valueOf", s_toString }, { "concat", s_concat }, { "bold", s_bold },
        { "italics", s_italics }, { "link", s_link }, { "fontcolor", s_fontcolor }, { "toFixed", s_toFixed }, { 0, 0 } };
    for (int i = 0; sm[i].n; i++) { method(P_str, sm[i].n, sm[i].f); }
    method(P_num, "toString", s_toString); method(P_num, "toFixed", s_toFixed); method(P_num, "valueOf", s_toString);
    static const struct { const char *n; Native f; } am[] = { { "push", a_push }, { "pop", a_pop }, { "shift", a_shift }, { "unshift", a_unshift }, { "join", a_join },
        { "reverse", a_reverse }, { "slice", a_slice }, { "concat", a_concat }, { "splice", a_splice }, { "sort", a_sort }, { "indexOf", a_indexOf }, { "toString", a_join }, { 0, 0 } };
    for (int i = 0; am[i].n; i++) method(P_arr, am[i].n, am[i].f);
    static const struct { const char *n; Native f; } dm[] = { { "getFullYear", d_year }, { "getYear", d_yy }, { "getMonth", d_month }, { "getDate", d_date }, { "getDay", d_day },
        { "getHours", d_hours }, { "getMinutes", d_minutes }, { "getSeconds", d_seconds }, { "getMilliseconds", d_ms }, { "getTime", d_time }, { "valueOf", d_time },
        { "getTimezoneOffset", d_tz }, { "toString", d_str }, { "toLocaleString", d_str }, { "toGMTString", d_str }, { "toUTCString", d_str }, { "toLocaleDateString", d_str },
        { "toLocaleTimeString", d_str }, { "setTime", d_settime },
        { "getUTCFullYear", d_year }, { "getUTCMonth", d_month }, { "getUTCDate", d_date }, { "getUTCDay", d_day }, { "getUTCHours", d_hours }, { "getUTCMinutes", d_minutes }, { "getUTCSeconds", d_seconds }, { 0, 0 } };
    for (int i = 0; dm[i].n; i++) method(P_date, dm[i].n, dm[i].f);
    method(P_re, "test", re_test); method(P_re, "exec", re_exec);
    method(P_err, "toString", o_toString); setc(P_err, "name", vstr(str_c("Error"))); setc(P_err, "message", vstr(str_c("")));
    Obj *S = ctor("String", f_String, P_str); method(S, "fromCharCode", f_fromCharCode);
    ctor("Array", f_Array, P_arr); ctor("Object", f_Object, P_obj); ctor("Boolean", f_Boolean, obj_new(P_obj));
    ctor("Date", f_Date, P_date); ctor("RegExp", f_RegExp, P_re); ctor("Error", f_Error, P_err); ctor("Function", b_nothing, P_func);
    Obj *N = ctor("Number", f_Number, P_num); setc(N, "MAX_VALUE", vnum(1.7976931348623157e308)); setc(N, "MIN_VALUE", vnum(5e-324)); setc(N, "NaN", vnum(0.0 / 0.0));
    Obj *M = obj_new(P_obj); setc(G, "Math", vobj(M));
    static const struct { const char *n; Native f; } mm[] = { { "floor", m_floor }, { "ceil", m_ceil }, { "round", m_round }, { "abs", m_abs }, { "sqrt", m_sqrt }, { "pow", m_pow },
        { "random", m_random }, { "max", m_max }, { "min", m_min }, { "sin", m_sin }, { "cos", m_cos }, { "log", m_log }, { "exp", m_exp }, { 0, 0 } };
    for (int i = 0; mm[i].n; i++) method(M, mm[i].n, mm[i].f);
    setc(M, "PI", vnum(3.141592653589793)); setc(M, "E", vnum(2.718281828459045)); setc(M, "LN2", vnum(0.6931471805599453)); setc(M, "SQRT2", vnum(1.4142135623730951));
    rnd_state ^= plat_ms() * 2654435761u; if (!rnd_state) rnd_state = 1;
    static const struct { const char *n; Native f; } gm[] = { { "parseInt", g_parseInt }, { "parseFloat", g_parseFloat }, { "isNaN", g_isNaN }, { "isFinite", g_isFinite },
        { "escape", g_esc }, { "unescape", g_unescape }, { "encodeURIComponent", g_encURIc }, { "encodeURI", g_encURI }, { "decodeURIComponent", g_unescape }, { "decodeURI", g_unescape },
        { "alert", b_alert }, { "confirm", b_confirm }, { "prompt", b_prompt }, { "open", b_open }, { "close", b_nothing }, { "focus", b_nothing }, { "blur", b_nothing },
        { "setTimeout", b_setTimeout }, { "setInterval", b_setTimeout }, { "clearTimeout", b_nothing }, { "clearInterval", b_nothing }, { "eval", b_eval },
        { "print", b_nothing }, { "scroll", b_nothing }, { "scrollTo", b_nothing }, { "moveTo", b_nothing }, { "resizeTo", b_nothing }, { 0, 0 } };
    for (int i = 0; gm[i].n; i++) method(G, gm[i].n, gm[i].f);
    setc(G, "NaN", vnum(0.0 / 0.0)); setc(G, "Infinity", vnum(1.0 / 0.0)); setc(G, "undefined", UNDEF);
    setc(G, "window", vobj(G)); setc(G, "self", vobj(G)); setc(G, "top", vobj(G)); setc(G, "parent", vobj(G));
    setc(G, "status", vstr(str_c(""))); setc(G, "defaultStatus", vstr(str_c(""))); setc(G, "name", vstr(str_c("")));
    setc(G, "innerWidth", vnum(400)); setc(G, "innerHeight", vnum(240)); setc(G, "opener", vnull());
    /* location, document, navigator, screen, history */
    O_loc = obj_new(P_obj); O_loc->host = 1; url_part(O_loc, page_url);
    method(O_loc, "replace", b_loc_set); method(O_loc, "assign", b_loc_set); method(O_loc, "reload", b_reload);
    setc(G, "location", vobj(O_loc));
    O_doc = obj_new(P_obj); O_doc->host = 3; setc(G, "document", vobj(O_doc));
    method(O_doc, "write", b_write); method(O_doc, "writeln", b_writeln); method(O_doc, "open", b_nothing); method(O_doc, "close", b_nothing);
    method(O_doc, "getElementById", b_element); method(O_doc, "createElement", b_element); method(O_doc, "getElementsByTagName", b_elements); method(O_doc, "getElementsByName", b_elements);
    setc(O_doc, "location", vobj(O_loc)); setc(O_doc, "URL", vstr(page_url)); setc(O_doc, "title", vstr(str_c(title ? title : "")));
    setc(O_doc, "referrer", vstr(str_c(""))); setc(O_doc, "cookie", vstr(str_c(""))); setc(O_doc, "domain", O_loc->props ? get(vobj(O_loc), str_c("hostname")) : vstr(str_c("")));
    setc(O_doc, "lastModified", vstr(date_str(now_ms()))); setc(O_doc, "bgColor", vstr(str_c("#ffffff"))); setc(O_doc, "fgColor", vstr(str_c("#000000")));
    setc(O_doc, "images", vobj(arr_new())); setc(O_doc, "forms", vobj(arr_new())); setc(O_doc, "links", vobj(arr_new())); setc(O_doc, "anchors", vobj(arr_new()));
    setc(O_doc, "body", b_element(UNDEF, 0, 0)); setc(O_doc, "documentElement", b_element(UNDEF, 0, 0));
    Obj *nv = obj_new(P_obj); setc(G, "navigator", vobj(nv));
    setc(nv, "appName", vstr(str_c("Netscape"))); setc(nv, "appCodeName", vstr(str_c("Mozilla"))); setc(nv, "appVersion", vstr(str_c("4.0 (compatible; Halcyon; Nintendo 3DS)")));
    setc(nv, "userAgent", vstr(str_c("Mozilla/4.0 (compatible; Halcyon 1.27; Nintendo 3DS)"))); setc(nv, "platform", vstr(str_c("Nintendo 3DS")));
    setc(nv, "language", vstr(str_c("en-US"))); setc(nv, "userLanguage", vstr(str_c("en-US"))); setc(nv, "cookieEnabled", vbool(1)); setc(nv, "onLine", vbool(1));
    method(nv, "javaEnabled", b_false); setc(nv, "plugins", vobj(arr_new())); setc(nv, "mimeTypes", vobj(arr_new()));
    Obj *sc = obj_new(P_obj); setc(G, "screen", vobj(sc)); setc(sc, "width", vnum(400)); setc(sc, "height", vnum(240)); setc(sc, "availWidth", vnum(400)); setc(sc, "availHeight", vnum(240)); setc(sc, "colorDepth", vnum(16)); setc(sc, "pixelDepth", vnum(16));
    Obj *hi = obj_new(P_obj); setc(G, "history", vobj(hi)); method(hi, "back", b_back); method(hi, "go", b_go); method(hi, "forward", b_nothing); setc(hi, "length", vnum(1));
    timers = arr_new();
    jb = outer;
}
static Val run_src(const char *code, u32 n, Env *e) {
    src = code; sn = n; sp = 0; line_start = 0; have_peek = 0; last_sig = 0; depth = 0; no_in_flag = 0;
    lex();
    Node *first = 0, **tail = &first;
    while (tok.t != L_EOF) { Node *s = stmt(); *tail = s; tail = &s->next; }
    hoist(first, e);
    Val last = UNDEF;                                         /* eval() gives the last expression's value */
    for (Node *s = first; s; s = s->next) { if (s->t == S_EXPR) { last = eval(s->a, e); continue; } int c = exec(s, e); if (c == C_RETURN) return ret_val; }
    return last;
}
static Val b_eval(Val self, Val *a, int n) {
    (void)self; (void)n; if (ARG(0).t != T_STR) return ARG(0);
    const char *s0 = src; u32 n0 = sn, p0 = sp, l0 = line_start; typeof(tok) t0 = tok; int h0 = have_peek, g0 = last_sig;
    Val r = run_src(a[0].s->s, a[0].s->len, genv);
    src = s0; sn = n0; sp = p0; line_start = l0; tok = t0; have_peek = h0; last_sig = g0;
    return r;
}
/* Scripts run on a stack of their own (256 KB): the system stack is only 48 KB, and a tree-walking
 * interpreter goes deep. */
#if defined(__arm__)
static u8 jstack[256 * 1024] __attribute__((aligned(8)));
#include "bsod.h"
static void on_big_stack(void (*f)(void)) {
    u32 *g = (u32 *)jstack; for (int i = 0; i < 64; i++) g[i] = 0x5AFE57AC;      /* the bottom: must stay as it is */
    __asm__ volatile("mov r4, sp\n\tmov sp, %1\n\tblx %0\n\tmov sp, r4"
                     :: "r"(f), "r"(jstack + sizeof jstack) : "r0", "r1", "r2", "r3", "r4", "r12", "lr", "memory", "cc");
    for (int i = 0; i < 64; i++) if (g[i] != 0x5AFE57AC)
        halcyon_fatal(BSOD_STACK, "A web page's script used up its 256 KB stack (it went too deep). Memory after the stack may be damaged.");
}
#else
static void on_big_stack(void (*f)(void)) { f(); }
#endif
static const char *run_code; static u32 run_n; static int run_ok;
static char result[80];                                       /* the last expression's value, as text */
static void run_inner(void) {
    stack_top = (__UINTPTR_TYPE__)__builtin_frame_address(0);
    void *buf[5]; void **outer = jb; jb = buf;
    run_ok = 1;
    if (__builtin_setjmp(buf) == 0) {
        Env *e = genv;
        if (sel_obj) {                                          /* an onchange handler: `this` is the list */
            e = alloc(sizeof(Env)); e->up = genv; e->vars = obj_new(0); setc(e->vars, "this", vobj(sel_obj));
        }
        Val r = run_src(run_code, run_n, e);
        result[0] = 0;
        if (r.t != T_UNDEF) { Str *t = to_str(r); u32 k = 0; for (; k < t->len && k < 79; k++) result[k] = t->s[k] == '\n' ? ' ' : t->s[k]; result[k] = 0; }
    } else run_ok = 0;
    jb = outer;
}
int js_run(const char *code, u32 n, char *out, u32 *len, u32 max) {
    if (!G) { err_msg = "no page"; return 0; }
    out_buf = out; out_len = len; out_max = max; steps = 0; call_depth = 0; thrown = UNDEF;
    run_code = code; run_n = n;
    on_big_stack(run_inner);
    out_buf = 0; sel_obj = 0;
    return run_ok;
}
static Val timer_fn;
static void timer_inner(void) {
    stack_top = (__UINTPTR_TYPE__)__builtin_frame_address(0); thrown = UNDEF;
    void *buf[5]; void **outer = jb; jb = buf;
    if (__builtin_setjmp(buf) == 0) call(timer_fn, vobj(G), 0, 0);
    jb = outer;
}
void js_run_timers(char *out, u32 *len, u32 max) {
    if (!G || !timers) return;
    Val due[32]; u32 nd = timers->alen < 32 ? timers->alen : 32; if (nd) memcpy(due, timers->arr, nd * sizeof(Val)); timers->alen = 0;
    for (u32 i = 0; i < nd; i++) {
        Val f = due[i];
        if (f.t == T_STR) js_run(f.s->s, f.s->len, out, len, max);
        else if (f.t == T_OBJ) { timer_fn = f; out_buf = out; out_len = len; out_max = max; steps = 0; call_depth = 0; on_big_stack(timer_inner); out_buf = 0; }
    }
}
const char *js_error(void) { return err_msg; }
const char *js_result(void) { return result; }
int js_ready(void) { return G != 0; }
const char *js_nav(void) { return nav_url; }
int js_nav_back(void) { return nav_back_flag; }
const char *js_alerts(void) { return alerts; }
void js_take(void) { nav_url[0] = 0; nav_back_flag = 0; alerts[0] = 0; }
