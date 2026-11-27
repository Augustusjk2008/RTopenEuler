#!/usr/bin/env python3
"""Exercise RK1 release rejection paths on isolated copies of the workspace evidence."""
import argparse
import gzip
from pathlib import Path
import shutil
import subprocess
import tempfile

from evb7_excel_matrix import ROOT
from rk1_userspace import Ext4, check_initrd, check_program
from validate_rk1_release import DRIVERS, DTB_NAME, check_config, check_driver, check_image, check_module, partitions


def reject(label, message, function, *args):
    try:
        function(*args)
    except ValueError as exc:
        if message not in str(exc):
            raise AssertionError(f"{label}: unexpected rejection {exc}") from exc
        print(f"REJECT {label} — {exc}")
        return
    raise AssertionError(f"{label} incorrectly passed acceptance")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel-out", type=Path, help="also substitute the BSP non-RT config in a copy of this Image")
    parser.add_argument("--kernel-tree", type=Path)
    args = parser.parse_args()
    bsp = ROOT / "openEuler-RK3588-kernel"
    old_rt = ROOT / "openEuler-RK3588-rt-kernel"
    build = ROOT / "openeuler-sbc-sig/scripts/build"
    old_boot = build / "evb7-openEuler-boot"
    release = "5.10.0-rk1-rt62"
    with tempfile.TemporaryDirectory(prefix="rk1-controls-") as tmp:
        tmp = Path(tmp)
        print("PASS reference rootfs init chain", check_program(Ext4(build / "rootfs.img").entry, "/sbin/init"))
        shutil.copyfile(old_boot / "initrd.img", tmp / "initrd.img")
        reject("host initrd", "AArch64 ELF, e_machine=62", check_initrd, tmp / "initrd.img")
        old_config = (bsp / ".config").read_bytes()
        reject("non-RT BSP config", "CONFIG_PREEMPT_RT=y", check_config, old_config)
        if args.kernel_out:
            release = (args.kernel_out / "include/config/kernel.release").read_text().strip()
            image = (args.kernel_out / "arch/arm64/boot/Image").read_bytes()
            start = image.index(b"IKCFG_ST\x1f\x8b") + 8
            end = image.index(b"IKCFG_ED", start)
            (tmp / "Image").write_bytes(image[:start] + gzip.compress(old_config, mtime=0) + image[end:])
            (tmp / ".config").write_bytes(old_config)
            reject("non-RT embedded config", "CONFIG_PREEMPT_RT=y", check_image,
                   tmp / "Image", args.kernel_tree or bsp, tmp / ".config", release)

        source = "drivers/mmc/host/sdhci-of-dwcmshc.c"
        dest = tmp / source
        dest.parent.mkdir(parents=True)
        shutil.copyfile(old_rt / source, dest)
        reject("old eMMC match table", "missing OF match rockchip,rk3588-dwcmshc", check_driver,
               tmp, source, DRIVERS[source])
        module = next(old_rt.rglob("*.ko"))
        shutil.copyfile(module, tmp / module.name)
        reject("foreign module", "vermagic differs", check_module, tmp / module.name, release)

        stage = tmp / "boot"
        (stage / "extlinux").mkdir(parents=True)
        for name in ("Image", "initrd.img", DTB_NAME):
            (stage / name).symlink_to(old_boot / name)
        good = (old_boot / "extlinux/extlinux.conf").read_text()
        bad = good.replace("label openEuler", "label stale").replace("console=ttyS0", "console=ttyS2")
        (stage / "extlinux/extlinux.conf").write_text("default stale\n" + good + "\n" + bad)
        result = subprocess.run(["python3", str(ROOT / "tools/validate_evb7_stage1.py"), "--boot-dir", str(stage)],
                                capture_output=True, text=True)
        if result.returncode != 1 or "extlinux differs" not in result.stderr:
            raise AssertionError(f"unexpected extlinux result {result.returncode}: {result.stderr}")
        print("REJECT selected ttyS2 label —", result.stderr.strip())

        disk = tmp / "gpt.img"
        with disk.open("wb") as stream:
            stream.truncate(32 * 1024 * 1024)
        subprocess.run(["sgdisk", "-o", "-n", "1:16384:32767", "-n", "2:32768:0", str(disk)],
                       check=True, stdout=subprocess.DEVNULL)
        partitions(disk)
        with disk.open("r+b") as stream:
            stream.seek(-512 + 16, 2)
            value = stream.read(1)[0]
            stream.seek(-1, 1)
            stream.write(bytes([value ^ 1]))
        reject("backup GPT CRC", "GPT header CRC", partitions, disk)
    print("PASS isolated controls")


if __name__ == "__main__":
    main()
