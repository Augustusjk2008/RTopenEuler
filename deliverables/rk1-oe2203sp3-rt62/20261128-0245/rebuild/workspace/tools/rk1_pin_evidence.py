"""Correlate selected BGA balls in the public RK1 core schematic with a compiled DTB."""
import argparse
import csv
from functools import lru_cache
from pathlib import Path
import re
import subprocess
import xml.etree.ElementTree as ET
import zipfile

from evb7_excel_matrix import binding, read_signals
from rk1_userspace import require

CORE_PDF = "3588核心板-主从一致（公开）.pdf"
GPIO = re.compile(r"GPIO([0-4])_([A-D])([0-7])(?:_[a-z])?")


def schematic_balls(archive, signals):
    with zipfile.ZipFile(archive) as package:
        pdf = package.read(CORE_PDF)
    bbox = subprocess.run(["pdftotext", "-bbox", "-", "-"], input=pdf, capture_output=True, check=True)
    balls = {s.ball: s for s in signals}
    evidence = {}
    for page_no, page in enumerate(ET.fromstring(bbox.stdout).findall(".//{*}page"), 1):
        words = [(w.text, float(w.attrib["xMin"]), float(w.attrib["yMin"])) for w in page.findall("{*}word")]
        for ball, x, y in words:
            if ball not in balls:
                continue
            # These drawings place a pin's name slightly below its BGA annotation.
            # Distances are PDF points. Another sheet revision must be rechecked.
            near = {t for t, xx, yy in words if t and abs(xx - x) < 90 and 0.1 < yy - y < 5.9}
            sig = balls[ball]
            if sig.kind == "USB":
                names = {t.split("/")[0].replace("_USB20_OTG", "_OTG") for t in near}
                require(sig.name in names, f"core p.{page_no} {ball}: absent dedicated signal {sig.name}")
                pin = sig.name
            else:
                gpios = {m[0].split("_")[0] + "_" + m[2] + m[3] for t in near if (m := GPIO.fullmatch(t))}
                require(len(gpios) == 1, f"core p.{page_no} {ball}: ambiguous GPIO {gpios}")
                pin = gpios.pop()
            require(ball not in evidence, f"multiple schematic entries for {ball}")
            evidence[ball] = (page_no, pin)
    require(evidence.keys() == balls.keys(), f"schematic lacks balls {balls.keys() - evidence.keys()}")
    return evidence


def verify_pins(archive, dtb, output=None):
    rows = read_signals()
    require(len(rows) == 110 and len({r.ball for r in rows}) == 110, "expected 110 distinct Excel balls")
    reference = schematic_balls(archive, rows)

    @lru_cache(maxsize=None)
    def prop(node, name, fmt="s"):
        return subprocess.check_output(["fdtget", "-t", fmt, str(dtb), node, name], text=True).strip()

    table = []
    for row in rows:
        page, pin = reference[row.ball]
        route = binding(row)
        controller = row.name.split("_")[0].lower()
        pin_mux = ""
        if row.kind == "USB":
            if row.name.startswith("TYPEC"):
                port = int(row.name[5])
                node = f"/usbdrd3_{port}/usb@{0xfc000000 + port * 0x400000:x}"
                endpoint = f"Type-C{port}" + ("；J194 仅 D+/D−，SS 出口待登记" if port else "；含升级口")
                driver, test = "dwc3 / USB2 PHY / USBDP PHY", f"USB{port}"
            else:
                port = int(row.name[10])
                node = " + ".join(f"/usb@{0xfc800000 + port * 0x80000 + d:x}" for d in (0, 0x40000))
                driver, test = "ehci-platform / ohci-platform / USB 网卡按枚举模式", f"NET{port+2}"
                endpoint = f"U{port+8} CH397A → {test}"
        else:
            bank = int(pin[4])
            number = 8 * (ord(pin[6]) - ord("A")) + int(pin[7])
            if row.kind == "GMAC":
                node = prop("/aliases", "ethernet" + controller[-1])
                driver = "dwmac-rk / stmmac / Realtek PHY"
                test, endpoint = ("GMAC0", "RTL8211FI → RK2") if controller == "gmac0" else ("NET1", "RTL8211FI → NET1")
            elif row.kind == "eMMC":
                node = prop("/aliases", "mmc0")
                driver, test, endpoint = "sdhci-of-dwcmshc / RK806", "eMMC", "核心板 8 位 eMMC"
            elif row.kind == "UART":
                node = prop("/aliases", "serial" + controller[4:])
                driver, test, endpoint = "8250_dw", controller.upper(), "FPGA 透传；针脚待登记"
            elif row.kind == "SPI":
                node = prop("/aliases", controller)
                driver, endpoint = "spi-rockchip", "FPGA / 实装设备或已知夹具"
                cs = re.search(r"_(CS[01])_", row.name)
                test = controller.upper() + ("-" + cs[1] if cs else "-CS0/CS1")
            else:
                node = prop("/aliases", controller)
                driver, test = "i2c-rk3x", controller.upper()
                endpoint = "U24 → 器件/夹具" if controller == "i2c4" else "器件/夹具待登记"
            if row.kind == "GMAC" and row.name.upper().endswith("_RSTN"):
                node += "/mdio/ethernet-phy@1"
                cells = prop(node, "reset-gpios", "u").split()
                bank_handle = prop("/pinctrl/gpio@fec40000", "phandle", "u")
                require(bank == 3 and cells == [bank_handle, str(number), "1"], f"{row.coord}: PHY reset differs from {pin}")
                pin_mux = "GPIO active-low"
            else:
                group = route.split(" / ")[1].replace("_", "-")
                path = f"/pinctrl/{controller}/{group}"
                cells = list(map(int, prop(path, "rockchip,pins", "u").split()))
                funcs = [f for b, n, f in zip(cells[::4], cells[1::4], cells[2::4]) if (b, n) == (bank, number)]
                require(len(funcs) == 1 and funcs[0] > 0, f"{row.coord} {row.ball} {pin} missing from DT {group}")
                pin_mux = str(funcs[0])
        result = "待实测"
        if row.kind == "USB" and "SBU" in row.name:
            result = "辅助线已对图；DP 不在验收范围"
        table.append([row.coord, row.name, row.ball, page, pin, node, route, pin_mux, driver, endpoint, test, result])
    if output:
        with output.open("w", newline="", encoding="utf-8") as f:
            writer = csv.writer(f, delimiter="\t", lineterminator="\n")
            writer.writerow(["Sheet1 单元格", "信号", "球位", "核心板图页", "图纸 GPIO 或专用信号", "DTB 节点",
                             "复用与接线", "IOMUX 功能值", "驱动", "实物端", "验收项", "实测结果"])
            writer.writerows(table)
    return len(table)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("schematics", "dtb", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    print("verified schematic-to-DTB rows:", verify_pins(args.schematics, args.dtb, args.output))
