#!/usr/bin/env python3
"""Read the RK1 factory update inputs and independently hash both FIT copies."""
import hashlib
import re
import subprocess
import sys
import tempfile
from pathlib import Path

base = Path(sys.argv[1])
fit_path = base / "uboot.img"
fit = fit_path.read_bytes()
if len(fit) != 4 * 1024 ** 2 or fit[:len(fit)//2] != fit[len(fit)//2:]:
    sys.exit("unexpected factory FIT copy layout")

def fdt(*args):
    return subprocess.check_output(["fdtget", *map(str, args)], text=True).strip()

def digest(data):
    return hashlib.sha256(data).hexdigest()

print("Factory package material (SHA-256, bytes, relative name)")
for rel in ["MiniLoaderAll.bin", "package-file", "parameter.txt", "uboot.img",
            "syboot.img", "syboot/boot.dtb", "syboot/boot.bin", "oem.img"]:
    data = (base / rel).read_bytes()
    print(digest(data), len(data), rel)
update_path = base.parent / "evb7/rk3588-sylixos-update.img"
update = update_path.read_bytes()
print("Source update", repr(update[:4]), len(update), digest(update))
for rel in ["package-file", "parameter.txt", "uboot.img", "MiniLoaderAll.bin", "syboot.img", "oem.img"]:
    index = update.find((base / rel).read_bytes())
    if index < 0:
        sys.exit(f"unpacked material differs from original update: {rel}")
    print("  exact file bytes at update offset", index, rel)
print((base / "package-file").read_text(), (base / "parameter.txt").read_text(), sep="\n")
ldr = (base / "MiniLoaderAll.bin").read_bytes()
print("MiniLoader container header", repr(ldr[:4]), "UTF-16LE component names")
for entry in re.findall(rb'(?:[\x20-\x7e]\x00){5,}', ldr[:512]):
    print(" ", entry.decode("utf-16-le"))
print("Two identical 2 MiB FIT slots at file offsets 0 and 0x200000.")
print("FIT default config", fdt(fit_path, "/configurations", "default"))
print("FIT signature properties", fdt("-p", fit_path, "/configurations/conf/signature").split())
for node in fdt("-l", fit_path, "/images").splitlines():
    key = "/images/" + node
    pos, size = [int(fdt("-t", "x", fit_path, key, prop), 16)
                 for prop in ["data-position", "data-size"]]
    expected = bytes(int(x, 16) for x in fdt("-t", "bx", fit_path, key + "/hash", "value").split()).hex()
    payload = fit[pos:pos+size]
    if len(payload) != size or digest(payload) != expected:
        sys.exit(f"FIT hash mismatch: {node}")
    print(node, f"offset={pos:#x}", f"bytes={size}", digest(payload))
    if node == "uboot":
        items = re.findall(rb'[\x20-\x7e]{4,}', payload)
        for line in items:
            if re.match(rb'(bootcmd=|boot_extlinux=|bootdelay=|boot_targets=|boot_prefixes=|kernel_addr_r=|ramdisk_addr_r=|scriptaddr=|fdt_addr_r=|U-Boot 20|sysboot$|booti$)', line):
                print("  ", line.decode())
    if node == "fdt":
        with tempfile.NamedTemporaryFile() as dtb:
            dtb.write(payload)
            dtb.flush()
            print("  U-Boot DT model:", fdt(dtb.name, "/", "model"))
print("Factory OS DT model:", fdt(base / "syboot/boot.dtb", "/", "model"))
