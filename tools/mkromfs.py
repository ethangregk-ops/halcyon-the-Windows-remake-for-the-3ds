#!/usr/bin/env python3
"""Pack the system/ directory into HSYS, Halcyon's read-only system volume.

Layout (little endian):
  0x00 'HSYS'  u32 version(1)  u32 count  u32 reserved
  count * { char name[24]; u32 offset; u32 size }   (offset from image start)
  file data, each padded to 4 bytes
"""
import os, struct, sys
srcdir, dst = sys.argv[1], sys.argv[2]
names = sorted(n for n in os.listdir(srcdir) if os.path.isfile(os.path.join(srcdir, n)))
datas = [open(os.path.join(srcdir, n), "rb").read() for n in names]
off = 16 + 32 * len(names)
entries, blob = b"", b""
for n, d in zip(names, datas):
    nb = n.upper().encode()
    assert len(nb) < 24, n
    entries += struct.pack("<24sII", nb, off + len(blob), len(d))
    blob += d + b"\0" * ((-len(d)) % 4)
img = b"HSYS" + struct.pack("<III", 1, len(names), 0) + entries + blob
open(dst, "wb").write(img)
# also emit as C so no assembler incbin path issues
with open(dst + ".c", "w") as f:
    f.write("/* generated */\n#include \"gfx.h\"\nconst u32 hsys_size = %d;\n" % len(img))
    f.write("const u8 hsys_image[] __attribute__((aligned(4))) = {\n")
    for i in range(0, len(img), 16):
        f.write(",".join(str(b) for b in img[i:i+16]) + ",\n")
    f.write("};\n")
print(f"HSYS: {len(names)} files, {len(img)} bytes")
