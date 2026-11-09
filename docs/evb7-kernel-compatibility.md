# EVB7 与当前 openEuler 5.10 DTS 兼容记录

本阶段使用 `openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip/rk3588.dtsi`、`rk3588s.dtsi`、`rk3588s-pinctrl.dtsi` 和 `rk3588-vccio3-pinctrl.dtsi` 作为 SoC 基础，不覆盖这些通用文件，也没有引入 `rk3588j.dtsi`。板级差异只放在 `rk3588-evb7-openEuler.dtsi`。

## 审计结果

| 文件 | EVB7 压缩包特征 | 当前 5.10 特征 | 第一阶段处理 |
| --- | --- | --- | --- |
| `rk3588s-pinctrl.dtsi` | 400 个标签；多出 `*_idle` 标签 | 393 个标签；Excel 所需 UART/SPI/I2C/CAN/PWM/SD/eMMC/HDMI/PCIe 标签均存在 | 直接使用当前文件，未回移 idle 标签 |
| `rk3588-vccio3-pinctrl.dtsi` | 55 个标签；多出 `i2s2m0_idle` | 54 个标签；GMAC0、I2C M1/M2、UART M0、SPI M0、PWM M2 标签存在 | 直接使用当前文件 |
| `rk3588s.dtsi` | 6,865 行；包含 `*_opp_info`、额外 MIPI/DP/HDCP、`rkvtunnel` 等新资源 | 5,889 行；使用当前内核已有 DMC/OPP/电源域和 CSI/USB/PCIe 资源 | 不整体替换；只引用当前 SoC label |
| `rk3588.dtsi` | 925 行；包含 `gmac_uio0` 等新板/驱动资源 | 960 行；已包含当前 RK3588 专用 PCIe、HDMI RX、MIPI4/5 等扩展 | 不整体替换 |

当前文件相对 EVB7 的 pinctrl 缺失项只属于 I2S/PDM idle 状态；没有影响 Excel 第一阶段接口矩阵的 label。EVB7 新增的 `mipi*_csi2_hw`、`rkvtunnel`、额外 OPP nvmem cell 和专用电源信息不能直接引用，因为当前 5.10 树没有同名定义或驱动语义。

## `SYS_STATUS_VIDEO_SVEP`

压缩包 `board-input/evb7/rk3588s.dtsi:1744-1757` 在 DMC `system-status-level` 中加入 `SYS_STATUS_VIDEO_SVEP`，并使用当前头文件中不存在的 `SYS_STATUS_HDMIRX`、`SYS_STATUS_DEEP_SUSPEND` 语义。当前内核 `include/dt-bindings/soc/rockchip-system-status.h:19-41` 没有这些宏，当前 DMC 表 `openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:1263-1274` 也没有这些条目；当前 system monitor 使用的是 `SYS_STATUS_VIDEO_4K`、`SYS_STATUS_VIDEO_4K_10B` 和 `SYS_STATUS_VIDEO_1080P`（`drivers/soc/rockchip/rockchip_system_monitor.c`）。

因此第一阶段删除/不回移 `SYS_STATUS_VIDEO_SVEP`，不把新 SoC 头文件或新 system-status 宏整份覆盖到旧内核。该处理只舍弃一个当前驱动没有语义的 DMC 状态，不改变普通 RK3588 的 OPP 表和频率逻辑。若后续确认 SVEP 与现有 `SYS_STATUS_VIDEO_4K` 语义相同，应在单独兼容补丁中回移并补充驱动验证。

## 板级最小兼容改动

- 新入口 `rk3588-evb7-openEuler.dts` 只包含 `rk3588-evb7-openEuler.dtsi` 和当前 `rk3588-linux.dtsi`。
- `rk3588-evb7-openEuler.dtsi` 定义 EVB7 电源占位、GMAC/RGMII、Excel mux 的 UART/SPI/I2C/CAN/PWM/eMMC/SD 描述，以及 HDMI、USB、PCIe、CSI0 图连接。
- SylixOS 所属控制器保留 pinctrl 映射但默认 disabled；UART2 只作为 Linux early-console 例外。
- IMX415 节点保留四 lane endpoint 但 disabled；sensor 电源、xvclk、pwdn 和真实 lane 需要原理图/实机确认。
- `rk3588-evb7-openEuler.dtsi` 没有 `bootdisk`、SylixOS bootargs、Android 分区或 `rk3588j.dtsi`。

## 验证记录

标准 `make ARCH=arm64 rk3588-evb7-openEuler.dtb` 在当前容器于 `scripts/kconfig/lexer.lex.c` 阶段因缺少 `flex` 失败；这属于构建环境依赖，不是 DTS 语法错误。按内核 Makefile 的 `-x assembler-with-cpp` 方式执行等价预处理和 DTC：

```text
cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp ... rk3588-evb7-openEuler.dts
 dtc -@ -I dts -O dtb ...
```

已成功生成 `rk3588-evb7-openEuler.dtb`，DTC 返回 0；剩余为当前 SoC 文件已有的 duplicate-unit-address/graph 风格 warning。生成文件放在当前内核 DTS 输出目录，供 boot 目录验证使用。
