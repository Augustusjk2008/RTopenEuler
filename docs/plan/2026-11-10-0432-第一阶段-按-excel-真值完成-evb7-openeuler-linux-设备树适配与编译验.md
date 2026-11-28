# 2026 年 11 月 10 日第一阶段计划 · 按原接口表适配 EVB7 设备树

**文档目的**　保留第一阶段以哪张接口表为准、怎样选择 Linux 板级源码、当时准备交付什么，供追溯设计决定。

**适用读者**　核对老版本接口的人、维护板级内核和启动脚本的工程人员，以及需要判断新旧验收范围的集成人员。

**所属部门（项目分工）**　系统集成与验收组汇总接口、内核兼容和构建三项检查。内核与实时移植组维护板级源码，启动与镜像组维护启动目录。

**主要内容**　以下步骤和验收条件对应 11 月 10 日的原计划。开头列出后来采用的口径，方便读者选择正确的表和测试单。

## 先确认要查哪个版本

| 查阅目的 | 应用的接口口径 |
|---|---|
| 追溯 11 月 10 日决定 | 当时以原工作簿中 213 个黄色信号为准。球位、复用、用途或操作系统归属与设备树冲突时，按表中决定处理。Linux 和 SylixOS 分别拥有部分接口。原表见[11 月 10 日使用的接口表](../../board-input/RK3588对外设备树接口表_最终版.xlsx)。 |
| 构建或验收 11 月 28 日 RK1 | 后续根据电路图修订接口表，采用 RK1 单一 openEuler。新范围是 98 条对外接口信号加 12 条板载闪存 eMMC 信号。串口 UART0–9 归 Linux，UART0 为控制台。控制器局域网（CAN）、HDMI 视频、PCIe 高速扩展、可移除 SD 卡和 MIPI 摄像头链路均在本版对外验收范围之外。现行范围见[修订版接口矩阵](../evb7-excel-dts-interface-matrix.md)和[11 月 28 日实施计划](2026-11-28-0245-rk1-轻量化-openeuler-实时镜像构建-实机验收与报告交付.md)。 |

## 当时要交付到哪一步

第一阶段要让 openEuler 5.10 读懂这块板。工作从 Excel 的每个物理信号出发，在设备树源文件（DTS）中找到对应的控制器、引脚组和电源，编译成二进制设备树（DTB），再检查启动菜单能找到它。生产镜像、eMMC 烧写、板上全部外设收发和量产包 `update.img` 留给后续阶段。内存初始化固件（DDR/TPL）、启动引导程序 U-Boot、电源时序、网络物理层收发器（PHY）延时和摄像头时钟仍需原理图或实机确认。

当时计划沿用现有的实时内核（RT）补丁、内核配置和根文件系统（rootfs）构建流程。此项是当时的复用假设。后续对比源码后，11 月 28 日方案改为在保留 RK3588 驱动的板级支持包上适配 rt62，初始文件系统也重新按目标架构制作。[内核移植记录](../../deliverables/rk1-oe2203sp3-rt62/20261128-0245/kernel/移植记录.md)

## 第一步　分三路只读审计

原计划要求主代理先检查 TCB 任务集群状态，用同一执行会话的 `run_id` 通过 `tcb-cluster` 并行启动以下三项只读任务。主代理轮询并等待三项完成，再合并结论，避免多个任务同时修改同一文件。

| 审计方向 | 当时要求读取的输入 | 应交回的结论 |
|---|---|---|
| 接口映射 | 黄色信号、Firefly 板的现有 DTS，及 `board-input/evb7/` 下的 `rk3588-evb7-v11-linux.dts`、`rk3588_evb7.dts`、`rk3588-evb7-v11.dtsi`、`rk3588-evb7-v11-imx415.dtsi`。DTSI 是由入口引用的设备树公共描述文件。 | 每个信号一行，写明 Excel 和 EVB7 各自选择的引脚复用（mux）、现有内核的引脚组标签、目标节点和状态、冲突原因、是否启用、是否还需查图。 |
| 内核兼容 | 比较 `board-input/evb7/` 和 `openEuler-RK3588-kernel/arch/arm64/boot/dts/rockchip/` 的 `rk3588.dtsi`、`rk3588s.dtsi`、`rk3588s-pinctrl.dtsi`、`rk3588-vccio3-pinctrl.dtsi`。 | 列出新增、删除的节点和标签，设备树绑定常量的差异，内存控制器（DMC）、电压与频率工作点（OPP）、电源域的变化，并指出板级最少要改哪几处。 |
| 构建和启动 | 查 `openeuler-sbc-sig/scripts/` 下的 `build_boot.sh`、`build.sh`、`gen_image.sh`、`boards/firefly-itx-3588j.conf`、`bin/u-boot/firefly-rk3588/`，与解包的原厂材料 `board-input/evb7-image-unpacked/` 对照。 | 确定 DTB 文件名和 Makefile 编译目标、内核启动参数（bootargs）、能否单独生成 boot 目录，并标明哪些引导固件只能先用来对照、哪些留给下一阶段。 |

接口矩阵原本覆盖网口、通用异步串口（UART）、串行外设总线（SPI）、两线总线（I²C）、CAN 总线、eMMC/SD、逐次逼近模数转换器（SARADC）、通用输入输出引脚（GPIO）、脉宽调制（PWM）、USB、HDMI 视频收发、PCIe 高速扩展和 MIPI 摄像头。原计划要求即使接口在 Linux 下关闭，也解释该引脚属于谁、是否可作 GPIO，并防止无线网、蓝牙、扩展卡、摄像头或电源节点占用它。

## 第二步　确定 Linux 入口和芯片基础描述

原计划选 `rk3588-evb7-v11-linux.dts` 作 Linux 入口的参考。`rk3588_evb7.dts` 含 SylixOS/Android 的启动参数、启动盘标识（bootdisk UUID）和文件系统设置，这些内容不能沿用到 openEuler。计划在内核的 Rockchip 设备树目录分别新增入口 `rk3588-evb7-openEuler.dts` 和板级公共文件 `rk3588-evb7-openEuler.dtsi`，保留压缩包原件。原定的包含顺序和板型标识如下。

```dts
#include "rk3588-evb7-openEuler.dtsi"
#include "rk3588-linux.dtsi"
```

```dts
model = "RK3588 EVB7 openEuler";
compatible = "rockchip,rk3588-evb7", "rockchip,rk3588";
```

后一版本把实际 `model` 写为 `RK3588 EVB7 RK1 openEuler`。以上示例保留原计划的名字。芯片按普通 RK3588 处理，继续用现有 5.10 内核的四个通用 DTSI 文件。板级补丁只带入板上接线和有驱动依据的定义。原计划明确排除下面这行，以免套用 RK3588J 的限频工作点。

```dts
#include "rk3588j.dtsi"
```

兼容审计要单独记录 `SYS_STATUS_VIDEO_SVEP`。先在现有驱动里找出谁会产生这一系统状态、它对应哪个内存频率档位。若没有可比的行为，移除该条目或使用已证实适用的档位，记录影响。确认行为一致后才回移缺少的宏名，避免用新头文件整体覆盖旧内核。[四份源码的兼容判断](../evb7-kernel-compatibility.md)

## 第三步　按原表逐项落实业务归属

以下是 11 月 10 日要求审计和实施的原始决定。M0、M1、M2 表示同一信号可选择的不同引脚组。

| 原计划对象 | 当时的决定和需要核对的地方 |
|---|---|
| 串口、CAN、网口 | UART3 选 M2，Sylix 入口原用 M0。CAN1 选 M1，EVB7 原用 M0。逐一核对两个千兆以太网控制器 GMAC0/1 的 Linux 业务归属。 |
| 视频、扩展、摄像头 | 按原表打开 HDMI TX0 和 HDMI RX，给输入端补热插拔检测（HPD）、设备控制（CEC）和检测引脚。打开 PCIe 3.0 x4 的 `pcie30phy` 和 `pcie3x4`。摄像头按 CSI0 的数据通道（lane）补齐物理接口 DPHY、串行接收控制器 CSI、Rockchip 采集控制器 RKCIF 和传感器端点。 |
| USB Type-C | 分别核对物理收发器、主机/设备角色切换、供电协商控制器（PD）和端口总线电源（VBUS）。只启用其中一个节点不能证明端口可用。 |
| 存储 | eMMC 明确绑定到控制器和引脚组。可移除 SD 卡按原表系统归属决定是否启用，插卡检测 `SDMMC_DET_L` 的有效电平要查硬件定义。 |
| GPIO 和系统归属 | 原表标 Linux 的功能默认启用或给出可启用描述。标 SylixOS 的信号保留物理映射，按需留作 GPIO 或复用候选。没有 Linux 外设消费者的黄色引脚应保持可用。对默认关闭的节点写清原因。 |

## 第四步　接入编译和历史启动目录

在 Rockchip 设备树目录的 Makefile 加入本板目标，板级专用行为只写在本板文件里。

```make
dtb-$(CONFIG_ARCH_ROCKCHIP) += rk3588-evb7-openEuler.dtb
```

原计划提议增加独立板型 `openeuler-sbc-sig/scripts/boards/evb7-openEuler.conf`，使用 `dtb_name=rk3588-evb7-openEuler`、`platform=rockchip`、`soc_name=rk3588`、`arch=arm64`、`bootmode=extlinux`、`part_table=gpt`、`boot_size=256`。extlinux 是启动菜单格式，GPT 是磁盘分区表格式，`boot_size` 是当时的引导分区大小提议。查交付版容量时以实际分区记录为准。[交付镜像分区记录](../../deliverables/rk1-oe2203sp3-rt62/20261128-0245/boot/image-layout.json)

第一阶段预期生成内核 `Image` 和本板 DTB，在 boot 目录准备 `Image`、初始内存文件系统 initrd、DTB 与 `extlinux.conf`。当时拟沿用现有 rootfs 流程，采用 AP6398S 无线固件覆盖目录。11 月 28 日轻量版取消了这项覆盖。旧 SylixOS 的 `uboot.img` 与脚本要求的 `idbloader.img`、`u-boot.itb` 格式不同，因此当时未将其指定为 `local_uboot_dir` 的可用成品，量产 `update.img` 留给后续阶段。

## 第五步　按原口径验证并交接

1. 对照原 Excel 逐项检查 213 个黄色信号都有映射结论。复核引脚复用有无重复、Linux/SylixOS 归属、保留 GPIO 和待查原理图项。用 `git diff --check` 检查改动文本。
2. 在对应内核源码根目录加载 RK3588 默认配置后编译单板 DTB。原计划命令的第二行省略了目录前缀，此处按实际 Kbuild 目标补上 `rockchip/`。

```bash
make ARCH=arm64 openeuler_rk3588_defconfig
make ARCH=arm64 rockchip/rk3588-evb7-openEuler.dtb
```

若缺少生成内核配置所需的工具，当时计划先独立验证 DTS。以下命令也在内核源码根目录运行，先展开公共文件和宏，再用设备树编译器 DTC 生成临时 DTB。

```bash
cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp \
  -I include \
  -I arch/arm64/boot/dts \
  -I arch/arm64/boot/dts/rockchip \
  -I scripts/dtc/include-prefixes \
  arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dts \
  > /tmp/rk3588-evb7-openEuler.pre.dts

dtc -@ -I dts -O dtb \
  -o /tmp/rk3588-evb7-openEuler.dtb \
  /tmp/rk3588-evb7-openEuler.pre.dts
```

3. 用 `fdtdump` 展开 DTB，或用 `fdtget` 读指定属性。检查 `compatible`、`model`、各接口的启停状态 `status`、引脚组 `pinctrl-0`、复位与供电 GPIO。覆盖 GMAC0/1、UART、SPI/I²C/CAN、eMMC/SD、USB、HDMI、PCIe、MIPI 及 AP6398S 无线网/蓝牙节点。每项能反查到原接口矩阵。
4. 核对普通 RK3588 的通用文件、OPP 和 Linux 启动参数。确认未引入 RK3588J 限频或 SylixOS 的启动参数、分区和文件系统定义。检查 rootfs、内核参数、启动菜单和 DTB 文件名指向同一板型。
5. 交付两个板级源文件、Makefile 条目、独立板型配置、接口矩阵、兼容记录、生成的 DTB、boot 目录检查结果及未决问题清单。编译受阻要记录文件、行号、缺少的宏或标签、补丁方案及运行影响。原计划允许单列编译阻塞的解决方案，验收中的“已生成并核对 DTB”仍需对应成品与结果。
6. 原计划将引脚推断、需原理图确认、需 DDR/U-Boot 确认和需实机验证分别登记。尤其列出电源管理芯片（PMIC）、PHY、电源时序及启动介质风险。第一阶段以设备树和启动目录交接为止，实板写入、U-Boot、GPT 整盘和量产包另行验收。

按修订表完成的第一阶段结果另有[板级验证记录](../evb7-stage1-validation.md)。交付候选镜像及其真板待验项见[实施与验收报告](../../deliverables/rk1-oe2203sp3-rt62/20261128-0245/RK1-openEuler-RT实施与验收报告.md)。

## 变更记录

- 2026-11-28　标明原表 213 项、两系统归属和原阶段验收条件，保留当时对视频、PCIe、摄像头和无线固件的决定，补充修订表去向并校正单板编译命令。
