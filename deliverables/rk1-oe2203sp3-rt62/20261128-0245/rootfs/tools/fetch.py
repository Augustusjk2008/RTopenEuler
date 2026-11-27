#!/usr/bin/env python3
"""Fetch content-locked official RPMs. Keep a single copy per archive across profiles."""
import argparse
import concurrent.futures
import csv
import hashlib
import os
from pathlib import Path
import subprocess
from urllib.parse import urlsplit

parser = argparse.ArgumentParser()
parser.add_argument("delivery", type=Path)
parser.add_argument("--jobs", type=int, default=12)
parser.add_argument("--profiles", nargs="+", default=["light", "full", "initrd", "bench", "image", "debug", "bench-build"])
args = parser.parse_args()
pool = args.delivery / "rpms"
pool.mkdir(exist_ok=True)
def fetch(row):
    url = row["URL"]
    name = urlsplit(url).path.split("/")[-1]
    dest = pool / name
    part = dest.with_suffix(".part")
    if not dest.exists():
        subprocess.run(["curl", "--fail", "--location", "--silent", "--show-error",
                        "--retry", "5", "--retry-all-errors", "--connect-timeout", "15",
                        "--speed-limit", "256", "--speed-time", "60", "--continue-at", "-",
                        "--output", str(part), url], check=True)
        actual = part
    else:
        actual = dest
    if actual.stat().st_size != int(row["BYTES"]) or hashlib.sha256(actual.read_bytes()).hexdigest() != row["SHA256"]:
        raise ValueError("archive integrity error: " + str(actual))
    if actual == part:
        os.replace(part, dest)
    print(row["SHA256"], name, flush=True)

rows = {}
for name in args.profiles:
    lock = args.delivery / (name + ".lock.tsv")
    if lock.is_file():
        with lock.open() as stream:
            for row in csv.DictReader(stream, delimiter="\t"):
                rows.setdefault(row["SHA256"], row)
with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as jobs:
    list(jobs.map(fetch, sorted(rows.values(), key=lambda row: -int(row["BYTES"]))))
