# RK1 openEuler 实时系统实施与验收报告

**文档目的**　帮助负责人判断这批系统能否上板、离正式发布还差哪些证据，帮助工程师找到对应的安装文件和测试记录。

**适用读者**　项目负责人、负责系统集成和维护的工程师、板卡及 FPGA 工程师、地面台架测试人员。

**所属部门（项目分工）**　系统集成与验收组负责判断是否达到发布条件。内核与实时移植组、根文件系统组、启动与镜像组提供各自的构建和检查记录。

**主要内容**　本批交付的文件和大小、原厂板怎样保留启动能力、系统精简了多少、电脑上已经验证什么，以及哪些项目必须等 RK1 真板确认。

## 本批能交付到哪一步

**构建号 `20261128-0245` 已通过离线验收，可以进入地面台架测试。** 工程师从最终镜像重新读出了内核、板卡配置和系统文件，又用 QEMU 在电脑上模拟一台 64 位 ARM 机器，实际看到 `rk1 login:` 登录提示。项目还需要一块已知版次的 RK1 来证明断电后能自动启动、各个实物插口能工作、最坏调度延迟满足要求。当前状态为候选版，正式签发待这些实测完成。[最终镜像的回读结果](validation/candidate-readback.json) · [模拟机登录日志](validation/qemu-userspace-serial.log)

| 使用场景 | 文件或数值 | 该怎样理解 |
|---|---|---|
| 下载和传输 | `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz`，82,776,020 字节（78.94 MiB） | 这是压缩后的候选镜像。用随附的 `SHA256SUMS` 核对内容是否与本批相同。 |
| 打开候选镜像 | 解压后为 600,834,048 字节（573 MiB） | 里面有 Linux 的启动分区和系统分区。前部留出了原厂启动程序的位置。 |
| 准备实际写回设备的文件 | `rk1-same-device.img`，大小等于该板 eMMC 用户区容量 | eMMC 是焊在板上的存储芯片。先完整备份该板，再在备份副本中放入新分区。直接把通用候选镜像从第 0 扇区写到设备上，会擦掉原厂启动程序。 |
| 确认适用硬件 | 原理图上的 RK3588 主处理器 RK1，单 RK806 电源管理芯片，8 位 eMMC | 台架人员还需登记实物板号、主板版次、DDR 内存配置、FPGA 版本和 eMMC 容量。 |

本报告对应的压缩件 SHA-256 为 `eeeddf13fa32679be30afb415e2cf2c89cce4b10bf1797b55253b501ec9df1d6`。SHA-256 是由文件内容算出的校验值，下载后以及签发前均可用来核对。现场人员按安装手册准备同板副本，再按台架手册测试。[候选镜像](rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz) · [镜像校验清单](SHA256SUMS) · [安装和恢复手册](boot/README.md) · [台架验收单](bench/台架验收.md)

## 为了让 RK1 启动，改了哪些地方

### 保留板卡驱动，给 Linux 加入实时调度

内核负责安排 CPU 工作，也负责驱动硬件。原瑞芯微板卡支持代码（BSP）能识别 RK3588 和电源芯片，但采用 `PREEMPT_NONE` 配置。历史实时内核具备实时调度能力，却缺少本板 eMMC 等设备的匹配项。这次在瑞芯微 Linux 5.10.0 的独立源码副本中合入 openEuler 的两个 rt62 补丁，使同一个内核兼顾这两件事。

37 个文件中有 80 处修改重叠。内核组逐处处理任务调度、共享数据访问、硬件中断、定时器、内存和串口等差异。最终版本为 **`5.10.0-rk1-rt62`**，启用实时抢占（`PREEMPT_RT=y`）和高精度定时器（`HIGH_RES_TIMERS=y`），常规定时节拍为每秒 1000 次（`HZ=1000`）。构建时还将实际配置放入内核文件（`IKCONFIG=y`），便于以后核对。该 ARM64 配置关闭 KVM 虚拟化。Android 专用的 `pause_cpus/resume_cpus` 接口返回 `-EOPNOTSUPP`，标准 CPU 上下线功能已在模拟机验证。[内核移植记录](kernel/移植记录.md) · [逐文件修改记录](kernel/logs/port-files.tsv)

eMMC 控制器（DWCMSHC）、RK806 经 SPI 通信所需的驱动和稳压器、引脚选择、时钟、电源控制、串口控制台、分区表及 ext4 支持均直接编入内核。这样在 Linux 还没读到系统盘时，它就能给存储供电并读盘。串口编译和运行上限均为 10。另有 22 个可单独加载的驱动模块，在最终镜像中读出的版本标记为 `5.10.0-rk1-rt62 SMP preempt_rt mod_unload aarch64`，与交付内核匹配。[模块及版本记录](kernel/logs/modules-vermagic.tsv)

### 换成 RK1 能执行的早期启动程序

启动时，内核先打开一个小文件包 `initrd.img`，用里面的程序找到并挂载真正的系统盘。旧工作目录里的第一个启动程序 `/init` 指向给 x86-64 电脑编译的 systemd，ARM 处理器无法执行。本次在 openEuler 22.03 LTS SP3 的 AArch64 环境中，通过 QEMU 运行目标系统的 dracut 工具，明确指定本次内核版本和驱动目录。构建环境不能直接创建设备节点，改用同次内核生成的 `gen_init_cpio` 把节点名称和设备号写进启动包。

解包后逐一检查了 113 个 ARM64 程序和库文件（ELF 格式）、脚本使用的解释器、加载动态库的程序以及内核版本标记。启动包内的 `/init` 和正式系统里的 `/sbin/init` 最终都指向 AArch64 的 `/usr/lib/systemd/systemd`。[启动包架构检查](rootfs/initrd.arch.json) · [系统软件交接说明](rootfs/HANDOFF.md)

### 让引导程序读到本批启动文件

通电后，原厂引导程序 U-Boot 先于 Linux 运行。原厂默认命令从旧第 2 分区找 `boot.dtb` 和 `boot.bin`。本批采用第 1 分区放启动文件、第 2 分区放根文件系统的布局。根文件系统（rootfs）就是登录后看到的 `/`，包含系统服务、库、工具和配置。

启动与镜像组修改了板型文件 `evb7-openEuler.conf`、`build.sh`、`build_boot.sh`、`build_u-boot.sh`、`gen_image.sh` 和 `rk1_pack.py`。打包脚本只操作普通文件，从本批输出目录取内核 `Image`、硬件配置文件（设备树 DTB）和 `initrd.img`。引导菜单 extlinux 的参数从这份 DTB 的 `/chosen` 节点读取，三份文件和菜单因此能一起核对。[SBC 构建脚本补丁](rebuild/sbc-rk1.patch) · [原厂启动文件检查](boot/factory-readback.txt)

## 存储分区和恢复演练

每个扇区为 512 字节，下面的起止编号均包含在分区内。GPT 是记录这些分区位置的表，磁盘前后各存一份。压缩件通过 `xz -t` 和 SHA-256 检查。解压后，检查器以只读方式核对主、备 GPT 的位置和 CRC 校验值，并从两个分区内重新读取文件。[分区及启动文件校验值](boot/image-layout.json) · [整盘检查日志](validation/candidate-readback.log)

| 分区 | 起止扇区 | 可用空间 | 分区内容的 SHA-256 |
|---|---:|---:|---|
| p1，FAT32，放启动文件 | 40,960–131,071 | 7,633,920 字节 | `45c3c160c84960f623ebf569affe33fefb144fa80ed00348abe751326eda4e5a` |
| p2，ext4，放根文件系统 | 131,072–1,171,455 | 176,009,216 字节 | `8cf9d01654635d3e3f38bb365637266bf0c5ad58ab749687352caef5eec5caf9` |

p1 的默认菜单项实际引用 `/Image`、`/initrd.img` 和 `/rk3588-evb7-openEuler.dtb`。菜单和 DTB 均用 `console=ttyS0,1500000n8` 指定调试串口，用 `root=/dev/mmcblk0p2 rootfstype=ext4 rootwait` 指定等待 eMMC 第 2 分区出现。系统的挂载清单 `fstab` 也将根目录指到同一分区。

原厂存储另有一段名为 `uboot` 的引导程序，占扇区 8192–16383，包含两个相同的固件槽位（FIT）。旧 `syboot` 占扇区 16384–40959。最先运行的一段启动代码（SPL）会按名字找 `uboot`。同板迁移工具因此保留原厂字节，在工作副本的 GPT 中保留名为 `uboot` 的第 3 项（p3），再把备份 GPT 放到这块存储的实际末端。用本批候选镜像和 768 MiB 的模拟原厂备份做过完整演练，p1、p2 和原厂引导内容的校验值都符合预期，原始备份也通过复核。[同板备份迁移工具](boot/prepare-on-backup.py) · [模拟迁移日志](validation/candidate-migration-rehearsal.log)

现场分别登记候选压缩件、p1、p2 和该板专用整盘副本的校验值。两个分区要在首次开机前回读，与写入前的内容核对。若验收合同按整块 eMMC 用户区签发，以该板写后回读并完成冷启动的同一份恢复镜像为准。

## 系统小了多少，还能做什么

根文件系统组选用同一内核、DTB、启动包和 22 个模块制作两版，两版都保留串口维护、网络和故障日志。对照版使用原通用软件清单，轻量版通过 `scripts/build_rootfs.sh --spec rk1-light` 选包，对照规格名为 `rk1-full`。下表的 RPM 数是实际软件包数量，已扣除导入公钥的虚拟记录。ext4 的“已用”按文件系统的总块数减空闲块数计算，包含它自己的管理数据和日志。[轻量版测量](rootfs/light.final.metrics) · [对照版测量](rootfs/full.final.metrics) · [对照整盘数据](validation/full-control-layout.json)

| 比较项 | 对照版 | 轻量版 |
|---|---:|---:|
| 已装 RPM 软件包 | 260 个 | 169 个 |
| 根文件系统已用 | 610,435,072 字节 | 356,667,392 字节 |
| 根文件系统总容量 | 869,269,504 字节 | 532,676,608 字节 |
| 根文件系统可用 | 258,834,432 字节 | 176,009,216 字节 |
| 解压后的整盘大小 | 937,426,944 字节 | 600,834,048 字节 |
| 传输用压缩件大小 | 143,899,128 字节 | 82,776,020 字节 |

**根文件系统少占 253,767,680 字节，减少 41.57%。** 压缩整盘小了 61,123,108 字节。主要省去音频、蓝牙、无线软件及额外复制的 AP6398S 固件。保留 Python 供软件包管理工具 DNF 使用，保留 glibc、coreutils、util-linux、C/C++ 运行库、证书、设备规则和许可证，确保能启动、查故障和维护。首次在物理串口设置管理员密码后，可配 SSH 公钥进行网络维护。[逐包清单](rootfs/light.final.rpm.tsv) · [最大的软件包](rootfs/light.largest-rpms.tsv) · [目录用量](rootfs/light.final.dirs.txt)

容量设计为持久系统日志、运行和升级分别留出 32、16、64 MiB。journald 管理的单个持久日志文件上限为 4 MiB，内存日志合计上限为 8 MiB。已启用的服务有离线清单。实板还需比较两版真正运行的服务、开机时间、日志增长和同一空闲时刻的可用内存。[启用的服务](rootfs/light.final.enabled.txt)

台架工具单独安装，安装目录增加 10,399,744 字节。图像扩展包在 CPU 上处理 JPEG，包含 `libjpeg-turbo`、`libjpeg-turbo-utils` 和 `turbojpeg`，安装目录增加 1,273,856 字节。在目标系统环境中，一张固定的 8×8 灰色样图完成了编码、解码和逐字节比对。基础系统因其他软件需要而带有 libpng。整套 OpenCV、RKNN、训练框架和神经网络处理器（NPU）的运行库均未预装。[台架工具包](rootfs/bench-offline.tar.xz) · [JPEG 图像扩展包](rootfs/image-offline.tar.xz) · [扩展测试日志](rootfs/extensions.log)

## 真板还需完成的验收

从最终镜像取回的 DTB 校验值为 `f3ffe4be977143990ff40bc1e9ecb63a43e7ec986892142540270dabc796137f`。工程师把 Excel 的单元格对到核心板原理图的“球位”（芯片底面焊点编号），再核对 Linux 的引脚配置。共检查 **98 条接口信号和 12 条 eMMC 信号**，其中 82 条能对应到通用引脚（GPIO），28 条是 USB 专用信号。另一次检查统计了含电源芯片和网口复位在内的 86 个已选 GPIO 引脚，没有发现重复占用。这些数字说明接线表与软件配置的核对范围，实物收发要逐路留记录。[110 行接口对照](bench/接口矩阵.tsv) · [直接搬运数据的通道配置（DMA）](kernel/logs/dtb-dma.tsv)

| 对象 | 已核实的配置 | 谁来测，记录什么 |
|---|---|---|
| eMMC 和调试串口 | `mmc0` 指向 8 位板载 eMMC，RK806 提供 3.3 V、1.8 V。UART0 M2 从 AL29 发、AL28 收，UART2 的 FIQ 调试器已关闭。 | 硬件人员登记容量和 FPGA 引出。台架人员做 3 次断电冷启动、3 次热重启，保存 UART0 登录和 J56 早期日志，校验重启后保留的测试文件。 |
| 业务串口 UART1–9 | UART0 至 UART9 的引脚组依次是 M2、M1、M0、M2、M1、M1、M1、M0、M0、M2。UART0 用于 Linux 控制台。 | 接回环夹具，逐路比较发送和接收的字节数及 CRC 校验值。另记业务串口是否实际用到 DMA。 |
| I²C 和 SPI 器件 | I²C2/3/4/6 分别用 M3/M0/M4/M1，I²C4 经 U24 电平转换器。SPI0/1 均选 M2，每组两个片选，SPI2 连接 RK806。I²C 的 rk3x 驱动通过中断通知或主动查询完成收发。 | 用已知器件分别读 I²C 寄存器。四个 SPI 片选各自回读数据并观察片选线波形，登记器件、模式、速率及 DMA 观测结果。 |
| USB | USB0/1 控制器可作主机或设备，相应收发电路已启用。USB2/3 作为主机，分别连到 U8/U9 两颗 CH397A。 | USB0/1 都验正反插、角色、速率和数据，USB0 另验恢复设备识别。J194 只确认了 D+/D− 两根 USB 2.0 线，硬件人员需指明 USB1 的 SuperSpeed 高速线实际出口或提供对应版次图纸。 |
| 以太网 | GMAC1 经 RTL8211FI 接面板 NET1，GMAC0 经另一颗同型芯片接 RK2。各自管理总线（MDIO）的芯片地址均为 1，GMAC0、GMAC1 的复位脚分别为 GPIO3_C7、GPIO3_B7，均为低电平复位。 | NET1 接千兆对端，GMAC0 接 RK2。NET2、NET3 分别接百兆对端，测单口双向和双口并发，保存协商速率与错误数。 |

**实时功能与实际延迟要分别记录。** 双核 AArch64 QEMU 已读到 `/sys/kernel/realtime=1`，并验证 FIFO 实时调度、绝对定时器、CPU1 上下线及任务迁移。模拟机使用 virtio 虚拟磁盘和 PL011 串口，供电、温度及硬件中断分布均与 RK1 实板不同。[实时内核运行日志](kernel/logs/qemu-virt-serial.log)

台架上先空载 30 分钟，再同时读写网络、eMMC 和串行接口至少 2 小时。用 `cyclictest` 测量任务比预定唤醒时间晚了多少，保存原始直方图和样本数。P99、P99.9 分别表示 99%、99.9% 的样本延迟在该值以内，最坏一次看最大值。本批还没有真板实测值，也没有取得项目约定的最大延迟上限。[台架采集脚本](bench/collect.sh)

构建机当时仅识别到本机 NVMe 硬盘，无 RK1 串口、板载 eMMC 或远程台架。硬件人员需补齐板号、接线及 USB1 高速出口。台架人员登记夹具和四路网络对端，在逐项记录表填写测量值和原始日志路径。项目负责人确认镜像大小预算与延迟上限后，由系统集成与验收按同一校验值核实结果，再签发正式版。[台架接入检查](baseline/bench-discovery.txt) · [逐项实测记录表](bench/台架记录.tsv)

## 维护人员如何核对来源和重新构建

| 构建输入 | 本批使用的版本及核对依据 |
|---|---|
| 瑞芯微 BSP | `openEuler-22.03-LTS-RK3588`，提交 `2d3fca5f358ac25dcb6a951d551e0d7625ae76f8`。本地两份 RK1 DTS/DTSI 和 Makefile 的修改已收进板级补丁。 |
| 单板系统构建脚本（SBC） | `master`，实际提交 `521f1ae01de979bf4c18d577be2c18cd1f2e9824`。早期计划所记提交有出入，离线仓库、补丁和本批重建均使用这里的版本。 |
| rt62 实时补丁 | 源码包 `kernel-rt-5.10.0-60.18.0.rt62.52.oe2203.src.rpm`，SHA-256 为 `f303ca6673e0447ae56f017e2ae837ba459935b8c040ab4bdd93012888c427ef`。按包内 spec 配方核实 Patch0、Patch1 及顺序。 |
| 接口和硬件 | 修订 Excel 的 `Sheet1`，SHA-256 为 `b667b69f2c9b4f0cba323d81809315d536939d9858de20e8b22a2e1fd6b83417`。公开图 ZIP 的 SHA-256 为 `992584b11df73e05e8dd9cd6ba525c856971e9e562ec9fab51160fa524c23b91`。 |
| 软件包与工具 | SP3 OS/everything 源的 AArch64 和与架构无关的 RPM，逐包记录名称、完整版本、架构、来源、校验值和签名。交叉编译器 GCC 12.3.1、链接器 GNU ld 2.41、Make 4.3、设备树编译器 DTC 1.6.0，另附 x86_64 SP3 构建容器与 QEMU 工具镜像。 |

交付包中保存了原补丁、适配补丁、最终配置、最小配置 `savedefconfig`、定位符号用的 `System.map` 和 `Module.symvers`、模块索引及构建日志。这些文件可追查构建时的每一项选择。[仓库版本](baseline/repositories.tsv) · [构建前的输入校验值](baseline/inputs-before.sha256) · [构建环境](baseline/build-host.txt)

从本仓库根目录执行下面的命令。先核对手头的压缩件，再给脚本一个新的目录名。实测环境为 Ubuntu 24.04 x86_64，需本机 Docker、GNU 编译工具、设备树和分区工具、Python 3.11+、openpyxl、pdftotext、xz、zstd。脚本会把 mtools 等工具展开到新工作区，并用随包保存的源码、RPM 和工具链重新生成镜像与检查结果。

```bash
D="$PWD/deliverables/rk1-oe2203sp3-rt62/20261128-0245"
(cd "$D" && sha256sum -c SHA256SUMS)
bash "$D/rebuild/rebuild.sh" "$PWD/tmp/rk1-fresh-workspace"
```

独立重建中，内核、DTB、配置、符号表、驱动模块和 initrd 逐字节一致。重新安装 RPM 后得到的 ext4 容量和已用块数也相同。对比 13,212 条路径，其中 13,206 条的文件类型、权限、所属用户和组、内容均相同。6 条差异来自 RPM/DNF 的事务数据库及 Java 证书库文件，两份证书库的 145 个证书已核对一致。这些差异及文件系统自身的管理数据会改变整盘校验值。固定使用随包的 `rootfs/light.final.img.xz`、`rootfs/initrd.img` 和独立重建的内核重打包，则已得到与本批相同的压缩件和分区清单。[内核重建比对](kernel/logs/rebuild-compare.tsv) · [系统文件差异](validation/rootfs-content-comparison.json) · [重建镜像回读](validation/rebuild-readback.json) · [固定输入重打包验证](validation/exact-repack.log)

完整入口从新目录运行到镜像回读，退出码为 0。另用独立副本故意放入错误文件，确认检查器能指出旧 x86-64 initrd、非实时内核配置、错误的 `ttyS2`、缺少 RK3588 eMMC 匹配、版本不合的模块和损坏的备用 GPT。验镜像用 `SHA256SUMS`，验全部交付材料用 `MATERIALS.sha256`。[完整入口日志](validation/end-to-end-rebuild.log) · [完整入口回读](validation/end-to-end-readback.json) · [错误样本的检查结果](validation/negative-controls.txt) · [全部材料校验清单](MATERIALS.sha256)

## 变更记录

- 2026-11-28　补充读者、用途与项目分工。分开说明下载文件和同板写入文件，按启动、精简和真板验收解释测量口径，并增加现场人员的阅读入口。
