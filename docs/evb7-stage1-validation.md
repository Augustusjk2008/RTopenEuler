# EVB7 第一阶段验证记录

以 `board-input/RK3588对外设备树接口表_最终版_电路图冲突标注后修改.xlsx` 的 Sheet1 核对 98 项接口信号和 12 项 eMMC 信号。工作簿保留原始所属系统字段，板级配置按 RK1 单 openEuler 分配。

```bash
python3 tools/evb7_excel_matrix.py
python3 tools/validate_evb7_stage1.py --boot-dir openeuler-sbc-sig/scripts/build/evb7-openEuler-boot
```

设备树构建现已通过用户目录工具链完成：

```text
make ARCH=arm64 olddefconfig
make ARCH=arm64 rockchip/rk3588-evb7-openEuler.dtb
make ARCH=arm64 dtbs
```

另外保留以下等价预处理和 DTC 流程：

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

## RK1 编译结果

| 项目 | 从 DTB 和启动目录核对的配置 |
| --- | --- |
| 控制台 | stdout-path 为 `serial0:1500000n8`，Linux 控制台为 `ttyS0`。UART0 M2 使用 AL29/AL28。UART2 的 FIQ 调试节点已关闭。 |
| 串行总线 | UART0–9、I²C2/3/4/6、SPI0/1 全部启用，复用组与修订表逐组匹配。两路 SPI 各两个片选。 |
| USB | USB0/1 为支持 SuperSpeed 的双角色 DWC3，USB2/3 的 EHCI/OHCI 和 USB2 PHY 均启用。两路 CH397A 经 USB 枚举，分别接 NET2、NET3。 |
| GMAC | 各自 MDIO 上的 RTL8211FI 地址均为 1。GMAC0 对应板内互联，GMAC1 对应 NET1。 |
| eMMC | mmc0 对应 8 位不可移除 eMMC，连接 VCC 和 VCCQ。extlinux 与 DTB 均指定工程 GPT 布局中的第二分区 `/dev/mmcblk0p2`、ext4 和 rootwait。 |
| 引脚占用 | 对上述 UART、I²C、SPI、PMIC 的 SPI2、eMMC、两路 GMAC 及各自 PHY 复位脚做静态检查，86 个 GPIO-bank 引脚无重复。USB 专用差分引脚按控制器的 PHY 引用单独检查。 |
| 其他 | HDMI TX/RX、PCIe x4、摄像头链路和可移除 SD 关闭。 |

## 实物验收

1. 将 FPGA 的 UART0 透传到可接线的调试端，用 1500000 8N1 接收 Linux 日志。原理图上的 J56 仍为 UART2。loader 阶段的串口由相应固件单独设置。
2. 用 `findmnt /` 和 `lsblk -f` 确认根文件系统来自 eMMC。此配置对应工程生成的 boot 分区 1、ext4 根分区 2，现板若保留旧的 syboot/filesys 分区布局，部署时需匹配实际分区。
3. 用 `lsusb -t`、`ip -br link` 和 `ethtool` 分别检验两颗 CH397A 的枚举及百兆链路。两个 USB 3.0 口的实际 SuperSpeed、正反插及角色切换需用已知良好的设备和线材验证，公开图中 J194 仅画出 USB 2.0 数据对。
4. 串口、SPI 在 FPGA 上的引出和片选需按实际逻辑验证。I²C 常规读写与 DMA 分开验收，当前 rk3x I²C 驱动实现中断或轮询传输。
