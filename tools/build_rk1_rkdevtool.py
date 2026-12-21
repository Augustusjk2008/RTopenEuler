#!/usr/bin/env python3
"""Build and read back an RK3588 unified firmware image for Windows RKDevTool."""
import argparse
import ctypes
import ctypes.util
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import zipfile

from rk1_userspace import Ext4, check_program, resolve
from validate_rk1_release import SECTOR, check_fstab, extract_partition, partitions, require, sha


ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT / "deliverables/rk1-oe2203sp3-rt62/20261128-0245"
FACTORY = ROOT / "board-input/evb7-image-unpacked"
TOOL_DIR = ROOT / "openeuler-sbc-sig/scripts/bin/tools/rockchip/rk3588-pack"
LINUX_IMAGE = "rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz"
WINDOWS_ZIP = "RK1-openEuler-22.03-LTS-SP3-rt62-RKDevTool-Windows.zip"
FACTORY_FILES = {
    "MiniLoaderAll.bin": "170e505fd1e57b1fa16d90bc6dce165981908c68707c79c4ed59196d7f7db7f2",
    "uboot.img": "383c1e139e76a008627557ae37e3e073236be0a12818b65b28565064275e9415",
    "parameter.txt": "7aef1e2bfdd53b7e16ded50f54da8832a3156d0ba4a5757c2e2222433823c185",
}
TOOL_HASHES = {
    "afptool": "c93fb6321b5b193e7462e0a1dc1ca86d3e608589035f030fd150a8e3bce8c111",
    "rkImageMaker": "dbfadc52afad7c59c988df9d83ac86c701140a24d665fc1c016c7dd0b4136270",
}
# Use the factory's compressed-kernel staging address for the short menu: this
# release boots an uncompressed Image, and the factory's scriptaddr overlaps it.
BOOT_COMMAND = (
    "setenv kernel_addr_r 0x00400000; setenv fdt_addr_r 0x08300000; "
    "setenv ramdisk_addr_r 0x0a200000; "
    "if mmc dev 0 0; then sysboot mmc 0:1 fat 0x05480000 /extlinux/extlinux.conf; fi"
)
MEMBERS = {"package-file": "package-file", "parameter": "parameter.txt",
           "bootloader": "MiniLoaderAll.bin", "boot": "boot.img", "rootfs": "rootfs.img", "uboot": "uboot.img"}


def run(*args, **kwargs):
    return subprocess.run(list(map(str, args)), check=True, **kwargs)


def read_output(*args):
    return run(*args, stdout=subprocess.PIPE).stdout


def get_fdt(path, node, key, fmt="s"):
    return read_output("fdtget", "-t", fmt, path, node, key).decode().strip()


def tree_text(path):
    return read_output("dtc", "-q", "-s", "-I", "dtb", "-O", "dts", path)


def update_fit_header(header, dtb):
    """Only change the size and SHA-256 value for the external control DTB."""
    lib = ctypes.CDLL(ctypes.util.find_library("fdt") or "libfdt.so.1")
    lib.fdt_path_offset.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.fdt_setprop_inplace.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p,
                                        ctypes.c_void_p, ctypes.c_int]
    buf = ctypes.create_string_buffer(header, len(header))
    for path, key, value in ((b"/images/fdt", b"data-size", struct.pack(">I", len(dtb))),
                             (b"/images/fdt/hash", b"value", hashlib.sha256(dtb).digest())):
        node = lib.fdt_path_offset(buf, path)
        require(node >= 0, f"missing factory FIT node {path!r}")
        require(lib.fdt_setprop_inplace(buf, node, key, value, len(value)) == 0, f"FIT property {key!r}")
    return buf.raw


def configure_uboot(work, destination):
    factory = FACTORY / "uboot.img"
    old = factory.read_bytes()
    slot = old[:len(old) // 2]
    require(len(slot) == 2 * 1024**2 and old == slot * 2, "unexpected factory FIT slots")
    signature_props = read_output("fdtget", "-p", factory, "/configurations/conf/signature").split()
    require(b"value" not in signature_props, "signed FIT requires the board vendor's signing workflow")
    require(get_fdt(factory, "/configurations/conf", "fdt") == "fdt", "unexpected FIT configuration")
    nodes = read_output("fdtget", "-l", factory, "/images").decode().split()
    require(set(nodes) == {"uboot", "atf-1", "atf-2", "atf-3", "optee", "fdt"}, "unexpected FIT components")
    components = {}
    for n in nodes:
        node = "/images/" + n
        offset = int(get_fdt(factory, node, "data-position", "u"))
        size = int(get_fdt(factory, node, "data-size", "u"))
        payload = slot[offset:offset + size]
        expected = bytes(int(x, 16) for x in get_fdt(factory, node + "/hash", "value", "bx").split())
        require(len(payload) == size and hashlib.sha256(payload).digest() == expected, f"factory hash of {n}")
        components[n] = (offset, payload)
    offset, control = components["fdt"]
    require(all(pos + len(data) <= offset for n, (pos, data) in components.items() if n != "fdt"),
            "factory control DTB is not the last FIT component")
    orig, changed = work / "control-original.dtb", work / "control-rk1.dtb"
    orig.write_bytes(control)
    require(get_fdt(orig, "/aliases", "mmc0") == "/mmc@fe2e0000", "factory eMMC alias mismatch")
    require(b"config" not in read_output("fdtget", "-l", orig, "/").splitlines(), "unexpected factory /config")
    shutil.copyfile(orig, changed)
    run("fdtput", "-p", "-t", "s", changed, "/config", "bootcmd", BOOT_COMMAND)
    require(get_fdt(changed, "/config", "bootcmd") == BOOT_COMMAND, "autoboot configuration mismatch")
    restored = work / "control-without-config.dtb"
    shutil.copyfile(changed, restored)
    run("fdtput", "-r", restored, "/config")
    require(tree_text(restored) == tree_text(orig), "unrelated U-Boot DT property changed")
    dtb = changed.read_bytes()
    total = int(get_fdt(factory, "/", "totalsize", "u"))
    require(offset + len(dtb) <= total <= len(slot) and not any(slot[offset + len(control):]),
            "no room inside factory FIT extent")
    header_size = struct.unpack_from(">I", slot, 4)[0]
    header = update_fit_header(slot[:header_size], dtb)
    require(update_fit_header(header, control) == slot[:header_size], "unrelated FIT metadata changed")
    new_slot = bytearray(slot)
    new_slot[:header_size] = header
    new_slot[offset:offset + max(len(control), len(dtb))] = dtb.ljust(max(len(control), len(dtb)), b"\0")
    destination.write_bytes(new_slot * 2)
    for n, (pos, data) in components.items():
        expected = dtb if n == "fdt" else data
        require(new_slot[pos:pos + len(expected)] == expected, f"rebuilt FIT component {n}")
        words = get_fdt(destination, "/images/" + n + "/hash", "value", "bx").split()
        require(bytes(int(x, 16) for x in words) == hashlib.sha256(expected).digest(), f"rebuilt FIT digest {n}")
    return {n: hashlib.sha256(dtb if n == "fdt" else data).hexdigest() for n, (_, data) in components.items()}


def check_container(path, loader, inner, offsets, inputs):
    """Independently check the RKFW envelope and the offsets that RKAF will flash."""
    with path.open("rb") as stream:
        header = stream.read(102)
        require(header[:6] == b"RKFW\x66\x00" and header[21:25] == b"8853", "not an RK3588 RKFW image")
        lbase, lsize, fbase, fsize = struct.unpack_from("<4I", header, 25)
        require((lbase, lsize, fbase, fsize) == (102, loader.stat().st_size, 102 + lsize, inner.stat().st_size),
                "RKFW payload offsets")
        require(path.stat().st_size == fbase + fsize + 32, "RKFW total length")
        require(stream.read(lsize) == loader.read_bytes(), "RKFW loader differs from factory")
        afp_hash = hashlib.sha256()
        md5 = hashlib.md5(header + loader.read_bytes())  # RKFW format trailer
        pending = fsize
        while pending:
            chunk = stream.read(min(pending, 4 * 1024**2))
            require(chunk, "truncated RKFW payload")
            afp_hash.update(chunk)
            md5.update(chunk)
            pending -= len(chunk)
        require(afp_hash.hexdigest() == sha(inner) and stream.read() == md5.hexdigest().encode(), "RKFW digest")
    with inner.open("rb") as stream:
        index = stream.read(2048)
    require(index[:4] == b"RKAF" and struct.unpack_from("<I", index, 4)[0] + 4 == fsize, "invalid RKAF size")
    require(struct.unpack_from("<I", index, 136)[0] == len(MEMBERS), "unexpected RKAF member count")
    end = 2048
    seen = set()
    for i in range(len(MEMBERS)):
        name, file, pos, target, padded, length = struct.unpack_from("<32s64s4I", index, 140 + i * 112)
        name = name.split(b"\0")[0].decode()
        file = file.split(b"\0")[0].decode()
        require(name not in seen and MEMBERS.get(name) == file, f"unexpected RKAF member {name!r}")
        seen.add(name)
        require(target == offsets[name], f"RKAF flash LBA for {name}: {target:#x} != {offsets[name]:#x}")
        # AFP uses 2048-byte package blocks. The parameter is wrapped in PARM + length + CRC.
        require(length == (inputs / file).stat().st_size + (12 if name == "parameter" else 0),
                f"RKAF length of {name}")
        require(pos == end and padded == (length + 2047) // 2048, f"RKAF alignment of {name}")
        end = pos + padded * 2048
    require(end + 4 == fsize, "RKAF payload does not end at CRC")


def write_windows_zip(folder):
    """Create an Explorer-compatible ZIP and verify its expanded firmware digest."""
    img = folder / "update.img"
    info = json.loads((folder / "components.json").read_text())
    require(sha(img) == info["firmware_sha256"], "firmware changed before ZIP packaging")
    guide = (ROOT / "docs/rk1-rkdevtool-windows.txt").read_text(encoding="utf-8")
    (folder / "README-Windows.txt").write_bytes(guide.replace("\n", "\r\n").encode("utf-8-sig"))
    (folder / "SHA256SUMS.txt").write_bytes(f"{info['firmware_sha256']}  update.img\r\n".encode("ascii"))
    archive = folder / WINDOWS_ZIP
    files = ["update.img", "README-Windows.txt", "SHA256SUMS.txt", "components.json"]
    with zipfile.ZipFile(archive, "x", zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=False) as z:
        for name in files:
            z.write(folder / name, name)
    with zipfile.ZipFile(archive) as z:
        require(z.namelist() == files, "ZIP directory mismatch")
        for name in files:
            with z.open(name) as member:
                require(hashlib.file_digest(member, "sha256").hexdigest() == sha(folder / name),
                        f"ZIP readback failed for {name}")
    (folder / (WINDOWS_ZIP + ".sha256")).write_bytes(f"{sha(archive)}  {WINDOWS_ZIP}\r\n".encode("ascii"))


def build(work, release, output):
    require(not os.path.lexists(output), f"choose a new output directory: {output}")
    for name, expected in FACTORY_FILES.items():
        require(sha(FACTORY / name) == expected, f"unsupported factory {name}")
    for name, expected in TOOL_HASHES.items():
        require(sha(TOOL_DIR / name) == expected, f"unexpected {name} tool")
        shutil.copyfile(TOOL_DIR / name, work / name)
        (work / name).chmod(0o755)
    disk = release / LINUX_IMAGE
    layout = json.loads((release / "boot/image-layout.json").read_text())
    published = [line.split()[0] for line in (release / "SHA256SUMS").read_text().splitlines()
                 if line.split()[-1].lstrip("*") == LINUX_IMAGE]
    require(published == [layout["image_sha256"]] and sha(disk) == published[0], "unexpected Linux release")
    published_sha = published[0]
    inputs = work / "images"
    inputs.mkdir()
    raw = work / "linux.raw"
    with raw.open("xb") as stream:
        run("xz", "-dc", "--", disk, stdout=stream)
    parts = partitions(raw)
    fs = []
    regions = {}
    for n, (part, label) in enumerate(zip(parts, ("boot", "rootfs")), 1):
        path = inputs / MEMBERS[label]
        fs.append(extract_partition(raw, part, path))
        require(sha(path) == layout["partition_sha256"][str(n)], f"Linux partition p{n} bytes differ")
        regions[label] = (part.start, part.end - part.start + 1)
    # Geometry is fixed by rk1_pack.py (BOOT_BYTES, ROOT_BYTES): uboot follows the root partition and
    # /data follows uboot, so any other size or start would make a reflash format /data.
    require(regions["boot"] == (0xA000, 0x16000) and regions["rootfs"] == (0x20000, 0xFE800),
            "unexpected Linux geometry")
    require([m["TYPE"] for m in fs] == ["vfat", "ext4"], "wrong Linux filesystem types")
    root = inputs / "rootfs.img"
    check_fstab(resolve(Ext4(root).entry, "/etc/fstab")[2], parts, fs)
    chain = check_program(Ext4(root).entry, "/sbin/init")
    fat = inputs / "boot.img"
    run("fsck.fat", "-n", fat)
    run("e2fsck", "-fn", root)
    for i, (name, expected) in enumerate(layout["fat_files_sha256"].items()):
        item = work / f"from-fat-{i}"
        run("mcopy", "-i", fat, "::/" + name, item)
        require(sha(item) == expected, f"Linux boot file {name} changed")
    shutil.copyfile(FACTORY / "MiniLoaderAll.bin", inputs / "MiniLoaderAll.bin")
    components = configure_uboot(work, inputs / "uboot.img")
    regions["uboot"] = (parts[-1].end + 1, (inputs / "uboot.img").stat().st_size // SECTOR)
    # AFP rejects the unordered partition map used by the board-backup migration.
    # Keep Linux p1 and p2 intact. The factory SPL looks up the partition named uboot.
    items = [f"0x{size:08X}@0x{start:08X}({name}{':bootable' if name == 'boot' else ''})"
             for name, (start, size) in regions.items()]
    param = (FACTORY / "parameter.txt").read_text().split("CMDLINE:", 1)[0]
    param += "CMDLINE: mtdparts=rk29xxnand:" + ",".join(items) + "\n"
    param += "".join(f"uuid:{p.name}={p.guid}\n" for p in parts)
    (inputs / "parameter.txt").write_text(param)
    (inputs / "package-file").write_text("".join(f"{name}\t{file}\n" for name, file in MEMBERS.items()))
    inner, image = work / "firmware.img", work / "update.img"
    run(work / "afptool", "-pack", inputs, inner)
    run(work / "rkImageMaker", "-RK3588", inputs / "MiniLoaderAll.bin", inner, image, "-os_type:androidos", "-storage:EMMC")
    offsets = {"package-file": 0xffffffff, "parameter": 0, "bootloader": 0xffffffff}
    offsets.update({label: region[0] for label, region in regions.items()})
    check_container(image, inputs / "MiniLoaderAll.bin", inner, offsets, inputs)
    outer, unpacked = work / "rkfw-readback", work / "rkaf-readback"
    outer.mkdir()
    unpacked.mkdir()
    run(work / "rkImageMaker", "-unpack", image, outer)
    run(work / "afptool", "-unpack", outer / "firmware.img", unpacked)
    require(sha(outer / "boot.bin") == FACTORY_FILES["MiniLoaderAll.bin"], "RKFW readback loader mismatch")
    hashes = {name: sha(inputs / name) for name in MEMBERS.values()}
    require({p.name: sha(p) for p in unpacked.iterdir()} == hashes, "RKAF readback member mismatch")
    summary = {"firmware": image.name, "firmware_bytes": image.stat().st_size, "firmware_sha256": sha(image),
               "linux_input_sha256": published_sha, "members_sha256": hashes, "fit_components_sha256": components,
               "gpt": [{"number": n, "name": name, "start_lba": start, "sectors": count}
                       for n, (name, (start, count)) in enumerate(regions.items(), 1)],
               "sector_bytes": SECTOR, "uboot_control_bootcmd": BOOT_COMMAND, "root_init": chain,
               "fat_files_sha256": layout["fat_files_sha256"], "tools_sha256": TOOL_HASHES}
    # Publish the image and the matching evidence together after both unpackers succeed.
    ready = work / "ready"
    ready.mkdir()
    image.rename(ready / image.name)
    (ready / "components.json").write_text(json.dumps(summary, indent=2) + "\n")
    shutil.copyfile(inputs / "parameter.txt", ready / "parameter.txt")
    shutil.copyfile(inputs / "package-file", ready / "package-file")
    write_windows_zip(ready)
    os.rename(ready, output)
    return summary


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new directory for the Windows ZIP, update.img and verification data")
    parser.add_argument("--release", type=Path, default=BASE)
    args = parser.parse_args()
    out = args.output.parent.resolve() / args.output.name
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".rk1-firmware-", dir=out.parent) as temp:
        result = build(Path(temp), args.release.resolve(), out)
    print(f"{result['firmware_sha256']}  {out / 'update.img'}")
