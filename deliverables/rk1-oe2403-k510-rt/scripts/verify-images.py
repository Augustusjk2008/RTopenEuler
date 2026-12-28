#!/usr/bin/env python3
"""Offline checks of a locally generated RK1 base bundle. No mount, no device I/O."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

os.environ["LC_ALL"] = "C"
UUID = "40146fd8-f904-5abf-8955-472edaa09738"
FLAGS = "rw"
LAYOUT = [("uboot", 16384, 16384), ("boot", 32768, 131072), ("rootfs", 163840, 1048576)]


def check(value, message):
    if not value:
        raise SystemExit("FAIL " + message)


def run(*args, cwd=None):
    return subprocess.check_output(args, cwd=cwd, text=True).strip()


def copy_region(src, count, dest=None, algorithm="sha256"):
    digest = hashlib.new(algorithm, usedforsecurity=False)
    while count > 0:
        buf = src.read(min(count, 1024 * 1024))
        check(buf, "short read")
        digest.update(buf)
        if dest:
            dest.write(buf)
        count -= len(buf)
    return digest.hexdigest()


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def check_boot(bundle):
    base = bundle / "base"
    boot = (bundle / "rockdev/boot.img").read_bytes()
    original = (base / "original-boot.img").read_bytes()
    args = (bundle / "metadata/bootargs.txt").read_text().strip()
    check(args == f"console=ttyS2,1500000n8 root=PARTUUID={UUID} rootfstype=ext4 rootwait {FLAGS}",
          "kernel arguments")
    check(boot[:8] == b"ANDROID!" and boot[:64] == original[:64] and
          boot[576:] == original[576:] and not any(original[64:576]) and
          boot[64:576] == args.encode().ljust(512, b"\x00"), "Android boot header delta")
    ks, _, ramdisk, _, ss, _, _, page = struct.unpack_from("<8I", boot, 8)
    check(ramdisk == 0 and page == 2048, "Android boot profile")
    offset = page + ((ks + page - 1) // page) * page
    resource = (base / "resource.img").read_bytes()
    check(boot[page:page+ks] == (base / "Image").read_bytes() and
          boot[offset:offset+ss] == resource, "kernel or resource")
    dtb = base / "rk3588-rk2603-rk1-linux.dtb"
    if not dtb.is_file():
        # A previously released bundle keeps its original file name.
        previous = list((base).glob("rk3588-*-rk1-linux.dtb"))
        check(len(previous) == 1, "expected one archived RK1 DTB")
        dtb = previous[0]
    check(resource[:4] == b"RSCE" and resource.count(dtb.read_bytes()) == 1, "Linux DTB")
    check(run("fdtget", "-t", "s", dtb, "/chosen", "stdout-path") == "serial2:1500000n8",
          "console")
    print("PASS boot.img only cmdline field changed, no ramdisk, kernel and RSCE match")
    print("Linux DTB", dtb.stat().st_size, sha(dtb), args)


def check_loader(media, tools, tmp):
    shutil.copyfile(media / "loader.bin", tmp / "loader.bin")
    run(tools / "boot_merger", "unpack", "-i", "loader.bin", "-o", ".", cwd=tmp)
    data = (media / "idblock.img").read_bytes()
    check(data == b"".join((tmp / ("Flash" + part + ".bin")).read_bytes()
                           for part in ("Head", "Data", "Boot")), "idblock != loader")
    check(data[:4] == b"RKNS" and hashlib.sha256(data[:1536]).digest() == data[1536:1568],
          "RKNS header")
    end = 2048
    for name, pos in (("DDR", 120), ("SPL", 208)):
        start, count = struct.unpack_from("<HH", data, pos)
        check(count and start * 512 == end, name + " sector range")
        end = (start + count) * 512
        digest = hashlib.sha256(data[start * 512:end]).digest()
        check(digest == data[pos+24:pos+56], name + " hash")
        print("PASS RKNS", name, count * 512, digest.hex())
    check(end == len(data), "idblock length")
    fit = media / "uboot.img"
    data = fit.read_bytes()
    half = len(data) // 2
    check(half == 2**21 and data[:half] == data[half:], "FIT copies")
    nodes = run("fdtget", "-l", fit, "/images").split()
    check(set(nodes) == {"uboot", "atf-1", "atf-2", "atf-3", "optee", "fdt"}, "FIT nodes")
    for name in nodes:
        path = "/images/" + name
        start, size = [int(run("fdtget", "-t", "x", fit, path, key), 16)
                       for key in ("data-position", "data-size")]
        check(size and start + size <= half, path + " range")
        check(run("fdtget", "-t", "s", fit, path + "/hash", "algo") == "sha256", path)
        hashes = run("fdtget", "-t", "bx", fit, path + "/hash", "value").split()
        check(hashlib.sha256(data[start:start+size]).digest() ==
              bytes(int(x, 16) for x in hashes), path + " checksum")
    print("PASS U-Boot FIT 2 identical copies, SHA-256", *nodes)


def check_wic(wic, media):
    check("No problems found" in run("sgdisk", "-v", wic), "GPT")
    if FLAGS != "rw":
        check(wic.stat().st_size <= 1310720 * 512, "WIC extends into /data")
        check(max(start + size for _, start, size in LAYOUT) < 1310720, "RK layout overlaps /data")
    table = json.loads(run("sfdisk", "--json", wic))["partitiontable"]
    parts = table["partitions"]
    check(table["label"] == "gpt" and table["sectorsize"] == 512 and
          [(p["name"], p["start"], p["size"]) for p in parts] == LAYOUT and
          parts[2]["uuid"].lower() == UUID, "layout")
    spec = ",".join(f"0x{size:08x}@0x{start:08x}({name})" for name, start, size in LAYOUT)
    check((media / "parameter").read_text().splitlines() ==
          ["FIRMWARE_VER: 1.0", "TYPE: GPT", "CMDLINE: mtdparts=rk29xxnand:" + spec,
           "uuid: rootfs=" + UUID], "RK parameter")
    print("PASS Wic GPT and parameter match, root PARTUUID", UUID)
    with wic.open("rb") as disk:
        for name, start, sectors in [("idblock", 64, 16384 - 64)] + LAYOUT:
            image = media / (name + ".img")
            disk.seek(start * 512)
            size = image.stat().st_size
            check(0 < size <= sectors * 512, name + " length")
            digest = copy_region(disk, size)
            check(digest == sha(image), name + " rawcopy")
            check(not any(disk.read(sectors * 512 - size)), name + " padding")
            print("PASS Wic", name, "LBA", start, size, digest)


def check_update(update, media, tools, tmp):
    with update.open("rb") as src:
        head = src.read(102)
        check(head[:4] == b"RKFW" and head[21:25] == b"8853", "RKFW chip")
        a, alen, b, blen = struct.unpack_from("<IIII", head, 25)
        check(a == 102 and b == a + alen and b + blen + 32 == update.stat().st_size,
              "RKFW boundaries")
        check(src.read(alen) == (media / "loader.bin").read_bytes(), "RKFW loader")
        check(src.read(4) == b"RKAF", "RKAF header")
        src.seek(0)
        md5 = copy_region(src, b + blen, algorithm="md5")
        check(md5.encode() == src.read(), "RKFW MD5")
        print("PASS RKFW RK3588, loader.bin, RKAF, stored MD5", md5)
        src.seek(b)
        with (tmp / "firmware.img").open("xb") as raw:
            copy_region(src, blen, raw)
    (tmp / "unpack").mkdir()
    result = run(tools / "afptool", "-unpack", "firmware.img", "unpack", cwd=tmp)
    check("Check file... OK" in result and "Unpack firmware OK!" in result, "afptool")
    names = sorted(p.name for p in (tmp / "unpack").iterdir())
    check(names == sorted(["package-file", "loader.bin", "parameter",
                           "uboot.img", "boot.img", "rootfs.img"]), "RKAF members")
    for name in names:
        check(sha(tmp / "unpack" / name) == sha(media / name), "RKAF " + name)
    print("PASS afptool check, unpack and compare", *names)


def main(bundle, tools):
    check_boot(bundle)
    media = bundle / "rockdev"
    with tempfile.TemporaryDirectory(prefix="rk1-verify-", dir="/tmp") as temp:
        check_loader(media, tools, Path(temp))
        check_wic(bundle / "images/rk1-base.wic", media)
        check_update(bundle / "images/update.img", media, tools, Path(temp))
    print("PASS offline packaging checks only")


if __name__ == "__main__":
    if sys.argv[3:] == ["--v5"]:
        UUID = "3708741d-9c5e-5128-a6ca-2422d04819b7"
        FLAGS = "ro cgroup.memory=nokmem net.ifnames=0"
    elif sys.argv[3:]:
        raise SystemExit("unknown verification profile")
    main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
