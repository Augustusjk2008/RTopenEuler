#!/usr/bin/env python3
import csv
from pathlib import Path
import sys
import tarfile

delivery = Path(sys.argv[1]).resolve()
tool = Path(__file__).resolve().parent
for kit in ("bench", "image"):
    lock = delivery / (kit + ".lock.tsv")
    with lock.open() as table, tarfile.open(delivery / (kit + "-offline.tar.xz"), "w:xz") as archive:
        archive.add(lock, arcname=kit + "/packages.lock.tsv")
        archive.add(tool / "install-kit.sh", arcname=kit + "/install.sh")
        for row in csv.DictReader(table, delimiter="\t"):
            name = row["URL"].split("/")[-1]
            archive.add(delivery / "rpms" / name, arcname=kit + "/rpms/" + name)
        if kit == "bench":
            for name in ("cyclictest", "uart-loop.py", "COPYING.rt-tests"):
                archive.add(delivery / "bench-tools" / name, arcname=kit + "/tools/" + name)
