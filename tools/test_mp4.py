#!/usr/bin/env python3
"""Checks Halcyon's MP4 reader and H.264 decoder against FFmpeg: every picture must match bit for bit, in every
layout web video comes in (index at the front, at the end, in parts), and the sound frames must all be found."""
import filecmp, os, re, subprocess, sys, tempfile
exe = sys.argv[1]; d = tempfile.mkdtemp(); __import__("atexit").register(__import__("shutil").rmtree, d, True)
sh = lambda c: subprocess.run(c, shell=True, capture_output=True, text=True)
SRC = '-f lavfi -i "testsrc2=s=%s:r=30:d=2,noise=alls=10:allf=t" -f lavfi -i "sine=440:r=44100:d=2" -pix_fmt yuv420p -c:a aac -ac 2'
FRAG = "-movflags +frag_keyframe+empty_moov+default_base_moof"
cases = [("Baseline, index at the end", "176x144", "-profile:v baseline"),
         ("Main, B pictures, index at the front", "256x144", '-profile:v main -x264-params "bframes=3:ref=4:partitions=all:direct=temporal:weightp=2" -movflags +faststart'),
         ("Main without CABAC", "256x144", '-profile:v main -x264-params "cabac=0:bframes=3:ref=4:direct=spatial:weightb=1"'),
         ("High, 8x8, slices, matrices, in parts", "426x240", '-profile:v high -x264-params "8x8dct=1:bframes=5:b-pyramid=normal:ref=6:partitions=all:direct=auto:slices=3:cqm=jvt" ' + FRAG),
         ("High, as YouTube cuts it", "426x240", "-profile:v high -g 30 -movflags +dash+global_sidx+frag_keyframe"),
         ("odd size, constrained intra", "182x98", '-profile:v high -x264-params "constrained-intra=1:bframes=2:deblock=2,-3:chroma-qp-offset=5"')]
def run(c):
    i, (name, size, opts) = c; f = f"{d}/{i}.mp4"
    if (r := sh(f"ffmpeg -loglevel error -y {SRC % size} -c:v libx264 -preset fast -threads 1 {opts} {f}")).returncode: return name, False, "ffmpeg: " + r.stderr[:200]
    p = sh(f"{exe} {f} {d}/{i}.a"); sh(f"ffmpeg -loglevel error -y -i {f} -map 0:v -fps_mode passthrough -f rawvideo -pix_fmt yuv420p {d}/{i}.b")
    out = p.stdout.strip(); q = sh(f"ffprobe -v error -select_streams a -count_packets -show_entries stream=nb_read_packets -of csv=p=0 {f}").stdout.strip().strip(",")
    snd = re.search(r"(\d+) sound", out); same = os.path.getsize(f"{d}/{i}.b") > 0 and filecmp.cmp(f"{d}/{i}.a", f"{d}/{i}.b", False)
    z = sh(f"{exe} fuzz {f} {i + 1} 300")
    return name, p.returncode == 0 and same and snd and abs(int(snd[1]) - int(q)) <= 1 and z.returncode == 0, f"{out}; pictures {'match' if same else 'DIFFER'}; ffprobe {q} sound; damaged: rc {z.returncode}"
from concurrent.futures import ThreadPoolExecutor
res = list(ThreadPoolExecutor(3).map(run, enumerate(cases)))
for n, ok, m in res: print("ok  " if ok else "FAIL", n, "-", m)
print(f"{sum(bool(r[1]) for r in res)}/{len(res)} MP4 files match FFmpeg"); sys.exit(not all(r[1] for r in res))
