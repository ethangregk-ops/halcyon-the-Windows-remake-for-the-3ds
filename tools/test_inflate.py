#!/usr/bin/env python3
"""Checks Halcyon's DEFLATE / zlib / gzip decoder against Python's zlib."""
import gzip, os, random, subprocess, sys, tempfile, zlib
exe = sys.argv[1]; d = tempfile.mkdtemp(); __import__("atexit").register(__import__("shutil").rmtree, d, True); ok = fail = 0
def run(mode, data, maxn=None):
    open(f"{d}/in", "wb").write(data)
    r = subprocess.run([exe, mode, f"{d}/in", f"{d}/out"] + ([str(maxn)] if maxn else []), capture_output=True, text=True).stdout.split()
    n = int(r[0]); return n, (open(f"{d}/out", "rb").read() if n > 0 else b"")
random.seed(5)
samples = {"empty-ish": b"a", "text": open(__file__, "rb").read() * 20, "random": os.urandom(70000),
           "runs": b"\0" * 100000 + b"xyz" * 5000, "mixed": bytes(random.choice(b"abcdefg \n") for _ in range(200000))}
for name, data in samples.items():
    for lvl in (0, 1, 6, 9):
        for mode, enc in (("z", lambda x: zlib.compress(x, lvl)), ("g", lambda x: gzip.compress(x, lvl)),
                          ("r", lambda x: (lambda c: c.compress(x) + c.flush())(zlib.compressobj(lvl, zlib.DEFLATED, -15)))):
            n, out = run(mode, enc(data)); good = out == data and n == len(data)
            ok += good; fail += not good
            if not good: print(f"FAIL {name} level {lvl} {mode}: {n} vs {len(data)}")
n, out = run("z", zlib.compress(samples["text"]), 1000); good = n == 1000 and out == samples["text"][:1000]; ok += good; fail += not good
print(("PASS" if good else "FAIL") + " output limit stops early")
c = zlib.compress(samples["mixed"]); n, _ = run("z", c[:len(c) // 2]); good = n == -1; ok += good; fail += not good
print(("PASS" if good else "FAIL") + " truncated input -> -1")
n, _ = run("z", os.urandom(5000)); good = n == -1; ok += good; fail += not good
print(("PASS" if good else "FAIL") + " garbage -> -1")
print(f"{ok}/{ok + fail} checks passed"); sys.exit(1 if fail else 0)
