# RK1 接口需求版镜像 20261201-0237

**文档目的**　说明本批镜像相对 `20261128-0245` 改了什么、为什么改、怎样核对，以及上板后要先测哪些项。

**适用读者**　烧写和台架测试人员、编写飞控与外设程序的应用工程师、维护内核和根文件系统的构建人员。

**所属部门（项目分工）**　内核与实时移植组维护设备树补丁，根文件系统组维护选包和 can-utils，系统集成与验收组安排真板验收。

**主要内容**　按《欧拉接口需求》调整的五项内容、各接口在 Linux 中的设备名、产物与校验、构建步骤和尚未实测的项目。

> **已知问题（2026-12-05 实板确认），本批已由 [20261205-0343](../20261205-0343/README.md) 取代。** 本批串口登录服务的配置写成了 `agetty … - 1500000 vt100`，`-` 让 agetty 使用标准输入，而服务给它的是空设备，agetty 报 `-: not open for read/write` 后约每 15 秒重启一次，`ttyS2` 始终不出现 `rk1 login:`。首次设置密码只提示一次，输错后本次开机也没有登录提示。SSH 只接受密钥，板上又没有公钥，所以设完密码也无法登录。已烧本批（或 `20261201-0237-win1`）的板子可用新批次重新烧写，或按新批次说明第 3 节就地修正。

## 1. 与 20261128-0245 的差别

本批取代 `20261201-0222`。两批唯一的差别是 SPI 设备的最高速率由 100 MHz 改为 10 MHz，内核、驱动模块、根文件系统和 initrd 与 `20261201-0222` 逐字节相同。[与 0222 的设备树差异](kernel/dtb-diff-20261201-0222.txt)

以下差别相对于 `20261128-0245`。内核 `Image`、内核配置、`System.map`、`Module.symvers` 和 22 个驱动模块与上一批逐字节相同，只有设备树（DTB）和根文件系统变化。[逐项比对](kernel/compare.tsv) · [反编译设备树差异](kernel/dtb-diff-20261128-0245.txt) · [设备树补丁](kernel/patches/0003-rk1-interface-requirements.patch)

| 项目 | 需求 | 本批做法 |
|---|---|---|
| 调试串口 | UART2 为调试口；YF3.5/YF4.0 的 UART0 接数传 | Linux 控制台、登录和首次设置密码改到 UART2 M0（`ttyS2`，1500000 8N1），即主板 J56 的 `UART2_*_M0_DEBUG`。UART0 不再输出内核日志，作为普通串口 `ttyS0`。 |
| SPI 惯性测量单元 | SPI0 CS0 接 ICM20602；SPI1 CS0、CS1 接 ICM42605、ICM42688 | 增加三个 spidev 设备：`/dev/spidev0.0`、`/dev/spidev1.0`、`/dev/spidev1.1`。`spi-max-frequency` 设为 10 MHz。SPI0/SPI1 源时钟固定为 200 MHz，驱动 20 分频后正好输出 10 MHz。 |
| CAN | RK2603 的 CAN0 接电调，CAN1 接电池 BMS | 启用 CAN0（M0，球位 T28/T31）和 CAN1（M1，球位 AM25/AK25），控制器时钟按 Rockchip 参考板设为 200 MHz。Linux 网卡名为 `can0`、`can1`。 |
| USB1（Type-C1） | 激光雷达网口 | 固定为主机模式。板上没有 Type-C 角色控制芯片，原来的双角色设置不能自动切到主机。USB0 仍为双角色，用于升级和预留外设。 |
| 板上工具 | 调试 I²C 和 CAN | 轻量版加入 SP3 官方 `i2c-tools-4.3-3`。SP3 的 OS、everything、EPOL 仓库都没有 can-utils，本批用 SP3 交叉工具链编译上游 can-utils 2023.03 的 14 个经典 CAN 工具，装在 `/usr/local/bin`。 |

RTC（I2C4，RK2603）按要求暂不处理，I2C4 总线仍可用 `/dev/i2c-4` 访问。

**SPI 速率。** 三个 spidev 设备的最高速率为 10 MHz。应用不设置速率时，spidev 就按 10 MHz 传输，等于 ICM20602 的 SPI 上限，也在 ICM42605/ICM42688 的 24 MHz 以内。应用可以用 `SPI_IOC_WR_MAX_SPEED_HZ` 或每次传输的 `speed_hz` 改用更低的速率，不能超过 10 MHz。SPI 模式由应用用 `SPI_IOC_WR_MODE` 设置。开机日志中的 `no high_speed pinctrl state` 只与 24 MHz 以上的传输有关，本批不受影响。

## 2. 接口在 Linux 中的名字

| 接口 | 设备 | 说明 |
|---|---|---|
| UART0–9 | `/dev/ttyS0`–`/dev/ttyS9` | `ttyS2` 是控制台，其余九路给业务设备。串口回环脚本 `uart-loop.py` 拒绝在 `ttyS2` 上测试。 |
| I²C2/3/4/6 | `/dev/i2c-2`、`-3`、`-4`、`-6` | 用 `i2cdetect -l`、`i2cdetect -y 2` 等命令检查。设备树没有声明气压计、磁力计等器件，由应用直接访问。 |
| SPI | `/dev/spidev0.0`、`/dev/spidev1.0`、`/dev/spidev1.1` | `spidev.ko` 随设备树匹配自动加载。 |
| CAN | `can0`、`can1` | 例：`ip link set can0 type can bitrate 1000000`，`ip link set can0 up`，`candump can0`，`cansend can0 123#11223344`。RK3588 控制器只支持经典 CAN 2.0。 |
| 网口 | GMAC0 → RK2，GMAC1 → NET1；USB2/USB3 → CH397A → NET2/NET3 | 与上一批相同。 |
| USB | USB0 双角色，USB1 主机 | USB 网卡驱动内建 cdc_ether、cdc_ncm、rndis_host、r8152、asix、ax88179。 |

## 3. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件：第 1 分区为启动 FAT（内核、DTB、initrd、extlinux），第 2 分区为 ext4 根文件系统。烧写和恢复方法与上一批相同，只是登录串口改到 UART2。[上一批引导与恢复说明](../20261128-0245/boot/README.md) |
| `SHA256SUMS` | 整盘压缩件的 SHA-256。 |
| Windows 烧写包 | RKDevTool 的“升级固件”页只接受瑞芯微 `update.img`，不能直接选这里的 `.img.xz` 或解压出的 `.img`，否则报“固件识别错误”或“加载固件失败”。用 [20261201-0237-win1](../20261201-0237-win1/) 的 ZIP，内含由本批整盘生成的 `update.img`。 |
| `kernel/` | 新 DTB、内核配置、三个内核补丁、比对表和设备树差异（相对 `20261128-0245` 和 `20261201-0222`）。 |
| `rootfs/` | 沿用 `20261201-0222` 的轻量版根文件系统、initrd、包清单、包锁定表、can-utils 源码与二进制及构建日志。 |
| `boot/image-layout.json` | 分区、启动文件和容量的回读记录。 |
| `validation/` | 发布回读和模拟启动的结果。 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游提交 `521f1ae` 的全部改动，与 `20261201-0222` 相同。 |

整盘压缩件 82,998,260 字节，SHA-256 为 `a7428fd783ebcbf2a1c0b087be5c2e70fc1c79107c0f538c55bbe40325938b9d`。根分区与 `20261201-0222` 逐字节相同：已用 357,384,192 字节，比 `20261128-0245` 多约 0.7 MB（i2c-tools 与 can-utils），可用 176,340,992 字节。

已完成的检查：

| 检查 | 结果 |
|---|---|
| 内核产物比对 | 本批重新编译内核。`Image`、配置、符号表、22 个模块与 `20261128-0245`、`20261201-0222` 相同。设备树与 0222 只差三个 `spi-max-frequency`。[比对表](kernel/compare.tsv) |
| 设备树静态校验 | 98 条接口信号与 12 条 eMMC 信号通过，选用引脚 90 个（比上一批多 CAN 的 4 个），无引脚冲突；控制台、spidev（10 MHz）、CAN、USB1 主机模式均按本批要求检查。 |
| 整盘回读 | GPT、FAT、ext4、启动文件、内核嵌入配置、模块版本和 110 个原理图球位全部通过。启动分区内只有 DTB 与 0222 不同，`Image`、`initrd.img`、`extlinux.conf` 相同。[回读记录](validation/readback.json) |
| 包与签名（0222 构建时） | 170 个 RPM 均校验 SHA-256 和 openEuler 签名，包数据库与锁定表一致，只比上一批多 `i2c-tools`。[轻量版包清单](rootfs/light.final.rpm.tsv) |
| 工具可执行（0222 构建时） | 在目标架构环境中检查 14 个 can-utils 程序能由板上加载器载入，`i2cdetect -V` 输出 4.3。 |
| 模拟启动（0222 构建时） | QEMU 虚拟机启动到 `rk1 login:`，无失败单元。模拟机不加载 RK1 设备树，本批内核、initrd 和根分区与 0222 相同，故未重跑。[0222 串口日志](../20261201-0222/validation/qemu-userspace.serial.log) |

## 4. 构建步骤

在项目根目录执行。本批只重编内核与设备树，根分区和 initrd 沿用 `20261201-0222`（其完整构建步骤见该批说明）。

```bash
id=20261201-0237
new=deliverables/rk1-oe2203sp3-rt62/$id
work=$PWD/tmp/rk1-$id
bash $new/kernel/rebuild.sh $work/kernel-build          # 应用 0001–0003，编译 Image、模块和 DTB
ln -s $work/kernel-build/src $work/kernel-src
ln -s $work/kernel-build/out $work/kernel-out
ln -s $work/kernel-build/modules $work/kernel-modules
mkdir -p $work/rootfs $work/pack
cp tmp/rk1-20261201-0222/rootfs/{rootfs.img,initrd.img} $work/rootfs/   # 根分区 SHA-256 ffb1e491…
cp -a tmp/rk1-20261201-0222/pack/tools $work/pack/                      # 本地 mtools
RK1_BUILD_ID=$id bash openeuler-sbc-sig/scripts/build.sh --board evb7-openEuler
```

## 5. 上板先测什么

以下各项在本批仍为**待实测**，只做过设备树、配置、文件系统回读和模拟启动检查。

1. 串口线接到 J56（UART2 M0），1500000 8N1，确认能看到启动日志、首次设置密码提示和 `rk1 login:`。Rockchip 启动固件和 U-Boot 默认也用 UART2 M0，最早的日志从哪里输出以实测为准。
2. `ls /dev/spidev*` 应有三个设备。以 10 MHz 或更低速率、按器件手册的模式读 WHO_AM_I 寄存器：ICM20602 应为 `0x12`，ICM42605 为 `0x42`，ICM42688 为 `0x47`。SPI 要经 FPGA 透传，FPGA 需放通对应信号。
3. `ip -details link show can0` 能看到时钟频率。设置波特率后与电调、BMS 或 CAN 分析仪互发，确认收发与终端电阻。CAN 同样经过 FPGA。
4. USB1 接 USB 网卡或激光雷达，`lsusb -t` 应看到主机端口枚举设备，`ip link` 出现对应网卡。
5. `i2cdetect -y 2`、`-y 3` 能扫到气压计、磁力计地址。

## 变更记录

- 2026-12-01　首版，取代 `20261201-0222`。SPI 设备最高速率由 100 MHz 改为 10 MHz，其余与 0222 相同。
- 2026-12-03　补充 Windows 烧写包 `20261201-0237-win1` 的位置，说明整盘镜像不能直接用于“升级固件”页。
