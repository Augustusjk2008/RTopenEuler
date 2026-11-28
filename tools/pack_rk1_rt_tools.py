#!/usr/bin/env python3
"""Package the verified RK1 bench binaries and latency scripts for offline board installation."""
import argparse
import csv
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import tarfile
import tempfile
import zipfile


ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT / "deliverables/rk1-oe2203sp3-rt62"
RELEASE = BASE / "20261128-0245"
ARCHIVE = "RK1-RT-Tools-20261128-0245.zip"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def contents():
    published = {name: h for h, name in (l.split("  ", 1) for l in (RELEASE / "MATERIALS.sha256").read_text().splitlines())}

    def released(name):
        data = (RELEASE / name).read_bytes()
        if digest(data) != published[name]:
            raise ValueError(f"release checksum mismatch: {name}")
        return data

    files = {}
    pack = released("rootfs/bench-offline.tar.xz")
    with tarfile.open(fileobj=io.BytesIO(pack), mode="r:xz") as src:
        for member in src.getmembers():
            name = Path(member.name)
            if (not member.isfile() or name.is_absolute() or ".." in name.parts
                    or name.parts[0] != "bench" or member.name in files):
                raise ValueError(f"unexpected bench kit entry: {name}")
            files[member.name] = src.extractfile(member).read()
    rows = list(csv.DictReader(io.StringIO(files["bench/packages.lock.tsv"].decode()), delimiter="\t"))
    for row in rows:
        name = "bench/rpms/" + row["URL"].rsplit("/", 1)[1]
        if digest(files[name]) != row["SHA256"] or len(files[name]) != int(row["BYTES"]):
            raise ValueError(f"RPM mismatch: {name}")
    if len(rows) != 6 or digest(files["bench/tools/cyclictest"]) != published["rootfs/bench-tools/cyclictest"]:
        raise ValueError("unexpected real-time tool bundle")
    files["collect.sh"] = released("bench/collect.sh")
    files["latency-summary.py"] = released("bench/latency-summary.py")
    files["README.md"] = (ROOT / "docs/rk1-board-rt-tools.md").read_bytes()
    files["rk1-rt-test.sh"] = (ROOT / "tools/rk1-rt-test.sh").read_bytes()
    layout = json.loads(released("boot/image-layout.json"))
    win = json.loads((BASE / "20261128-0245-win1/components.json").read_text())
    if (win["linux_input_sha256"] != layout["image_sha256"]
            or win["fat_files_sha256"] != layout["fat_files_sha256"]):
        raise ValueError("inconsistent Linux and Windows releases")
    files["image-ids.tsv"] = f"win1\t{win['firmware_sha256']}\nlinux\t{layout['image_sha256']}\n".encode()
    files["boot-files.sha256"] = "".join(f"{h}  {n}\n" for n, h in sorted(layout["fat_files_sha256"].items())).encode()
    files["CONTENTS.sha256"] = "".join(f"{digest(b)}  {n}\n" for n, b in sorted(files.items())).encode()
    return files


def build(output):
    if os.path.lexists(output):
        raise FileExistsError(f"choose a new output directory: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    files = contents()
    with tempfile.TemporaryDirectory(dir=output.parent, prefix=".rk1-rt-kit-") as temp:
        ready = Path(temp) / "ready"
        ready.mkdir()
        archive = ready / ARCHIVE
        with zipfile.ZipFile(archive, "x", allowZip64=False) as z:
            for name, data in sorted(files.items()):
                info = zipfile.ZipInfo("rk1-rt-tools/" + name, date_time=(2026, 11, 28, 0, 0, 0))
                info.create_system = 3
                executable = name.endswith((".sh", ".py")) or name == "bench/tools/cyclictest"
                info.external_attr = (0o100755 if executable else 0o100644) << 16
                z.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=6)
        with zipfile.ZipFile(archive) as z:
            if z.testzip() or any(z.read("rk1-rt-tools/" + n) != b for n, b in files.items()):
                raise ValueError("final ZIP readback failed")
        (ready / (ARCHIVE + ".sha256")).write_text(f"{digest(archive.read_bytes())}  {ARCHIVE}\n")
        shutil.copyfile(ROOT / "docs/rk1-board-rt-tools.md", ready / "README.md")
        os.rename(ready, output)
    print(output / ARCHIVE)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new output directory")
    args = parser.parse_args()
    build(args.output.parent.resolve() / args.output.name)
