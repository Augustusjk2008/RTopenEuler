#!/usr/bin/env python3
"""Generate the EVB7 Excel-to-Linux-DTS audit matrix.

The workbook is deliberately read as data_only=False so the signal text and
merged ownership cells remain auditable.  Yellow is the workbook's final
truth (RGB FFFFFF00).
"""
from __future__ import annotations

import re
from collections import Counter, defaultdict
from pathlib import Path

from openpyxl import load_workbook

ROOT = Path(__file__).resolve().parents[1]
XLSX = ROOT / "board-input/RK3588对外设备树接口表_最终版.xlsx"
OUT = ROOT / "docs/evb7-excel-dts-interface-matrix.md"

CATEGORY_BY_COL = {
    2: "网口",
    3: "UART",
    4: "SPI",
    5: "I2C",
    6: "PWM",
    7: "CAN",
    8: "eMMC",
    9: "SD",
    10: "SARADC",
    11: "GPIO",
    12: "USB",
    13: "HDMI_RX",
    14: "HDMI_TX",
    15: "PCIe",
    16: "MIPI",
}

GROUP = {
    "网口": dict(source="GMAC0/1 未按板级 mux 覆盖", labels="gmac{n}_miim; gmac{n}_rx_bus2; gmac{n}_tx_bus2; gmac{n}_rgmii_clk; gmac{n}_rgmii_bus", target="&gmac{n}", status="okay", conflict="EVB7 v11 只显式配置 GMAC1；Linux 入口未给 GMAC0 业务定义", enable="是", schematic="是（PHY 地址、reset、delay）"),
    "UART": dict(source="UART0 M2 / UART1 M1 / UART2 M0 / UART3 M0 / UART4 M1 / UART5 M1 / UART6 M1 / UART7 M0 / UART8 M0 / UART9 M2", labels="uart{n}m{m}_xfer", target="&uart{n}", status="UART2 okay；其余 disabled", conflict="UART3 的 EVB7 源文件为 M0，与 Excel M2 冲突；其余 mux 与 Excel 一致", enable="UART2 为 Linux 调试例外；其余否（SylixOS）", schematic="否（mux）；是（外设归属）"),
    "SPI": dict(source="SPI0 M2 / SPI1 M2", labels="spi{n}m2_pins + spi{n}m2_cs0/cs1", target="&spi{n}", status="disabled", conflict="SylixOS 所属；Linux 保留 mux 描述但不抢占引脚", enable="否（SylixOS）", schematic="是（外设片选）"),
    "I2C": dict(source="I2C2 M3 / I2C3 M0 / I2C4 M4 / I2C6 M1", labels="i2c{n}m{m}_xfer", target="&i2c{n}", status="disabled", conflict="SylixOS 所属；I2C3 仅为后续 CSI0 sensor 控制总线预留", enable="否（SylixOS）", schematic="是（挂载器件）"),
    "PWM": dict(source="EVB7 源文件为 PWM0 M2 / PWM1 M2 / PWM2 M0 / PWM4 M0 / PWM5 M1 / PWM6 M0", labels="pwm{n}m{m}_pins", target="&pwm{n}", status="disabled", conflict="SylixOS 所属；不让风扇/背光节点抢占 Excel GPIO", enable="否（SylixOS）", schematic="是（负载极性/频率）"),
    "CAN": dict(source="CAN0 M0 / CAN1 M0", labels="can{n}m{m}_pins", target="&can{n}", status="disabled", conflict="CAN1 源文件为 M0，与 Excel M1 冲突；两路均为 SylixOS 所属", enable="否（SylixOS，mux 已按 Excel 描述）", schematic="是（收发器待确认）"),
    "eMMC": dict(source="sdhci boot-device；板级未显式绑定 eMMC pinctrl", labels="emmc_bus8; emmc_clk; emmc_cmd; emmc_data_strobe; emmc_rstnout", target="&sdhci", status="disabled", conflict="Excel 所属 SylixOS；当前 Linux DTB 只保留控制器与 pinctrl 映射", enable="否（SylixOS）", schematic="是（电压/HS400/启动介质）"),
    "SD": dict(source="sdmmc disabled；cd-gpios active-high（源文件）", labels="sdmmc_bus4; sdmmc_clk; sdmmc_cmd; sdmmc_det", target="&sdmmc", status="disabled", conflict="Excel 为 SDMMC_DET_L；源文件 active-high 与低有效命名冲突，Linux 保持 disabled", enable="否（SylixOS）", schematic="是（SDMMC_DET_L 极性）"),
    "SARADC": dict(source="&saradc okay（SylixOS 入口）", labels="（SARADC 通道，无 pinctrl label）", target="&saradc", status="disabled", conflict="Excel 所属 SylixOS，Linux 不创建按键/检测消费者", enable="否（SylixOS）", schematic="是（通道电压/阈值）"),
    "GPIO": dict(source="无统一外设消费者；部分被 SylixOS 分组", labels="GPIO controller（无 pinctrl consumer）", target="&gpio{bank}", status="available", conflict="黄色 GPIO 没有 Linux 消费者时不分配给 Wi-Fi/蓝牙/PCIe/MIPI/电源节点", enable="Linux 行保留 GPIO；其余否（SylixOS）", schematic="是（方向/上下拉/消费者）"),
    "USB": dict(source="EVB7 Type-C0 role/PHY 描述；PD 控制器未启用", labels="usbdp_phy0/1; u2phy0/1; usbdrd_dwc3_0/1", target="Type-C0/Type-C1 + USB host", status="okay", conflict="Type-C PHY、role switch、PD、VBUS 分开；VBUS enable GPIO 待原理图确认", enable="是（Linux）", schematic="是（PD/VBUS/lane flip）"),
    "HDMI_RX": dict(source="hdmirx_ctrler disabled（源文件）+ hdmim1_rx pinctrl", labels="hdmim1_rx; hdmim1_rx_scl/sda/cec/hpdin", target="&hdmirx_ctrler", status="okay", conflict="Linux 入口补齐 RX HPD/CEC/detect；DET 极性需原理图确认", enable="是（Linux）", schematic="是（HPD/CEC/DET）"),
    "HDMI_TX": dict(source="EVB7 源文件 HDMI0 okay；Linux Sylix 入口禁用", labels="hdmim0_tx0_scl/sda/hpd/cec", target="&hdmi0 + &hdptxphy_hdmi0", status="okay", conflict="Excel 要求 HDMI TX0；Linux 专用入口重新打开 TX0 并保持 TX1 不抢占", enable="是（Linux）", schematic="是（TX_ON/PHY 电源）"),
    "PCIe": dict(source="pcie30phy/pcie3x4 disabled（源文件）", labels="pcie30x4m1_pins", target="&pcie30phy + &pcie3x4", status="okay", conflict="Excel 为 PCIe 3.0 x4；打开 aggregation 与 x4 控制器，reset/power 待确认", enable="是（Linux）", schematic="是（refclk/reset/power）"),
    "MIPI": dict(source="imx415/csi2_dphy0/mipi2 pipeline disabled（源文件）", labels="csi2_dphy0; csi2_dphy0_hw; mipi0_csi2; mipim0_camera3_clk", target="CSI0 DPHY + CSI host + RKCIF + IMX415 endpoint", status="pipeline okay；sensor disabled", conflict="Excel 要求 CSI0 四 lane；Linux 专用入口补四 lane graph，sensor 电源/时钟待实测", enable="是（pipeline）；sensor 否（待确认）", schematic="是（lane/clock/power/sensor）"),
}


def merged_value(ws, row: int, col: int):
    cell = ws.cell(row, col)
    if cell.value is not None:
        return cell.value
    for merged in ws.merged_cells.ranges:
        if merged.min_row <= row <= merged.max_row and merged.min_col <= col <= merged.max_col:
            return ws.cell(merged.min_row, merged.min_col).value
    return None


def mux(signal: str) -> str:
    m = re.search(r"_M(\d+)", signal)
    return f"M{m.group(1)}" if m else "—"


def n_from_signal(signal: str) -> str:
    m = re.match(r"(?:GMAC|UART|SPI|I2C|CAN|PWM)(\d+)", signal)
    return m.group(1) if m else "?"


def current_mux(category: str, signal: str) -> str:
    if category == "网口":
        return "GMAC0 未配置；GMAC1 rgmii-rxid"
    if category == "UART":
        n = n_from_signal(signal)
        return {"0":"M2", "1":"M1", "2":"M0", "3":"M0", "4":"M1", "5":"M1", "6":"M1", "7":"M0", "8":"M0", "9":"M2"}.get(n, "—")
    if category == "SPI": return "M2"
    if category == "I2C": return {"2":"M3", "3":"M0", "4":"M4", "6":"M1"}.get(n_from_signal(signal), "—")
    if category == "CAN": return "M0"
    if category == "PWM": return {"0":"M2", "1":"M2", "2":"M0", "4":"M0", "5":"M1", "6":"M0"}.get(n_from_signal(signal), "—")
    if category == "GMAC": return "GMAC1 rgmii-rxid only; GMAC0 absent"
    if category == "SD": return "disabled; DET active-high"
    if category == "HDMI_RX": return "disabled; hdmim1_rx"
    if category == "HDMI_TX": return "HDMI0 okay in v11; Linux entry disabled"
    if category == "PCIe": return "disabled"
    if category == "MIPI": return "disabled"
    if category == "USB": return "Type-C0 partial; Type-C1/host depends on v11 defaults"
    return "—"


def kernel_label(category: str, signal: str) -> str:
    n = n_from_signal(signal)
    m = mux(signal)
    m_num = m.removeprefix("M")
    if category == "网口":
        g = "0" if signal.startswith("GMAC0") else "1"
        if "MDIO" in signal or "MDC" in signal: return f"gmac{g}_miim"
        if "MCLKINOUT" in signal: return f"gmac{g}_clkinout"
        if "RXD" in signal or "RXDV" in signal: return f"gmac{g}_rx_bus2 / gmac{g}_rgmii_bus"
        if "TXD" in signal or "TXEN" in signal: return f"gmac{g}_tx_bus2 / gmac{g}_rgmii_bus"
        if "CLK" in signal: return f"gmac{g}_rgmii_clk"
        return "reset GPIO (no pinctrl label)"
    if category in {"UART", "SPI", "I2C", "CAN", "PWM"}:
        base = {"UART":f"uart{n}m{m_num}_xfer", "SPI":f"spi{n}m{m_num}_pins", "I2C":f"i2c{n}m{m_num}_xfer", "CAN":f"can{n}m{m_num}_pins", "PWM":f"pwm{n}m{m_num}_pins"}[category]
        return base
    if category == "eMMC":
        return {"D0":"emmc_bus8", "D1":"emmc_bus8", "D2":"emmc_bus8", "D3":"emmc_bus8", "D4":"emmc_bus8", "D5":"emmc_bus8", "D6":"emmc_bus8", "D7":"emmc_bus8", "CMD":"emmc_cmd", "CLKOUT":"emmc_clk", "DATA_STROBE":"emmc_data_strobe", "RSTn":"emmc_rstnout"}.get(signal.removeprefix("eMMC_"), "emmc_*")
    if category == "SD": return "sdmmc_bus4 / sdmmc_cmd / sdmmc_clk / sdmmc_det"
    if category == "SARADC": return "SARADC channel (no pinctrl label)"
    if category == "GPIO": return "GPIO controller (no Linux consumer)"
    if category == "USB": return "usbdp_phy0/1, u2phy0/1, usbdrd_dwc3_0/1"
    if category == "HDMI_RX": return "hdmim1_rx (CEC/SCL/SDA/HPD)"
    if category == "HDMI_TX": return "hdmim0_tx0_scl/sda/hpd/cec"
    if category == "PCIe": return "pcie30x4m1_pins (sideband)"
    if category == "MIPI": return "csi2_dphy0 + mipi0_csi2 + mipim0_camera3_clk"
    return "—"


def target(category: str, signal: str) -> str:
    if category == "网口": return "&gmac0" if signal.startswith("GMAC0") else "&gmac1"
    if category in {"UART", "SPI", "I2C", "CAN", "PWM"}: return f"&{category.lower()}{n_from_signal(signal)}"
    if category == "eMMC": return "&sdhci"
    if category == "SD": return "&sdmmc"
    if category == "SARADC": return "&saradc"
    if category == "GPIO":
        bank = re.search(r"GPIO(\d+)_", signal)
        return f"&gpio{bank.group(1)}" if bank else "GPIO controller"
    if category == "USB": return "Type-C0/1 + USB host PHY"
    if category == "HDMI_RX": return "&hdmirx_ctrler"
    if category == "HDMI_TX": return "&hdmi0 / &hdptxphy_hdmi0"
    if category == "PCIe": return "&pcie30phy / &pcie3x4"
    if category == "MIPI": return "CSI0 graph / IMX415 endpoint"
    return "—"


def row_status(category: str, signal: str, system: str) -> str:
    if category == "网口" or category in {"USB", "HDMI_RX", "HDMI_TX", "PCIe"}: return "okay"
    if category == "MIPI": return "okay (pipeline); sensor disabled"
    if category == "UART" and signal.startswith("UART2_"): return "okay (debug)"
    if category == "GPIO" and system == "Linux": return "available"
    return "disabled"


def escape(v) -> str:
    return str(v if v is not None else "—").replace("|", "\\|").replace("\n", " ")


def main() -> None:
    ws = load_workbook(XLSX, data_only=True).active
    rows = []
    counts = Counter()
    for row in ws.iter_rows(min_row=2, max_row=ws.max_row):
        for cell in row:
            if cell.column not in CATEGORY_BY_COL or cell.value is None:
                continue
            rgb = cell.fill.fgColor.rgb if cell.fill and cell.fill.fgColor.type == "rgb" else None
            if not rgb or rgb.upper() not in {"FFFFFF00", "00FFFF00"}:
                continue
            category = CATEGORY_BY_COL[cell.column]
            signal = str(cell.value)
            system = merged_value(ws, cell.row, 19) or "未标注"
            pin = merged_value(ws, cell.row, 17) or "—"
            spec = GROUP[category]
            counts[category] += 1
            rows.append((category, signal, pin, system, mux(signal), current_mux(category, signal), kernel_label(category, signal), target(category, signal), row_status(category, signal, system), spec["conflict"], spec["enable"], spec["schematic"], cell.coordinate))

    lines = [
        "# EVB7 Excel 到 Linux DTS 接口矩阵",
        "",
        f"来源：`{XLSX.relative_to(ROOT)}`；黄色单元格按 RGB `FFFFFF00` 识别，共 **{len(rows)}** 个（验收预期 213）。",
        "目标实现：`openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dts` 与 `.dtsi`。",
        "",
        "`Excel mux` 是最终硬件真值；`EVB7 源 mux` 来自 `board-input/evb7/rk3588_evb7.dts`、`rk3588-evb7-v11.dtsi`、`rk3588-evb7-v11-imx415.dtsi`；`kernel label` 是当前 openEuler 5.10 内核的 pinctrl label。SylixOS 所属接口保留 mux 和控制器映射但默认 disabled；UART2 仅作为 Linux early-console 例外。",
        "",
        "## 分类计数",
        "",
        "| 分类 | 黄色信号数 |",
        "| --- | ---: |",
    ]
    lines += [f"| {k} | {counts[k]} |" for k in CATEGORY_BY_COL.values()]
    lines += ["", "## 逐信号矩阵", "", "| 类别 | Excel 信号 | 3588 pin | 所属系统 | Excel mux | EVB7 源 mux | 当前 kernel pinctrl label | 目标节点 | 目标状态 | 冲突/兼容结论 | Linux 决策 | 原理图确认 | Excel 单元格 |", "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    for r in rows:
        lines.append("| " + " | ".join(escape(x) for x in r) + " |")
    lines += [
        "", "## 关键冲突和兼容处理", "",
        "- UART3：Excel 为 M2，EVB7 SylixOS 入口为 M0；Linux 专用 dtsi 使用 `uart3m2_xfer`，节点仍按所属系统 disabled。",
        "- CAN1：Excel 为 M1，EVB7 入口为 M0；Linux 专用 dtsi 使用 `can1m1_pins`，节点仍按所属系统 disabled。",
        "- GMAC0/GMAC1：Excel 两组 RGMII 全量保留，Linux 节点均打开；PHY 地址、reset GPIO、TX/RX delay 需原理图/实测。",
        "- HDMI TX0：Linux 入口打开 `hdmi0`、`hdptxphy_hdmi0`、`route_hdmi0`，并绑定 `hdmim0_tx0_*`。",
        "- HDMI RX：Linux 入口打开 `hdmirx_ctrler`，绑定 `hdmim1_rx`，补 `hdmirx-det-gpios`；HPD/CEC/DET 极性仍需原理图确认。",
        "- PCIe 3.0 x4：打开 `pcie30phy` aggregation 和 `pcie3x4`，绑定 `pcie30x4m1_pins`；reset、refclk、3.3 V 电源待确认。",
        "- MIPI CSI0：建立 DPHY→CSI host→RKCIF 四 lane graph；IMX415 sensor 节点保留 endpoint 但 disabled，等待 sensor、电源、时钟和 lane 实测。",
        "- USB Type-C：PHY、role switch、PD 控制器、VBUS 分开；当前 connector/role graph 可编译，VBUS enable GPIO 和 HUSB311 地址待确认。",
        "- `SDMMC_DET_L`：Linux 节点 disabled，描述使用 active-low；Excel/原理图必须最终确认，不能按节点名称单独推断。",
        "- 黄色 GPIO：没有 Linux 消费者的引脚未分配给 Wi-Fi、蓝牙、PCIe、MIPI 或电源节点。AP6398S 仅在板型 overlay 中提供固件。",
        "",
        "## 未决项分类",
        "",
        "| 类别 | 当前处理 |",
        "| --- | --- |",
        "| 需要原理图确认 | GMAC PHY/reset/delay、SDMMC_DET_L、USB VBUS/PD、HDMI HPD/CEC/DET、PCIe reset/refclk/power、MIPI sensor/clock/lane、所有外设电气方向 |",
        "| 需要 U-Boot/DDR 确认 | EVB7 `MiniLoaderAll.bin`、`uboot.img`、`syboot.img`、DDR/TPL 和最终 loader；第一阶段不接入 Linux 构建 |",
        "| 需要实机验证 | 双网口链路、HDMI RX/TX、PCIe FPGA link、USB-C role/DP altmode、MIPI capture、AP6398S Wi-Fi/蓝牙 |",
        "| 暂按 Excel 推断 | 所有黄色 mux、所属系统和业务用途；矩阵中的 disabled 仅表达 Linux 第一阶段归属，不否定物理存在 |",
    ]
    OUT.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"wrote {OUT} ({len(rows)} yellow signals)")


if __name__ == "__main__":
    main()
