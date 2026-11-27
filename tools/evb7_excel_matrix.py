#!/usr/bin/env python3
"""Build the RK1 openEuler interface matrix from the revised workbook."""
from __future__ import annotations

import re
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

from openpyxl import load_workbook

ROOT = Path(__file__).resolve().parents[1]
XLSX = ROOT / "board-input/RK3588对外设备树接口表_最终版_电路图冲突标注后修改.xlsx"
OUT = ROOT / "docs/evb7-excel-dts-interface-matrix.md"
COLUMNS = {2: "GMAC", 3: "UART", 4: "SPI", 5: "I2C", 8: "eMMC", 12: "USB"}

# Sheet1 leaves Q76:Q87 blank. These BGA balls come from core schematic PDF p.4.
EMMC_BALLS = {
    "eMMC_D0": "Y33", "eMMC_D1": "W33", "eMMC_D2": "V32", "eMMC_D3": "AA33",
    "eMMC_D4": "Y32", "eMMC_D5": "AA32", "eMMC_D6": "W32", "eMMC_D7": "V33",
    "eMMC_CMD": "W34", "eMMC_CLKOUT": "V34", "eMMC_DATA_STROBE": "Y34", "eMMC_RSTn": "AA34",
}
# Only this green pair has a verified in-scope mux (core p.6 and interface board p.12).
I2C4_PINS = {("I2C4_SDA_M4", "D29"), ("I2C4_SCL_M4", "E29")}


@dataclass(frozen=True)
class Signal:
    kind: str
    name: str
    ball: str
    coord: str
    excel_os: str


def merged_value(ws, row: int, col: int):
    cell = ws.cell(row, col)
    if cell.value is not None:
        return cell.value
    for merged in ws.merged_cells.ranges:
        if merged.min_row <= row <= merged.max_row and merged.min_col <= col <= merged.max_col:
            return ws.cell(merged.min_row, merged.min_col).value
    return None


def read_signals() -> list[Signal]:
    wb = load_workbook(XLSX, data_only=True)
    ws = wb["Sheet1"]
    signals = []
    for row in ws.iter_rows(min_row=2):
        ball = row[16].value
        for col, kind in COLUMNS.items():
            cell = row[col - 1]
            color = cell.fill.fgColor
            if not cell.value or cell.fill.patternType != "solid" or color.type != "rgb":
                continue
            rgb = color.rgb[-6:].upper()
            confirmed_i2c4 = kind == "I2C" and rgb == "92D050" and (cell.value, ball) in I2C4_PINS
            if rgb != "FFFF00" and not confirmed_i2c4:
                continue
            pin = ball or EMMC_BALLS.get(cell.value)
            if not pin:
                raise ValueError(f"{cell.coordinate} ({cell.value}) 缺少球位")
            signals.append(Signal(kind, cell.value, pin, cell.coordinate, merged_value(ws, cell.row, 19) or "未标注"))
    wb.close()
    return signals


def bus_binding(signal: Signal) -> tuple[str, str]:
    match = re.fullmatch(r"(UART|SPI|I2C)(\d+)_(\w+)_M(\d+)", signal.name)
    if not match:
        raise ValueError(f"{signal.coord} 的复用名无法识别：{signal.name}")
    kind, number, func, mux = match.groups()
    controller = f"{kind.lower()}{number}"
    group = "xfer"
    if kind == "SPI":
        group = func.lower() if func.startswith("CS") else "pins"
    return controller, f"{controller}m{mux}_{group}"


def binding(signal: Signal) -> str:
    name = signal.name
    if signal.kind in ("UART", "SPI", "I2C"):
        controller, group = bus_binding(signal)
        return f"&{controller} / {group}"
    if signal.kind == "GMAC":
        controller, func = name.lower().split("_", 1)
        if func == "rstn":
            gpio = {"gmac0": "GPIO3_C7", "gmac1": "GPIO3_B7"}[controller]
            return f"&{controller} / PHY 复位 {gpio} 低有效"
        if func in ("mdc", "mdio"):
            group = "miim"
        elif func == "mclkinout":
            group = "clkinout"
        elif func in ("rxclk", "txclk"):
            group = "rgmii_clk"
        elif func in ("rxd0", "rxd1", "rxdv_crs"):
            group = "rx_bus2"
        elif func in ("txd0", "txd1", "txen"):
            group = "tx_bus2"
        else:
            group = "rgmii_bus"
        return f"&{controller} / {controller}_{group}"
    if signal.kind == "eMMC":
        func = name.removeprefix("eMMC_")
        groups = {"CMD": "cmd", "CLKOUT": "clk", "DATA_STROBE": "data_strobe", "RSTn": "rstnout"}
        return "&sdhci / emmc_" + (groups[func] if func in groups else "bus8")
    port, _, func = name.partition("_")
    if port in ("TYPEC0", "TYPEC1"):
        n = port[-1]
        if func.startswith("SBU"):
            return f"Type-C{n} SBU 辅助线（DP 未纳入数据口验收）"
        phy = f"u2phy{n}_otg" if func.startswith("OTG") else f"usbdp_phy{n}_u3"
        return f"&usbdrd_dwc3_{n} / {phy}"
    if name.startswith("USB20_HOST0_"):
        return "&usb_host0_ehci/ohci / u2phy2_host / U8 / NET2"
    if name.startswith("USB20_HOST1_"):
        return "&usb_host1_ehci/ohci / u2phy3_host / U9 / NET3"
    raise ValueError(f"{signal.coord} 的 USB 信号无法识别：{name}")


def render(signals: list[Signal]) -> str:
    counts = Counter(s.kind for s in signals)
    external = len(signals) - counts["eMMC"]
    lines = [
        "# RK1 单 openEuler 接口矩阵", "",
        f"输入为 `{XLSX.name}` 的 Sheet1。五类接口共 {external} 条，eMMC 启动另计 {counts['eMMC']} 条。",
        "球位和复用按修订表。I²C4 的绿色 M4 两行已经对图确认。eMMC 的球位取自核心板 PDF 第 4 页。",
        "“原表系统”保留工作簿原文。表中所有已启用的控制器均由 RK1 的 openEuler 管理。",
        "", "| 接口 | 信号数 |", "| --- | ---: |",
    ]
    lines.extend(f"| {kind} | {counts[kind]} |" for kind in COLUMNS.values())
    lines += ["", "| 接口 | 信号 | RK3588 球位 | 原表系统 | 配置或接线 | 原表位置 |",
              "| --- | --- | --- | --- | --- | --- |"]
    for s in signals:
        lines.append(f"| {s.kind} | {s.name} | {s.ball} | {s.excel_os} | {binding(s)} | {s.coord} |")
    lines += [
        "", "## 对外连接与启动", "",
        "- UART0 M2（AL29 TX、AL28 RX）经 FPGA 引出 Linux 控制台，1500000 8N1。UART1–9 供业务使用。主板第 2 页的 J56 仍接 UART2 M0。早期固件日志取决于 loader 和 FPGA 的初始化。",
        "- SPI0/1 均使用 M2，分别启用两个原生片选。I²C2/3/4/6 分别使用 M3/M0/M4/M1。具体 SPI 从设备、片选模式和频率由外设资料决定。Linux 5.10 rk3x I²C 驱动使用中断或轮询，I²C DMA 尚未验证。",
        "- USB0/1 是两路 USB 3.0 Type-C OTG 控制器。接口主板第 5 页的 J194 只引出 Type-C1 的 D+/D−。SuperSpeed 对外连接、翻转和角色切换以实装联调为准。",
        "- USB2/3 是两路 USB 2.0 Host。电源板第 4 页的 U8/U9 均为 CH397A，各引出一路 10/100 Mbit/s 以太网，分别对应 NET2/NET3。Linux 按实际 USB 描述符枚举网卡，CDC-ECM 模式使用 cdc_ether。",
        "- RK1 的 GMAC1 经 RTL8211FI 接面板 NET1，GMAC0 经 RTL8211FI 接 RK2 板内互联。各自的 MDIO 地址为 1。参考时钟方向按 PHY CLKOUT 回到 MCLKINOUT 的图纸配置，RGMII 时序需在板上验证。",
        "- CPU 的 MMC0 别名指向 8 位 eMMC。工程镜像布局为 eMMC 第一分区放 boot、第二分区放 ext4 根文件系统。HDMI、PCIe、摄像头和可移除 SD 均未纳入这版外设。",
    ]
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    rows = read_signals()
    OUT.write_text(render(rows), encoding="utf-8")
    print(f"{OUT.name}: {len(rows)} 条启用接口与启动信号")
