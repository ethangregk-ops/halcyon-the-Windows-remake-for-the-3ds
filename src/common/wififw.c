/* Find the Wi-Fi chip firmware blocks inside a decrypted NWM module (.app).
 *
 * Layout facts (GBATEK, "3DS Files - Module NWM"): the module's ExeFS .code
 * contains the Xtensa firmware as six data blocks; the ARM11 code's literal
 * pool lists their addresses next to the constants 0x00524C00 and 0x3ED.
 * Pool addresses are virtual addresses: 3DS processes load .code at 0x00100000,
 * so file offset = address - 0x100000. (GBATEK says 10000h; real NWM files,
 * e.g. one whose blocks end at 0x1536D4 in a 0x55000-byte .code, need 100000h.
 * The smaller base is still accepted as a fallback.) */
#include "wififw.h"

static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static char line[64];
static void put(const char *s) { cat_(line, s); }
static void hex(u32 v, int d) { char t[12]; for (int i = 0; i < d; i++) t[i] = "0123456789ABCDEF"[(v >> ((d - 1 - i) * 4)) & 15]; t[d] = 0; cat_(line, t); }
#define LOG(ok, ...) do { line[0] = 0; __VA_ARGS__; log(ok, line); } while (0)

/* Backward LZ as used for 3DS .code: decoded from the end of the buffer
 * towards the start; the footer gives the compressed region and size delta. */
u32 blz_decompress(const u8 *in, u32 len, u8 *out, u32 out_max) {
    if (len < 8) return 0;
    u32 tb = rd32(in + len - 8), delta = rd32(in + len - 4);
    u32 hdr = tb >> 24, enc = tb & 0xFFFFFF, dec = len + delta;
    if (dec > out_max || hdr < 8 || enc > len || hdr > enc) return 0;
    memcpy(out, in, len);
    u32 idx = len - hdr, stop = len - enc, o = dec;
    while (idx > stop) {
        u8 ctl = in[--idx];
        for (int i = 0; i < 8; i++) {
            if (idx <= stop || o == 0) break;
            if (ctl & 0x80) {
                if (idx < stop + 2) return 0;
                idx -= 2;
                u32 seg = in[idx] | in[idx + 1] << 8, n = ((seg >> 12) & 15) + 3, off = (seg & 0xFFF) + 2;
                if (o < n) return 0;
                for (u32 j = 0; j < n; j++) { if (o + off >= dec) return 0; u8 b = out[o + off]; out[--o] = b; }
            } else {
                if (o < 1) return 0;
                out[--o] = in[--idx];
            }
            ctl <<= 1;
        }
    }
    return dec;
}

static u32 last_base;
static int block(const u8 *code, u32 size, u32 start, u32 end, u32 dst, FwBlock *b) {
    if (start < 0x10000 || end < start) return 0;
    u32 base = (start >= 0x100000 && end - 0x100000 <= size) ? 0x100000 : 0x10000;
    last_base = base;
    start -= base; end -= base;
    if (end > size || end - start > 0x20000) return 0;
    b->p = code + start; b->n = end - start; b->dst = dst;
    return b->n > 0;
}

/* Find two adjacent pool words forming a block of exactly n bytes, in either
 * order, inside [from, to). If link != 0, the block's start (want_start) or
 * end (!want_start) must equal link. Returns the pool offset or -1. */
static int find_pair(const u8 *code, u32 size, u32 n, u32 from, u32 to, u32 link, int want_start, FwBlock *b, u32 dst) {
    if (to > size - 8) to = size - 8;
    for (u32 i = from & ~3u; i < to; i += 4) {
        u32 a = rd32(code + i), c = rd32(code + i + 4), s, e;
        if (a - c == n) { e = a; s = c; } else if (c - a == n) { e = c; s = a; } else continue;
        if (link && (want_start ? s : e) != link) continue;
        if (block(code, size, s, e, dst, b)) return (int)i;
    }
    return -1;
}

int wififw_parse(const u8 *f, u32 len, u8 *work, u32 worksz, WifiFw *fw, void (*log)(int, const char *)) {
    memset(fw, 0, sizeof *fw);
    if (len < 0x400 || f[0x100] != 'N' || f[0x101] != 'C' || f[0x102] != 'C' || f[0x103] != 'H') { LOG(0, put("Not an NCCH (.app) file")); return 0; }
    u32 pid_lo = rd32(f + 0x118), pid_hi = rd32(f + 0x11C);
    fw->program_id_lo = pid_lo;
    LOG(pid_hi == 0x00040130 && (pid_lo & 0xFFFF) >= 0x2D02 && (pid_lo & 0xFFFF) <= 0x2D03,
        put("Program ID "); hex(pid_hi, 8); hex(pid_lo, 8); put((pid_lo & 0xFFFF) == 0x2D02 ? " (NWM)" : (pid_lo & 0xFFFF) == 0x2D03 ? " (NWM safe)" : " (not NWM?)"));
    if (!(f[0x18F] & 0x04)) { LOG(0, put("File is encrypted: decrypt it in GodMode9")); return 0; }
    u32 exefs = rd32(f + 0x1A0) * 0x200, exefs_sz = rd32(f + 0x1A4) * 0x200;
    if (!exefs || exefs + exefs_sz > len) { LOG(0, put("No ExeFS in file")); return 0; }
    int compressed = rd32(f + 0x180) >= 0x400 ? (f[0x200 + 0x0D] & 1) : 1;
    const u8 *code = 0; u32 code_len = 0;
    for (int i = 0; i < 10; i++) {
        const u8 *e = f + exefs + i * 16;
        if (e[0] == '.' && e[1] == 'c' && e[2] == 'o' && e[3] == 'd' && e[4] == 'e' && e[5] == 0) {
            u32 off = rd32(e + 8), sz = rd32(e + 12);
            if (exefs + 0x200 + off + sz > len) break;
            code = f + exefs + 0x200 + off; code_len = sz;
        }
    }
    if (!code) { LOG(0, put("No .code in ExeFS")); return 0; }
    u32 size = code_len;
    if (compressed) {
        size = blz_decompress(code, code_len, work, worksz);
        if (!size) { LOG(0, put("Could not decompress .code")); return 0; }
        code = work;
    }
    fw->code_size = size;
    LOG(1, put(".code "); hex(code_len, 6); put(compressed ? " -> " : " (raw) "); hex(size, 6); put(" bytes"));

    /* look for the large literal pool (it also lists the stub and database) */
    for (u32 k = 0; k + 0x50 <= size; k += 4) {
        const u8 *p = code + k;
        if (rd32(p) != 0x00524C00) continue;
        if (rd32(p + 4) == 0x3ED && rd32(p + 0x28) == 0x0053FE18 && rd32(p + 0x34) == 0x00527000) {   /* newer layout */
            if (block(code, size, rd32(p + 0x14), rd32(p + 0x10), 0x524C00, &fw->main) &&
                block(code, size, rd32(p + 0x24), rd32(p + 0x20), 0x53FE18, &fw->database) &&
                block(code, size, rd32(p + 0x30), rd32(p + 0x2C), 0x527000, &fw->stub_code) &&
                block(code, size, rd32(p + 0x3C), rd32(p + 0x38), 0x524C00, &fw->stub_data)) { fw->newer_layout = 1; break; }
        }
        if (k + 0x4C <= size && rd32(p + 0x0C) == 0x0053FE18 && rd32(p + 0x18) == 0x00527000 && rd32(p + 0x48) == 0x3ED) {   /* older layout */
            if (block(code, size, rd32(p + 0x44), rd32(p + 0x40), 0x524C00, &fw->main) &&
                block(code, size, rd32(p + 0x14), rd32(p + 0x10), 0x53FE18, &fw->database) &&
                block(code, size, rd32(p + 0x20), rd32(p + 0x1C), 0x527000, &fw->stub_code) &&
                block(code, size, rd32(p + 0x28), rd32(p + 0x24), 0x524C00, &fw->stub_data)) { fw->newer_layout = 0; break; }
        }
    }
    int heuristic = 0;
    if (!fw->main.p) {
        /* Small table (documented): 524C00, 3ED, then (end,start) for Type1, Type4, Type5.
         * Take Type4 from it, then find the stub and database anywhere in .code using the
         * invariant "database end == stub code start" and their fixed sizes. */
        for (u32 k = 0; k + 0x20 <= size && !fw->main.p; k += 4) {
            if (rd32(code + k) != 0x00524C00 || rd32(code + k + 4) != 0x3ED) continue;
            FwBlock t1, t4, t5;
            if (!block(code, size, rd32(code + k + 0x0C), rd32(code + k + 0x08), 0, &t1) ||
                !block(code, size, rd32(code + k + 0x14), rd32(code + k + 0x10), 0x524C00, &t4) ||
                !block(code, size, rd32(code + k + 0x1C), rd32(code + k + 0x18), 0, &t5)) continue;
            LOG(1, put("Small table: T1 "); hex(t1.n, 4); put(" T4 "); hex(t4.n, 4); put(" T5 "); hex(t5.n, 4));
            for (u32 i = 0; i + 8 <= size; i += 4) {            /* database, then stub code linked to it */
                FwBlock db, sc, sd;
                int pd = find_pair(code, size, 0x1E8, i, i + 4, 0, 0, &db, 0x53FE18);
                if (pd < 0) continue;
                u32 lo = (u32)pd >= 0x40 ? (u32)pd - 0x40 : 0;
                if (find_pair(code, size, 0x316, lo, (u32)pd + 0x40, (u32)(db.p - code) + db.n + last_base, 1, &sc, 0x527000) < 0) continue;
                if (find_pair(code, size, 0x38, lo, (u32)pd + 0x60, 0, 0, &sd, 0x524C00) < 0) continue;
                fw->main = t4; fw->database = db; fw->stub_code = sc; fw->stub_data = sd; heuristic = 2;
                break;
            }
        }
    }
    if (!fw->main.p) {
        /* Undocumented layout: near each 0x00524C00 constant, look for (end, start)
         * address pairs and identify blocks by their fixed sizes; the main firmware
         * (Type4) is the largest block in the Type4 size range. */
        u32 hits = 0, first_hit = 0xFFFFFFFF;
        for (u32 k = 0; k + 4 <= size && !fw->main.p; k += 4) {
            if (rd32(code + k) != 0x00524C00) continue;
            if (first_hit == 0xFFFFFFFF) first_hit = k;
            hits++;
            u32 lo = k >= 0x60 ? k - 0x60 : 0, hi2 = k + 0xA0 < size ? k + 0xA0 : size - 4;
            FwBlock sd = {0, 0, 0}, sc = {0, 0, 0}, db = {0, 0, 0}, mn = {0, 0, 0};
            for (u32 i = lo; i + 8 <= hi2; i += 4) {
                u32 e = rd32(code + i), s = rd32(code + i + 4);
                if (e <= s || s < 0x10000 || e > size + 0x10000) continue;
                u32 n = e - s; FwBlock b;
                if (!block(code, size, s, e, 0, &b)) continue;
                if (n == 0x38) { sd = b; sd.dst = 0x524C00; }
                else if (n == 0x316) { sc = b; sc.dst = 0x527000; }
                else if (n == 0x1E8) { db = b; db.dst = 0x53FE18; }
                else if (n >= 0x8000 && n <= 0x10000 && n > mn.n) { mn = b; mn.dst = 0x524C00; }
            }
            if (sd.p && sc.p && db.p && mn.p) { fw->stub_data = sd; fw->stub_code = sc; fw->database = db; fw->main = mn; heuristic = 1; }
        }
        if (!fw->main.p) {
            LOG(0, put("Firmware table not found in .code"));
            LOG(0, put("524C00 seen "); hex(hits, 2); put("x, first at "); hex(first_hit, 6));
            u32 second = 0xFFFFFFFF;
            for (u32 k = first_hit + 4; first_hit != 0xFFFFFFFF && k + 4 <= size; k += 4) if (rd32(code + k) == 0x00524C00) { second = k; break; }
            if (second != 0xFFFFFFFF) {
                LOG(0, put("Second 524C00 at "); hex(second, 6));
                u32 st = second >= 0x30 ? second - 0x30 : 0;
                for (int r = 0; r < 14 && st + r * 12 + 12 <= size; r++) {
                    u32 o = st + r * 12;
                    LOG(0, hex(o, 5); put(" "); hex(rd32(code + o), 8); put(" "); hex(rd32(code + o + 4), 8); put(" "); hex(rd32(code + o + 8), 8));
                }
            }
            if (0 && first_hit != 0xFFFFFFFF) {      /* (first area already decoded) */
                u32 st = first_hit >= 0x20 ? first_hit - 0x20 : 0;
                for (int r = 0; r < 14 && st + r * 12 + 12 <= size; r++) {
                    u32 o = st + r * 12;
                    LOG(0, hex(o, 5); put(" "); hex(rd32(code + o), 8); put(" "); hex(rd32(code + o + 4), 8); put(" "); hex(rd32(code + o + 8), 8));
                }
            }
            return 0;
        }
    }
    LOG(1, put("Code base "); hex(last_base, 6));
    LOG(1, put(heuristic == 2 ? "Table found (small table + linked blocks)" : heuristic ? "Table found (matched by block sizes)" : fw->newer_layout ? "Table found (newer layout)" : "Table found (older layout)"));
    LOG(fw->stub_data.n == 0x38, put("Stub data "); hex(fw->stub_data.n, 4); put(" -> "); hex(fw->stub_data.dst, 6));
    LOG(fw->stub_code.n == 0x316, put("Stub code "); hex(fw->stub_code.n, 4); put(" -> "); hex(fw->stub_code.dst, 6));
    LOG(fw->database.n == 0x1E8, put("Database  "); hex(fw->database.n, 4); put(" -> "); hex(fw->database.dst, 6));
    LOG(1, put("Main (Type4, LZ) "); hex(fw->main.n, 5); put(" -> "); hex(fw->main.dst, 6));
    return 1;
}
