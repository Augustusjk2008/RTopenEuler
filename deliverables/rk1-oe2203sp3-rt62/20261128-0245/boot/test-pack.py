#!/usr/bin/env python3
"""Run packing checks entirely in a temporary directory; fixtures are never release inputs."""
import json
import os
import shutil
from pathlib import Path
import sys
import tempfile
import time

repo = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(repo / "openeuler-sbc-sig/scripts"))
import rk1_pack as pack

build = "20261128-0245"
scratch = repo / ("tmp/rk1-" + build) / "pack"
local_tools = scratch / "tools/usr/bin"
os.environ.update(TZ="UTC", LC_ALL="C", SOURCE_DATE_EPOCH="1795833900",
                  PATH=str(local_tools) + os.pathsep + os.environ["PATH"])
args = "console=ttyS0,1500000n8 rw root=/dev/mmcblk0p2 rootfstype=ext4 init=/sbin/init rootwait"


def rejects(label, func, *args):
    try:
        func(*args)
    except ValueError as err:
        print("REJECT", label, str(err))
        return
    raise AssertionError("unexpected acceptance: " + label)


with tempfile.TemporaryDirectory(dir=scratch, prefix="fixture-") as name:
    tmp = Path(name)
    files = {}
    for key in ("Image", pack.DTB, "initrd.img"):
        path = tmp / key
        path.write_bytes(("pack-test-only " + key + "\n").encode())
        files[key] = path
    root = tmp / "root.ext4"
    tree = tmp / "filesystem"
    tree.mkdir()
    (tree / "readback.txt").write_text("small isolated ext4 test\n")
    with root.open("xb") as r:
        r.truncate(12*pack.MIB)
    pack.run("mkfs.ext4", "-q", "-L", "ROOTFS", "-d", tree, root)
    pack.run("e2fsck", "-fn", root)
    assert pack.output("debugfs", "-R", "cat /readback.txt", root) == (tree / "readback.txt").read_bytes()
    prior = None
    for pass_id in ("first", "second"):
        attempt = tmp / pass_id
        attempt.mkdir()
        fat, entries = pack.make_fat(attempt, files, args)
        raw, parts = pack.make_disk(attempt, fat, root, build)
        compressed = attempt / "fixture-only.img.xz"
        with compressed.open("xb") as f:
            pack.run("xz", "-3", "-T1", "-c", raw, stdout=f)
        pack.run("xz", "-t", compressed)
        raw.unlink()
        with raw.open("xb") as f:
            pack.run("xz", "-dc", compressed, stdout=f)
        table = pack.readback(attempt, raw, parts, entries, fat, root)
        measured = [pack.sha(fat), pack.sha(raw), pack.sha(compressed)]
        print(pass_id, "FAT, disk, xz SHA-256", *measured, flush=True)
        if prior is None:
            prior = measured
            time.sleep(2.1)  # distinguish wall-clock FAT timestamps across runs
        else:
            assert prior == measured, "assembly is not reproducible"
    measured = pack.capacity(fat, root)
    assert 0 < measured["fat_free_bytes"] < fat.stat().st_size
    assert 0 < measured["rootfs_nonroot_available_bytes"] < root.stat().st_size
    print("PASS offline filesystem capacity", json.dumps(measured))
    print("PASS repeat assembly from same input files", json.dumps(table))
    # Exercise the conditional factory migration on a larger *regular file*.
    backup = tmp / "factory-layout-fixture.img"
    with backup.open("xb") as f:
        f.truncate(raw.stat().st_size + 4*pack.MIB)
    pack.run("sgdisk", "--clear", "-n", "1:8192:16383", "-c", "1:uboot", "-n", "2:16384:40959",
             "-c", "2:syboot", "-n", "3:40960:0", "-c", "3:filesys", backup)
    with backup.open("r+b") as f:
        f.seek(64*512)
        f.write(b"fixture: preserve factory region")
        for start, name in [(8192, "uboot.img"), (16384, "syboot.img")]:
            f.seek(start*512)
            with (repo / "board-input/evb7-image-unpacked" / name).open("rb") as data:
                shutil.copyfileobj(data, f)
        f.seek(-128*512, 2)
        f.write(b"fixture: preserve outside both filesystems")
    layout = tmp / "fixture-layout.json"
    layout.write_text(json.dumps({"image_sha256": pack.sha(compressed), "logical_bytes": raw.stat().st_size,
                                  "partition_sha256": {"1": pack.sha(fat), "2": pack.sha(root)}}))
    clone = tmp / "clone.img"
    backup_hash = pack.sha(backup)
    command = [sys.executable, Path(__file__).with_name("prepare-on-backup.py"),
               "--backup", backup, "--backup-sha256", backup_hash, "--layout", layout,
               "--candidate", compressed, "--output", clone]
    pack.run(*command)
    assert clone.stat().st_size == backup.stat().st_size and pack.sha(backup) == backup_hash
    print("PASS cloned fixture; relocated backup GPT and preserved ranges verified")
    rejects("ttyS2", pack.check_args, args.replace("ttyS0", "ttyS2"))
    rejects("wrong root", pack.check_args, args.replace("mmcblk0p2", "mmcblk1p1"))
    rejects("duplicate root", pack.check_args, args + " root=/dev/sda")
    with raw.open("r+b") as f:
        f.seek(64*512)
        f.write(b"X")
    rejects("reserved factory area modified", pack.readback, attempt, raw, parts, entries, fat, root)
    with raw.open("r+b") as f:
        f.seek(64*512)
        f.write(b"\0")
        f.seek(-512, 2)
        f.write(b"BAD")
    rejects("corrupt backup GPT", pack.readback, attempt, raw, parts, entries, fat, root)
    with raw.open("r+b") as f:
        f.seek(-512, 2)
        f.write(b"EFI")
        f.seek(parts[1][0]*512)
        f.write(b"X")
    rejects("root partition changed", pack.readback, attempt, raw, parts, entries, fat, root)
    special = tmp / "output.img"
    special.symlink_to("/dev/null")
    rejects("symlink output", pack.publish, fat, special)
    rejects("device input", pack.regular, Path("/dev/null"))
    special.unlink()
    special.write_bytes(b"unrelated file")
    rejects("existing different file", pack.publish, fat, special)
    assert special.read_bytes() == b"unrelated file"
    old_init = repo / "openeuler-sbc-sig/scripts/build/evb7-openEuler-boot/initrd.img"
    if old_init.is_file():
        rejects("archived host initrd", pack.check_initrd, old_init)
print("PASS isolated controls")
