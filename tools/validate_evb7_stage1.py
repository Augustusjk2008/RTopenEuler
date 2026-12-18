#!/usr/bin/env python3
"""Validate the revised RK1 workbook, built DTB, and optionally a staged boot directory."""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
from functools import lru_cache
from pathlib import Path
import subprocess
import sys

from evb7_excel_matrix import OUT, ROOT, bus_binding, read_signals, render

KERNEL = ROOT / "openEuler-RK3588-kernel"
DTB = KERNEL / "arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dtb"


def require(condition, message):
    if not condition:
        raise ValueError(message)


@lru_cache(maxsize=None)
def prop(node, key, fmt="s"):
    result = subprocess.run(["fdtget", "-t", fmt, str(DTB), node, key], capture_output=True, text=True)
    require(result.returncode == 0, f"{node} {key} — {result.stderr.strip()}")
    return result.stdout.strip()


def expect(node, key, value, fmt="s"):
    actual = prop(node, key, fmt)
    require(actual == value, f"{node} {key} — expected {value!r}, got {actual!r}")


def alias(name):
    return prop("/aliases", name)


def handle(node):
    return prop(node, "phandle", "u")


def check_pins(node, family, groups, claimed):
    expect(node, "status", "okay")
    paths = [f"/pinctrl/{family}/{group}" for group in groups]
    actual = set(prop(node, "pinctrl-0", "u").split())
    require(actual == {handle(p) for p in paths}, f"{node} default pinctrl differs from {groups}")
    for path in paths:
        cells = [int(s) for s in prop(path, "rockchip,pins", "u").split()]
        require(len(cells) % 4 == 0, f"{path} incomplete pin tuple")
        for i in range(0, len(cells), 4):
            key = tuple(cells[i:i + 2])
            require(key not in claimed, f"{path} shares {key} with {claimed.get(key)}")
            claimed[key] = path


def check_dtb(rows):
    claimed = {}
    expect("/", "model", "RK3588 EVB7 RK1 openEuler")
    # UART2 M0 is the debug port in the interface requirement; UART0 is a data link.
    expect("/chosen", "stdout-path", "serial2:1500000n8")
    args = prop("/chosen", "bootargs").split()
    require([a for a in args if a.startswith("console=")] == ["console=ttyS2,1500000n8"], "unexpected console")
    require([a for a in args if a.startswith("root=")] == ["root=/dev/mmcblk0p2"], "unexpected root")
    require("rootfstype=ext4" in args and "rootwait" in args, "incomplete eMMC root arguments")
    expect("/fiq-debugger", "status", "disabled")

    workbook_groups = defaultdict(set)
    for signal in rows:
        if signal.kind in ("UART", "I2C", "SPI"):
            controller, group = bus_binding(signal)
            workbook_groups[controller].add(group.replace("_", "-"))
    for n in range(10):
        node = alias(f"serial{n}")
        check_pins(node, f"uart{n}", workbook_groups[f"uart{n}"], claimed)
        if n:
            expect(node, "dma-names", "tx rx")
    for n in (2, 3, 4, 6):
        check_pins(alias(f"i2c{n}"), f"i2c{n}", workbook_groups[f"i2c{n}"], claimed)
    for n, chip_selects in ((0, (0,)), (1, (0, 1))):  # ICM20602; ICM42605, ICM42688
        node = alias(f"spi{n}")
        expect(node, "num-cs", "2", "u")
        expect(node, "assigned-clock-rates", "200000000", "u")
        check_pins(node, f"spi{n}", workbook_groups[f"spi{n}"], claimed)
        children = set(subprocess.run(["fdtget", "-l", str(DTB), node], capture_output=True, text=True,
                                      check=True).stdout.split())
        require(children == {f"spidev@{cs}" for cs in chip_selects}, f"{node} spidev children: {children}")
        for cs in chip_selects:
            expect(f"{node}/spidev@{cs}", "compatible", "rockchip,spidev")
            expect(f"{node}/spidev@{cs}", "reg", str(cs), "u")
            expect(f"{node}/spidev@{cs}", "spi-max-frequency", "10000000", "u")
    # GC41 ESC (CAN0 M0) and BMS (CAN1 M1), the yellow Excel selections.
    for node, family, group in (("/can@fea50000", "can0", "can0m0-pins"), ("/can@fea60000", "can1", "can1m1-pins")):
        expect(node, "compatible", "rockchip,can-2.0")
        expect(node, "assigned-clock-rates", "200000000", "u")
        check_pins(node, family, [group], claimed)
    expect("/can@fea70000", "status", "disabled")
    check_pins(alias("spi2"), "spi2", ["spi2m2-pins", "spi2m2-cs0"], claimed)  # RK806 PMIC

    mmc = alias("mmc0")
    require(mmc == "/mmc@fe2e0000", "mmc0 is not eMMC")
    expect(mmc, "bus-width", "8", "u")
    expect(mmc, "non-removable", "")
    check_pins(mmc, "emmc", [f"emmc-{s}" for s in ("bus8", "clk", "cmd", "data-strobe", "rstnout")], claimed)
    pmic = alias("spi2") + "/rk806single@0/regulators/"
    expect(mmc, "vmmc-supply", handle(pmic + "DCDC_REG8"), "u")
    expect(mmc, "vqmmc-supply", handle(pmic + "DCDC_REG10"), "u")

    for n, reset_pin in ((0, 23), (1, 15)):  # GPIO3_C7, GPIO3_B7
        mac = alias(f"ethernet{n}")
        groups = [f"gmac{n}-{s}" for s in ("miim", "tx-bus2", "rx-bus2", "rgmii-clk", "rgmii-bus", "clkinout")]
        check_pins(mac, f"gmac{n}", groups, claimed)
        phy = mac + "/mdio/ethernet-phy@1"
        expect(mac, "phy-handle", handle(phy), "u")
        expect(mac, "clock_in_out", "input")
        # RGMII clock delays: the PHY adds the receive delay (rgmii-rxid), the
        # MAC delay line the transmit delay. Without tx_delay nothing is sent.
        expect(mac, "phy-mode", "rgmii-rxid")
        expect(mac, "tx_delay", "43", "x")
        expect(phy, "reg", "1", "u")
        expect(phy, "reset-gpios", f"{handle('/pinctrl/gpio@fec40000')} {reset_pin} 1", "u")
        require((3, reset_pin) not in claimed, f"GMAC{n} PHY reset pin already claimed")
        claimed[3, reset_pin] = phy

    for n, addr in enumerate(("0", "4000", "8000", "c000")):
        phy = f"/syscon@{0xfd5d0000 + n * 0x4000:x}/usb2-phy@{addr}"
        port = phy + ("/otg-port" if n < 2 else "/host-port")
        expect(phy, "status", "okay")
        expect(port, "status", "okay")
        if n < 2:
            parent = f"/usbdrd3_{n}"
            dwc = f"{parent}/usb@{0xfc000000 + n * 0x400000:x}"
            ss_phy = f"/phy@{0xfed80000 + n * 0x10000:x}"
            expect(parent, "status", "okay")
            expect(dwc, "status", "okay")
            expect(dwc, "maximum-speed", "super-speed")
            if n == 0:  # image upgrade plus the reserved peripheral
                expect(dwc, "dr_mode", "otg")
                expect(dwc, "extcon", handle(phy), "u")
            else:  # lidar network adapter; no Type-C port controller on the boards
                expect(dwc, "dr_mode", "host")
                require(subprocess.run(["fdtget", str(DTB), dwc, "extcon"], capture_output=True).returncode != 0,
                        f"{dwc} host port must not use OTG extcon")
            expect(ss_phy, "status", "okay")
            expect(ss_phy + "/u3-port", "status", "okay")
            expect(dwc, "phys", f"{handle(port)} {handle(ss_phy + '/u3-port')}", "u")
        else:
            for offset in (0, 0x40000):  # EHCI and OHCI companion for each port
                host = f"/usb@{0xfc800000 + (n - 2) * 0x80000 + offset:x}"
                expect(host, "status", "okay")
                expect(host, "phys", handle(port), "u")
    for node in ("/pcie@fe150000", "/phy@fee80000", "/hdmirx-controller@fdee0000",
                 "/hdmi@fde80000", "/csi2-dphy0", "/usbhost3_0"):
        expect(node, "status", "disabled")
    return len(claimed)


def check_boot(boot_dir):
    entries = {}
    default = None
    current = None
    for line in (boot_dir / "extlinux/extlinux.conf").read_text().splitlines():
        words = line.partition("#")[0].split()
        if not words:
            continue
        key = words[0].lower()
        if key == "default":
            require(len(words) == 2 and default is None, "invalid extlinux default")
            default = words[1]
        elif key == "label":
            require(len(words) == 2 and words[1] not in entries, "invalid extlinux label")
            current = entries[words[1]] = {}
        elif key in ("linux", "kernel", "fdt", "initrd", "append"):
            key = "kernel" if key == "linux" else key
            require(current is not None and key not in current, f"ambiguous extlinux {key}")
            current[key] = words[1:]
    require(entries and (default is None or default in entries), "missing extlinux boot label")
    selected = entries[default or next(iter(entries))]
    files = (("kernel", "Image"), ("fdt", DTB.name))
    if "initrd" in selected:
        files += (("initrd", "initrd.img"),)
    else:
        # Without an initrd the kernel mounts the root file system itself, read-only, so that
        # systemd-fsck-root checks it before systemd-remount-fs makes it writable.
        require(not (boot_dir / "initrd.img").exists(), "initrd.img is staged but not booted")
        append = selected.get("append") or []
        require(append.count("ro") == 1 and "rw" not in append, "no initrd: the kernel must mount root read-only")
    for key, filename in files:
        require(selected.get(key) == ["/" + filename] and (boot_dir / filename).stat().st_size > 0, f"bad {key} entry")
    require((boot_dir / DTB.name).read_bytes() == DTB.read_bytes(), "staged DTB is stale")
    require(selected.get("append") == prop("/chosen", "bootargs").split(), "extlinux differs from compiled /chosen")


def check_kernel_config(path):
    config = dict(line.split("=", 1) for line in path.read_text().splitlines() if line.startswith("CONFIG_"))
    for option in ("CONFIG_SERIAL_8250_NR_UARTS", "CONFIG_SERIAL_8250_RUNTIME_UARTS"):
        require(int(config.get(option, "0")) >= 10, f"{option} must cover all ten UARTs")
    for option in ("SERIAL_8250_CONSOLE", "MMC_BLOCK", "MMC_SDHCI_OF_DWCMSHC", "EXT4_FS"):
        require(config.get("CONFIG_" + option) == "y", f"RK1 boot kernel needs built-in {option}")
    for option in ("SERIAL_8250_DW", "I2C_RK3X", "SPI_ROCKCHIP", "DWMAC_ROCKCHIP", "REALTEK_PHY",
                   "USB_DWC3_DUAL_ROLE", "USB_EHCI_HCD_PLATFORM", "USB_USBNET", "USB_NET_CDCETHER",
                   "CANFD_ROCKCHIP", "CAN_RAW", "SPI_SPIDEV", "I2C_CHARDEV"):
        require(config.get("CONFIG_" + option) in ("y", "m"), f"missing kernel support for {option}")


def main():
    global DTB
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--boot-dir", type=Path, help="also check an RK1 extlinux staging directory")
    parser.add_argument("--kernel-tree", type=Path, default=KERNEL, help="source tree providing the Kbuild target")
    parser.add_argument("--dtb", type=Path, help="compiled RK1 DTB (also accepts a file read back from FAT)")
    parser.add_argument("--kernel-config", type=Path,
                        help="configuration of the kernel used with this DTB")
    args = parser.parse_args()
    dts_source = args.kernel_tree / "arch/arm64/boot/dts/rockchip"
    DTB = args.dtb or dts_source / "rk3588-evb7-openEuler.dtb"
    prop.cache_clear()
    rows = read_signals()
    counts = Counter(row.kind for row in rows)
    expected = {"GMAC": 32, "UART": 20, "SPI": 10, "I2C": 8, "USB": 28, "eMMC": 12}
    require(counts == expected, f"unexpected revised workbook counts: {counts}")
    require(len({row.ball for row in rows}) == len(rows), "duplicate ball in selected functions")
    require(OUT.read_text(encoding="utf-8") == render(rows), "matrix is stale; run evb7_excel_matrix.py")
    require("dtb-$(CONFIG_ARCH_ROCKCHIP) += rk3588-evb7-openEuler.dtb" in (dts_source / "Makefile").read_text(),
            "missing Kbuild target")
    pins = check_dtb(rows)
    check_kernel_config(args.kernel_config or args.kernel_tree / ".config")
    if args.boot_dir:
        check_boot(args.boot_dir)
    print(f"VALIDATION OK: 98 interface signals + 12 eMMC signals, {pins} distinct selected GPIO-bank pins")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as exc:
        sys.exit(f"VALIDATION FAILED: {exc}")
