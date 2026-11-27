#!/usr/bin/env python3
import csv
import sys
from pathlib import Path

inventory, requested = map(Path, sys.argv[1:])
with requested.open() as f:
    want = {r["NEVRA"] for r in csv.DictReader(f, delimiter="\t")}
actual = set()
for row in inventory.read_text().splitlines():
    name, epoch, version, release, arch, _, _ = row.split("\t", 6)
    if name == "gpg-pubkey":
        continue
    if arch not in ("aarch64", "noarch"):
        raise ValueError(row)
    ev = epoch + ":" if epoch != "0" else ""
    actual.add(f"{name}-{ev}{version}-{release}.{arch}")
if want != actual:
    sys.exit(f"RPMDB mismatch; missing {sorted(want-actual)}; extra {sorted(actual-want)}")
print(f"RPMDB matches signed archive manifest: {len(actual)} packages")
