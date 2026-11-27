#!/usr/bin/env python3
"""Overlay two candidate filesystems onto an identified factory eMMC *backup file*."""
import argparse
import hashlib
import json
import os
import re
from pathlib import Path
import stat
import subprocess
import sys
import tempfile

bundle = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(bundle / "rebuild/workspace/tools"))
from validate_rk1_release import SECTOR, gpt_header, partitions, require, sha

FIRMWARE = {
    "uboot": (0x2000, 0x2000, "383c1e139e76a008627557ae37e3e073236be0a12818b65b28565064275e9415"),
    "syboot": (0x4000, 0x6000, "4b04bbee19ecb664e3a5855960d5e7f612cbbd1f244491c2580f5ab406237b87"),
}


def region(src, start, size, dest=None):
    digest = hashlib.sha256()
    with src.open("rb") as stream:
        stream.seek(start)
        if dest:
            dest.seek(start)
        while size:
            block = stream.read(min(size, 4 * 1024 * 1024))
            require(block, "short filesystem read")
            digest.update(block)
            if dest:
                dest.write(block)
            size -= len(block)
    return digest.hexdigest()


def run(*args, **kwargs):
    return subprocess.run(list(map(str, args)), check=True, **kwargs)


def prepare(args):
    for source in (args.backup, args.candidate, args.layout):
        require(stat.S_ISREG(source.lstat().st_mode), f"requires a regular input file: {source}")
    require(not os.path.lexists(args.output), "output exists; select a new file")
    layout = json.loads(args.layout.read_text())
    require(sha(args.backup) == args.backup_sha256, "source eMMC backup digest mismatch")
    require(sha(args.candidate) == layout["image_sha256"], "compressed candidate digest mismatch")
    length = args.backup.stat().st_size
    require(length % SECTOR == 0 and length >= layout["logical_bytes"], "backup capacity too small or unaligned")
    last = length // SECTOR - 1
    with args.backup.open("rb") as src:
        require(gpt_header(src, 1, last) == gpt_header(src, last, last), "inconsistent factory GPT")
    table = json.loads(run("sfdisk", "--json", args.backup, stdout=subprocess.PIPE).stdout)["partitiontable"]
    old = table["partitions"]
    require(table["sectorsize"] == SECTOR and len(old) == 3 and old[2]["start"] == 0xA000
            and old[2]["name"].split(":")[0] == "filesys", "unexpected factory GPT geometry")
    for part, (name, (start, count, digest)) in zip(old, FIRMWARE.items()):
        require((part["name"], part["start"], part["size"]) == (name, start, count), "unexpected " + name)
        require(region(args.backup, start * SECTOR, count * SECTOR) == digest, "factory content differs: " + name)
    with tempfile.TemporaryDirectory(dir=args.output.parent, prefix=".rk1-backup-") as scratch:
        tmp = Path(scratch)
        raw, clone = tmp / "candidate.raw", tmp / "private.img"
        with raw.open("xb") as out:
            run("xz", "-dc", "--", args.candidate, stdout=out)
        require(raw.stat().st_size == layout["logical_bytes"], "candidate logical size mismatch")
        parts = partitions(raw)
        require(parts[0].start == 0xA000 and parts[0].end + 1 == parts[1].start, "unexpected candidate bounds")
        run("cp", "--reflink=auto", "--sparse=always", "--", args.backup, clone)
        clone.chmod(0o600)
        gpt = tmp / "candidate.gpt"
        run("sgdisk", "--backup=" + str(gpt), raw)
        run("sgdisk", "--load-backup=" + str(gpt), clone)
        # The OEM SPL's eMMC path queries the partition named 'uboot'.
        # Only preserve its GPT descriptor. Its FIT bytes stay in the original slot.
        orig_uboot = old[0]
        attrs = run("sgdisk", "--info=1", args.backup, stdout=subprocess.PIPE,
                    env=dict(os.environ, LC_ALL="C")).stdout.decode()
        match = re.search(r"^Attribute flags: ([0-9a-fA-F]{16})$", attrs, re.M)
        require(match, "unknown original uboot GPT flags")
        run("sgdisk", "--move-second-header", "--new=3:8192:16383", "--change-name=3:uboot",
            "--typecode=3:" + orig_uboot["type"], "--partition-guid=3:" + orig_uboot["uuid"],
            "--attributes=3:=:0x" + match[1], clone)
        with clone.open("r+b") as dest:
            # Retain the original PMBR boot code and disk signature, then patch the two filesystems.
            region(args.backup, 0, 446, dest)
            for n, part in enumerate(parts, 1):
                actual = region(raw, part.start * SECTOR, (part.end - part.start + 1) * SECTOR, dest)
                require(actual == layout["partition_sha256"][str(n)], f"p{n} candidate digest mismatch")
            dest.flush()
            os.fsync(dest.fileno())
        with clone.open("rb") as src:
            require(gpt_header(src, 1, last) == gpt_header(src, last, last), "inconsistent clone GPT")
        def descriptors(path):
            table = json.loads(run("sfdisk", "--json", path, stdout=subprocess.PIPE).stdout)["partitiontable"]
            return [{k: v for k, v in entry.items() if k != "node"} for entry in table["partitions"]]
        require(descriptors(clone) == descriptors(raw) + [descriptors(args.backup)[0]],
                "clone must have candidate p1/p2 and the original uboot descriptor at p3")
        for n, part in enumerate(parts, 1):
            actual = region(clone, part.start * SECTOR, (part.end - part.start + 1) * SECTOR)
            require(actual == layout["partition_sha256"][str(n)], f"p{n} clone digest mismatch")
        for begin, end in [(0, 446), (34 * SECTOR, parts[0].start * SECTOR),
                           ((parts[-1].end + 1) * SECTOR, length - 33 * SECTOR)]:
            require(region(args.backup, begin, end - begin) == region(clone, begin, end - begin),
                    f"unexpected change in preserved bytes {begin}..{end - 1}")
        os.link(clone, args.output)
        print("Verified same-device regular-file overlay; SHA-256 =", sha(clone))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("backup", "candidate", "layout", "output"):
        p.add_argument("--" + key, type=Path, required=True)
    p.add_argument("--backup-sha256", required=True)
    try:
        prepare(p.parse_args())
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as err:
        sys.exit("Backup overlay stopped: " + str(err))
