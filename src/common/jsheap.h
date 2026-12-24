/* Memory for one script engine (webjs.c: pages, hjs.c: programs from the Store). Each includes this once and has its own
 * `area` (8-byte aligned) and HEAP_MAX; the two never share a block. */
/* ---- memory: blocks with their size before them, free ones listed by size ---- */
typedef struct Blk { u32 prev, size; struct Blk *next, *back; } Blk;       /* sizes with the 8-byte head; bit 0: in use */
#define HEAD 8u
static Blk *bins[64]; static u8 *h_end; static u32 allocs;
static int bin_of(u32 n) { int b = 0; while (n > 31) { n >>= 1; b++; } b = b * 2 + ((n >> 3) & 1); return b > 63 ? 63 : b; }
static Blk *after(Blk *b) { return (Blk *)((u8 *)b + (b->size & ~7u)); }
static void bin_in(Blk *b) { int k = bin_of(b->size); b->back = 0; b->next = bins[k]; if (bins[k]) bins[k]->back = b; bins[k] = b; }
static void bin_out(Blk *b) { if (b->back) b->back->next = b->next; else bins[bin_of(b->size)] = b->next; if (b->next) b->next->back = b->back; }
static void h_init(void) { memset(bins, 0, sizeof bins); Blk *b = (Blk *)area; b->prev = 0; b->size = HEAP_MAX - 32; h_end = area + b->size; Blk *e = (Blk *)h_end; e->prev = b->size; e->size = HEAD | 1; bin_in(b); }
static void trim(Blk *b, u32 need) { u32 have = b->size & ~7u; if (have - need < 32) return; Blk *r = (Blk *)((u8 *)b + need); r->prev = need; r->size = have - need; b->size = need | (b->size & 1); Blk *x = after(r); if (!(x->size & 1)) { bin_out(x); r->size += x->size; x = after(r); } x->prev = r->size; bin_in(r); }
static void *h_malloc(void *o, size_t n) {
    (void)o; if (n > HEAP_MAX) return 0; u32 need = ((u32)n + HEAD + 7) & ~7u; if (need < 24) need = 24; if (sizeof(void *) == 8 && need < 32) need = 32;
    if (!(++allocs & 255)) plat_heartbeat++;
    for (int k = bin_of(need); k < 64; k++) { int tries = 0; for (Blk *b = bins[k]; b && tries < 64; b = b->next, tries++) if (b->size >= need) { bin_out(b); b->size |= 1; trim(b, need); return (u8 *)b + HEAD; } }
    for (int k = bin_of(need); k < 64; k++) for (Blk *b = bins[k]; b; b = b->next) if (b->size >= need) { bin_out(b); b->size |= 1; trim(b, need); return (u8 *)b + HEAD; }   /* nearly full: look at all of them */
    return 0;
}
static void h_free(void *o, void *p) {
    (void)o; if (!p) return; Blk *b = (Blk *)((u8 *)p - HEAD); b->size &= ~1u; Blk *x = after(b); if (!(x->size & 1)) { bin_out(x); b->size += x->size; }
    if (b->prev) { Blk *q = (Blk *)((u8 *)b - b->prev); if (!(q->size & 1)) { bin_out(q); q->size += b->size; b = q; } } after(b)->prev = b->size; bin_in(b);
}
static size_t h_size(const void *p) { return p ? (((const Blk *)((const u8 *)p - HEAD))->size & ~7u) - HEAD : 0; }
static void *h_realloc(void *o, void *p, size_t n) {
    if (!p) return h_malloc(o, n); if (!n) { h_free(o, p); return 0; } Blk *b = (Blk *)((u8 *)p - HEAD); u32 have = b->size & ~7u, need = ((u32)n + HEAD + 7) & ~7u; if (n > HEAP_MAX) return 0; if (need < 32) need = 32;
    if (need <= have) { trim(b, need); return p; } Blk *x = after(b); if (!(x->size & 1) && have + x->size >= need) { bin_out(x); b->size = (have + x->size) | 1; after(b)->prev = b->size & ~7u; trim(b, need); return p; }
    void *q = h_malloc(o, n); if (!q) return 0; memcpy(q, p, have - HEAD); h_free(o, p); return q;
}
#ifdef WEBJS_LIBC                                             /* for the tests: each block from malloc, so that overruns are caught */
#include "webjs_libc.h"
#endif
/* (the engine decides when to tidy up by malloc_size) */
static JSMallocState *msz;
static void *m_malloc(JSMallocState *s, size_t n) { msz = s; void *p = h_malloc(s, n); if (p) s->malloc_size += h_size(p) + HEAD; return p; }
static void m_free(JSMallocState *s, void *p) { if (p) { s->malloc_size -= h_size(p) + HEAD; h_free(s, p); } }
static void *m_realloc(JSMallocState *s, void *p, size_t n) { size_t a = p ? h_size(p) + HEAD : 0; void *q = h_realloc(s, p, n); if (q) s->malloc_size += h_size(q) + HEAD - a; else if (!n) s->malloc_size -= a; return q; }
