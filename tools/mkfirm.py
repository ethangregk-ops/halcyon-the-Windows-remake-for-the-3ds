#!/usr/bin/env python3
"""Build a 3DS FIRM container from flat ARM9 / ARM11 binaries.

Header (0x200 bytes):
  0x000 'FIRM' | 0x004 boot priority | 0x008 ARM11 entry | 0x00C ARM9 entry
  0x010 reserved (0x30)
  0x040 4 x section header { offset, load addr, size, copy method, sha256[32] }
  0x100 RSA-2048 signature (left zero: boot9strap / Luma / fastboot3DS /
        GodMode9 do not verify it for SD payloads, only section hashes)
"""
import hashlib, struct, sys, argparse
ap = argparse.ArgumentParser()
ap.add_argument("out")
ap.add_argument("--arm9", nargs=2, metavar=("BIN", "ADDR"), required=True)
ap.add_argument("--arm11", nargs=2, metavar=("BIN", "ADDR"), required=True)
ap.add_argument("--data", nargs=2, metavar=("BIN", "ADDR"), action="append", default=[], help="extra section (e.g. FCRAM data)")
a = ap.parse_args()
secs = []
for (path, addr), method in ((a.arm9, 0), (a.arm11, 1)):   # 0=NDMA 1=XDMA
    d = open(path, "rb").read()
    d += b"\0" * ((-len(d)) % 0x200)
    secs.append((int(addr, 0), method, d))
for path, addr in a.data:
    d = open(path, "rb").read(); d += b"\0" * ((-len(d)) % 0x200)
    secs.append((int(addr, 0), 0, d))
assert len(secs) <= 4
hdr = bytearray(0x200)
hdr[0:4] = b"FIRM"
struct.pack_into("<III", hdr, 4, 0, secs[1][0], secs[0][0])
off = 0x200
body = b""
for i, (addr, method, d) in enumerate(secs):
    struct.pack_into("<IIII32s", hdr, 0x40 + 0x30 * i, off, addr, len(d), method,
                     hashlib.sha256(d).digest())
    off += len(d); body += d
open(a.out, "wb").write(bytes(hdr) + body)
print(f"{a.out}: {0x200 + len(body)} bytes (ARM9 @{secs[0][0]:#x}, ARM11 @{secs[1][0]:#x}" + "".join(f", data {len(d)} B @{x:#x}" for x, _, d in secs[2:]) + ")")
