#!/usr/bin/env python3
"""Video: Halcyon's Sorenson Spark and MP3 decoding against ffmpeg's, on clips ffmpeg makes
(I/P pictures, 4-vector blocks, odd and large sizes, 11-bit escapes; MP3 mono and stereo).
usage: test_video.py build/sim/sparktest   (skipped when ffmpeg isn't installed)"""
import subprocess, sys, os, tempfile, shutil, math
import numpy as np
tool = sys.argv[1]
if not shutil.which("ffmpeg"): print("SKIP (no ffmpeg)"); sys.exit(0)
tmp = tempfile.mkdtemp()
def ff(*a): subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", *a], check=True)
clips = [
    ("plain", "testsrc2=size=320x240:rate=25", 4, ["-b:v", "300k", "-g", "50"], "sine=frequency=440:sample_rate=22050", ["-ac", "1", "-ar", "22050"]),
    ("mv4", "mandelbrot=size=320x240:rate=25", 3, ["-flags", "+mv4", "-q:v", "4", "-g", "30"], "sine=frequency=330:sample_rate=44100", ["-ac", "2", "-ar", "44100"]),
    ("qcif", "testsrc=size=176x144:rate=15", 3, ["-q:v", "20"], None, None),
    ("odd", "testsrc2=size=300x200:rate=25", 2, ["-q:v", "2", "-g", "20"], None, None),
    ("big", "mandelbrot=size=480x360:rate=25", 2, ["-q:v", "3", "-flags", "+mv4"], None, None),
]
fails = 0
for name, vsrc, dur, vopt, asrc, aopt in clips:
    f = os.path.join(tmp, name + ".flv")
    args = ["-f", "lavfi", "-t", str(dur), "-i", vsrc]
    if asrc: args += ["-f", "lavfi", "-t", str(dur), "-i", asrc]
    args += ["-c:v", "flv1", *vopt]
    args += (["-c:a", "libmp3lame", "-b:a", "64k", *aopt] if asrc else ["-an"])
    ff(*args, f)
    ff("-i", f, "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "yuv420p", f + ".ref.yuv")
    r = subprocess.run([tool, f, f + ".yuv", f + ".pcm"], capture_output=True, text=True)
    w, h = [int(x) for x in vsrc.split("size=")[1].split(":")[0].split("x")]
    a = np.fromfile(f + ".yuv", np.uint8).astype(float); b = np.fromfile(f + ".ref.yuv", np.uint8).astype(float)
    fs = w * h * 3 // 2; n = min(len(a), len(b)) // fs; worst = 99.0
    for i in range(n):
        d = a[i*fs:(i+1)*fs] - b[i*fs:(i+1)*fs]; m = (d * d).mean()
        worst = min(worst, 99.0 if m == 0 else 10 * math.log10(255 * 255 / m))
    ok = r.returncode == 0 and n == len(b) // fs and n > 0 and worst > 45
    print("%s video %-6s %3d pictures, worst PSNR %.1f dB" % ("PASS" if ok else "FAIL", name, n, worst)); fails += not ok
    if asrc:
        ff("-i", f, "-f", "s16le", "-acodec", "pcm_s16le", f + ".ref.pcm")
        x = np.fromfile(f + ".pcm", np.int16).astype(float); y = np.fromfile(f + ".ref.pcm", np.int16).astype(float)
        k = min(len(x), len(y)); err = ((x[:k] - y[:k]) ** 2).mean() if k else 1e9
        ok = k > 0 and abs(len(x) - len(y)) < 2400 and err < 4
        print("%s sound %-6s %d samples, mean square difference %.3f" % ("PASS" if ok else "FAIL", name, k, err)); fails += not ok
shutil.rmtree(tmp)
print("%d failure(s)" % fails); sys.exit(1 if fails else 0)
