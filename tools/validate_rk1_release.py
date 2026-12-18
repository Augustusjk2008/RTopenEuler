#!/usr/bin/env python3
"""Read back a complete RK1 GPT image and match its contents to one kernel build."""
import argparse
from dataclasses import dataclass
import gzip
import hashlib
import json
from pathlib import Path
import re
import stat
import struct
import subprocess
import sys
import tempfile
import uuid
import zlib

from rk1_userspace import Ext4, check_initrd, check_program, debugfs, elf_interpreter, quoted, require, resolve, unpack

DTB_NAME = "rk3588-evb7-openEuler.dtb"
SECTOR = 512
DRIVERS = {
    "drivers/mmc/host/sdhci-of-dwcmshc.c": "rockchip,rk3588-dwcmshc",
    "drivers/mfd/rk806-spi.c": "rockchip,rk806",
    "drivers/pinctrl/pinctrl-rockchip.c": "rockchip,rk3588-pinctrl",
    "drivers/clk/rockchip/clk-rk3588.c": "rockchip,rk3588-cru",
    "drivers/soc/rockchip/pm_domains.c": "rockchip,rk3588-power-controller",
    "drivers/spi/spi-rockchip.c": "rockchip,rk3066-spi",
}


def sha(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def check_config(config):
    options = dict(line.split("=", 1) for line in config.decode().splitlines() if line.startswith("CONFIG_"))
    for key in ("ARM64", "PREEMPT_RT", "HIGH_RES_TIMERS", "HZ_1000", "IKCONFIG", "BLK_DEV_INITRD", "MODULES",
                "ARCH_ROCKCHIP", "MMC", "MMC_BLOCK", "MMC_SDHCI", "MMC_SDHCI_PLTFM", "MMC_SDHCI_OF_DWCMSHC",
                "EFI_PARTITION", "EXT4_FS", "SERIAL_8250", "SERIAL_8250_CONSOLE", "SERIAL_8250_DW",
                "SPI", "SPI_ROCKCHIP", "MFD_RK806", "MFD_RK806_SPI", "REGULATOR_RK806", "REGULATOR_FIXED_VOLTAGE",
                "PINCTRL_ROCKCHIP", "CLK_RK3588", "ROCKCHIP_PM_DOMAINS", "DEVTMPFS"):
        require(options.get("CONFIG_" + key) == "y", f"release needs CONFIG_{key}=y")
    require(options.get("CONFIG_HZ") == "1000", "release needs CONFIG_HZ=1000")
    for key in ("USB_OHCI_HCD_PLATFORM", "USB_XHCI_PLATFORM", "PHY_ROCKCHIP_INNO_USB2", "PHY_ROCKCHIP_USBDP",
                "SERIAL_8250_DMA", "PL330_DMA", "I2C_RK3X", "DWMAC_ROCKCHIP"):
        require(options.get("CONFIG_" + key) in ("y", "m"), f"release needs CONFIG_{key}")
    return options


def check_driver(tree, source, compatible):
    code = re.sub(r"/\*.*?\*/|//[^\n]*", "", (tree / source).read_text(), flags=re.S)
    tables = re.findall(r"struct\s+of_device_id\s+\w+\s*\[\s*\]\s*=\s*\{(.*?)\n\};", code, re.S)
    pattern = r'\.compatible\s*=\s*"' + re.escape(compatible) + '"'
    require(any(re.search(pattern, table) for table in tables), f"{source}: missing OF match {compatible}")


def check_image(path, tree, config, release):
    image = path.read_bytes()
    require(len(image) >= 64 and image[56:60] == b"ARM\x64", "invalid arm64 Image magic")
    size, flags = struct.unpack_from("<QQ", image, 16)
    require(size and not flags & 1, "invalid little-endian arm64 Image header")
    found = re.findall(rb"Linux version ([^\s\x00]+) \(", image)
    require(found and set(found) == {release.encode()}, f"Image kernel release {found!r} differs from {release}")
    start = image.find(b"IKCFG_ST\x1f\x8b")
    end = image.find(b"IKCFG_ED", start + 8)
    require(0 <= start < end, "Image has no embedded IKCONFIG")
    embedded = gzip.decompress(image[start + 8:end])
    options = check_config(embedded)
    require(embedded == config.read_bytes(), "Image embedded config differs from release .config")
    for source, compatible in DRIVERS.items():
        check_driver(tree, source, compatible)
        require(compatible.encode() + b"\0" in image, f"built-in Image lacks {compatible}")
    gmac_source = "drivers/net/ethernet/stmicro/stmmac/dwmac-rk.c"
    check_driver(tree, gmac_source, "rockchip,rk3588-gmac")
    if options["CONFIG_DWMAC_ROCKCHIP"] == "y":
        require(b"rockchip,rk3588-gmac\0" in image, "built-in Image lacks RK3588 GMAC")
    for source in ("drivers/mfd/rk806-core.c", "drivers/regulator/rk806-regulator.c"):
        require('"rk806-regulator"' in (tree / source).read_text(), f"{source}: RK806 regulator binding missing")
    require(b"rk806-regulator\0" in image, "built-in Image lacks RK806 regulator")
    return {"kernelrelease": release, "embedded_config_sha256": hashlib.sha256(embedded).hexdigest(),
            "image_header_size": size, "built_in_matches": list(DRIVERS.values())}


def module_files(directory):
    return {p.relative_to(directory).as_posix(): p for p in directory.rglob("*")
            if re.search(r"\.ko(?:\.(?:gz|xz|zst))?$", p.name)}


def read_module_tree(image, directory, dest):
    """Copy module bytes only. debugfs rdump tries to chown even for read-only inspection."""
    dest.mkdir()
    listing = debugfs(image, "ls -p " + quoted(directory)).decode()
    for line in listing.splitlines():
        if not line:
            continue
        fields = line.split("/")
        inode, mode, name, size = fields[1], int(fields[2], 8), fields[5], fields[6]
        if inode == "0" or name in (".", ".."):
            continue
        require(name and "/" not in name, "unexpected ext4 directory entry")
        source = directory + "/" + name
        if stat.S_ISDIR(mode):
            read_module_tree(image, source, dest / name)
        elif stat.S_ISREG(mode):
            data = debugfs(image, "cat " + quoted(source))
            require(len(data) == int(size), f"short module or index read at {source}")
            (dest / name).write_bytes(data)
        else:
            require(stat.S_ISLNK(mode) and name in ("build", "source"), f"unexpected object in module tree {source}")


def check_module(path, release):
    require(path.is_file() and not path.is_symlink(), f"missing module file {path}")
    data = unpack(path.read_bytes())
    elf_interpreter(data, str(path))
    magic = re.search(rb"(?:^|\x00)vermagic=([^\x00]+)\x00", data)
    require(magic and magic[1].split()[0] == release.encode(), f"{path.name}: vermagic differs from {release}")
    return magic[1].decode().strip()


def check_modules(installed, reference, release):
    files = module_files(installed)
    sources = module_files(reference)
    require(files and files.keys() == sources.keys(), "installed module set differs from kernel staging")
    index_names = ("modules.dep", "modules.dep.bin", "modules.alias", "modules.alias.bin", "modules.builtin",
                   "modules.builtin.modinfo", "modules.builtin.bin", "modules.order")
    for index in index_names:
        require((installed / index).is_file() and sha(installed / index) == sha(reference / index),
                f"installed index {index} differs from kernel staging")
    deps = set()
    for line in (installed / "modules.dep").read_text().splitlines():
        name, colon, dependencies = line.partition(":")
        require(colon and name in files and name not in deps, f"invalid modules.dep entry {name}")
        require(all(dep in files for dep in dependencies.split()), f"unresolved module dependency for {name}")
        deps.add(name)
    require(deps == files.keys(), "modules.dep does not cover installed modules")
    magics = set()
    for name, path in files.items():
        magics.add(check_module(path, release))
        require(sha(path) == sha(sources[name]), f"{name}: installed bytes differ from staged module")
    require(len(magics) == 1, "inconsistent module vermagic within release")
    return {"count": len(files), "vermagic": magics.pop()}


@dataclass
class Partition:
    start: int
    end: int
    guid: str
    name: str


def gpt_header(disk, lba, last):
    disk.seek(lba * SECTOR)
    block = bytearray(disk.read(SECTOR))
    require(block[:8] == b"EFI PART", f"GPT signature at LBA {lba}")
    version, size, checksum = struct.unpack_from("<III", block, 8)
    require(version == 0x10000 and 92 <= size <= SECTOR, f"GPT header format at {lba}")
    block[16:20] = bytes(4)
    require(zlib.crc32(block[:size]) == checksum, f"GPT header CRC at LBA {lba}")
    current, other, first, end = struct.unpack_from("<QQQQ", block, 24)
    require(current == lba and other == (last if lba == 1 else 1), f"GPT backup pointer at LBA {lba}")
    entry_lba, count, stride, crc = struct.unpack_from("<QIII", block, 72)
    sectors = (count * stride + SECTOR - 1) // SECTOR
    require(2 <= count and stride >= 128 and 2 <= first <= end < last, "GPT entry geometry")
    if lba == 1:
        require(2 <= entry_lba and entry_lba + sectors <= first, "primary GPT overlaps usable LBAs")
    else:
        require(end < entry_lba and entry_lba + sectors <= last, "backup GPT overlaps usable LBAs")
    disk.seek(entry_lba * SECTOR)
    entries = disk.read(count * stride)
    require(len(entries) == count * stride and zlib.crc32(entries) == crc, f"GPT partition table CRC at LBA {lba}")
    return first, end, bytes(block[56:72]), stride, entries


def partitions(raw):
    length = raw.stat().st_size
    require(length >= 68 * SECTOR and length % SECTOR == 0, "invalid disk sector count")
    last = length // SECTOR - 1
    with raw.open("rb") as disk:
        mbr = disk.read(SECTOR)
        require(mbr[510:512] == b"\x55\xaa" and mbr[450] == 0xee, "missing protective MBR")
        primary = gpt_header(disk, 1, last)
        require(primary == gpt_header(disk, last, last), "primary and backup GPT differ")
    first, end, _, stride, table = primary
    parts = []
    for index in range(0, len(table), stride):
        entry = table[index:index + stride]
        if entry[:16] == bytes(16):
            continue
        require(index == len(parts) * stride, "boot/root partitions must be GPT entries 1 and 2")
        start, stop = struct.unpack_from("<QQ", entry, 32)
        require(first <= start <= stop <= end and (not parts or parts[-1].end < start), "invalid partition bounds")
        parts.append(Partition(start, stop, str(uuid.UUID(bytes_le=entry[16:32])),
                               entry[56:128].decode("utf-16le").rstrip("\0")))
    require(len(parts) == 2, "expected two GPT partitions")
    # Factory parameter.txt reserves sectors 0x2000..0x3fff for RK1 U-Boot.
    require(parts[0].start >= 0x4000, "boot partition overlaps factory U-Boot")
    require(parts[0].guid != parts[1].guid, "duplicate GPT partition UUID")
    return parts


def extract_partition(raw, partition, path):
    subprocess.run(["dd", f"if={raw}", f"of={path}", "bs=4M", "iflag=skip_bytes,count_bytes", "conv=sparse",
                    f"skip={partition.start * SECTOR}", f"count={(partition.end - partition.start + 1) * SECTOR}",
                    "status=none"], check=True)
    result = subprocess.check_output(["blkid", "-p", "-o", "export", str(path)], text=True)
    return dict(line.split("=", 1) for line in result.splitlines() if "=" in line)


def check_fstab(data, parts, metadata, root_fsck=False):
    """With root_fsck, / must be checked first (pass 1) and remounted read-write: images that boot
    without an initrd have the kernel mount / read-only for systemd-fsck-root."""
    rows = [line.partition("#")[0].split() for line in data.decode().splitlines()]
    for n, (mount, kind) in enumerate((("/boot", "vfat"), ("/", "ext4")), 1):
        entries = [r for r in rows if len(r) >= 4 and r[1] == mount]
        require(len(entries) == 1 and entries[0][2] == kind, f"fstab {mount} must have one {kind} entry")
        part, fs = parts[n - 1], metadata[n - 1]
        sources = {f"/dev/mmcblk0p{n}", "PARTUUID=" + part.guid}
        if part.name:
            sources.add("PARTLABEL=" + part.name)
        for field in ("UUID", "LABEL"):
            if fs.get(field):
                sources.add(f"{field}={fs[field]}")
        require(entries[0][0] in sources, f"fstab {mount} source {entries[0][0]} is absent from disk")
    if root_fsck:
        root = [r for r in rows if len(r) >= 4 and r[1] == "/"][0]
        require("ro" not in root[3].split(","), "fstab keeps / read-only")
        require(len(root) == 6 and root[5] == "1", "fstab must check / first (pass 1)")


def validate(args, scratch):
    from rk1_pin_evidence import verify_pins

    raw = args.disk
    require(stat.S_ISREG(raw.stat().st_mode), "--disk must be a regular image file")
    digest = sha(raw)
    if args.sha256sums:
        hashes = [line.split(maxsplit=1) for line in args.sha256sums.read_text().splitlines()]
        matches = [h for h, name in hashes if name.lstrip("*") in (raw.name, "./" + raw.name)]
        require(matches == [digest], "release disk SHA256SUMS mismatch")
    if raw.suffix == ".xz":
        raw = scratch / "disk.raw"
        with raw.open("xb") as out:
            subprocess.run(["xz", "-dc", "--", str(args.disk)], check=True, stdout=out)
    parts = partitions(raw)
    fat, root = scratch / "boot.fat", scratch / "root.ext4"
    metadata = [extract_partition(raw, p, path) for p, path in zip(parts, (fat, root))]
    require([d["TYPE"] for d in metadata] == ["vfat", "ext4"], "expected FAT boot then ext4 rootfs")
    subprocess.run(["fsck.fat", "-n", str(fat)], check=True)
    subprocess.run(["e2fsck", "-fn", str(root)], check=True)
    boot = scratch / "boot"
    (boot / "extlinux").mkdir(parents=True)
    # Releases up to 20261208-2102 boot through an initrd (--initrd); later ones boot without one.
    names = ["Image", DTB_NAME, "extlinux/extlinux.conf"] + (["initrd.img"] if args.initrd else [])
    listing = subprocess.run(["mdir", "-/", "-b", "-i", str(fat), "::"], check=True, stdout=subprocess.PIPE,
                             text=True).stdout.split()
    on_fat = sorted(n.removeprefix("::/") for n in listing if not n.endswith("/"))
    require(on_fat == sorted(names), f"boot partition holds {on_fat}, expected {sorted(names)}")
    for name in names:
        subprocess.run(["mcopy", "-i", str(fat), "::/" + name, str(boot / name)], check=True)
    inputs = (("Image", args.image), (DTB_NAME, args.dtb)) + ((("initrd.img", args.initrd),) if args.initrd else ())
    for name, source in inputs:
        require(sha(boot / name) == sha(source), f"on-disk {name} differs from selected input")
    config = args.kernel_out / ".config"
    release = (args.kernel_out / "include/config/kernel.release").read_text().strip()
    require(re.fullmatch(r"5\.10\.0[-+.a-zA-Z0-9_]*", release), f"unexpected RK1 kernelrelease {release!r}")
    kernel = check_image(boot / "Image", args.kernel_tree, config, release)
    subprocess.run([sys.executable, str(Path(__file__).with_name("validate_evb7_stage1.py")),
                    "--dtb", str(boot / DTB_NAME), "--kernel-tree", str(args.kernel_tree),
                    "--kernel-config", str(config), "--boot-dir", str(boot)], check=True)
    pin_count = verify_pins(args.schematics, boot / DTB_NAME)
    initrd = check_initrd(boot / "initrd.img", release) if args.initrd else None
    fs = Ext4(root)
    root_chain = check_program(fs.entry, "/sbin/init")
    require(resolve(fs.entry, "/etc/rk1/kernelrelease")[2] == (release + "\n").encode(), "rootfs release marker mismatch")
    os_release = resolve(fs.entry, "/etc/os-release")[2].decode()
    require(re.search(r'^ID="?openEuler"?$', os_release, re.M | re.I) and "22.03" in os_release
            and "LTS-SP3" in os_release, "rootfs is not openEuler 22.03 LTS SP3")
    check_fstab(resolve(fs.entry, "/etc/fstab")[2], parts, metadata, root_fsck=not args.initrd)
    moddir = resolve(fs.entry, "/lib/modules")[0]
    listing = debugfs(root, "ls -p " + quoted(moddir)).decode().splitlines()
    versions = [line.split("/")[5] for line in listing if line and line.split("/")[5] not in (".", "..")]
    require(versions == [release], f"rootfs module releases {versions} differ from {release}")
    readback = scratch / "modules"
    read_module_tree(root, moddir + "/" + release, readback)
    reference = args.modules_root / "lib/modules" / release
    if not reference.is_dir():
        reference = args.modules_root / "usr/lib/modules" / release
    modules = check_modules(readback, reference, release)
    return {"disk_sha256": digest, "disk_bytes": args.disk.stat().st_size, "raw_bytes": raw.stat().st_size,
            "partitions": [vars(p) | {"filesystem": d["TYPE"]} for p, d in zip(parts, metadata)],
            "boot_sha256": {p.relative_to(boot).as_posix(): sha(p) for p in boot.rglob("*") if p.is_file()},
            "kernel": kernel, "initrd": initrd, "root_init_chain": root_chain, "modules": modules,
            "verified_schematic_balls": pin_count}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("kernel-tree", "kernel-out", "modules-root", "image", "dtb", "disk", "schematics"):
        parser.add_argument("--" + flag, type=Path, required=True)
    parser.add_argument("--initrd", type=Path, help="the initrd of releases that boot through one (up to 20261208-2102)")
    parser.add_argument("--sha256sums", type=Path, help="also verify the compressed disk against the release manifest")
    parser.add_argument("--scratch-dir", type=Path, help="parent for temporary read-only inspection copies")
    parser.add_argument("--json", type=Path, help="write machine-readable evidence after every check passes")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="rk1-readback-", dir=args.scratch_dir) as tmp:
        result = validate(args, Path(tmp))
    report = json.dumps(result, indent=2, ensure_ascii=False) + "\n"
    if args.json:
        args.json.write_text(report)
    print(report, end="")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, EOFError, struct.error, subprocess.CalledProcessError) as error:
        sys.exit(f"RK1 RELEASE FAILED: {error}")
