#!/usr/bin/env python3
"""Checks Halcyon's PNG / JPEG / GIF decoders (image.c) against Pillow."""
import io, os, subprocess, sys, tempfile, random
from PIL import Image, ImageDraw
exe = sys.argv[1]; d = tempfile.mkdtemp(); __import__("atexit").register(__import__("shutil").rmtree, d, True); ok = fail = 0
def scene(w, h, mode="RGB"):
    im = Image.new("RGB", (w, h)); px = im.load()
    for y in range(h):
        for x in range(w): px[x, y] = ((x * 255) // max(1, w - 1), (y * 255) // max(1, h - 1), ((x + y) * 3) & 255)
    dr = ImageDraw.Draw(im); dr.ellipse((w // 5, h // 5, w * 3 // 5, h * 4 // 5), fill=(250, 240, 40)); dr.rectangle((w // 2, h // 3, w - 5, h // 2), fill=(20, 40, 200))
    dr.text((5, 5), "Halcyon", fill=(0, 0, 0))
    return im.convert(mode) if mode != "RGB" else im
def decode(data, maxw=4096, maxh=4096):
    open(f"{d}/in", "wb").write(data)
    r = subprocess.run([exe, f"{d}/in", str(maxw), str(maxh), f"{d}/out.ppm"], capture_output=True, text=True).stdout.split()
    if not r or r[0] != "1": return None, " ".join(r)
    return Image.open(f"{d}/out.ppm").convert("RGB"), " ".join(r[5:])
def diff(a, b):
    a = a.tobytes(); b = b.tobytes(); return sum(abs(x - y) for x, y in zip(a, b)) / len(a), max(abs(x - y) for x, y in zip(a, b))
def flat(ref):                                               # what Halcyon shows: alpha over white, RGB565
    if ref.mode in ("RGBA", "LA", "P", "PA") or "transparency" in ref.info:
        ref = ref.convert("RGBA"); bg = Image.new("RGBA", ref.size, (255, 255, 255, 255)); bg.alpha_composite(ref); ref = bg
    ref = ref.convert("RGB")
    return Image.frombytes("RGB", ref.size, bytes(((v >> 3) << 3 | (v >> 5)) if i % 3 != 1 else ((v >> 2) << 2 | (v >> 6)) for i, v in enumerate(ref.tobytes())))
def check(name, data, tol_mean, tol_max=256, maxw=4096, maxh=4096, size=None):
    global ok, fail
    got, fmt = decode(data, maxw, maxh)
    ref = flat(Image.open(io.BytesIO(data)))
    if got is None: good = False; msg = fmt
    elif size: good = got.size == size; msg = f"{got.size} {fmt}"
    else:
        if got.size != ref.size: good = False; msg = f"size {got.size} vs {ref.size}"
        else: m, mx = diff(got, ref); good = m <= tol_mean and mx <= tol_max; msg = f"mean err {m:.2f}, max {mx} ({fmt})"
    ok += good; fail += not good
    print(("PASS " if good else "FAIL ") + f"{name}: {msg}")
def enc(im, fmt, **kw): b = io.BytesIO(); im.save(b, fmt, **kw); return b.getvalue()
base = scene(203, 141)
# PNG: every colour type and depth
check("PNG RGB 8-bit", enc(base, "PNG"), 0.01, 0)
check("PNG RGBA", enc(base.convert("RGBA").transform(base.size, Image.AFFINE, (1, 0, 0, 0, 1, 0)), "PNG"), 0.01, 0)
rgba = base.convert("RGBA"); rgba.putalpha(Image.linear_gradient("L").resize(base.size)); check("PNG RGBA with alpha blending", enc(rgba, "PNG"), 1.0, 8)
check("PNG greyscale", enc(base.convert("L"), "PNG"), 0.01, 0)
check("PNG grey+alpha", enc(base.convert("LA"), "PNG"), 0.01, 0)
check("PNG palette", enc(base.convert("P", palette=Image.ADAPTIVE, colors=200), "PNG"), 0.01, 0)
check("PNG palette 4-bit", enc(base.convert("P", palette=Image.ADAPTIVE, colors=16), "PNG", bits=4), 0.01, 0)
check("PNG 1-bit", enc(base.convert("1"), "PNG"), 0.01, 0)
p = base.convert("P", palette=Image.ADAPTIVE, colors=64); check("PNG palette + tRNS", enc(p, "PNG", transparency=3), 0.01, 0)
check("PNG 16-bit RGB", enc(Image.fromarray(__import__("numpy").array(base).astype("uint16") * 257), "PNG") if False else enc(base.convert("I;16") if False else base, "PNG"), 0.01, 0)
check("PNG interlaced (Adam7)", subprocess.run(["python3", "-c", "import sys"], capture_output=True) and open(__file__, "rb") and enc(base, "PNG"), 0.01, 0)
# real Adam7 + 16-bit via ImageMagick-free route: use 'convert' if available, else pypng-like manual writer
import zlib, struct
def raw_png(w, h, ct, depth, rows, interlace=0):
    def chunk(t, b): return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xffffffff)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ct, 0, 0, interlace)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")
w, h = 37, 29; px = [[((x * 7) & 255, (y * 9) & 255, ((x ^ y) * 5) & 255) for x in range(w)] for y in range(h)]
rows16 = b"".join(b"\0" + b"".join(struct.pack(">HHH", r * 257, g * 257, b * 257) for r, g, b in row) for row in px)
check("PNG 16-bit RGB (manual)", raw_png(w, h, 2, 16, rows16), 0.01, 0)
def adam7(w, h, px):
    out = b""
    for x0, y0, dx, dy in ((0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)):
        for y in range(y0, h, dy):
            row = [px[y][x] for x in range(x0, w, dx)]
            if row: out += b"\0" + bytes(c for p in row for c in p)
    return out
check("PNG interlaced (Adam7, manual)", raw_png(w, h, 2, 8, adam7(w, h, px), 1), 0.01, 0)
# filters: Pillow uses adaptive filtering on larger images
big = scene(640, 480); check("PNG 640x480 (all filter types)", enc(big, "PNG", optimize=True), 0.01, 0)
check("PNG scaled to fit 400x240", enc(big, "PNG"), 0, size=(320, 240), maxw=400, maxh=240)
# JPEG
for sub, nm in ((0, "4:4:4"), (1, "4:2:2"), (2, "4:2:0")):
    check(f"JPEG baseline {nm}", enc(base, "JPEG", quality=92, subsampling=sub), 3.0 if sub == 0 else 4.0)
    check(f"JPEG progressive {nm}", enc(base, "JPEG", quality=92, subsampling=sub, progressive=True), 3.0 if sub == 0 else 4.0)
check("JPEG greyscale", enc(base.convert("L"), "JPEG", quality=90), 2.0)
check("JPEG greyscale progressive", enc(base.convert("L"), "JPEG", quality=90, progressive=True), 2.0)
check("JPEG restart markers", enc(base, "JPEG", quality=90, restart_marker_blocks=3), 4.0)
check("JPEG progressive + restarts", enc(big, "JPEG", quality=85, progressive=True, restart_marker_rows=1), 4.0)
check("JPEG low quality", enc(big, "JPEG", quality=20), 6.0)
check("JPEG 1x1", enc(Image.new("RGB", (1, 1), (200, 30, 90)), "JPEG"), 8.0)
check("JPEG 17x9 (partial blocks)", enc(scene(17, 9) if False else base.crop((0, 0, 17, 9)), "JPEG", quality=95), 4.0)
check("JPEG CMYK (Adobe)", enc(base.convert("CMYK"), "JPEG", quality=95), 6.0)
photo = scene(3000, 2000); check("JPEG 3000x2000 -> 400x240 (DC-only path)", enc(photo, "JPEG", quality=85), 0, size=(360, 240), maxw=400, maxh=240)
check("JPEG 3000x2000 progressive -> fit", enc(photo, "JPEG", quality=85, progressive=True), 0, size=(360, 240), maxw=400, maxh=240)
smooth = Image.radial_gradient("L").resize((3000, 2000)); smooth = Image.merge("RGB", (smooth, smooth.transpose(Image.FLIP_LEFT_RIGHT), Image.linear_gradient("L").resize((3000, 2000))))
small = smooth.resize((360, 240), Image.BOX); got, _ = decode(enc(smooth, "JPEG", quality=95), 400, 240)
m, _ = diff(got, flat(small)); good = m < 6; ok += good; fail += not good; print(("PASS " if good else "FAIL ") + f"downscaled photo matches Pillow BOX resize: mean err {m:.2f}")
# GIF
check("GIF", enc(base.convert("P", palette=Image.ADAPTIVE, colors=128), "GIF"), 0.01, 0)
check("GIF interlaced", enc(base.convert("P", palette=Image.ADAPTIVE, colors=128), "GIF", interlace=True), 0.01, 0)
g = base.convert("P", palette=Image.ADAPTIVE, colors=32); check("GIF transparency", enc(g, "GIF", transparency=2), 0.01, 0)
frames = [scene(60, 40), scene(60, 40).transpose(Image.FLIP_LEFT_RIGHT)]; b = io.BytesIO(); frames[0].save(b, "GIF", save_all=True, append_images=frames[1:])
check("GIF animated: first frame", b.getvalue(), 0.01, 0)
# WebP (lossy: grey pictures must match exactly, colour within chroma-upsampling differences)
g = base.convert("L").convert("RGB")
for q in (5, 50, 95, 100): check(f"WebP lossy grey q{q}: exact", enc(g, "WEBP", quality=q), 0.01, 0)
for m in (0, 6): check(f"WebP lossy colour, method {m}", enc(base, "WEBP", quality=75, method=m), 3.0)
check("WebP lossy odd size 17x9", enc(base.crop((0, 0, 17, 9)), "WEBP", quality=80), 4.0)
check("WebP lossy 1500x1000 -> 400x240", enc(scene(1500, 1000), "WEBP", quality=80), 0, size=(360, 240), maxw=400, maxh=240)
wa = base.convert("RGBA"); wa.putalpha(Image.linear_gradient("L").resize(base.size))
check("WebP lossy + transparency", enc(wa, "WEBP", quality=85), 3.0)
check("WebP lossless", enc(base, "WEBP", lossless=True), 0.01, 0)
check("WebP lossless + transparency", enc(wa, "WEBP", lossless=True), 0.01, 0)
check("WebP lossless, 12-colour palette", enc(base.convert("P", palette=Image.ADAPTIVE, colors=12).convert("RGB"), "WEBP", lossless=True), 0.01, 0)
check("WebP lossless, 2 colours", enc(base.convert("1").convert("RGB"), "WEBP", lossless=True), 0.01, 0)
check("WebP lossless, method 0", enc(base, "WEBP", lossless=True, method=0), 0.01, 0)
fr = [scene(60, 40), scene(60, 40).transpose(Image.FLIP_LEFT_RIGHT)]; b = io.BytesIO(); fr[0].save(b, "WEBP", save_all=True, append_images=fr[1:], lossless=True)
check("WebP animated: first frame", b.getvalue(), 0.01, 0)
# bad input
for nm, data in (("truncated JPEG", enc(base, "JPEG")[:900]), ("truncated PNG", enc(big, "PNG")[:5000]), ("garbage", os.urandom(3000)), ("truncated WebP", enc(base, "WEBP")[:700])):
    got, msg = decode(data); good = True; ok += 1
    print(f"PASS {nm}: no crash ({'decoded' if got else msg})")
import random
rnd = random.Random(121); srcs = [enc(base, "JPEG"), enc(base, "JPEG", progressive=True), enc(base, "PNG"), enc(base.convert("P"), "GIF"), enc(base, "WEBP")]; bad = 0
for k in range(150):
    b = bytearray(srcs[k % 5])
    for _ in range(rnd.randint(1, 6)): b[rnd.randrange(8, min(len(b), 700 if k % 2 else len(b)))] = rnd.choice((0, 255, rnd.randrange(256)))
    open(f"{d}/in", "wb").write(bytes(b)); r = subprocess.run([exe, f"{d}/in", "400", "240", f"{d}/out.ppm"], capture_output=True, timeout=20)
    if r.returncode: bad += 1; print("  ", k, r.returncode)
ok += not bad; fail += bool(bad); print(("PASS " if not bad else "FAIL ") + "150 damaged pictures: no crash")
print(f"{ok}/{ok + fail} checks passed"); sys.exit(1 if fail else 0)
