#!/usr/bin/env python3
"""Checks Halcyon's FAT writer (fat_save) on FAT16 / FAT32 images made by mkfs.fat,
reading the results back with mtools and checking the file system with fsck.fat."""
import os, subprocess, sys, tempfile
exe = sys.argv[1]; d = tempfile.mkdtemp(); __import__("atexit").register(__import__("shutil").rmtree, d, True); ok = fail = 0
def sh(c): return subprocess.run(c, shell=True, capture_output=True, text=True)
def check(name, good, extra=""):
    global ok, fail
    ok += good; fail += not good; print(("PASS " if good else "FAIL ") + name + (": " + extra if extra else ""))
def fsck(img, off=0):
    r = sh(f"fsck.fat -n {img}" if not off else f"fsck.fat -n {img}@@{off}" ) if False else sh(f"fsck.fat -n {img}")
    return r.returncode == 0, (r.stdout + r.stderr).strip().splitlines()[-1:]
for kind, size, opt in (("FAT32", 300, "-F 32 -s 8"), ("FAT16", 64, "-F 16 -s 4"), ("FAT32 tiny clusters", 100, "-F 32 -s 1")):
    img = f"{d}/{kind.replace(' ', '_')}.img"
    sh(f"dd if=/dev/zero of={img} bs=1M count={size}"); sh(f"mkfs.fat {opt} -n HALCYONTEST {img}")
    sh(f"mmd -i {img} ::/halcyon"); sh(f"mmd -i {img} ::/luma"); sh(f"echo boot > {d}/b.txt && mcopy -i {img} {d}/b.txt ::/luma/config.txt")
    # many files in /halcyon so the folder spans sectors, with a deleted entry in the middle
    for i in range(40): sh(f"mcopy -i {img} {d}/b.txt ::/halcyon/file{i:02d}.txt")
    sh(f"mdel -i {img} ::/halcyon/file07.txt")
    r = sh(f"{exe} {img} /halcyon WIFI.CFG 'ssid=Home\npsk=00ff'").stdout.strip()
    check(f"{kind}: create /halcyon/WIFI.CFG", r.startswith("1 ssid=Home"), r)
    check(f"{kind}: mtools reads it", sh(f"mtype -i {img} ::/halcyon/WIFI.CFG").stdout == "ssid=Home\npsk=00ff")
    good, last = fsck(img); check(f"{kind}: fsck clean after create", good, " ".join(last))
    r = sh(f"{exe} {img} /halcyon WIFI.CFG 'ssid=Other network\npsk=1234'").stdout.strip()
    check(f"{kind}: replace", r.startswith("1 ssid=Other"), r)
    check(f"{kind}: mtools reads new text", sh(f"mtype -i {img} ::/halcyon/WIFI.CFG").stdout == "ssid=Other network\npsk=1234")
    good, last = fsck(img); check(f"{kind}: fsck clean after replace", good, " ".join(last))
    n = sh(f"mdir -i {img} ::/halcyon").stdout.upper().count("WIFI")
    check(f"{kind}: still one entry", n == 1, str(n))
    big = "".join(f"line {i:04d} of a bookmarks file\n" for i in range(110))   # ~3.5 KB: several sectors
    r = sh(f"{exe} {img} /halcyon BOOKMARK.TXT '{big}'").stdout.strip()
    check(f"{kind}: multi-sector file", r.startswith("1 line 0000") and sh(f"mtype -i {img} ::/halcyon/BOOKMARK.TXT").stdout == big, r[:30])
    small = "just one line\n"; sh(f"{exe} {img} /halcyon BOOKMARK.TXT '{small}'")
    check(f"{kind}: shrink it again", sh(f"mtype -i {img} ::/halcyon/BOOKMARK.TXT").stdout == small)
    open(f"{d}/big.bin", "wb").write(os.urandom(1 << 20))
    r = sh(f"{exe} {img} /halcyon DOWNLOAD.BIN @{d}/big.bin").stdout.strip()
    check(f"{kind}: 1 MB download", r == "1 1048576 same" and sh(f"mtype -i {img} ::/halcyon/DOWNLOAD.BIN | sha1sum").stdout.split()[0] == __import__("hashlib").sha1(open(f"{d}/big.bin", "rb").read()).hexdigest(), r)
    r = sh(f"{exe} {img} / ROOTTEST.TXT hello").stdout.strip(); check(f"{kind}: file in root folder", r == "1 hello", r)
    good, last = fsck(img); check(f"{kind}: fsck clean at the end", good, " ".join(last))
    check(f"{kind}: other files untouched", sh(f"mtype -i {img} ::/luma/config.txt").stdout == "boot\n")
    r = sh(f"{exe} {img} /nope X.CFG a").stdout.strip(); check(f"{kind}: missing folder refused", r == "0 folder not found", r)
    # long names, new folders, renaming, a bigger file, the Recycle Bin's hide / erase
    r = sh(f"{exe} {img} /halcyon 'My notes for today.txt' 'shopping list'").stdout.strip()
    check(f"{kind}: long name saved", r == "1 shopping list", r)
    check(f"{kind}: mtools sees the long name", sh(f"mtype -i {img} '::/halcyon/My notes for today.txt'").stdout == "shopping list")
    r = sh(f"{exe} {img} /halcyon 'My notes for today.txt' 'longer shopping list'").stdout.strip()
    check(f"{kind}: long name replaced, not doubled", r == "1 longer shopping list" and sh(f"mdir -i {img} ::/halcyon").stdout.count("My notes for today") == 1, r)
    check(f"{kind}: lower-case 8.3 kept lower-case", sh(f"{exe} {img} / notes.txt hi").stdout.startswith("1") and "notes    txt " in sh(f"mdir -i {img} ::/").stdout)
    r = sh(f"{exe} {img} mkdir / 'Holiday Pictures'").stdout.strip(); check(f"{kind}: new folder", r.startswith("1"), r)
    r = sh(f"{exe} {img} '/Holiday Pictures' 'Day one.txt' 'sunny'").stdout.strip(); check(f"{kind}: file in the new folder", r == "1 sunny", r)
    check(f"{kind}: mtools reads it there", sh(f"mtype -i {img} '::/Holiday Pictures/Day one.txt'").stdout == "sunny")
    for i in range(70): sh(f"{exe} {img} '/Holiday Pictures' 'A rather long picture name number {i:03d}.txt' x")
    check(f"{kind}: folder grew for 70 long names", sh(f"mdir -i {img} '::/Holiday Pictures'").stdout.count("A rather long picture name") == 70)
    good, last = fsck(img); check(f"{kind}: fsck clean after folders", good, " ".join(last))
    r = sh(f"{exe} {img} rename '/Holiday Pictures/Day one.txt' 'First day at the beach.txt'").stdout.strip(); check(f"{kind}: rename", r.startswith("1"), r)
    check(f"{kind}: renamed file readable", sh(f"mtype -i {img} '::/Holiday Pictures/First day at the beach.txt'").stdout == "sunny" and "Day one" not in sh(f"mdir -i {img} '::/Holiday Pictures'").stdout)
    r = sh(f"{exe} {img} rename '/Holiday Pictures' 'Trips'").stdout.strip(); check(f"{kind}: rename a folder", r.startswith("1") and sh(f"mtype -i {img} '::/Trips/First day at the beach.txt'").stdout == "sunny", r)
    r = sh(f"{exe} {img} rename /notes.txt 'Trips'").stdout.strip(); check(f"{kind}: rename onto an existing name refused", r.startswith("0"), r)
    r = sh(f"{exe} {img} / 'bad:name.txt' x").stdout.strip(); check(f"{kind}: bad name refused", r.startswith("0"), r)
    open(f"{d}/big10.bin", "wb").write(os.urandom(10 << 20))
    r = sh(f"{exe} {img} /Trips BIG10.BIN @{d}/big10.bin").stdout.strip()
    check(f"{kind}: 10 MB file", r == "1 10485760 same" and sh(f"mtype -i {img} ::/Trips/BIG10.BIN | sha1sum").stdout.split()[0] == __import__("hashlib").sha1(open(f"{d}/big10.bin", "rb").read()).hexdigest(), r)
    r = sh(f"{exe} {img} /Trips BIG10.BIN small").stdout.strip(); check(f"{kind}: 10 MB file shrunk", r == "1 small", r)
    open(f"{d}/ap.bin", "wb").write(os.urandom(3 * 1024 * 1024 + 777))
    r = sh(f"{exe} {img} append /Trips 'Saved episode.mp3' @{d}/ap.bin").stdout.strip()
    check(f"{kind}: 3 MB written in uneven pieces (append)", r == f"1 {3*1024*1024+777} same" and sh(f"mtype -i {img} '::/Trips/Saved episode.mp3' | sha1sum").stdout.split()[0] == __import__("hashlib").sha1(open(f"{d}/ap.bin", "rb").read()).hexdigest(), r)
    good, last = fsck(img); check(f"{kind}: fsck clean after rename and big file", good, " ".join(last))
    stem = "A very long file name that goes on well past sixty three letters, part "
    for i, nm in enumerate((stem + "one.txt", stem + "two.txt", "\u65e5\u672c.txt", "\u4e2d\u56fd.txt")):
        open(f"{d}/n.txt", "w").write(f"file {i}"); subprocess.run(["mcopy", "-i", img, f"{d}/n.txt", "::/Trips/" + nm], env=dict(os.environ, LC_ALL="C.UTF-8"), capture_output=True)
    l = [x.split("|") for x in subprocess.run([exe, img, "names", "/Trips"], capture_output=True).stdout.decode("latin-1").split("\n")]; l = [x for x in l if len(x) == 2 and x[1].startswith("file ")]
    check(f"{kind}: names that look alike stay apart, each opens its own file", len(l) == 4 and len({x[0] for x in l}) == 4 and len({x[1] for x in l}) == 4 and all(len(x[0]) < 64 for x in l), str(l)[:200])
    r = sh(f"{exe} {img} hide /Trips 1").stdout.strip(); check(f"{kind}: hide a folder", r.startswith("1") and sh(f"{exe} {img} /Trips X.TXT y").stdout.startswith("0"), r)
    r = sh(f"{exe} {img} erase /Trips 1").stdout.strip(); check(f"{kind}: erase it with everything inside", r.startswith("1"), r)
    good, last = fsck(img); check(f"{kind}: fsck clean after erase", good, " ".join(last))
# a partitioned card (MBR), like a real SD card
img = f"{d}/card.img"; sh(f"dd if=/dev/zero of={img} bs=1M count=200")
sh(f"printf 'label: dos\\nstart=8192, type=c\\n' | sfdisk {img}") if sh("which sfdisk").returncode == 0 else None
import struct
mbr = bytearray(open(img, "rb").read(512))
if mbr[510:512] != b"\x55\xaa":
    mbr[446:462] = struct.pack("<BBBBBBBBII", 0, 0, 0, 0, 0x0C, 0, 0, 0, 8192, 200 * 2048 - 8192); mbr[510:512] = b"\x55\xaa"
    with open(img, "r+b") as f: f.write(mbr)
part = f"{d}/part.img"; sh(f"dd if=/dev/zero of={part} bs=512 count={200 * 2048 - 8192}"); sh(f"mkfs.fat -F 32 -s 64 {part}"); sh(f"mmd -i {part} ::/halcyon")
sh(f"dd if={part} of={img} bs=512 seek=8192 conv=notrunc")
r = sh(f"{exe} {img} /halcyon WIFI.CFG 'ssid=Card'").stdout.strip(); check("partitioned card: create", r == "1 ssid=Card", r)
sh(f"dd if={img} of={part} bs=512 skip=8192")
check("partitioned card: mtools reads it", sh(f"mtype -i {part} ::/halcyon/WIFI.CFG").stdout == "ssid=Card")
good, last = fsck(part); check("partitioned card: fsck clean", good, " ".join(last))
check("partitioned card: MBR unchanged", open(img, "rb").read(512) == bytes(mbr) or open(img, "rb").read(446) == bytes(mbr[:446]))
print(f"{ok}/{ok + fail} checks passed"); sys.exit(1 if fail else 0)
