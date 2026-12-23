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
with open(dst, "w") as f:
    f.write("/* Generated from tools/font.txt - do not edit */\n#include \"gfx.h\"\n")
    f.write("const u8 font5x8[95][8] = {\n")
    for c in range(32, 127):
        f.write("  {" + ",".join("0x%02x" % b for b in glyphs[c]) + "}, /* %r */\n" % chr(c))
    f.write("};\n")
