# EVB7 板级设备树与 openEuler 5.10 的兼容记录

**文档目的**　说明哪些 EVB7 硬件描述可以带进现有内核，哪些必须沿用内核自带的定义，供下次修改接口时查证。

**适用读者**　修改板级引脚、电源或设备树的内核工程人员，以及复核设备树能否供镜像使用的集成人员。

**所属部门（项目分工）**　内核与实时移植组判断哪些板卡描述能用于这个版本的内核，系统集成与验收组核对编译结果。

**主要内容**　对照 EVB7 压缩包和 Rockchip 板级支持包（BSP）的四份源码，解释内存调频状态的取舍，给出最终 RK1 板级配置和第一阶段编译记录。

## 芯片通用文件用哪一份

设备树源文件（DTS）描述内核要驱动的硬件。入口可以引用多份公共描述文件（DTSI），最后编译成供内核读取的二进制设备树（DTB）。这里的区分很重要。某个控制器位于芯片什么地址，由 RK3588 的通用文件描述。板上把它接到哪个引脚、是否供电和启用，则由板级文件决定。

两组对照文件分别位于 `board-input/evb7/` 和 `openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip/`。表中的“标签”是源码给节点起的名字，板级文件靠它选择引脚组或引用控制器。

| 同名文件 | 压缩包与内核的差异 | 板级处理及原因 |
|---|---|---|
| `rk3588s-pinctrl.dtsi` | 压缩包有 400 个引脚标签，内核有 393 个。额外的标签描述引脚空闲时的状态。 | 使用内核文件。原表涉及的串口（UART）、两线总线（I²C）、串行外设总线（SPI）、控制器局域网（CAN）、脉宽调制（PWM）、可移除 SD 卡、板载闪存（eMMC）、HDMI 视频和 PCIe 高速扩展接口所需的复用标签都能找到。 |
| `rk3588-vccio3-pinctrl.dtsi` | 压缩包有 55 个标签，内核有 54 个。额外标签是音频引脚的 `i2s2m0_idle`。 | 使用内核文件。板上需要的千兆网控制器 GMAC0、I²C 总线 M1/M2、串口 M0、SPI 总线 M0 及脉宽调制 M2 引脚组均已定义。M 后的数字表示可选引脚组。 |
| `rk3588s.dtsi` | 压缩包 6,865 行，内核 5,889 行。压缩包额外描述摄像头、显示、内容保护、`rkvtunnel` 和 `*_opp_info`。 | 板级文件引用内核已有的内存控制器（DMC）、电压与频率工作点（OPP）、电源域、摄像头串行接口、USB 和 PCIe 资源。包中部分摄像头标签（如 `mipi*_csi2_hw`）、额外的 OPP 非易失存储单元和专用电源信息在本内核缺少对应定义或驱动。 |
| `rk3588.dtsi` | 压缩包 925 行，内核 960 行。前者有 `gmac_uio0` 等资源，后者已有 RK3588 的 PCIe 总线、HDMI 视频接收和 MIPI4/5 摄像头扩展。 | 使用本内核的通用文件。板上实际需要的功能由 RK1 板级文件选择。 |

两份引脚文件中缺少的标签属于 I²S/PDM 音频引脚的空闲状态。第一阶段接口映射能在现有内核中完成。芯片按普通 RK3588 配置，沿用其 OPP 表，没有引入 RK3588J 的 `rk3588j.dtsi` 限频覆盖。

## 为什么省去 SYS_STATUS_VIDEO_SVEP

压缩包 `rk3588s.dtsi` 第 1744–1757 行将系统状态映射到内存频率档位。其中 `SYS_STATUS_VIDEO_SVEP` 对应中高档，同时还列有 `SYS_STATUS_HDMIRX` 和 `SYS_STATUS_DEEP_SUSPEND`。现有内核 `include/dt-bindings/soc/rockchip-system-status.h` 第 19–41 行和 `rk3588s.dtsi` 第 1263–1274 行均没有这三项。系统监控驱动 `drivers/soc/rockchip/rockchip_system_monitor.c` 实际会设置的是 `SYS_STATUS_VIDEO_4K`、`SYS_STATUS_VIDEO_4K_10B` 和 `SYS_STATUS_VIDEO_1080P`。

只复制宏名能让预处理器识别它，却无法让驱动在对应场景发出该状态。因此本次沿用 5.10 的状态表和普通 RK3588 的调频逻辑。后续若需支持 SVEP，应先查清产生该状态的驱动和需要的内存频率，确认是否与 4K 视频状态等价，再单独提交兼容补丁并验证调频行为。

## RK1 板级入口最后选择了什么

入口 `rk3588-evb7-openEuler.dts` 包含板级 `rk3588-evb7-openEuler.dtsi` 和内核的 `rk3588-linux.dtsi`。入口再明确设置控制台、启动参数和板型，并关闭通用 Linux 文件启用的 UART2 快速中断调试器（FIQ debugger），以免占用 UART2。

修订版按 RK1 运行单一 openEuler 系统配置串口 UART0–9、串行外设总线 SPI0/1、两线总线 I²C2/3/4/6、两个千兆以太网控制器、四个 USB 数据口，以及 8 位板载闪存 eMMC。UART0 M2 经现场可编程逻辑器件（FPGA）引出 Linux 控制台。I²C4 M4 的 GPIO1_C6/C7 已按电平转换器两端的接线核对。eMMC 使用 RK806 提供的 3.3 V 主供电 VCC 和 1.8 V 接口供电 VCCQ。RK1 设备树关闭 HDMI、摄像头链路和 PCIe。逐行的球位、引脚组和系统归属见[接口矩阵](evb7-excel-dts-interface-matrix.md)。

## 怎样看第一阶段的编译结果

第一次执行标准构建时，宿主环境缺少生成配置解析器的 `flex` 和 `bison`，构建在 `scripts/kconfig` 阶段停止。随后将 Ubuntu 24.04 的这两个工具、启动镜像工具 `mkimage`、初始文件系统工具 `dracut` 及依赖装入用户目录，并用 `BISON_PKGDATADIR` 指向相应数据。以下是当时在内核源码根目录执行的目标。

```bash
make ARCH=arm64 olddefconfig
make ARCH=arm64 rockchip/rk3588-evb7-openEuler.dtb
make ARCH=arm64 dtbs
```

设备树编译器 DTC 返回 0，生成的 RK1 DTB 供启动目录核对。留下的警告涉及通用描述中的重复单元地址和设备连接图写法。若要区分源码问题与构建环境问题，可先用 C 预处理器展开引用，再让 DTC 单独编译。完整命令、输出位置和现场待验项见[第一阶段验证记录](evb7-stage1-validation.md)。本批实时内核的独立构建另有[移植记录](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/kernel/移植记录.md)。

## 变更记录

- 2026-11-28　补明板级分工和两套源码的位置，按四个文件解释取舍，并把 SVEP 的驱动依据、历史编译结果和修订版接口范围分别写清。
