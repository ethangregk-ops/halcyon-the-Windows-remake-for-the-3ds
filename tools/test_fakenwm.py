#!/usr/bin/env python3
"""Build a SYNTHETIC NWM-like NCCH (random data, no real firmware) to test
Halcyon's extractor: backward-LZ .code, ExeFS, and the literal-pool table.
Prints the expected checksum of every block."""
import random, struct, sys
random.seed(int(sys.argv[2]) if len(sys.argv) > 2 else 1)
layout = sys.argv[3] if len(sys.argv) > 3 else "newer"
BASE = 0x100000 if layout in ("real", "split") else 0x10000

def blz_encode(dec):
    """Greedy encoder producing the format Halcyon's blz_decompress reads."""
    seq, o, toks = [], len(dec), []
    while o > 0:
        best_n, best_off = 0, 0
        for off in range(2, min(0x100, len(dec) - o) + 1):
            n = 0
            while n < 18 and o - 1 - n >= 0 and o + off - n < len(dec) and dec[o - 1 - n] == dec[o + off - n]:
                n += 1
            if n > best_n: best_n, best_off = n, off
            if n == 18: break
        if best_n >= 3:
            seg = ((best_n - 3) << 12) | (best_off - 2)
            toks.append((1, [seg >> 8, seg & 0xFF])); o -= best_n
        else:
            toks.append((0, [dec[o - 1]])); o -= 1
    for i in range(0, len(toks), 8):
        grp = toks[i:i + 8]; ctl = 0
        for k, (m, _) in enumerate(grp): ctl |= m << (7 - k)
        seq.append(ctl)
        for _, b in grp: seq.extend(b)
    stream = bytes(reversed(seq))
    hdr = 8; enc = len(stream) + hdr
    comp = stream + struct.pack("<II", enc | (hdr << 24), len(dec) - (len(stream) + hdr))
    return comp

def rnd(n):   # compressible random-ish data
    out = bytearray()
    while len(out) < n:
        if out and random.random() < 0.5:
            s = random.randrange(len(out)); out += out[s:s + random.randint(3, 12)]
        else: out.append(random.randrange(256))
    return bytes(out[:n])

big = layout in ("weird", "split", "real")
blocks = {"stub_data": rnd(0x38), "stub_code": rnd(0x316), "database": rnd(0x1E8), "t1": rnd(0x0FD3), "t4": rnd(0xA482 if big else 0x2A53), "t5": rnd(0x78F6 if big else 0x1F00)}
code = bytearray(rnd(0x3000))
addr = {}
for k in ["t1", "t4", "t5", "database", "stub_code", "stub_data"]:
    while len(code) % 4: code.append(0)
    addr[k] = (len(code) + BASE, len(code) + len(blocks[k]) + BASE); code += blocks[k]
while len(code) % 4: code.append(0)
A = lambda k: addr[k]
if layout in ("newer", "real"):
    pool = [0x11111111, 0x22222222, 0x33333333, 0x44444444, 0x55555555, 0x00524C00, 0x3ED,
            A("t1")[1], A("t1")[0], A("t4")[1], A("t4")[0], A("t5")[1], A("t5")[0],
            A("database")[1], A("database")[0], 0x0053FE18, A("stub_code")[1], A("stub_code")[0], 0x00527000,
            A("stub_data")[1], A("stub_data")[0], 0, 0, 0]
elif layout == "split":    # small table as documented + large table in an unknown arrangement
    pool = [0x00524C00, 0x3ED, A("t1")[1], A("t1")[0], A("t4")[1], A("t4")[0], A("t5")[1], A("t5")[0]]
    pool += [0x4604B5FE, 0x68354E5E] * 20      # unrelated code between the tables
    pool += [0x00524C00, 0x77777777, A("t4")[1], A("t4")[0], 0x13579BDF,
             A("stub_data")[1], A("stub_data")[0], 0xCAFEBABE, A("database")[1], A("database")[0],
             0x0, A("stub_code")[1], A("stub_code")[0], 0x0, 0x0]
elif layout == "weird":    # undocumented order, junk words in between
    pool = [0xDEADBEEF, A("database")[1], A("database")[0], 0x00524C00, 0x12345678, A("t5")[1], A("t5")[0],
            0x0053FE18, A("stub_data")[1], A("stub_data")[0], 0x0BADF00D, A("t4")[1], A("t4")[0],
            A("stub_code")[1], A("stub_code")[0], 0x00527000, A("t1")[1], A("t1")[0], 0x3ED, 0, 0]
else:
    pool = [0x1, 0x2, 0x3, 0x4, 0x5, 0x6, 0x00524C00, A("t5")[1], A("t5")[0], 0x0053FE18,
            A("database")[1], A("database")[0], 0x00527000, A("stub_code")[1], A("stub_code")[0],
            A("stub_data")[1], A("stub_data")[0], 0, 0, 0, A("t1")[1], A("t1")[0], A("t4")[1], A("t4")[0], 0x3ED]
code += struct.pack("<%dI" % len(pool), *pool) + rnd(0x800)
comp = blz_encode(bytes(code))

# NCCH: header 0x200, exheader 0x400, ExeFS at 0x600 (media units of 0x200)
exefs = bytearray(0x200); exefs[0:8] = b".code\0\0\0"; struct.pack_into("<II", exefs, 8, 0, len(comp))
exefs += comp; exefs += b"\0" * ((-len(exefs)) % 0x200)
h = bytearray(0x200); h[0x100:0x104] = b"NCCH"
struct.pack_into("<II", h, 0x118, 0x00002D02, 0x00040130)
struct.pack_into("<I", h, 0x180, 0x400); h[0x18F] = 0x04
struct.pack_into("<II", h, 0x1A0, 0x600 // 0x200, len(exefs) // 0x200)
exh = bytearray(0x400); exh[0x0D] = 1
open(sys.argv[1], "wb").write(bytes(h) + bytes(exh) + bytes(exefs))

def s(b):
    v = 0
    for x in b: v = (v * 31 + x) & 0xFFFFFFFF
    return v
for k, name in [("stub_data", "stub_data"), ("stub_code", "stub_code"), ("database", "database "), ("t4", "main     ")]:
    print("[fw %s n=%x sum=%08x]" % (name, len(blocks[k]), s(blocks[k])))
print("code %x bytes, compressed %x" % (len(code), len(comp)), file=sys.stderr)
