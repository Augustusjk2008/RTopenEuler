# EVB7 第一阶段验证记录

已执行：

```text
python3 tools/evb7_excel_matrix.py
  wrote .../docs/evb7-excel-dts-interface-matrix.md (213 yellow signals)

python3 tools/validate_evb7_stage1.py
  yellow_signals=213
  matrix_rows=213
  VALIDATION OK
```

设备树等价构建（内核 `make` 因环境缺少 `flex` 无法进入 syncconfig，见兼容记录）：

```text
cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp \
  -I openEuler-RK3588-kernel/scripts/dtc/include-prefixes \
  -I openEuler-RK3588-kernel/include \
  -I openEuler-RK3588-kernel/arch/arm64/boot/dts \
  -I openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip \
  openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dts \
  >/tmp/rk3588-evb7-openEuler.pre.dts

dtc -@ -I dts -O dtb \
  -o /tmp/rk3588-evb7-openEuler.dtb \
  /tmp/rk3588-evb7-openEuler.pre.dts
# exit 0; only existing RK3588 graph/unit-address warnings
```

DTB 内容检查：

```text
model      = RK3588 EVB7 openEuler
compatible = rockchip,rk3588-evb7 rockchip,rk3588
GMAC0/1    = okay
HDMI TX0   = okay
HDMI RX    = okay
PCIe x4    = okay
CSI0 graph = okay; IMX415 sensor = disabled pending hardware confirmation
Type-C0/1 = okay
SD/eMMC    = disabled according to Excel SylixOS ownership
chosen.bootargs = Linux extlinux template; root UUID remains the builder placeholder
```

`git diff --check` 在根仓库、当前 kernel 子仓库和 sbc 构建子仓库均通过。没有把 `rk3588j.dtsi`、SylixOS `bootargs`、`bootdisk` 或 `SYS_STATUS_VIDEO_SVEP` 引入新 Linux DTS。

对 Linux 第一阶段实际启用的 GMAC0/1、UART2、HDMI TX0/RX、PCIe x4 pinctrl group 做了静态 pin tuple 去重：17 个 group、41 个 pin tuple，重复数为 0。
