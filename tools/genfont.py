#!/usr/bin/env python3
"""Compile tools/font.txt into a C array (one byte per row, bit4 = leftmost)."""
import sys
src, dst = sys.argv[1], sys.argv[2]
glyphs, cur = {}, None
for line in open(src):
    line = line.rstrip("\n")
    if not line or (cur is None and line.startswith("#")): continue
    if line.startswith("=="): cur = int(line[2:]); glyphs[cur] = []; continue
    glyphs[cur].append(sum((1 << (4 - i)) for i, ch in enumerate(line) if ch == "#"))

# ---- letters with accents (0x80-0xFF): built from the plain ones, 10 rows (two above the usual eight).
# 0xA0-0xFF are Latin-1; 0x80-0x9F the common letters of Central European languages (src/common/text.c)
base = {c: [''.join('#' if v >> (4 - i) & 1 else '.' for i in range(5)) for v in g] for c, g in glyphs.items()}
E = '.....'
ACC = {'`': ['.#...', '..#..'], "'": ['...#.', '..#..'], '^': ['..#..', '.#.#.'], '~': ['.##.#', '#.##.'], ':': [E, '.#.#.'], 'o': ['..#..', '.###.'],
       'v': ['.#.#.', '..#..'], '.': [E, '..#..'], 'u': ['#...#', '.###.'], '"': ['..#.#', '.#.#.'], '-': [E, '.###.']}
def squeeze(g):                                        # a capital one row shorter: rows 1..6
    r = g[:7]
    for i in (1, 4, 5, 2, 3):
        if r[i] == r[i + 1]: return [E] + r[:i] + r[i + 1:] + [g[7]]
    return [E] + r[:1] + r[2:] + [g[7]]
def acc(ch, a, tail=0):
    g = list(base[ord(ch)])
    if ch == 'i' or ch == 'j': g[0] = g[1] = E
    if a:
        if ch.isupper(): g = ACC[a] + squeeze(g)
        elif ch in 'dtlkhb': g = [E, E] + g
        else: g = [E] + ACC[a] + g[1:]
    else: g = [E, E] + g
    return g
def put(g, row, bits): g = list(g); g[row + 2] = ''.join('#' if a == '#' or b == '#' else '.' for a, b in zip(g[row + 2], bits)); return g
def ced(ch): return put(put(acc(ch, ''), 7, '..#..'), 7, '.##..')
def ogo(ch): return put(acc(ch, ''), 7, '...##')
def art(t): r = t.split('/'); return [E, E] + (r + [E] * 8)[:8]
ext = {0xA0: [E] * 10}
latin = "ÀA`ÁA'ÂA^ÃA~ÄA:ÅAoÈE`ÉE'ÊE^ËE:ÌI`ÍI'ÎI^ÏI:ÑN~ÒO`ÓO'ÔO^ÕO~ÖO:ÙU`ÚU'ÛU^ÜU:ÝY'àa`áa'âa^ãa~äa:åaoèe`ée'êe^ëe:ìi`íi'îi^ïi:ñn~òo`óo'ôo^õo~öo:ùu`úu'ûu^üu:ýy'ÿy:"
for i in range(0, len(latin), 3): ext[ord(latin[i])] = acc(latin[i + 1], latin[i + 2])
ext[0xC7], ext[0xE7] = ced('C'), ced('c')
for c, t in {0xA1: '..#../...../..#../..#../..#../..#../..#..', 0xA2: '..#../.####/#.#../#.#../#.#../.####/..#..', 0xA3: '..##./.#..#/.#.../###../.#.../.#..#/#.##.', 0xA4: '...../#...#/.###./.#.#./.###./#...#',
             0xA5: '#...#/.#.#./#####/..#../#####/..#../..#..', 0xA6: '..#../..#../..#../...../..#../..#../..#..', 0xA7: '.###./#..../.###./#...#/.###./....#/.###.', 0xA8: '.#.#.', 0xA9: '.###./#...#/#.###/#.#../#.###/#...#/.###.',
             0xAA: '.##../..##./.#.#./.####', 0xAB: '...../..#.#/.#.#./#.#../.#.#./..#.#', 0xAC: '...../...../#####/....#/....#', 0xAD: '...../...../...../.###.', 0xAE: '.###./#...#/###.#/###.#/#.#.#/#...#/.###.',
             0xAF: '.###.', 0xB0: '.##../#..#./#..#./.##..', 0xB1: '..#../..#../#####/..#../..#../...../#####', 0xB2: '##.../..#../.#.../###..', 0xB3: '##.../.##../..#../##...', 0xB4: '...#./..#..', 0xB5: '...../...../#...#/#...#/#...#/##..#/#.##./#....',
             0xB6: '.####/###.#/###.#/.##.#/..#.#/..#.#/..#.#', 0xB7: '...../...../...../..#..', 0xB8: '...../...../...../...../...../...../..#../.##..', 0xB9: '.#.../##.../.#.../###..', 0xBA: '.##../#..#./#..#./.##../...../####.', 0xBB: '...../#.#../.#.#./..#.#/.#.#./#.#..',
             0xBC: '#...#/#..#./#.#../.#.#./#.##./..###/...#.', 0xBD: '#...#/#..#./#.#../.#.##/#...#/...#./...##', 0xBE: '##..#/.#.#./###../.#.#./#.##./..###/...#.', 0xBF: '..#../...../..#../.#.../#..../#...#/.###.',
             0xC6: '.####/#.#../#.#../#####/#.#../#.#../#.###', 0xD0: '###../#..#./#...#/###.#/#...#/#..#./###..', 0xD7: '...../...../.#.#./..#../.#.#.', 0xD8: '.####/#..##/#.#.#/#.#.#/#.#.#/##..#/####.', 0xDE: '#..../####./#...#/#...#/####./#..../#....',
             0xDF: '.##../#..#./#..#./#.##./#...#/#...#/#.##.', 0xE6: '...../...../##.#./..#.#/.####/#.#../.#.##', 0xF0: '.#.#./..#../.#.#./...#./.####/#...#/.###.', 0xF7: '...../..#../...../#####/...../..#..', 0xF8: '...../...../.####/#..##/#.#.#/##..#/####.', 0xFE: '#..../#..../####./#...#/####./#..../#....',
             0x80: '..###/.#.../####./.#.../####./.#.../..###', 0x87: '.#.../.#.../.#.#./.##../##.../.#.../.####', 0x88: '.##../..#../..##./.##../..#../..#../.###.', 0x9B: '...../...../.##../..#../..#../..#../.###.',
             0x9C: '.####/#.#../#.#../#.###/#.#../#.#../.####', 0x9D: '...../...../##.#./#.#.#/#.###/#.#../.#.##', 0x95: '#.#.#/..#../###.#/#..#./...../...../.....'}.items(): ext[c] = art(t)
more = {0x81: ('C', 'v'), 0x82: ('c', 'v'), 0x83: ('C', "'"), 0x84: ('c', "'"), 0x89: ('S', "'"), 0x8A: ('s', "'"), 0x8B: ('Z', "'"), 0x8C: ('z', "'"), 0x8D: ('Z', '.'), 0x8E: ('z', '.'),
        0x91: ('N', "'"), 0x92: ('n', "'"), 0x93: ('S', 'v'), 0x94: ('s', 'v'), 0x95: ('Z', 'v'), 0x96: ('z', 'v'), 0x97: ('R', 'v'), 0x98: ('r', 'v'), 0x99: ('E', 'v'), 0x9A: ('e', 'v'), 0x9E: ('g', 'u')}
for c, (l, a) in more.items(): ext[c] = acc(l, a)
ext[0x85], ext[0x86], ext[0x8F], ext[0x90], ext[0x9F] = ogo('a'), ogo('A'), ogo('E'), ogo('e'), ced('s')
if len(sys.argv) > 3:                                    # a picture of them all, to look at
    for r0 in range(0x80, 0x100, 16):
        for r in range(10): print('  '.join(ext[c][r].replace('.', ' ') for c in range(r0, r0 + 16)))
with open(dst, "w") as f:
    f.write("/* Generated from tools/font.txt - do not edit */\n#include \"gfx.h\"\n")
    f.write("const u8 font5x8[96][8] = {\n")
    for c in range(32, 128):
        f.write("  {" + ",".join("0x%02x" % b for b in glyphs[c]) + "}, /* %r */\n" % chr(c))
    f.write("};\n")
    f.write("/* 0x80..0xFF, rows -2..7 */\nconst u8 font_ext[128][10] = {\n")
    for c in range(0x80, 0x100):
        assert len(ext[c]) == 10 and all(len(r) == 5 for r in ext[c]), hex(c)
        f.write("  {" + ",".join("0x%02x" % int(r.replace('.', '0').replace('#', '1'), 2) for r in ext[c]) + "},\n")
    f.write("};\n")
