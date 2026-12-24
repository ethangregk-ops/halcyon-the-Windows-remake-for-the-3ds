/* Halcyon picture decoders: PNG, JPEG (baseline + progressive), GIF. Own code. */
#include "image.h"
#include "svg.h"
#include "inflate.h"
#include "webp.h"
#include "platform.h"

static const char *ierr = "";
const char *image_error(void) { return ierr; }
#define FAIL(m) do { ierr = (m); return 0; } while (0)

/* ---- scratch memory: a bump allocator over plat_heap() ---- */
static u8 *heap; static u32 heap_size, heap_used;
u32 image_heap_cap;
static void *halloc(u32 n) {
    if (n > heap_size - heap_used || heap_size - heap_used - n < 16) return 0;
    n = (n + 15) & ~15u;
    void *p = heap + heap_used; heap_used += n; memset(p, 0, n); return p;
}

/* ---- output: area-averaging downscaler fed one RGB row at a time ---- */
static struct { int W, H, ow, oh, cur; u32 *acc; u16 *out; } SC;
static void fit(int W, int H, int maxw, int maxh, int *ow, int *oh) {
    if (W <= maxw && H <= maxh) { *ow = W; *oh = H; return; }
    if ((long long)W * maxh >= (long long)H * maxw) { *ow = maxw; *oh = (int)((long long)H * maxw / W); }
    else { *oh = maxh; *ow = (int)((long long)W * maxh / H); }
    if (*ow < 1) *ow = 1; if (*oh < 1) *oh = 1;
}
static int sc_begin(int W, int H, int ow, int oh, u16 *out) {
    SC.W = W; SC.H = H; SC.ow = ow; SC.oh = oh; SC.cur = -1; SC.out = out;
    SC.acc = halloc((u32)ow * 16);
    return SC.acc != 0;
}
static void sc_flush(void) {
    if (SC.cur < 0) return;
    u16 *o = SC.out + SC.cur * SC.ow; u32 *a = SC.acc;
    for (int x = 0; x < SC.ow; x++, a += 4) {
        u32 c = a[3] ? a[3] : 1;
        o[x] = RGB(a[0] / c, a[1] / c, a[2] / c); a[0] = a[1] = a[2] = a[3] = 0;
    }
    SC.cur = -1;
}
static void sc_row(int y, const u8 *rgb) {
    int oy = (int)((long long)y * SC.oh / SC.H);
    if (oy != SC.cur) { sc_flush(); SC.cur = oy; }
    if (SC.ow == SC.W) { u32 *a = SC.acc; for (int x = 0; x < SC.W; x++, a += 4, rgb += 3) { a[0] += rgb[0]; a[1] += rgb[1]; a[2] += rgb[2]; a[3]++; } return; }
    int ox = 0, nx = SC.W;                         /* next x where ox advances: (ox+1)*W/ow rounded up */
    nx = (int)(((long long)(ox + 1) * SC.W + SC.ow - 1) / SC.ow);
    for (int x = 0; x < SC.W; x++, rgb += 3) {
        while (x >= nx && ox < SC.ow - 1) { ox++; nx = (int)(((long long)(ox + 1) * SC.W + SC.ow - 1) / SC.ow); }
        u32 *a = SC.acc + ox * 4; a[0] += rgb[0]; a[1] += rgb[1]; a[2] += rgb[2]; a[3]++;
    }
}

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
u32 image_blend_bg = 0xFFFFFF;                             /* transparent parts are blended onto this */
void image_set_background(u32 rgb) { image_blend_bg = rgb; }
static u8 blend(u32 c, u32 a, int ch) { u32 b = (image_blend_bg >> (16 - 8 * ch)) & 255; return (u8)((c * a + b * (255 - a) + 127) / 255); }

/* ================================ PNG ================================ */
static int paeth(int a, int b, int c) { int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p; return pa <= pb && pa <= pc ? a : pb <= pc ? b : c; }
static int png(const u8 *d, u32 n, u16 *out, int maxw, int maxh, ImageInfo *info) {
    u32 p = 8, W = 0, H = 0; int depth = 0, ct = 0, il = 0, npal = 0, has_trns = 0;
    u8 pal[256 * 4]; u16 trns[3] = {0, 0, 0};
    for (int i = 0; i < 256; i++) { pal[i * 4] = pal[i * 4 + 1] = pal[i * 4 + 2] = 0; pal[i * 4 + 3] = 255; }
    u32 idat_total = 0;
    /* pass 1: header, palette, and the total IDAT size */
    for (u32 q = 8; q + 12 <= n;) {
        u32 len = be32(d + q); const u8 *t = d + q + 4, *c = d + q + 8;
        if (len > n - q - 12) break;
        if (!mem_cmp(t, "IHDR", 4) && len >= 13) { W = be32(c); H = be32(c + 4); depth = c[8]; ct = c[9]; il = c[12]; }
        else if (!mem_cmp(t, "PLTE", 4)) { npal = (int)(len / 3); if (npal > 256) npal = 256; for (int i = 0; i < npal; i++) { pal[i * 4] = c[i * 3]; pal[i * 4 + 1] = c[i * 3 + 1]; pal[i * 4 + 2] = c[i * 3 + 2]; } }
        else if (!mem_cmp(t, "tRNS", 4)) {
            has_trns = 1;
            if (ct == 3) for (u32 i = 0; i < len && i < 256; i++) pal[i * 4 + 3] = c[i];
            else if (ct == 0 && len >= 2) trns[0] = (u16)(c[0] << 8 | c[1]);
            else if (ct == 2 && len >= 6) for (int k = 0; k < 3; k++) trns[k] = (u16)(c[2 * k] << 8 | c[2 * k + 1]);
        }
        else if (!mem_cmp(t, "IDAT", 4)) idat_total += len;
        else if (!mem_cmp(t, "IEND", 4)) break;
        q += 12 + len;
    }
    (void)p;
    if (!W || !H || W > 16384 || H > 16384) FAIL("bad PNG header");
    int ch = ct == 0 ? 1 : ct == 2 ? 3 : ct == 3 ? 1 : ct == 4 ? 2 : ct == 6 ? 4 : 0;
    if (!ch || (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16) || (ct == 3 && depth == 16) || ((ct == 2 || ct == 4 || ct == 6) && depth < 8)) FAIL("unsupported PNG type");
    u32 bpp = (u32)ch * depth;                                     /* bits per pixel */
    u8 *z = halloc(idat_total + 16); if (!z) FAIL("picture too large");
    u32 zl = 0;
    for (u32 q = 8; q + 12 <= n;) {
        u32 len = be32(d + q); if (len > n - q - 12) break;
        if (!mem_cmp(d + q + 4, "IDAT", 4)) { memcpy(z + zl, d + q + 8, len); zl += len; }
        q += 12 + len;
    }
    static const int ax[7] = {0, 4, 0, 2, 0, 1, 0}, ay[7] = {0, 0, 4, 0, 2, 0, 1}, dx[7] = {8, 8, 4, 4, 2, 2, 1}, dy[7] = {8, 8, 8, 4, 4, 2, 2};
    int passes = il ? 7 : 1;
    u32 rawsize = 0;
    for (int ps = 0; ps < passes; ps++) {
        u32 pw = il ? (W - ax[ps] + dx[ps] - 1) / dx[ps] : W, ph = il ? (H - ay[ps] + dy[ps] - 1) / dy[ps] : H;
        if (pw && ph) rawsize += ph * (1 + (pw * bpp + 7) / 8);
    }
    u8 *raw = halloc(rawsize + 16); if (!raw) FAIL("picture too large");
    int got = zlib_decode(z, zl, raw, rawsize);
    if (got < 0) FAIL("damaged PNG data");
    if ((u32)got < rawsize) memset(raw + got, 0, rawsize - (u32)got);         /* truncated: show what arrived */
    int ow, oh; fit((int)W, (int)H, maxw, maxh, &ow, &oh);
    if (!sc_begin((int)W, (int)H, ow, oh, out)) FAIL("picture too large");
    u8 *full = 0; if (il) { full = halloc(W * H * 3); if (!full) FAIL("picture too large"); }
    u8 *line = halloc(W * 3 + 16); if (!line) FAIL("picture too large");
    u32 bypp = (bpp + 7) / 8; u8 *r = raw;
    for (int ps = 0; ps < passes; ps++) {
        u32 pw = il ? (W - ax[ps] + dx[ps] - 1) / dx[ps] : W, ph = il ? (H - ay[ps] + dy[ps] - 1) / dy[ps] : H;
        if (!pw || !ph) continue;
        u32 stride = (pw * bpp + 7) / 8; u8 *prev = 0;
        for (u32 y = 0; y < ph; y++) {
            u8 f = r[0], *cur = r + 1;
            for (u32 i = 0; i < stride; i++) {
                int a = i >= bypp ? cur[i - bypp] : 0, b = prev ? prev[i] : 0, c = (prev && i >= bypp) ? prev[i - bypp] : 0;
                int v = cur[i];
                if (f == 1) v += a; else if (f == 2) v += b; else if (f == 3) v += (a + b) >> 1; else if (f == 4) v += paeth(a, b, c);
                cur[i] = (u8)v;
            }
            for (u32 x = 0; x < pw; x++) {
                u32 s[4]; u32 a = 255, R, G, B;
                for (int k = 0; k < ch; k++) {
                    if (depth == 8) s[k] = cur[x * ch + k];
                    else if (depth == 16) s[k] = (u32)cur[(x * ch + k) * 2] << 8 | cur[(x * ch + k) * 2 + 1];
                    else { u32 bit = x * depth; s[k] = (cur[bit >> 3] >> (8 - depth - (bit & 7))) & ((1u << depth) - 1); }
                }
                u32 mx = (1u << depth) - 1;
                if (ct == 3) { u8 *e = pal + (s[0] & 255) * 4; R = e[0]; G = e[1]; B = e[2]; a = e[3]; }
                else if (ct == 0 || ct == 4) {
                    R = G = B = s[0] * 255 / mx;
                    if (ct == 4) a = s[1] * 255 / mx; else if (has_trns && s[0] == trns[0]) a = 0;
                } else {
                    R = s[0] * 255 / mx; G = s[1] * 255 / mx; B = s[2] * 255 / mx;
                    if (ct == 6) a = s[3] * 255 / mx; else if (has_trns && s[0] == trns[0] && s[1] == trns[1] && s[2] == trns[2]) a = 0;
                }
                u8 *o = il ? full + ((ay[ps] + y * dy[ps]) * W + ax[ps] + x * dx[ps]) * 3 : line + x * 3;
                if (a < 255) { R = blend(R, a, 0); G = blend(G, a, 1); B = blend(B, a, 2); }
                o[0] = (u8)R; o[1] = (u8)G; o[2] = (u8)B;
            }
            if (!il) sc_row((int)y, line);
            prev = cur; r += 1 + stride;
        }
    }
    if (il) for (u32 y = 0; y < H; y++) sc_row((int)y, full + y * W * 3);
    sc_flush();
    info->w = ow; info->h = oh; info->src_w = (int)W; info->src_h = (int)H; info->format = "PNG";
    return 1;
}

/* ================================ GIF ================================ */
static int gif(const u8 *d, u32 n, u16 *out, int maxw, int maxh, ImageInfo *info) {
    if (n < 13) FAIL("bad GIF");
    u32 W = d[6] | d[7] << 8, H = d[8] | d[9] << 8; u8 flags = d[10];
    if (!W || !H || W > 16384 || H > 16384) FAIL("bad GIF size");
    u8 gct[768], lct[768]; int gn = 0; u32 p = 13; int trans = -1;
    if (flags & 0x80) { gn = 2 << (flags & 7); if (p + (u32)gn * 3 > n) FAIL("bad GIF"); memcpy(gct, d + p, (u32)gn * 3); p += (u32)gn * 3; }
    u8 *canvas = halloc(W * H * 3); if (!canvas) FAIL("picture too large");
    for (u32 q = 0; q < W * H; q++) { canvas[3 * q] = (u8)(image_blend_bg >> 16); canvas[3 * q + 1] = (u8)(image_blend_bg >> 8); canvas[3 * q + 2] = (u8)image_blend_bg; }
    while (p < n) {
        u8 b = d[p++];
        if (b == 0x3B) break;
        if (b == 0x21) {                                                   /* extension */
            if (p >= n) break; u8 label = d[p++];
            while (p < n && d[p]) { u32 sl = d[p]; if (label == 0xF9 && sl >= 4 && p + 4 < n && (d[p + 1] & 1)) trans = d[p + 4]; p += 1 + sl; }
            p++; continue;
        }
        if (b != 0x2C || p + 9 > n) FAIL("bad GIF");
        u32 fx = d[p] | d[p + 1] << 8, fy = d[p + 2] | d[p + 3] << 8, fw = d[p + 4] | d[p + 5] << 8, fh = d[p + 6] | d[p + 7] << 8; u8 ff = d[p + 8]; p += 9;
        const u8 *ct = gct; int cn = gn;
        if (ff & 0x80) { cn = 2 << (ff & 7); if (p + (u32)cn * 3 > n) FAIL("bad GIF"); memcpy(lct, d + p, (u32)cn * 3); p += (u32)cn * 3; ct = lct; }
        if (p >= n) FAIL("bad GIF");
        int minsz = d[p++]; if (minsz < 2 || minsz > 8) FAIL("bad GIF");
        /* gather sub-blocks */
        u32 tot = 0, q = p; while (q < n && d[q]) { tot += d[q]; q += 1 + d[q]; }
        u8 *z = halloc(tot + 4), *idx = halloc(fw * fh + 1); if (!z || !idx) FAIL("picture too large");
        u32 zl = 0; q = p; while (q < n && d[q]) { u32 sl = d[q]; if (q + 1 + sl > n) sl = n - q - 1; memcpy(z + zl, d + q + 1, sl); zl += sl; q += 1 + d[q]; }
        /* LZW */
        static u16 prefix[4096]; static u8 suffix[4096], stack[4097];
        int clear = 1 << minsz, eoi = clear + 1, avail = clear + 2, csz = minsz + 1, old = -1; u8 first = 0;
        u32 bits = 0, nb = 0, zp = 0, o = 0, np = fw * fh;
        for (int i = 0; i < clear; i++) { prefix[i] = 0xFFFF; suffix[i] = (u8)i; }
        while (o < np) {
            while (nb < (u32)csz && zp < zl) { bits |= (u32)z[zp++] << nb; nb += 8; }
            if (nb < (u32)csz) break;
            int code = (int)(bits & ((1u << csz) - 1)); bits >>= csz; nb -= (u32)csz;
            if (code == clear) { csz = minsz + 1; avail = clear + 2; old = -1; continue; }
            if (code == eoi) break;
            if (old < 0) { if (code >= clear) break; idx[o++] = (u8)code; first = (u8)code; old = code; continue; }
            int c = code, sp = 0;
            if (code >= avail) { if (code > avail) break; stack[sp++] = first; c = old; }
            while (c >= clear && sp < 4096) { stack[sp++] = suffix[c]; c = prefix[c]; }
            stack[sp++] = (u8)c; first = (u8)c;
            while (sp && o < np) idx[o++] = stack[--sp];
            if (avail < 4096) { prefix[avail] = (u16)old; suffix[avail] = first; avail++; if (avail == (1 << csz) && csz < 12) csz++; }
            old = code;
        }
        /* place the frame (interlaced rows: 0,8,.. 4,12,.. 2,6,.. 1,3,..) */
        for (u32 r = 0; r < fh; r++) {
            u32 row = r;
            if (ff & 0x40) { u32 a = (fh + 7) / 8, b = a + (fh + 3) / 8, c = b + (fh + 1) / 4;
                row = r < a ? r * 8 : r < b ? (r - a) * 8 + 4 : r < c ? (r - b) * 4 + 2 : (r - c) * 2 + 1; }
            u32 y = fy + row; if (y >= H) continue;
            for (u32 x = 0; x < fw; x++) {
                if (fx + x >= W) break;
                int v = r * fw + x < o ? idx[r * fw + x] : -1;
                if (v < 0 || v == trans || v >= cn) continue;
                u8 *px = canvas + (y * W + fx + x) * 3; px[0] = ct[v * 3]; px[1] = ct[v * 3 + 1]; px[2] = ct[v * 3 + 2];
            }
        }
        break;                                                             /* first frame only */
    }
    int ow, oh; fit((int)W, (int)H, maxw, maxh, &ow, &oh);
    if (!sc_begin((int)W, (int)H, ow, oh, out)) FAIL("picture too large");
    for (u32 y = 0; y < H; y++) sc_row((int)y, canvas + y * W * 3);
    sc_flush();
    info->w = ow; info->h = oh; info->src_w = (int)W; info->src_h = (int)H; info->format = "GIF";
    return 1;
}

/* ---- animated GIFs (screen savers): every frame in turn, with its delay, transparency and
 * disposal; frames are drawn on a canvas and scaled into out. The memory is the caller's. ---- */
static struct { const u8 *d; u32 n, p, first, W, H, mark; u8 gct[768]; int gn, ow, oh, disp, fx, fy, fw, fh, loops; u8 *canvas, *prev; u32 bg; } GA;
static void ga_rect(u32 x0, u32 y0, u32 w, u32 h, const u8 *from) {        /* clear to the background, or restore */
    for (u32 y = y0; y < y0 + h && y < GA.H; y++) for (u32 x = x0; x < x0 + w && x < GA.W; x++) {
        u8 *px = GA.canvas + (y * GA.W + x) * 3;
        if (from) { const u8 *q = from + (y * GA.W + x) * 3; px[0] = q[0]; px[1] = q[1]; px[2] = q[2]; }
        else { px[0] = (u8)(GA.bg >> 16); px[1] = (u8)(GA.bg >> 8); px[2] = (u8)GA.bg; }
    }
}
int gif_anim_open(const u8 *d, u32 n, u8 *work, u32 worksize, int maxw, int maxh, int *ow, int *oh) {
    ierr = ""; heap = work; heap_size = worksize; heap_used = 0;
    if (n < 13 || mem_cmp(d, "GIF8", 4)) FAIL("not a GIF");
    GA.d = d; GA.n = n; GA.W = d[6] | d[7] << 8; GA.H = d[8] | d[9] << 8; GA.bg = 0;
    if (!GA.W || !GA.H || GA.W > 2048 || GA.H > 2048) FAIL("bad GIF size");
    u8 flags = d[10]; GA.p = 13; GA.gn = 0;
    if (flags & 0x80) { GA.gn = 2 << (flags & 7); if (GA.p + (u32)GA.gn * 3 > n) FAIL("bad GIF"); memcpy(GA.gct, d + GA.p, (u32)GA.gn * 3); GA.p += (u32)GA.gn * 3; }
    GA.first = GA.p;
    GA.canvas = halloc(GA.W * GA.H * 3); GA.prev = halloc(GA.W * GA.H * 3);
    if (!GA.canvas || !GA.prev) FAIL("GIF too large");
    ga_rect(0, 0, GA.W, GA.H, 0); GA.disp = 0; GA.loops = 0;
    fit((int)GA.W, (int)GA.H, maxw, maxh, &GA.ow, &GA.oh); *ow = GA.ow; *oh = GA.oh;
    GA.mark = heap_used;
    return 1;
}
int gif_anim_next(u16 *out, int *delay_ms) {
    const u8 *d = GA.d; u32 n = GA.n; int trans = -1, disp = 0, delay = 100, tries = 0;
    for (;;) {
        heap_used = GA.mark;
        if (GA.p >= n || d[GA.p] == 0x3B) {                                    /* the end: round again */
            GA.p = GA.first; ga_rect(0, 0, GA.W, GA.H, 0); GA.disp = 0;
            if (++tries > 1) FAIL("no frames in the GIF");
            continue;
        }
        u8 b = d[GA.p++];
        if (b == 0x21) {
            if (GA.p >= n) { GA.p = n; continue; } u8 label = d[GA.p++];
            while (GA.p < n && d[GA.p]) {
                u32 sl = d[GA.p];
                if (label == 0xF9 && sl >= 4 && GA.p + 4 < n) { u8 pf = d[GA.p + 1]; disp = (pf >> 2) & 7; delay = (d[GA.p + 2] | d[GA.p + 3] << 8) * 10; trans = (pf & 1) ? d[GA.p + 4] : -1; }
                GA.p += 1 + sl;
            }
            GA.p++; continue;
        }
        if (b != 0x2C || GA.p + 9 > n) { GA.p = n; continue; }
        u32 fx = d[GA.p] | d[GA.p + 1] << 8, fy = d[GA.p + 2] | d[GA.p + 3] << 8, fw = d[GA.p + 4] | d[GA.p + 5] << 8, fh = d[GA.p + 6] | d[GA.p + 7] << 8; u8 ff = d[GA.p + 8]; GA.p += 9;
        if (!fw || !fh || fw > 4096 || fh > 4096) { GA.p = n; continue; }
        u8 lct[768]; const u8 *ct = GA.gct; int cn = GA.gn;
        if (ff & 0x80) { cn = 2 << (ff & 7); if (GA.p + (u32)cn * 3 > n) { GA.p = n; continue; } memcpy(lct, d + GA.p, (u32)cn * 3); GA.p += (u32)cn * 3; ct = lct; }
        if (GA.p >= n) continue;
        int minsz = d[GA.p++]; if (minsz < 2 || minsz > 8) { GA.p = n; continue; }
        u32 tot = 0, q = GA.p; while (q < n && d[q]) { tot += d[q]; q += 1 + d[q]; }
        u8 *z = halloc(tot + 4), *idx = halloc(fw * fh + 1); if (!z || !idx) FAIL("GIF too large");
        u32 zl = 0; q = GA.p; while (q < n && d[q]) { u32 sl = d[q]; if (q + 1 + sl > n) sl = n - q - 1; memcpy(z + zl, d + q + 1, sl); zl += sl; q += 1 + d[q]; }
        GA.p = q + 1;
        /* the last frame's disposal, then this frame's, before drawing */
        if (GA.disp == 2) ga_rect((u32)GA.fx, (u32)GA.fy, (u32)GA.fw, (u32)GA.fh, 0);
        else if (GA.disp == 3) ga_rect((u32)GA.fx, (u32)GA.fy, (u32)GA.fw, (u32)GA.fh, GA.prev);
        if (disp == 3) memcpy(GA.prev, GA.canvas, GA.W * GA.H * 3);
        static u16 prefix[4096]; static u8 suffix[4096], stack[4097];
        int clear = 1 << minsz, eoi = clear + 1, avail = clear + 2, csz = minsz + 1, old = -1; u8 first = 0;
        u32 bits = 0, nb = 0, zp = 0, o = 0, np = fw * fh;
        for (int i = 0; i < clear; i++) { prefix[i] = 0xFFFF; suffix[i] = (u8)i; }
        while (o < np) {
            while (nb < (u32)csz && zp < zl) { bits |= (u32)z[zp++] << nb; nb += 8; }
            if (nb < (u32)csz) break;
            int code = (int)(bits & ((1u << csz) - 1)); bits >>= csz; nb -= (u32)csz;
            if (code == clear) { csz = minsz + 1; avail = clear + 2; old = -1; continue; }
            if (code == eoi) break;
            if (old < 0) { if (code >= clear) break; idx[o++] = (u8)code; first = (u8)code; old = code; continue; }
            int c = code, sp = 0;
            if (code >= avail) { if (code > avail) break; stack[sp++] = first; c = old; }
            while (c >= clear && sp < 4096) { stack[sp++] = suffix[c]; c = prefix[c]; }
            stack[sp++] = (u8)c; first = (u8)c;
            while (sp && o < np) idx[o++] = stack[--sp];
            if (avail < 4096) { prefix[avail] = (u16)old; suffix[avail] = first; avail++; if (avail == (1 << csz) && csz < 12) csz++; }
            old = code;
        }
        for (u32 r = 0; r < fh; r++) {
            u32 row = r;
            if (ff & 0x40) { u32 a = (fh + 7) / 8, b2 = a + (fh + 3) / 8, c = b2 + (fh + 1) / 4;
                row = r < a ? r * 8 : r < b2 ? (r - a) * 8 + 4 : r < c ? (r - b2) * 4 + 2 : (r - c) * 2 + 1; }
            u32 y = fy + row; if (y >= GA.H) continue;
            for (u32 x = 0; x < fw && fx + x < GA.W; x++) {
                int v = r * fw + x < o ? idx[r * fw + x] : -1;
                if (v < 0 || v == trans || v >= cn) continue;
                u8 *px = GA.canvas + (y * GA.W + fx + x) * 3; px[0] = ct[v * 3]; px[1] = ct[v * 3 + 1]; px[2] = ct[v * 3 + 2];
            }
        }
        GA.disp = disp; GA.fx = (int)fx; GA.fy = (int)fy; GA.fw = (int)fw; GA.fh = (int)fh;
        if (!sc_begin((int)GA.W, (int)GA.H, GA.ow, GA.oh, out)) FAIL("GIF too large");
        for (u32 y = 0; y < GA.H; y++) sc_row((int)y, GA.canvas + y * GA.W * 3);
        sc_flush();
        *delay_ms = delay < 20 ? 100 : delay;                                 /* 0 or 10 ms: browsers use 100 */
        return 1;
    }
}

/* ================================ JPEG ================================ */
static const u8 ZZ[64] = {0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,
                          35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63};
typedef struct { u8 look_len[512]; u8 look_sym[512]; u16 mincode[17]; int maxcode[18]; int valptr[17]; u8 vals[256]; int ok; } JHuff;
typedef struct { int id, h, v, tq, td, ta, bw, bh, pred; s16 *coef; } JComp;
static struct {
    const u8 *d; u32 n, p; u32 bits; int nb, marker;
    u16 q[4][64]; JHuff dc[4], ac[4];
    JComp c[4]; int nc, W, H, hmax, vmax, mcux, mcuy, progressive, restart, adobe, transform, eobrun;
} J;

static void jbuild(JHuff *h, const u8 *counts, const u8 *vals) {
    int code = 0, k = 0;
    memset(h->look_len, 0, sizeof h->look_len);
    for (int l = 1; l <= 16; l++) {
        h->valptr[l] = k; h->mincode[l] = (u16)code;
        for (int i = 0; i < counts[l - 1]; i++, k++, code++) {
            if (code >= 1 << l || k > 255) { h->ok = 0; h->maxcode[l] = code - 1; for (; l <= 16; l++) h->maxcode[l] = -1; h->maxcode[17] = 0x7FFFFFFF; return; }      /* a damaged table */
            h->vals[k] = vals[k];
            if (l <= 9) { int sh = 9 - l; for (int f = 0; f < (1 << sh); f++) { h->look_len[(code << sh) | f] = (u8)l; h->look_sym[(code << sh) | f] = vals[k]; } }
        }
        h->maxcode[l] = counts[l - 1] ? code - 1 : -1;
        code <<= 1;
    }
    h->maxcode[17] = 0x7FFFFFFF; h->ok = 1;
}
static void jfill(void) {
    while (J.nb <= 24) {
        u32 b = 0;
        if (!J.marker && J.p < J.n) {
            b = J.d[J.p++];
            if (b == 0xFF) { u8 m = J.p < J.n ? J.d[J.p] : 0xD9; if (m == 0) J.p++; else { J.marker = m; J.p--; b = 0; } }
        }
        J.bits |= b << (24 - J.nb); J.nb += 8;
    }
}
static int jbit(void) { if (J.nb < 1) jfill(); int b = (int)(J.bits >> 31); J.bits <<= 1; J.nb--; return b; }
static int jget(int k) { if (!k) return 0; if (J.nb < k) jfill(); int v = (int)(J.bits >> (32 - k)); J.bits <<= k; J.nb -= k; return v; }
static int jextend(int v, int s) { return s && v < (1 << (s - 1)) ? v - (1 << s) + 1 : v; }
static int jdecode(const JHuff *h) {
    if (J.nb < 16) jfill();
    int look = (int)(J.bits >> 23), l = h->look_len[look];
    if (l) { J.bits <<= l; J.nb -= l; return h->look_sym[look]; }
    int code = (int)(J.bits >> 22); l = 10;                                  /* 10-bit code so far */
    while (l <= 16 && code > h->maxcode[l]) { l++; code = (int)(J.bits >> (32 - l)); }
    if (l > 16) { J.bits <<= 1; J.nb--; return 0; }                       /* corrupt: skip */
    J.bits <<= l; J.nb -= l;
    return h->vals[(h->valptr[l] + code - h->mincode[l]) & 255];
}
static void jreset_bits(void) { J.bits = 0; J.nb = 0; J.marker = 0; }

static void jblock_baseline(s16 *b, JComp *c) {
    int s = jdecode(&J.dc[c->td]) & 15; int diff = s ? jextend(jget(s), s) : 0;
    c->pred = (s16)(c->pred + diff); b[0] = (s16)c->pred;
    for (int k = 1; k < 64;) {
        int rs = jdecode(&J.ac[c->ta]), r = rs >> 4; s = rs & 15;
        if (s) { k += r; if (k > 63) break; b[ZZ[k]] = (s16)jextend(jget(s), s); k++; }
        else { if (r != 15) break; k += 16; }
    }
}
static int Ss, Se, Ah, Al;
static void jblock_prog(s16 *b, JComp *c) {
    if (Ss == 0) {                                                         /* DC scans */
        if (!Ah) { int s = jdecode(&J.dc[c->td]) & 15; int diff = s ? jextend(jget(s), s) : 0; c->pred = (s16)(c->pred + diff); b[0] = (s16)(c->pred * (1 << Al)); }
        else if (jbit()) b[0] |= (s16)(1 << Al);
        return;
    }
    if (!Ah) {                                                             /* AC first */
        if (J.eobrun) { J.eobrun--; return; }
        for (int k = Ss; k <= Se;) {
            int rs = jdecode(&J.ac[c->ta]), r = rs >> 4, s = rs & 15;
            if (s) { k += r; if (k > 63) break; b[ZZ[k]] = (s16)(jextend(jget(s), s) * (1 << Al)); k++; }
            else { if (r < 15) { J.eobrun = (1 << r) - 1; if (r) J.eobrun += jget(r); break; } k += 16; }
        }
        return;
    }
    int p1 = 1 << Al, m1 = -1 * (1 << Al), k = Ss;                        /* AC refinement */
    if (!J.eobrun) {
        for (; k <= Se; k++) {
            int rs = jdecode(&J.ac[c->ta]), r = rs >> 4, s = rs & 15;
            if (s) s = jbit() ? p1 : m1;
            else if (r != 15) { J.eobrun = 1 << r; if (r) J.eobrun += jget(r); break; }
            while (k <= Se) {
                s16 *t = b + ZZ[k];
                if (*t) { if (jbit() && !(*t & p1)) *t = (s16)(*t >= 0 ? *t + p1 : *t + m1); }
                else { if (--r < 0) break; }
                k++;
            }
            if (s && k <= 63) b[ZZ[k]] = (s16)s;
        }
    }
    if (J.eobrun > 0) {
        for (; k <= Se; k++) { s16 *t = b + ZZ[k]; if (*t && jbit() && !(*t & p1)) *t = (s16)(*t >= 0 ? *t + p1 : *t + m1); }
        J.eobrun--;
    }
}
static int jrestart(void) {                                               /* find RSTn, reset predictors */
    jreset_bits();
    while (J.p + 1 < J.n && !(J.d[J.p] == 0xFF && J.d[J.p + 1] >= 0xD0 && J.d[J.p + 1] <= 0xD7)) J.p++;
    if (J.p + 1 < J.n) J.p += 2;
    for (int i = 0; i < J.nc; i++) J.c[i].pred = 0;
    J.eobrun = 0; return 1;
}
static int jscan(void) {
    u32 len = (u32)(J.d[J.p] << 8 | J.d[J.p + 1]); const u8 *s = J.d + J.p + 2;
    int ns = s[0]; JComp *sc[4];
    if (ns < 1 || ns > 4 || len < (u32)(6 + 2 * ns)) FAIL("bad JPEG scan");
    for (int i = 0; i < ns; i++) {
        sc[i] = 0; for (int k = 0; k < J.nc; k++) if (J.c[k].id == s[1 + 2 * i]) sc[i] = &J.c[k];
        if (!sc[i]) FAIL("bad JPEG scan");
        sc[i]->td = s[2 + 2 * i] >> 4 & 3; sc[i]->ta = s[2 + 2 * i] & 3;
    }
    Ss = s[1 + 2 * ns]; Se = s[2 + 2 * ns]; Ah = s[3 + 2 * ns] >> 4; Al = s[3 + 2 * ns] & 15;
    if (!J.progressive) { Ss = 0; Se = 63; Ah = Al = 0; }
    if (Se > 63 || Ss > Se) FAIL("bad JPEG scan");
    J.p += len; jreset_bits();
    for (int i = 0; i < J.nc; i++) J.c[i].pred = 0;
    J.eobrun = 0;
    int count = 0;
    if (ns == 1) {                                                         /* non-interleaved: the component's own blocks */
        JComp *c = sc[0];
        int cw = (J.W * c->h + J.hmax - 1) / J.hmax, chh = (J.H * c->v + J.vmax - 1) / J.vmax;
        int bx = (cw + 7) / 8, by = (chh + 7) / 8;
        for (int y = 0; y < by; y++) for (int x = 0; x < bx; x++) {
            if (J.restart && count && count % J.restart == 0) jrestart();
            s16 *b = c->coef + ((y * c->bw) + x) * 64;
            if (J.progressive) jblock_prog(b, c); else jblock_baseline(b, c);
            count++;
        }
    } else {
        for (int my = 0; my < J.mcuy; my++) for (int mx = 0; mx < J.mcux; mx++) {
            if (J.restart && count && count % J.restart == 0) jrestart();
            for (int i = 0; i < ns; i++) {
                JComp *c = sc[i];
                for (int v = 0; v < c->v; v++) for (int h = 0; h < c->h; h++) {
                    s16 *b = c->coef + (((my * c->v + v) * c->bw) + mx * c->h + h) * 64;
                    if (J.progressive) jblock_prog(b, c); else jblock_baseline(b, c);
                }
            }
            count++;
        }
    }
    /* continue after the entropy-coded data: find the next marker that isn't RSTn */
    while (J.p + 1 < J.n && !(J.d[J.p] == 0xFF && J.d[J.p + 1] != 0 && !(J.d[J.p + 1] >= 0xD0 && J.d[J.p + 1] <= 0xD7))) J.p++;
    return 1;
}
/* 8x8 inverse DCT, fixed point. Each 1-D pass gives 8192 x the true value. */
static const s16 COS[8][8] = {   /* 4096 * cos((2x+1)u*pi/16), row 0: 4096/sqrt(2) */
    {2896,2896,2896,2896,2896,2896,2896,2896},
    {4017,3406,2276,799,-799,-2276,-3406,-4017},
    {3784,1567,-1567,-3784,-3784,-1567,1567,3784},
    {3406,-799,-4017,-2276,2276,4017,799,-3406},
    {2896,-2896,-2896,2896,2896,-2896,-2896,2896},
    {2276,-4017,799,3406,-3406,-799,4017,-2276},
    {1567,-3784,3784,-1567,-1567,3784,-3784,1567},
    {799,-2276,3406,-4017,4017,-3406,2276,-799}};
static void idct(const s16 *in, const u16 *q, u8 *out, int stride) {
    int t[64];
    for (int x = 0; x < 8; x++) {                                          /* columns (u = vertical frequency) */
        int f[8], nz = 0; for (int v = 0; v < 8; v++) { f[v] = (s16)(in[v * 8 + x] * q[v * 8 + x]); nz |= v && f[v]; }
        if (!nz) { for (int y = 0; y < 8; y++) t[y * 8 + x] = (f[0] * COS[0][0]) >> 2; continue; }
        for (int y = 0; y < 8; y++) { int s = f[0] * COS[0][0]; for (int v = 1; v < 8; v++) s += f[v] * COS[v][y]; t[y * 8 + x] = s >> 2; }
    }
    for (int y = 0; y < 8; y++) {                                          /* rows */
        int *r = t + y * 8;
        for (int x = 0; x < 8; x++) {
            long long s = (long long)r[0] * COS[0][0]; for (int u = 1; u < 8; u++) s += (long long)r[u] * COS[u][x];
            int v = (int)((s + (1LL << 23)) >> 24) + 128;                  /* 8192 * 2048 = 2^24 */
            out[y * stride + x] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
    }
}
static u8 clamp(int v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : v); }
static int jpeg(const u8 *d, u32 n, u16 *out, int maxw, int maxh, ImageInfo *info) {
    memset(&J, 0, sizeof J); J.d = d; J.n = n; J.p = 2; J.transform = -1;
    int frame = 0;
    while (J.p + 4 <= n) {
        if (d[J.p] != 0xFF) { J.p++; continue; }
        u8 m = d[J.p + 1]; J.p += 2;
        if (m == 0xFF) { J.p--; continue; }
        if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0x01) continue;
        if (m == 0xD9) break;
        if (J.p + 2 > n) break;
        u32 len = (u32)(d[J.p] << 8 | d[J.p + 1]); const u8 *s = d + J.p + 2;
        if (len < 2 || J.p + len > n) FAIL("damaged JPEG");
        if (m == 0xDB) {
            for (u32 k = 0; k + 1 < len - 2;) {
                int pq = s[k] >> 4, tq = s[k] & 3; k++; if (k + (pq ? 128 : 64) > len - 2) FAIL("damaged JPEG");
                for (int i = 0; i < 64; i++) { J.q[tq][ZZ[i]] = pq ? (u16)(s[k + 2 * i] << 8 | s[k + 2 * i + 1]) : s[k + i]; }
                k += pq ? 128 : 64;
            }
        } else if (m == 0xC4) {
            for (u32 k = 0; k + 17 <= len - 2;) {
                int tc = s[k] >> 4, th = s[k] & 3; const u8 *cnt = s + k + 1; int tot = 0; for (int i = 0; i < 16; i++) tot += cnt[i];
                if (tot > 256 || k + 17 + (u32)tot > len - 2) FAIL("damaged JPEG");
                jbuild(tc ? &J.ac[th] : &J.dc[th], cnt, s + k + 17); k += 17 + (u32)tot;
            }
        } else if (m == 0xC0 || m == 0xC1 || m == 0xC2) {
            J.progressive = m == 0xC2; if (len < 8 || len < 8 + 3 * (u32)s[5]) FAIL("damaged JPEG");
            if (s[0] != 8) FAIL("12-bit JPEG not supported");
            J.H = s[1] << 8 | s[2]; J.W = s[3] << 8 | s[4]; J.nc = s[5];
            if (!J.W || !J.H || (J.nc != 1 && J.nc != 3 && J.nc != 4)) FAIL("unsupported JPEG");
            for (int i = 0; i < J.nc; i++) { J.c[i].id = s[6 + 3 * i]; J.c[i].h = s[7 + 3 * i] >> 4; J.c[i].v = s[7 + 3 * i] & 15; J.c[i].tq = s[8 + 3 * i] & 3;
                if (J.c[i].h < 1 || J.c[i].h > 4 || J.c[i].v < 1 || J.c[i].v > 4) FAIL("unsupported JPEG"); }
            if (J.nc == 1) J.c[0].h = J.c[0].v = 1;
            for (int i = 0; i < J.nc; i++) { if (J.c[i].h > J.hmax) J.hmax = J.c[i].h; if (J.c[i].v > J.vmax) J.vmax = J.c[i].v; }
            J.mcux = (J.W + 8 * J.hmax - 1) / (8 * J.hmax); J.mcuy = (J.H + 8 * J.vmax - 1) / (8 * J.vmax);
            for (int i = 0; i < J.nc; i++) {
                J.c[i].bw = J.mcux * J.c[i].h; J.c[i].bh = J.mcuy * J.c[i].v;
                if ((long long)J.c[i].bw * J.c[i].bh * 128 > (long long)heap_size) FAIL("picture too large");
                J.c[i].coef = halloc((u32)J.c[i].bw * J.c[i].bh * 128);
                if (!J.c[i].coef) FAIL("picture too large");
            }
            frame = 1;
        } else if (m >= 0xC3 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) FAIL("unsupported JPEG (lossless or arithmetic)");
        else if (m == 0xDD && len >= 4) J.restart = s[0] << 8 | s[1];
        else if (m == 0xEE && len >= 14 && !mem_cmp(s, "Adobe", 5)) { J.adobe = 1; J.transform = s[11]; }
        else if (m == 0xDA) { if (!frame) FAIL("damaged JPEG"); J.p -= 0; if (!jscan()) return 0; continue; }
        J.p += len;
    }
    if (!frame) FAIL("damaged JPEG");
    /* output: full IDCT, or DC only (1/8 size) when the picture shrinks 8x anyway */
    int ow, oh; fit(J.W, J.H, maxw, maxh, &ow, &oh);
    int dconly = J.W >= ow * 8 && J.H >= oh * 8;
    int sW = dconly ? (J.W + 7) / 8 : J.W, sH = dconly ? (J.H + 7) / 8 : J.H, bs = dconly ? 1 : 8;
    fit(sW, sH, maxw, maxh, &ow, &oh);
    if (!sc_begin(sW, sH, ow, oh, out)) FAIL("picture too large");
    u8 *plane[4]; int pw[4];
    for (int i = 0; i < J.nc; i++) { pw[i] = J.c[i].bw * bs; plane[i] = halloc((u32)pw[i] * J.c[i].v * bs); if (!plane[i]) FAIL("picture too large"); }
    u8 *line = halloc((u32)sW * 3 + 16); if (!line) FAIL("picture too large");
    int rgb = J.nc == 3 && ((J.adobe && J.transform == 0) || (!J.adobe && J.c[0].id == 'R' && J.c[1].id == 'G' && J.c[2].id == 'B'));
    int rows_per_mcu = J.vmax * bs;
    for (int my = 0; my < J.mcuy; my++) {
        for (int i = 0; i < J.nc; i++) {
            JComp *c = &J.c[i];
            for (int v = 0; v < c->v; v++) for (int bx = 0; bx < c->bw; bx++) {
                const s16 *b = c->coef + ((my * c->v + v) * c->bw + bx) * 64;
                if (dconly) { int val = (b[0] * J.q[c->tq][0] + 4) / 8 + 128; plane[i][v * pw[i] + bx] = clamp(val); }
                else idct(b, J.q[c->tq], plane[i] + v * 8 * pw[i] + bx * 8, pw[i]);
            }
        }
        for (int r = 0; r < rows_per_mcu; r++) {
            int y = my * rows_per_mcu + r; if (y >= sH) break;
            for (int x = 0; x < sW; x++) {
                int s[4];
                for (int i = 0; i < J.nc; i++) { const JComp *c = &J.c[i]; s[i] = plane[i][(r * c->v / J.vmax) * pw[i] + x * c->h / J.hmax]; }
                u8 *o = line + x * 3;
                if (J.nc == 1) o[0] = o[1] = o[2] = (u8)s[0];
                else if (J.nc == 3 && rgb) { o[0] = (u8)s[0]; o[1] = (u8)s[1]; o[2] = (u8)s[2]; }
                else {
                    int Y = s[0] << 16, cb = s[1] - 128, cr = s[2] - 128;
                    int R = (Y + 91881 * cr + 32768) >> 16, G = (Y - 22554 * cb - 46802 * cr + 32768) >> 16, B = (Y + 116130 * cb + 32768) >> 16;
                    if (J.nc == 4) {                                       /* Adobe CMYK (stored inverted) or YCCK */
                        if (J.transform == 2) { R = 255 - clamp(R); G = 255 - clamp(G); B = 255 - clamp(B); }
                        else { R = s[0]; G = s[1]; B = s[2]; }
                        int k = s[3]; o[0] = clamp(R * k / 255); o[1] = clamp(G * k / 255); o[2] = clamp(B * k / 255);
                    } else { o[0] = clamp(R); o[1] = clamp(G); o[2] = clamp(B); }
                }
            }
            sc_row(y, line);
        }
    }
    sc_flush();
    info->w = ow; info->h = oh; info->src_w = J.W; info->src_h = J.H; info->format = J.progressive ? "JPEG (progressive)" : "JPEG";
    return 1;
}

/* ================================ WebP ================================ */
static int wp_maxw, wp_maxh; static u16 *wp_out; static ImageInfo *wp_info;
static void *wp_alloc(u32 n) { return halloc(n); }
static int wp_begin(int w, int h) {
    int ow, oh; fit(w, h, wp_maxw, wp_maxh, &ow, &oh);
    wp_info->w = ow; wp_info->h = oh; wp_info->src_w = w; wp_info->src_h = h;
    return sc_begin(w, h, ow, oh, wp_out);
}
static void wp_row(int y, const u8 *rgb) { sc_row(y, rgb); }
static int webp(const u8 *d, u32 n, u16 *out, int maxw, int maxh, ImageInfo *info) {
    WebpOut o = { wp_alloc, wp_begin, wp_row, 0 }; const char *e;
    wp_maxw = maxw; wp_maxh = maxh; wp_out = out; wp_info = info;
    if (!webp_decode(d, n, &o, &e)) FAIL(e[0] ? e : "bad WebP picture");
    sc_flush(); info->format = o.format; return 1;
}
int image_sniff(const u8 *d, u32 n) {
    if (n >= 8 && !mem_cmp(d, "\x89PNG\r\n\x1a\n", 8)) return 1;
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) return 1;
    if (n >= 6 && (!mem_cmp(d, "GIF87a", 6) || !mem_cmp(d, "GIF89a", 6))) return 1;
    if (n >= 12 && !mem_cmp(d, "RIFF", 4) && !mem_cmp(d + 8, "WEBP", 4)) return 1;
    return svg_sniff(d, n);
}
int image_decode(const u8 *d, u32 n, u16 *out, int maxw, int maxh, ImageInfo *info) {
    ierr = ""; heap = plat_heap(&heap_size); heap_used = 0;
    if (heap && heap_size > IMAGE_HEAP_RESERVED + IMAGE_HEAP_TAIL) { heap += IMAGE_HEAP_RESERVED; heap_size -= IMAGE_HEAP_RESERVED + IMAGE_HEAP_TAIL; } else heap = 0;
    if (heap && image_heap_cap && heap_size > image_heap_cap) heap_size = image_heap_cap;   /* Video holds the rest */
    memset(info, 0, sizeof *info);
    if (!heap) FAIL("no memory for pictures");
    if (n >= 8 && !mem_cmp(d, "\x89PNG\r\n\x1a\n", 8)) return png(d, n, out, maxw, maxh, info);
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8) return jpeg(d, n, out, maxw, maxh, info);
    if (n >= 6 && !mem_cmp(d, "GIF8", 4)) return gif(d, n, out, maxw, maxh, info);
    if (n >= 12 && !mem_cmp(d, "RIFF", 4) && !mem_cmp(d + 8, "WEBP", 4)) return webp(d, n, out, maxw, maxh, info);
    if (svg_sniff(d, n)) { if (svg_decode(d, n, out, maxw, maxh, image_blend_bg, halloc, info)) return 1; FAIL("this drawing can't be shown"); }
    FAIL("not a PNG, JPEG, GIF, WebP or SVG picture");
}
