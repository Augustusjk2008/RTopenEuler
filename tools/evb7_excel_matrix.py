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
        "# RK1 接口与芯片引脚对照表", "",
        "**文档目的**　根据原理图和 Excel，查出一根信号线接到芯片哪里，以及 Linux 应使用哪一组引脚。", "",
        "**适用读者**　负责板卡接线、硬件配置和台架测试的人员。", "",
        "**所属部门（项目分工）**　内核与实时移植组维护板级配置。硬件和 FPGA 联调人员核对实际接线。", "",
        f"**主要内容**　列出 {external} 条接口信号和 {counts['eMMC']} 条板载存储信号，"
        "并说明调试口、网口和启动存储接到哪里。", "",
        "## 怎样查一根线", "",
        "以 UART0 的发送线为例。Excel 的 `C34` 写着 `UART0_TX_M2`。"
        "`TX` 表示从芯片发出，`AL29` 是芯片底面焊球的位置。"
        "`M2` 是这组引脚的选择编号，对应 Linux 硬件配置（设备树）里的 `&uart0 / uart0m2_xfer`。"
        "下一行 `C35` 是接收线 `RX`，球位为 `AL28`。两根线经过可编程逻辑芯片（FPGA）后才到实际接线处。", "",
        f"数据来自 `{XLSX.name}` 的 `Sheet1`。“原表系统”照录工作簿，"
        "本版启用的控制器统一由 RK1 的 openEuler 管理。表中选用黄色信号，"
        "另计已经沿 U24 电平转换芯片对图确认的两条绿色 I²C4 信号。"
        "Excel 的 12 个 eMMC 球位留空，对照表从核心板原理图第 4 页补齐。", "",
        "## 到板上哪里找", "",
        "| 接口 | 实际接线或使用方法 |", "| --- | --- |",
        "| 串口 UART | 按接口需求，Linux 调试口用 UART2 M0（`ttyS2`），即主板图第 2 页 J56 上的 `UART2_*_M0_DEBUG`，"
        "速率 1500000，8 位数据、无校验、1 位停止位（8N1）。其余九路经 FPGA 引出供业务设备使用，"
        "YF3.5、YF4.0 的 UART0 接数传。最早的开机日志从哪里输出还要看启动固件和 FPGA。 |",
        "| 器件总线 SPI、I²C | SPI0、SPI1 都选 M2，每组有两根片选线，用于指定本次通信的器件。"
        "惯性测量单元由应用通过 spidev 访问：SPI0 CS0 接主 IMU ICM20602（`/dev/spidev0.0`），"
        "SPI1 CS0、CS1 接从 IMU ICM42605、ICM42688（`/dev/spidev1.0`、`/dev/spidev1.1`）。"
        "设备树把三个设备的最高速率设为 10 MHz，这也是 spidev 的默认传输速率，应用按器件手册设置模式和更低的速率。"
        "I²C2、3、4、6 分别选 M3、M0、M4、M1。"
        "现有 rk3x I²C 驱动靠中断通知或主动查询来收发数据。由控制器直接搬运数据（DMA）这一项尚无 I²C 实测结果。 |",
        "| USB0、USB1 | 两路 USB 3.0 Type-C 控制器。USB0 保持主机/设备双角色，用于升级和预留外设。"
        "USB1 接激光雷达网口，固定为主机。主板图第 5 页的 J194 只画出 USB1 的 D+/D− 两根 USB 2.0 数据线，"
        "高速线出口和正反插要用实物确认。 |",
        "| CAN0、CAN1 | RK2603 的 CAN0 选 M0（T28/T31）接电调，CAN1 选 M1（AM25/AK25）接电池 BMS，"
        "经 FPGA 后由主板 CAN 收发器引出。Linux 网卡名为 `can0`、`can1`，用 `ip link` 设置波特率，"
        "镜像带 can-utils。CAN 引脚不计入下表的 98 条信号，由校验脚本另查是否与其他接口冲突。 |",
        "| NET2、NET3 | 电源板图第 4 页的 U8、U9 各有一颗 CH397A，将 USB2、USB3 两路主机接口分别转为"
        " NET2、NET3 的 10/100 Mbit/s 网口。Linux 按芯片实际报告的 USB 模式选网卡驱动，CDC-ECM 模式使用 `cdc_ether`。 |",
        "| NET1、板内网 | RK1 的 GMAC1 通过 RTL8211FI 网口芯片接面板 NET1，GMAC0 通过另一颗同型芯片接 RK2。"
        "两颗芯片各有独立的管理总线（MDIO），地址均为 1。图中时钟由网口芯片的 CLKOUT 送回 MCLKINOUT，"
        "芯片与网口间的 RGMII 信号时序仍需实测。 |",
        "| 板载存储 eMMC | Linux 将 `mmc0` 分配给焊在板上的 8 位 eMMC。项目镜像的第 1 分区放启动文件，"
        "第 2 分区存放 ext4 根文件系统。HDMI、PCIe、摄像头和可移除 SD 卡在本版验收范围以外。 |", "",
        "## 信号数量", "",
        "| 接口 | 信号数 |", "| --- | ---: |",
    ]
    lines.extend(f"| {kind} | {counts[kind]} |" for kind in COLUMNS.values())
    lines += ["", "## 按 Excel 单元格核对", "",
              "| 接口 | 信号 | RK3588 球位 | 原表系统 | 配置或接线 | 原表位置 |",
              "| --- | --- | --- | --- | --- | --- |"]
    for s in signals:
        lines.append(f"| {s.kind} | {s.name} | {s.ball} | {s.excel_os} | {binding(s)} | {s.coord} |")
    lines += ["", "本表由 `python3 tools/evb7_excel_matrix.py` 生成。维护说明文字时应同步修改生成脚本。",
              "", "## 变更记录", "",
              "- 2026-11-28　补充读者和项目分工。增加 UART0 的查表示例，将实物接线说明移到逐行明细之前。",
              "- 2026-12-01　按接口需求改用 UART2 作调试口，补充 IMU 的 spidev 设备、USB1 固定主机和 CAN0/CAN1。SPI 设备最高速率定为 10 MHz。"]
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    rows = read_signals()
    OUT.write_text(render(rows), encoding="utf-8")
    print(f"{OUT.name}: {len(rows)} 条启用接口与启动信号")
