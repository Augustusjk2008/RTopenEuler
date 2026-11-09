#!/usr/bin/env python3
from __future__ import annotations

import re
import subprocess
from pathlib import Path

from openpyxl import load_workbook

ROOT = Path(__file__).resolve().parents[1]
XLSX = ROOT / "board-input/RK3588对外设备树接口表_最终版.xlsx"
DTS = ROOT / "openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dts"
DTSI = DTS.with_suffix(".dtsi")
MAKEFILE = DTS.parent / "Makefile"
MATRIX = ROOT / "docs/evb7-excel-dts-interface-matrix.md"
DTB = DTS.with_suffix(".dtb")


def run(*args: str) -> str:
    return subprocess.check_output(args, text=True, stderr=subprocess.STDOUT)


def yellow_count() -> int:
    ws = load_workbook(XLSX, data_only=True).active
    count = 0
    for row in ws.iter_rows(min_row=2):
        for cell in row:
            rgb = cell.fill.fgColor.rgb if cell.fill and cell.fill.fgColor.type == "rgb" else None
            if cell.value is not None and rgb and rgb.upper() in {"FFFFFF00", "00FFFF00"}:
                count += 1
    return count


def check_source() -> list[str]:
    errors: list[str] = []
    text = DTS.read_text() + DTSI.read_text()
    required = [
        "uart3m2_xfer", "can1m1_pins", "gmac0", "gmac1", "hdmi0",
        "hdmirx_ctrler", "pcie30phy", "pcie3x4", "csi2_dphy0", "mipi0_csi2",
        "usbdrd_dwc3_0", "usbdp_phy0", "sdhci", "sdmmc",
    ]
    for item in required:
        if item not in text:
            errors.append(f"missing required DTS token: {item}")
    for bad in ("rk3588j.dtsi", "SYS_STATUS_VIDEO_SVEP", "bootdisk", "kdlog=no", "rfsmap="):
        if bad in text:
            errors.append(f"forbidden token in Linux EVB7 DTS: {bad}")
    if "dtb-$(CONFIG_ARCH_ROCKCHIP) += rk3588-evb7-openEuler.dtb" not in MAKEFILE.read_text():
        errors.append("DTS Makefile target missing")
    return errors


def check_labels() -> list[str]:
    label_text = "\n".join(p.read_text(errors="ignore") for p in (DTS.parent / "rk3588.dtsi", DTS.parent / "rk3588s.dtsi", DTS.parent / "rk3588s-pinctrl.dtsi", DTS.parent / "rk3588-vccio3-pinctrl.dtsi", DTS.parent / "rockchip-pinconf.dtsi", DTS.parent / "rk3588-rk806-single.dtsi"))
    defs = set(re.findall(r"\b([A-Za-z_][\w]*):\s*[\w@.-]+\s*\{", label_text))
    refs = set(re.findall(r"&([A-Za-z_][\w]*)", DTSI.read_text()))
    # Labels introduced inside the board dtsi or standard constants are not
    # expected in the generic SoC files.
    own = set(re.findall(r"\b([A-Za-z_][\w]*):\s*[\w@.-]+\s*\{", DTSI.read_text()))
    ignored = {"pcfg_pull_none", "pcfg_pull_up", "pcfg_pull_down", "pcfg_output_low", "gpio0", "gpio1", "gpio2", "gpio3", "gpio4"}
    missing = sorted((refs - defs - own) - ignored)
    return [f"missing current-kernel label: {x}" for x in missing]


def check_dtb() -> list[str]:
    errors: list[str] = []
    if not DTB.exists():
        return [f"DTB missing: {DTB}"]
    try:
        model = run("fdtget", "-t", "s", str(DTB), "/", "model").strip()
        compatible = run("fdtget", "-t", "s", str(DTB), "/", "compatible")
    except (OSError, subprocess.CalledProcessError) as exc:
        return [f"fdtget failed: {exc}"]
    if model != "RK3588 EVB7 openEuler":
        errors.append(f"unexpected model: {model!r}")
    if "rockchip,rk3588-evb7" not in compatible or "rockchip,rk3588" not in compatible:
        errors.append(f"unexpected compatible: {compatible!r}")
    return errors


def main() -> int:
    errors: list[str] = []
    count = yellow_count()
    print(f"yellow_signals={count}")
    if count != 213:
        errors.append(f"expected 213 yellow signals, got {count}")
    matrix_rows = sum(1 for line in MATRIX.read_text(encoding="utf-8").splitlines() if re.search(r"\| [A-Z]+\d+ \|$", line))
    print(f"matrix_rows={matrix_rows}")
    if matrix_rows != 213:
        errors.append(f"expected 213 matrix rows, got {matrix_rows}")
    errors.extend(check_source())
    errors.extend(check_labels())
    errors.extend(check_dtb())
    if errors:
        print("VALIDATION FAILED")
        print("\n".join(f"- {e}" for e in errors))
        return 1
    print("VALIDATION OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
