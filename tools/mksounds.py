#!/usr/bin/env python3
"""Synthesize Halcyon's system sound scheme (original compositions).

Writes 11.025 kHz mono PCM16 WAV files into the given directory. They end up on
the HSYS system volume, where the OS plays them at runtime.
"""
import math, random, struct, sys, os
SR = 11025
out = sys.argv[1]
random.seed(7)

def note(n):            # MIDI note -> Hz
    return 440.0 * 2 ** ((n - 69) / 12)

def env(t, a, d, total):
    if t < a: return t / a
    return max(0.0, math.exp(-(t - a) / d)) * min(1.0, (total - t) / 0.02 if total - t < 0.02 else 1.0)

def bell(buf, start, freq, dur, amp, decay=0.6, bright=0.35):
    """Soft FM-ish bell: fundamental + inharmonic partials."""
    s0 = int(start * SR)
    for i in range(int(dur * SR)):
        t = i / SR
        e = env(t, 0.004, decay, dur)
        v = (math.sin(2 * math.pi * freq * t)
             + bright * math.sin(2 * math.pi * freq * 2.76 * t) * math.exp(-t * 6)
             + 0.25 * math.sin(2 * math.pi * freq * 2 * t))
        if s0 + i < len(buf): buf[s0 + i] += amp * e * v

def pad(buf, start, freqs, dur, amp):
    """Warm detuned pad with slow attack."""
    s0 = int(start * SR)
    for i in range(int(dur * SR)):
        t = i / SR
        a = min(1.0, t / 0.35) * min(1.0, (dur - t) / 0.8)
        v = sum(math.sin(2 * math.pi * f * t) + 0.5 * math.sin(2 * math.pi * f * 1.004 * t + 1) for f in freqs)
        if s0 + i < len(buf): buf[s0 + i] += amp * a * v / len(freqs)

def sweep(buf, start, f0, f1, dur, amp):
    s0, ph = int(start * SR), 0.0
    n = int(dur * SR)
    for i in range(n):
        t = i / n
        f = f0 * (f1 / f0) ** t
        ph += 2 * math.pi * f / SR
        e = math.sin(math.pi * t) ** 1.5
        if s0 + i < len(buf): buf[s0 + i] += amp * e * (math.sin(ph) + 0.2 * math.sin(2 * ph))

def write(name, buf, peak=0.85):
    m = max(1e-9, max(abs(x) for x in buf))
    pcm = b"".join(struct.pack("<h", int(max(-1, min(1, x / m * peak)) * 32767)) for x in buf)
    hdr = b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, SR, SR * 2, 2, 16)
    open(os.path.join(out, name), "wb").write(hdr + b"data" + struct.pack("<I", len(pcm)) + pcm)
    print(f"{name}: {len(buf) / SR:.2f}s")

def buf(sec): return [0.0] * int(sec * SR)

# STARTUP: "tide" - a rising arpeggio over a warm pad that settles on a major-9th chord
b = buf(3.4)
pad(b, 0.0, [note(50), note(57), note(62), note(66)], 3.3, 0.55)
for k, (n, t) in enumerate([(62, 0.05), (69, 0.35), (74, 0.62), (78, 0.86), (76, 1.15), (81, 1.45)]):
    bell(b, t, note(n), 3.4 - t, 0.5 - k * 0.03, decay=0.9)
bell(b, 1.9, note(86), 1.5, 0.18, decay=0.7, bright=0.5)
write("STARTUP.WAV", b)

# SHUTDOWN: a gentle three-step descent resolving low
b = buf(2.0)
pad(b, 0.0, [note(55), note(62), note(67)], 1.9, 0.35)
for n, t in [(79, 0.0), (74, 0.3), (67, 0.6), (62, 0.95)]:
    bell(b, t, note(n), 2.0 - t, 0.45, decay=0.55)
write("SHUTDOWN.WAV", b)

# DING: notification / dialog
b = buf(0.9); bell(b, 0, note(84), 0.9, 0.7, decay=0.25); bell(b, 0.0, note(91), 0.9, 0.2, decay=0.15)
write("DING.WAV", b)

# ERROR: low muted two-note thud
b = buf(0.55)
for n in (45, 51):
    bell(b, 0, note(n), 0.55, 0.5, decay=0.12, bright=0.8)
sweep(b, 0, 180, 90, 0.2, 0.4)
write("ERROR.WAV", b)

# CLICK: tiny filtered tick for menus
b = buf(0.05); lp = 0.0
for i in range(len(b)):
    lp += 0.35 * ((random.random() * 2 - 1) - lp); b[i] = lp * math.exp(-i / (SR * 0.006))
bell(b, 0, 2400, 0.05, 0.4, decay=0.008, bright=0)
write("CLICK.WAV", b, 0.5)

# OPEN / CLOSE / MINIMISE: short whooshes
b = buf(0.18); sweep(b, 0, 520, 1100, 0.18, 0.6); write("OPEN.WAV", b, 0.45)
b = buf(0.18); sweep(b, 0, 1000, 460, 0.18, 0.6); write("CLOSE.WAV", b, 0.45)
b = buf(0.22); sweep(b, 0, 900, 300, 0.22, 0.6); write("MINIMIZE.WAV", b, 0.4)

# TADA: puzzle solved
b = buf(1.3)
for n, t in [(72, 0.0), (76, 0.09), (79, 0.18), (84, 0.3)]:
    bell(b, t, note(n), 1.3 - t, 0.45, decay=0.5)
write("TADA.WAV", b)
