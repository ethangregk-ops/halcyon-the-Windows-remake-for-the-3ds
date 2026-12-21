#!/usr/bin/env python3
"""Checks Halcyon's AAC decoder (aac.c) against FFmpeg's: the same ADTS files decoded by both
must match (signal-to-noise above 90 dB), for stereo and mono, several sample rates, short
windows, TNS, M/S and intensity stereo. Noise-filled bands must carry the same energy."""
import numpy as np, os, subprocess, sys, tempfile, wave
exe = sys.argv[1]; d = tempfile.mkdtemp(); __import__("atexit").register(__import__("shutil").rmtree, d, True)
sh = lambda c: subprocess.run(c, shell=True, capture_output=True, text=True)
sr = 44100; t = np.arange(sr * 3) / sr; rng = np.random.default_rng(1)
L = 0.4 * np.sin(2 * np.pi * (200 + 300 * t) * t) * ((t % 0.5) < 0.25) + 0.2 * np.sin(2 * np.pi * 3000 * t) * ((t * 4) % 1)
clicks = np.zeros_like(t); clicks[::11025] = 0.9; L += np.convolve(clicks, np.exp(-np.arange(200) / 20) * rng.standard_normal(200), "same") * 0.5
R = 0.3 * np.sin(2 * np.pi * 440 * t) + 0.05 * rng.standard_normal(len(t)) + 0.3 * L
x = (np.clip(np.stack([L, R], 1), -1, 1) * 30000).astype(np.int16)
w = wave.open(f"{d}/src.wav", "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(sr); w.writeframes(x.tobytes()); w.close()
checks = []
def case(name, opts, min_snr=90, energy=False):
    a = f"{d}/case{len(checks)}.aac"
    if sh(f"ffmpeg -loglevel error -y -i {d}/src.wav {opts} {a}").returncode: checks.append((name, False, "ffmpeg failed")); return
    out = sh(f"{exe} {a} {d}/o.raw").stdout.strip(); sh(f"ffmpeg -loglevel error -y -i {a} -f s16le {d}/r.raw")
    o = np.fromfile(f"{d}/o.raw", dtype=np.int16).astype(float); r = np.fromfile(f"{d}/r.raw", dtype=np.int16).astype(float)
    n = min(len(o), len(r)); o, r = o[:n], r[:n]
    if energy: ok = abs(o.std() / r.std() - 1) < 0.05 and " 0 bad" in out; checks.append((name, ok, f"{out}; rms {o.std():.0f} vs {r.std():.0f}")); return
    snr = 10 * np.log10(np.dot(r, r) / max(np.dot(r - o, r - o), 1e-9))
    checks.append((name, snr >= min_snr and " 0 bad" in out, f"{out}; {snr:.1f} dB"))
case("stereo 128k 44.1 kHz", "-c:a aac -b:a 128k")
case("mono 32k with TNS", "-c:a aac -b:a 32k -ac 1 -aac_tns 1 -aac_pns 0")
case("intensity + M/S stereo 48k", "-c:a aac -b:a 48k -aac_pns 0 -aac_is 1 -aac_ms 1 -aac_tns 1")
case("22.05 kHz", "-c:a aac -b:a 64k -ar 22050 -aac_pns 0")
case("48 kHz", "-c:a aac -b:a 96k -ar 48000 -aac_pns 0")
case("32 kHz", "-c:a aac -b:a 64k -ar 32000 -aac_pns 0")
case("16 kHz mono", "-c:a aac -b:a 24k -ar 16000 -ac 1 -aac_pns 0")
case("noise substitution (energy)", "-c:a aac -b:a 24k -aac_pns 1", energy=True)
for n, ok, x in checks: print(f"AAC {n:32s} {'PASS' if ok else 'FAIL'}  {x}")
sys.exit(0 if all(ok for _, ok, _ in checks) else 1)
