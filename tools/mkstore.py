#!/usr/bin/env python3
"""The Store's list: checks every program in store/apps and writes store/index.txt.   tools/mkstore.py [--check]
Run it after a program is added or changed (GitHub does it by itself: .github/workflows/store.yml). Reads the programs as text only."""
import hashlib, os, re, sys
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "store"); KEYS = ("name", "by", "version", "kind", "about", "needs"); MAY = ("uses",)
MAX = dict(name=22, by=26, version=10, kind=10, about=250); LETTERS = set(".kwfsdlroygbcpnethuv"); bad = []; out = []
for f in sorted(os.listdir(os.path.join(D, "apps"))):
    def no(m): bad.append(f"{f}: {m}")
    if not re.fullmatch(r"[a-z0-9-]{1,20}\.js", f): no("the file's name may have a-z, 0-9 and - (up to 20), then .js"); continue
    data = open(os.path.join(D, "apps", f), "rb").read()
    if len(data) > 256 * 1024: no("larger than 256 KB"); continue
    try: text = data.decode("utf-8")
    except UnicodeDecodeError: no("not UTF-8 text"); continue
    m = re.match(r"/\* halcyon-app\r?\n(.*?)\*/", text, re.S)
    if not m: no("must begin with /* halcyon-app"); continue
    got, icon, rows = {}, [], False
    for l in m.group(1).splitlines():
        l = l.rstrip()
        if rows: icon.append(l); continue
        if l == "icon:": rows = True; continue
        k, c, v = l.partition(":"); k = k.strip()
        if not c or k not in KEYS + MAY or k in got: no(f"don't know what to do with the line: {l[:40]}"); continue
        got[k] = v.strip()
    for k in KEYS:
        if not got.get(k): no(f"'{k}:' is missing")
        elif k in MAX and len(got[k]) > MAX[k]: no(f"'{k}:' is longer than {MAX[k]} letters")
    if got.get("uses", "claude") != "claude": no("'uses:' can only be claude")
    if got.get("needs") and not got["needs"].isdigit(): no("'needs:' is a number (1)")
    while icon and not icon[-1]: icon.pop()
    if len(icon) != 16 or any(len(r) != 16 or set(r) - LETTERS for r in icon): no("the icon must be 16 rows of 16, of the letters " + "".join(sorted(LETTERS)))
    out.append("\n".join([f"app: {f[:-3]}", f"size: {len(data)}", f"sha: {hashlib.sha256(data).hexdigest()}"] + [f"{k}: {got.get(k, '')}" for k in KEYS + MAY if k in got] + ["icon:"] + icon + ["end", ""]))
if len(out) > 300: bad.append("the Store has room for 300 programs")
for b in bad: print("WRONG", b)
if bad: sys.exit(1)
if "--check" not in sys.argv: open(os.path.join(D, "index.txt"), "w", newline="\n").write("halcyon-store 1\n" + "\n".join(out))
print(len(out), "programs, all fine")
