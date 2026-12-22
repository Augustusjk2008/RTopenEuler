#!/usr/bin/env python3
"""compare.py OLD_DIR NEW_DIR [NEW_DIR_2]: file by file comparison of the two zips of two deliverables; the files of NEW_DIR_2 (built again) must be identical."""
import hashlib, sys, zipfile
from pathlib import Path
old, new, *again = map(Path, sys.argv[1:])
def files(z):
    with zipfile.ZipFile(z) as f: return {i.filename: hashlib.sha256(f.read(i)).hexdigest() for i in f.infolist() if not i.is_dir()}
for name in ("rk1-sysroot-oe2203sp3-k5.10.zip", "rk1-app-template.zip"):
    a, b = files(old / name), files(new / name)
    print(f"## {name}: {len(a)} files before, {len(b)} now")
    for t, s in (("only before", a.keys() - b.keys()), ("only now", b.keys() - a.keys()), ("different", {k for k in a.keys() & b.keys() if a[k] != b[k]})):
        print(f"{t}: {len(s)}", *sorted(s), sep="\n    ")
    print("identical:", sum(a[k] == b[k] for k in a.keys() & b.keys())); print()
for d in (new, *again):
    print("## SHA-256" + ("" if d == new else ", built again from the same inputs"))
    for name in ("rk1-sysroot-oe2203sp3-k5.10.zip", "rk1-app-template.zip"): print(hashlib.sha256((d / name).read_bytes()).hexdigest(), "", name)
