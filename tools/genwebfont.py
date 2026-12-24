#!/usr/bin/env python3
"""The smooth letters of web pages -> system/WEBFONT.BIN.   tools/genwebfont.py DIR OUT
DIR: the .woff files of Inter (npm @fontsource/inter, files/: inter-latin-400-normal.woff, -600-, inter-latin-ext-400-normal.woff). Inter is by Rasmus
Andersson and others, SIL Open Font License 1.1 (docs/OFL-Inter.txt). DejaVu Sans fills in for signs Inter's files don't have.
Needs Pillow. The result is kept in the repository, so building Halcyon doesn't need this.
Layout: 'HFN1', then for 5 sizes, plain and semi-bold: u8 line height, u8 baseline, 224 glyphs (codes 32-255) of 8 bytes: u32 (place of its points in the
file | how far to move on << 24), s8 x, s8 y (from the baseline up), u8 w, u8 h. A point is 4 bits, how covered it is; a glyph starts at a whole byte."""
import struct, sys
from PIL import Image, ImageDraw, ImageFont
D, OUT = sys.argv[1], sys.argv[2]; CPS = [32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 176, 8364, 268, 269, 262, 263, 261, 260, 321, 322, 346, 347, 377, 378, 379, 380, 280, 281, 323, 324, 352, 353, 381, 382, 344, 345, 282, 283, 305, 338, 339, 287, 351, 160, 161, 162, 163, 164, 165, 166, 167, 168, 169, 170, 171, 172, 173, 174, 175, 176, 177, 178, 179, 180, 181, 182, 0x2022, 184, 185, 186, 187, 188, 189, 190, 191, 192, 193, 194, 195, 196, 197, 198, 199, 200, 201, 202, 203, 204, 205, 206, 207, 208, 209, 210, 211, 212, 213, 214, 215, 216, 217, 218, 219, 220, 221, 222, 223, 224, 225, 226, 227, 228, 229, 230, 231, 232, 233, 234, 235, 236, 237, 238, 239, 240, 241, 242, 243, 244, 245, 246, 247, 248, 249, 250, 251, 252, 253, 254, 255]
# (code 183, the dot that lists begin with, is drawn as a real bullet)
SIZES = [(10, 11, 9), (11, 12, 10), (14, 16, 13), (18, 21, 17), (23, 27, 22)]          # points, line height, baseline
DJ = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"; DJB = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
head = 4 + 10 * (2 + 224 * 8); tables, bits = b"", b""
for pt, lh, base in SIZES:
    for w in (400, 600):
        fs = [ImageFont.truetype(f"{D}/inter-latin-{w}-normal.woff", pt), ImageFont.truetype(f"{D}/inter-latin-ext-400-normal.woff", pt), ImageFont.truetype(DJB if w == 600 else DJ, pt)]
        def has(f, c): return bytes(f.getmask(chr(c))) != bytes(f.getmask("\uFFFE")) or f.getmask(chr(c)).size != f.getmask("\uFFFE").size
        tables += bytes([lh, base])
        for c in CPS:
            f = next((f for f in fs if has(f, c)), fs[-1]) if c not in (32, 160) else fs[0]
            adv = max(1, round(f.getlength(chr(c)))) if c not in (32, 160) else max(4, -(-pt * 28 // 100)); im = Image.new("L", (pt * 3, pt * 3), 0); ImageDraw.Draw(im).text((pt, pt * 2), chr(c), font=f, fill=255, anchor="ls")
            bb = im.point(lambda v: 255 if v > 14 else 0).getbbox(); x = y = gw = gh = 0; at = head + len(bits)
            if bb:
                x, y, gw, gh = bb[0] - pt, pt * 2 - bb[1], bb[2] - bb[0], bb[3] - bb[1]; px = [min(15, round(im.getpixel((bb[0] + i, bb[1] + j)) * 15 / 235)) for j in range(gh) for i in range(gw)]
                if len(px) & 1: px.append(0)
                bits += bytes(px[k] << 4 | px[k + 1] for k in range(0, len(px), 2)); adv = max(adv, x + gw - 1)        # letters hardly touch
                cols = [max(px[j * gw + i] for j in range(gh)) for i in range(gw)]; end = x + gw - next((i for i in range(gw) if cols[gw - 1 - i] > 5), 0)      # where its clear ink ends
                if chr(c).isalpha() and pt <= 14: adv = min(adv, end + 1)      # rounding must not leave a gap after it
                if c == 110: n_gap = adv - end
                if c == 109: m_fix = (len(tables), end)      # an m stands as close as an n
            tables += struct.pack("<IbbBB", at | min(adv, 255) << 24, x, y, gw, gh)
        o, end = m_fix; v, = struct.unpack("<I", tables[o:o + 4]); tables = tables[:o] + struct.pack("<I", (v & 0xFFFFFF) | (end + n_gap) << 24) + tables[o + 4:]

# No two letters may touch: every pair is laid side by side, row by row, and a side that is too close to others is moved out by a point.
def spread(tables):
    t = bytearray(tables); moved = 0; al = [k for k, c in enumerate(CPS) if chr(c).isalpha() and c not in (0xAA, 0xBA)]
    for tab in range(10):
        pt = SIZES[tab // 2][0]; lo = tab * (2 + 224 * 8) + 2; g = {}
        for k in al:
            v, x, y, w, h = struct.unpack("<IbbBB", t[lo + k * 8:lo + k * 8 + 8]); at, adv = (v & 0xFFFFFF) - head, v >> 24; L, R = {}, {}
            for j in range(h):
                row = [bits[at + (j * w + i) // 2] >> (0 if (j * w + i) & 1 else 4) & 15 for i in range(w)]; ink = [i for i in range(w) if row[i] > 6]
                if ink: L[y - j] = x + ink[0]; R[y - j] = adv - (x + ink[-1] + 1)
            g[k] = [L, R, 0, 0]
        rows = range(-pt, pt * 2); INF = 99
        Lp = [[g[k][0].get(r, INF) for r in rows] for k in al]; Rp = [[g[k][1].get(r, INF) for r in rows] for k in al]
        def near(a, b): return min(map(int.__add__, Rp[a], Lp[b]))
        gap = [[near(a, b) for b in range(len(al))] for a in range(len(al))]; dl, dr = [0] * len(al), [0] * len(al)
        while True:
            bad = [(a, b) for a in range(len(al)) for b in range(len(al)) if gap[a][b] + dr[a] + dl[b] < 1]
            if not bad: break
            nr, nl = [0] * len(al), [0] * len(al)
            for a, b in bad: nr[a] += 1; nl[b] += 1
            m = max(nr + nl); k = (nr + nl).index(m); moved += 1
            if k < len(al): dr[k] += 1
            else: dl[k - len(al)] += 1
        for n, k in enumerate(al):
            v, x, y, w, h = struct.unpack("<IbbBB", t[lo + k * 8:lo + k * 8 + 8]); t[lo + k * 8:lo + k * 8 + 8] = struct.pack("<IbbBB", (v & 0xFFFFFF) | min(255, (v >> 24) + dl[n] + dr[n]) << 24, x + dl[n], y, w, h)
        print(pt, "bold " if tab & 1 else "plain", "moved:", " ".join(chr(CPS[k]) + ("<" * dl[n]) + (">" * dr[n]) for n, k in enumerate(al) if (dl[n] or dr[n]) and CPS[k] < 128))
    return bytes(t)
tables = spread(tables)
open(OUT, "wb").write(b"HFN1" + tables + bits); print(len(tables) + len(bits) + 4, "bytes")
