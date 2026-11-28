# EVB7 第一阶段板级验证记录

**文档目的**　帮助复核人确认 RK1 的硬件描述是否与修订后的接口表一致，并据此准备真板测试。

**适用读者**　板级内核工程人员、镜像集成人员和负责接线、采集日志的台架人员。

**所属部门（项目分工）**　系统集成与验收组负责检查工具和结果，内核与实时移植组负责设备树和驱动配置。

**主要内容**　说明第一阶段查了哪张表、如何编译与核对二进制设备树、现有证据支持哪些结论，以及上板后逐项看什么。

## 先选对表和产物

本记录使用 `board-input/RK3588对外设备树接口表_最终版_电路图冲突标注后修改.xlsx` 的 Sheet1。修订表选了 32 条原生以太网、20 条串口、10 条 SPI 串行外设总线、8 条 I²C 两线总线和 28 条 USB 接口信号，共 98 条。另查 12 条板载闪存（eMMC）信号。工作簿保留原始系统归属，设备树按 RK1 单一 openEuler 系统配置。11 月 10 日旧计划里的 213 个黄色信号是另一份表的范围。[接口矩阵](evb7-excel-dts-interface-matrix.md) · [11 月 10 日原计划](plan/2026-11-10-0432-第一阶段-按-excel-真值完成-evb7-openeuler-linux-设备树适配与编译验.md)

设备树源文件（DTS）描述引脚、电源和控制器，编译得到的二进制设备树（DTB）交给内核。核对交付批次 `20261128-0245` 时，在项目根目录显式指定该批源码、DTB 和内核配置，可避开历史启动暂存目录里的同名文件。

```bash
K=deliverables/rk1-oe2203sp3-rt62/20261128-0245/kernel
python3 tools/validate_evb7_stage1.py \
  --kernel-tree tmp/rk1-20261128-0245/kernel-src \
  --dtb "$K/rk3588-evb7-openEuler.dtb" --kernel-config "$K/config"
```

历史第一阶段从项目根目录运行过下面两条命令。第一条从工作簿重新生成矩阵并写入文档，第二条额外核对启动菜单中的文件引用、DTB 内容和启动参数。查阅已有结果时直接读日志即可。历史目录里的初始内存文件系统 `initrd.img` 混入过 x86-64 程序，板级检查通过本身不能证明它能在 ARM64 处理器上启动。[板级检查输出](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/kernel/logs/stage1.log) · [候选整盘回读记录](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/validation/candidate-readback.log)

```bash
python3 tools/evb7_excel_matrix.py
python3 tools/validate_evb7_stage1.py --boot-dir openeuler-sbc-sig/scripts/build/evb7-openEuler-boot
```

## 如何得到当时检查的 DTB

历史标准构建在已准备工具的内核源码根目录运行。第一行补齐已有 ARM64 配置，第二行编译指定板型，第三行编译该配置下的设备树集合。

```bash
make ARCH=arm64 olddefconfig
make ARCH=arm64 rockchip/rk3588-evb7-openEuler.dtb
make ARCH=arm64 dtbs
```

单独排查语法时，从项目根目录用 `cpp` 展开公共文件和宏，再用设备树编译器（DTC）生成临时文件。历史记录中此流程返回 0，有 RK3588 通用描述中已存在的设备连接图和单元地址警告。临时文件只供排查，交付批次使用内核构建系统的输出。

```bash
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
```

## 文件中已经核对的结果

| 对象 | 配置与证据 |
|---|---|
| 控制台 | `stdout-path` 为 `serial0:1500000n8`，Linux 使用 `ttyS0`。UART0 M2 的 AL29 发、AL28 收。UART2 的快速中断调试器（FIQ debugger）已关闭。 |
| 串行总线 | UART0–9、I²C2/3/4/6、SPI0/1 全部启用，引脚复用组与修订表对应。两个 SPI 控制器各有两个片选，用于区分同一总线上的器件。 |
| USB | USB0/1 的 DWC3 控制器配置为支持 SuperSpeed 高速率的双角色口，可作主机或设备。USB2/3 启用了 USB 2.0 主机控制器 EHCI/OHCI 和物理层收发器（PHY）。原理图把这两路分别接到 USB 转百兆网芯片 U8/U9 CH397A，再到 NET2/NET3。枚举和链路速率需在板上读取。 |
| 原生以太网 | 两个千兆控制器（GMAC）分别使用自己的 PHY 管理总线（MDIO），因此两个 RTL8211FI 都可取地址 1。GMAC0 接板内互联，GMAC1 接面板 NET1。 |
| eMMC 与根分区 | `mmc0` 指向 8 位不可移除 eMMC，连接 VCC 主电源和 VCCQ 接口电源。extlinux 启动菜单和 DTB 均要求等待设备就绪（`rootwait`），从 GPT 分区表的第 2 分区 `/dev/mmcblk0p2` 挂载 ext4 根文件系统。 |
| 引脚与裁剪 | 在串口、I²C、业务 SPI、供电芯片用的 SPI2、eMMC、两路 GMAC 及其 PHY 复位脚中，选中的 86 个通用输入输出引脚（GPIO）无重复占用。USB 专用差分线按控制器到 PHY 的连接另查。HDMI 视频收发、PCIe x4 扩展、摄像头链路、可移除 SD 卡均关闭。 |

## 现场复核顺序

1. **先确认日志出口。** 核对板号、FPGA（现场可编程逻辑器件）版本和 UART0 的实际引出。串口设为 1,500,000 波特、8 位数据、无校验、1 位停止位（8N1），保存 Linux 日志。调试座 J56 物理连接 UART2，另记早期引导固件的实际输出口。
2. **登录后确认启动介质。** 用 `findmnt /`、`lsblk -f` 核对 eMMC 第 1 分区用于引导，第 2 分区用于 ext4 根文件系统。旧板可能仍使用 `syboot/filesys` 布局，记录实际分区和所验镜像的校验值后再判定。
3. **逐个验证数据口和网口。** 用已知可跑 SuperSpeed 的设备和线材分别验证 USB0/1 的速率、正反插及角色切换。公开图在 J194 只画出 USB 2.0 数据对，USB1 的 SuperSpeed 出口需确认。对 NET2/NET3 分别插拔，用 `lsusb -t`、`ip -br link` 对应 USB 设备和网口，再用 `ethtool` 记录各口是否协商到 100 Mbit/s。
4. **最后验证业务收发。** 按 FPGA 实际映射逐路回环串口，逐个切换 SPI 片选并核对回读数据。I²C 要用已知器件验证读写。现有 `rk3x` 驱动用中断或轮询传输。若要求直接内存访问（DMA），应单独核查驱动和运行证据。现场结果填入[台架验收单](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/bench/台架验收.md)。

## 变更记录

- 2026-11-28　区分旧表与修订表，补入交付批次验证命令，并按日志、分区、接口和业务收发的顺序说明现场复核及证据边界。
