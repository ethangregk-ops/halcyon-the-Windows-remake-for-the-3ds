/* MP4 reader: see mp4.h. Every size and count is checked against the data that is there. */
#include "mp4.h"
typedef unsigned long long u64_; typedef long long s64_;
static u32 rd(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
int mp4_box(const u8 *d, u32 n, u32 *type, u32 *head, u32 *size) {
    if (n < 8) return 0;
    u32 s = rd(d); *type = rd(d + 4); *head = 8;
    if (s == 1) { if (n < 16) return 0; if (rd(d + 8)) return -1; s = rd(d + 12); *head = 16; }
    if (s && s < *head) return -1;
    *size = s; return 1;
}
static const u8 *find(const u8 *d, u32 n, u32 want, u32 *len, int nth) {
    for (u32 i = 0; i + 8 <= n;) {
        u32 ty, h, s; if (mp4_box(d + i, n - i, &ty, &h, &s) <= 0) return 0;
        if (!s) s = n - i;
        if (s > n - i) return 0;
        if (ty == want && !nth--) { *len = s - h; return d + i + h; }
        i += s;
    }
    return 0;
}
static const u8 *find0(const u8 *d, u32 n, u32 want, u32 *len) { return find(d, n, want, len, 0); }
static u32 ms_of(u64_ t, u32 scale) { u64_ m = t * 1000u / scale; return m > 0x7FFFFFFFu ? 0x7FFFFFFFu : (u32)m; }
static const u8 *table(const u8 *st, u32 sn, u32 want, u32 each, u32 *cnt) {      /* a table of `each`-byte rows: only the rows that are there */
    u32 n; const u8 *p = find0(st, sn, want, &n); *cnt = 0; if (!p || n < 8) return 0;
    u32 c = rd(p + 4); if (c > (n - 8) / each) c = (n - 8) / each; *cnt = c; return p + 8;
}
static void codec(Mp4Track *t, const u8 *sd, u32 n) {
    t->kind = -1; if (n < 16) return;
    u32 ty, h, s; const u8 *e = sd + 8; n -= 8; if (mp4_box(e, n, &ty, &h, &s) <= 0 || !s || s > n) return;
    const u8 *b = e + h; u32 bn = s - h, L;
    if (ty == MP4_FCC('a','v','c','1') || ty == MP4_FCC('a','v','c','3')) {
        if (bn < 78) return;
        t->w = b[24] << 8 | b[25]; t->h = b[26] << 8 | b[27];
        const u8 *c = find0(b + 78, bn - 78, MP4_FCC('a','v','c','C'), &L); if (!c || L > sizeof t->cfg) return;
        memcpy(t->cfg, c, L); t->cfgn = L; t->kind = 1;
    } else if (ty == MP4_FCC('m','p','4','a')) {
        if (bn < 28) return;
        u32 sk = 28 + (b[9] == 1 ? 16 : b[9] == 2 ? 36 : 0); if (bn < sk) return;
        const u8 *d = find0(b + sk, bn - sk, MP4_FCC('e','s','d','s'), &L); if (!d) return;
        for (u32 k = 4; k + 3 < L; k++) if (d[k] == 5) {
            u32 q = k + 1; while (q < L && d[q] & 0x80) q++;
            q++; if (q + 1 >= L) break;
            int aot = d[q] >> 3; t->sfi = (d[q] & 7) << 1 | d[q + 1] >> 7; t->chn = d[q + 1] >> 3 & 15;
            if ((aot == 2 || aot == 5 || aot == 29) && t->sfi < 13 && t->chn >= 1 && t->chn <= 2) { t->kind = 2; return; }
        }
    }
}
int mp4_moov(Mp4 *m, const u8 *d, u32 n) {
    memset(m, 0, sizeof *m); u32 L; const u8 *b = find0(d, n, MP4_FCC('m','v','h','d'), &L); u32 msc = 0;
    if (b && L >= 20) { if (!b[0]) { msc = rd(b + 12); if (msc) m->dur_ms = ms_of(rd(b + 16), msc); } else if (L >= 32) { msc = rd(b + 20); if (msc) m->dur_ms = ms_of((u64_)rd(b + 24) << 32 | rd(b + 28), msc); } }
    u32 xn; const u8 *mvex = find0(d, n, MP4_FCC('m','v','e','x'), &xn); m->parts = mvex != 0;
    for (int k = 0; k < 16; k++) {
        u32 tn; const u8 *tr = find(d, n, MP4_FCC('t','r','a','k'), &tn, k); if (!tr) break;
        static Mp4Track t; memset(&t, 0, sizeof t);
        if ((b = find0(tr, tn, MP4_FCC('t','k','h','d'), &L)) && L >= 24) t.id = b[0] ? rd(b + 20) : rd(b + 12);
        u32 dn, in, sn; const u8 *md = find0(tr, tn, MP4_FCC('m','d','i','a'), &dn), *mi, *st; if (!md) continue;
        u64_ mdur = 0; if ((b = find0(md, dn, MP4_FCC('m','d','h','d'), &L)) && L >= 20) { if (b[0] && L >= 32) { t.scale = rd(b + 20); mdur = (u64_)rd(b + 24) << 32 | rd(b + 28); } else if (!b[0]) { t.scale = rd(b + 12); mdur = rd(b + 16); } } if (!t.scale) continue;
        if (!(mi = find0(md, dn, MP4_FCC('m','i','n','f'), &in)) || !(st = find0(mi, in, MP4_FCC('s','t','b','l'), &sn)) || !(b = find0(st, sn, MP4_FCC('s','t','s','d'), &L))) continue;
        u32 hn; const u8 *hd = find0(md, dn, MP4_FCC('h','d','l','r'), &hn); int at = hd && hn >= 12 && rd(hd + 8) == MP4_FCC('s','o','u','n') ? 1 : hd && hn >= 12 && rd(hd + 8) == MP4_FCC('v','i','d','e') ? 0 : -1; if (at < 0) continue;
        codec(&t, b, L); if (m->t[at].kind > 0 || (m->t[at].kind && t.kind < 0)) continue;       /* the first of each that can be played */
        t.stts = table(st, sn, MP4_FCC('s','t','t','s'), 8, &t.nstts); t.ctts = table(st, sn, MP4_FCC('c','t','t','s'), 8, &t.nctts); t.stss = table(st, sn, MP4_FCC('s','t','s','s'), 4, &t.nstss);
        t.stsc = table(st, sn, MP4_FCC('s','t','s','c'), 12, &t.nstsc); t.stco = table(st, sn, MP4_FCC('s','t','c','o'), 4, &t.nchunk); if (!t.stco) { t.stco = table(st, sn, MP4_FCC('c','o','6','4'), 8, &t.nchunk); t.co64 = 1; }
        b = find0(st, sn, MP4_FCC('s','t','s','z'), &L); if (b && L >= 12) { t.fixed = rd(b + 4); t.n = rd(b + 8); t.stsz = b + 12; if (!t.fixed && t.n > (L - 12) / 4) t.n = (L - 12) / 4; }
        u32 en; const u8 *ed = find0(tr, tn, MP4_FCC('e','d','t','s'), &en); s32 empty = 0;
        if (ed && (b = find0(ed, en, MP4_FCC('e','l','s','t'), &L)) && L >= 8) {                /* where the track starts: skip `media time`, or wait */
            u32 c = rd(b + 4), sz = b[0] ? 20 : 12; for (u32 q = 0; q < c && q < 4 && 8 + (q + 1) * sz <= L; q++) { const u8 *r = b + 8 + q * sz; u32 du = b[0] ? rd(r + 4) : rd(r), mt = b[0] ? rd(r + 12) : rd(r + 4); if (mt == 0xFFFFFFFFu) { if (msc) empty += (s32)(ms_of(du, msc) & 0xFFFFFF); } else { t.shift = (s32)(ms_of(mt, t.scale) & 0xFFFFFF); break; } } }
        t.shift -= empty;
        if (mvex) for (int q = 0; q < 16; q++) { b = find(mvex, xn, MP4_FCC('t','r','e','x'), &L, q); if (!b) break; if (L >= 24 && rd(b + 4) == t.id) { t.d_dur = rd(b + 12); t.d_size = rd(b + 16); t.d_flags = rd(b + 20); } }
        if (ms_of(mdur, t.scale) > m->dur_ms) m->dur_ms = ms_of(mdur, t.scale);
        m->t[at] = t;
    }
    return m->t[0].kind > 0 || m->t[1].kind > 0 || m->t[0].kind || m->t[1].kind;
}
static void times(const Mp4Track *t, Mp4Sample *s, u64_ dts, s32 cts) {
    s64_ c = (s64_)cts * 1000 / (s64_)t->scale; s64_ d = (s64_)ms_of(dts, t->scale) - t->shift, p = d + c;
    s->dts = d < 0 ? 0 : (u32)d; s->pts = p < (s64_)s->dts ? s->dts : (u32)p;
}
int mp4_next(Mp4 *m, int k, Mp4Sample *s) {
    Mp4Track *t = &m->t[k]; if (t->kind <= 0 || t->i >= t->n || !t->stco || !t->nstsc || !t->stts || !t->stsz) return 0;
    while (!t->left) {                                          /* the next chunk */
        if (t->i) t->chunk++;
        if (t->chunk >= t->nchunk) return 0;
        while (t->ri + 1 < t->nstsc && rd(t->stsc + (t->ri + 1) * 12) <= t->chunk + 1) t->ri++;
        t->left = rd(t->stsc + t->ri * 12 + 4); if (!t->left) return 0;
        if (t->co64) { if (rd(t->stco + t->chunk * 8)) return 0; t->off = rd(t->stco + t->chunk * 8 + 4); } else t->off = rd(t->stco + t->chunk * 4);
    }
    s->size = t->fixed ? t->fixed : rd(t->stsz + t->i * 4); s->off = t->off; if (s->off + s->size < s->off) return 0;
    while (!t->sleft) { if (t->si >= t->nstts) return 0; t->sleft = rd(t->stts + t->si++ * 8); }
    s32 cts = 0; if (t->ctts) { while (!t->cleft && t->ci < t->nctts) t->cleft = rd(t->ctts + t->ci++ * 8); if (t->cleft) { cts = (s32)rd(t->ctts + (t->ci - 1) * 8 + 4); t->cleft--; } }
    times(t, s, t->t, cts); t->t += rd(t->stts + (t->si - 1) * 8 + 4); t->sleft--;
    s->key = !t->stss; if (t->stss) { while (t->ki < t->nstss && rd(t->stss + t->ki * 4) < t->i + 1) t->ki++; s->key = t->ki < t->nstss && rd(t->stss + t->ki * 4) == t->i + 1; }
    t->off += s->size; t->left--; t->i++; return 1;
}
int mp4_part(Mp4 *m, const u8 *d, u32 n, u32 at, int only, void (*out)(int, const Mp4Sample *)) {
    int cnt = 0;
    for (int k = 0; k < 8; k++) {
        u32 tn, L; const u8 *tr = find(d, n, MP4_FCC('t','r','a','f'), &tn, k); if (!tr) break;
        const u8 *h = find0(tr, tn, MP4_FCC('t','f','h','d'), &L); if (!h || L < 8) continue;
        u32 fl = rd(h) & 0xFFFFFF, id = rd(h + 4), i = 8; int ti = -1; for (int q = 0; q < 2; q++) if (m->t[q].kind > 0 && (m->t[q].id == id || only == q) && (only < 0 || only == q)) ti = q; if (ti < 0) continue;
        Mp4Track *t = &m->t[ti]; u32 base = at, dur = t->d_dur, size = t->d_size, flags = t->d_flags;
        u32 need = ((fl & 1) ? 8u : 0) + ((fl & 2) ? 4u : 0) + ((fl & 8) ? 4u : 0) + ((fl & 16) ? 4u : 0) + ((fl & 32) ? 4u : 0); if (L < 8 + need) continue;
        if (fl & 1) { base = rd(h + i + 4); i += 8; }
        if (fl & 2) i += 4;
        if (fl & 8) { dur = rd(h + i); i += 4; }
        if (fl & 16) { size = rd(h + i); i += 4; }
        if (fl & 32) flags = rd(h + i);
        u64_ dts = t->t; const u8 *b = find0(tr, tn, MP4_FCC('t','f','d','t'), &L); if (b && L >= 8) dts = b[0] == 1 && L >= 12 ? (u64_)rd(b + 4) << 32 | rd(b + 8) : rd(b + 4);
        u32 pos = base;
        for (int q = 0; q < 64; q++) {
            const u8 *r = find(tr, tn, MP4_FCC('t','r','u','n'), &L, q); if (!r) break;
            if (L < 8) continue;
            u32 rf = rd(r) & 0xFFFFFF, c = rd(r + 4), p = 8, first = flags; if (L < 8 + ((rf & 1) ? 4u : 0) + ((rf & 4) ? 4u : 0)) continue;
            if (rf & 1) { pos = base + rd(r + p); p += 4; }
            if (rf & 4) { first = rd(r + p); p += 4; }
            u32 each = ((rf & 0x100) ? 4u : 0) + ((rf & 0x200) ? 4u : 0) + ((rf & 0x400) ? 4u : 0) + ((rf & 0x800) ? 4u : 0); if (each && c > (L - p) / each) c = (L - p) / each; if (!each && c > 20000) c = 20000;
            for (u32 z = 0; z < c; z++) {
                Mp4Sample s; u32 du = dur, sz = size, f = z || !(rf & 4) ? flags : first; s32 ct = 0;
                if (rf & 0x100) { du = rd(r + p); p += 4; }
                if (rf & 0x200) { sz = rd(r + p); p += 4; }
                if (rf & 0x400) { f = rd(r + p); p += 4; }
                if (rf & 0x800) { ct = (s32)rd(r + p); p += 4; }
                times(t, &s, dts, ct); s.off = pos; s.size = sz; s.key = !(f & 0x10000); dts += du; if (pos + sz < pos) break;
                pos += sz; out(ti, &s); cnt++;
            }
        }
        t->t = dts;
    }
    return cnt;
}
int mp4_sidx(const u8 *d, u32 n, u32 end, Mp4Part *p, int max, u32 *dur) {
    if (n < 32) return 0;
    u32 sc = rd(d + 8), i; u64_ t; if (!sc) return 0;
    if (!d[0]) { t = rd(d + 12); end += rd(d + 16); i = 20; } else { t = (u64_)rd(d + 12) << 32 | rd(d + 16); end += rd(d + 24); i = 28; }
    u32 c = (u32)d[i + 2] << 8 | d[i + 3]; i += 4; int k = 0;
    for (; c-- && i + 12 <= n && k < max; i += 12) { u32 s = rd(d + i); if (s >> 31 || !s) return 0; p[k].off = end; p[k].size = s; p[k].ms = ms_of(t, sc); if (end + s < end) break; end += s; t += rd(d + i + 4); k++; }
    *dur = ms_of(t, sc); return k;
}
int mp4_adts(const Mp4Track *t, u32 n, u8 h[7]) {
    u32 L = n + 7; if (L > 8191) return 0;
    h[0] = 0xFF; h[1] = 0xF1; h[2] = (u8)(1 << 6 | t->sfi << 2 | t->chn >> 2); h[3] = (u8)((t->chn & 3) << 6 | L >> 11); h[4] = (u8)(L >> 3); h[5] = (u8)((L & 7) << 5 | 0x1F); h[6] = 0xFC; return 1;
}
