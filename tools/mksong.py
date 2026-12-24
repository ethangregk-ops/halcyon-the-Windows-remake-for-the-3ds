#!/usr/bin/env python3
"""A piano MIDI file -> the text that piano.song() plays (src/common/hpiano.c, docs/APPS.md).   tools/mksong.py FILE.mid
Each note: the time since the one before (5 ms steps), the key (A0 = 0), how loud, how long, a letter each; a note held by the pedal is as long as the pedal."""
import sys, math
AB = "".join(chr(c) for c in range(35, 127) if c not in (39, 92)); LEN = [30 * math.exp(0.0677 * i) for i in range(90)]
def notes(path):
    b = open(path, "rb").read(); assert b[:4] == b"MThd"; div = int.from_bytes(b[12:14], "big"); at = 8 + int.from_bytes(b[4:8], "big"); ev = []
    while at < len(b):
        n = int.from_bytes(b[at + 4:at + 8], "big"); p, e = at + 8, at + 8 + n; ok = b[at:at + 4] == b"MTrk"; at = e; t = run = 0
        while ok and p < e:
            d = 0
            while True:
                d = d << 7 | b[p] & 127; p += 1
                if not b[p - 1] & 128: break
            t += d; c = b[p]
            if c & 128: p += 1
            else: c = run
            if c == 255 or c in (240, 247):
                k = b[p] if c == 255 else -1; p += c == 255; n = 0
                while True:
                    n = n << 7 | b[p] & 127; p += 1
                    if not b[p - 1] & 128: break
                if k == 81: ev.append((t, 0, "tempo", int.from_bytes(b[p:p + 3], "big"), 0))
                p += n; continue
            run = c; two = c >> 4 not in (12, 13); x, y = b[p], b[p + 1] if two else 0; p += 2 if two else 1
            if c >> 4 == 9 and y: ev.append((t, 3, "on", x, y))
            elif c >> 4 in (8, 9): ev.append((t, 1, "off", x, 0))
            elif c >> 4 == 11 and x == 64: ev.append((t, 2, "pedal", y >= 64, 0))
    ev.sort(key=lambda x: x[:2]); out = []; down = {}; held = {}; ped = False; ms = last = 0.0; tempo = 500000
    for t, _, kind, x, y in ev:
        ms += (t - last) * tempo / div / 1000; last = t
        if kind == "tempo": tempo = x
        elif kind == "on":
            for d in (down, held):
                if x in d: d.pop(x)[3] = ms
            n = [ms, x - 21, y, None]; out.append(n); down[x] = n
        elif kind == "off" and x in down:
            n = down.pop(x)
            if ped: held[x] = n
            else: n[3] = ms
        elif kind == "pedal":
            ped = x
            if not ped:
                for n in held.values(): n[3] = ms
                held = {}
    for n in out:
        if n[3] is None: n[3] = ms
    return [n for n in out if 0 <= n[1] <= 87]
def text(ns):
    ns.sort(key=lambda n: (n[0], n[1])); t = max(0, ns[0][0] - 300) if ns else 0; at = 0; o = []
    for ms, k, v, e in ns:
        g = max(0, round((ms - t) / 5) - at); at += g; o.append(AB[g] if g < 89 else AB[89] + AB[min(89, g // 90)] + AB[g % 90])
        o.append(AB[k] + AB[round(v * 89 / 127)] + AB[min(range(90), key=lambda i: abs(LEN[i] - (e - ms)))])
    return "".join(o)
if __name__ == "__main__": print(text(notes(sys.argv[1])))
