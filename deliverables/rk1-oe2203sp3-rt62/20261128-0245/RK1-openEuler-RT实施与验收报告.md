# RK1 openEuler RT 实施与验收报告

**构建 20261128-0245 的候选镜像已通过离线验收。** 镜像采用 openEuler 22.03 LTS SP3 AArch64、Rockchip BSP 和 openEuler rt62。在 AArch64 QEMU 上，交付的内核、initrd 和轻量 ext4 已启动到 `rk1 login:`。RK1 实板冷启动、实物接口和最坏调度延迟均待台架验收；正式版本尚待签发。[候选镜像](rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz) · [整盘回读结果](validation/candidate-readback.json) · [台架验收单](bench/台架验收.md)

| 发行标识 | 本次实测或取值 |
|---|---|
| 压缩件 SHA-256 | `eeeddf13fa32679be30afb415e2cf2c89cce4b10bf1797b55253b501ec9df1d6` |
| 大小 | 原始整盘 600,834,048 字节（573 MiB），xz 82,776,020 字节（78.94 MiB） |
| Linux 版本 | `5.10.0-rk1-rt62`，`PREEMPT_RT=y`、`HIGH_RES_TIMERS=y`、`HZ=1000`、`IKCONFIG=y` |
| 目标硬件 | 公开图的 RK3588 RK1 主处理器、单 RK806、板载 8 位 eMMC。具体可签发的板号、版次、DDR 和最小实装 eMMC 容量待登记 |
| 安装方式 | 在同板原厂备份副本上保留 loader、FIT 和环境，迁入本批 p1/p2。原厂机型的 SPL 按名称查找 `uboot`。直接以通用压缩件从 LBA 0 覆盖 eMMC 会擦掉引导材料 |

## 基线和原始问题

| 输入 | 实际使用的来源 |
|---|---|
| BSP | `openEuler-22.03-LTS-RK3588`，提交 `2d3fca5f358ac25dcb6a951d551e0d7625ae76f8`。冻结时未提交的两份 RK1 DTS/DTSI 和 Makefile 差异已进入板级补丁 |
| SBC | `master`，本地提交 `521f1ae01de979bf4c18d577be2c18cd1f2e9824`。计划中所列提交与当前 checkout 有出入，离线仓库、补丁和复建均使用表中提交 |
| RT | `kernel-rt-5.10.0-60.18.0.rt62.52.oe2203.src.rpm`，SHA-256 `f303ca6673e0447ae56f017e2ae837ba459935b8c040ab4bdd93012888c427ef`。从 spec 核对 Patch0、Patch1 及顺序，历史 RT 归档用于比对 |
| 板级真值 | 修订后 Excel 的 `Sheet1`，SHA-256 `b667b69f2c9b4f0cba323d81809315d536939d9858de20e8b22a2e1fd6b83417`。公开图 ZIP 的 SHA-256 为 `992584b11df73e05e8dd9cd6ba525c856971e9e562ec9fab51160fa524c23b91` |
| 用户空间和工具 | SP3 OS/everything 的 AArch64/noarch RPM；记录 NEVRA、来源 URL、SHA-256 和签名。交叉 GCC 12.3.1、GNU ld 2.41、Make 4.3、DTC 1.6.0。并附指定的 x86_64 SP3 构建容器、QEMU 工具镜像和交叉工具链 |

原 BSP 有 RK3588 外设实现，配置为 `PREEMPT_NONE`。另一棵历史 RT 树缺少 RK3588 eMMC 等匹配。历史 boot 暂存中的 `/init` 指向 x86-64 systemd；原厂默认命令又从旧 p2 读取 `boot.dtb` 和 `boot.bin`。这三项分别在内核、目标架构 initrd 和引导流程中处理。基线目录保存执行前的 Git 状态、补丁、原理图分件及固件摘要。[仓库基线](baseline/repositories.tsv) · [输入哈希](baseline/inputs-before.sha256) · [原厂固件检查](boot/factory-readback.txt) · [构建环境](baseline/build-host.txt)

## 实际改动

| 范围 | 实现与验证 |
|---|---|
| 实时内核 | 在独立 BSP worktree 移植 SRPM 两个补丁。37 个文件含 80 个重叠块，逐项记录 ARM64 中断返回、FP/SIMD、调度迁移、锁、RCU、IRQ、定时器、内存和串口处理。ARM64 配置关闭 KVM；标准 CPU 热插拔在 QEMU 验证。Android 专用 `pause_cpus/resume_cpus` 当前返回 `-EOPNOTSUPP`。 |
| 启动依赖 | RK3588 专用 DWCMSHC 匹配、RK806 SPI/MFD/稳压器、pinctrl、时钟、电源域、GPT、ext4 和串口控制台均编入 Image。串口编译及运行上限均为 10。22 个模块来自同一 `O=`；实盘读出的 vermagic 为 `5.10.0-rk1-rt62 SMP preempt_rt mod_unload aarch64`。 |
| 根文件系统 | `scripts/build_rootfs.sh --spec rk1-light` 和 `rk1-full` 选择独立规格。轻量版保留 RPM/DNF、C/C++ 运行库、证书、设备规则、许可证、串口、NetworkManager、SSH 和持久日志。移除通用音频、蓝牙、无线套件及 RK1 的 AP6398S 固件覆盖。物理串口首次设置管理员密码，网络维护使用 SSH 公钥。 |
| initrd | 在 SP3 AArch64 目标根中用 QEMU 用户态运行目标 dracut，传入实际 ABI 与模块目录。针对私有用户命名空间创建设备节点的限制，使用本次内核的 `gen_init_cpio` 补入节点元数据。解包检查 113 个 AArch64 ELF、脚本/动态解释器和 release 标记。initrd 与 rootfs 的 init 均解析至 `/usr/lib/systemd/systemd` 和 AArch64 动态加载器。 |
| 引导与镜像 | `evb7-openEuler.conf`、`build.sh`、`build_boot.sh`、`build_u-boot.sh`、`gen_image.sh` 和 `rk1_pack.py` 从本次输出取 Image、DTB 与 initrd。extlinux 参数从这份 DTB 的 `/chosen` 读取。按实占、文件系统开销及运行余量计算容量。RK1 打包只操作普通文件，回读两份 GPT、FAT、ext4 和启动引用。 |

原补丁、适配后的补丁、最终 config、savedefconfig、System.map、Module.symvers、模块索引、冲突明细与构建日志随包交付。SBC 集成补丁可以从冻结提交重放，覆盖原工作区已有改动和本批所需脚本。[内核移植记录](kernel/移植记录.md) · [逐路径冲突台账](kernel/logs/port-files.tsv) · [SBC 补丁](rebuild/sbc-rk1.patch) · [目标根文件系统交接](rootfs/HANDOFF.md)

## 从最终镜像回读

按 512 字节逻辑扇区记录。压缩件通过 `xz -t` 和 SHA-256 校验；解压后以只读工具核对主/备 GPT 的位置、CRC、分区边界和文件系统。FAT 的默认 extlinux 项实际引用 `/Image`、`/initrd.img` 和 `/rk3588-evb7-openEuler.dtb`。`console=ttyS0,1500000n8`、`root=/dev/mmcblk0p2`、`rootfstype=ext4`、`rootwait` 与 DTB 和 fstab 一致。[校验清单](SHA256SUMS) · [分区与文件摘要](boot/image-layout.json) · [完整离线验收日志](validation/candidate-readback.log)

| 分区 | 首扇区–末扇区（含） | 文件系统可用空间 | 分区 SHA-256 |
|---|---:|---:|---|
| p1 boot，FAT32 | 40,960–131,071 | 7,633,920 字节 | `45c3c160c84960f623ebf569affe33fefb144fa80ed00348abe751326eda4e5a` |
| p2 rootfs，ext4 | 131,072–1,171,455 | 176,009,216 字节 | `8cf9d01654635d3e3f38bb365637266bf0c5ad58ab749687352caef5eec5caf9` |

原厂 FIT 含两个相同槽位，旧 `uboot` 占用扇区 8192–16383，`syboot` 占用 16384–40959。通用候选包保留这些位置。同板迁移工具在原厂用户区备份的工作副本上保留 `uboot` 的 p3 条目和原字节，并将备份 GPT 放到实装容量末端。用本次候选压缩件和 768 MiB 模拟原厂备份完成了迁移演练，回读确认 p1、p2 和原厂 FIT 哈希，原始备份哈希保持一致。现场须记录候选压缩件、p1、p2 及同板副本各自的哈希。若按整块 eMMC 用户区的哈希签发，应以该板回读并完成冷启动的同一恢复镜像签发。[安装、临时 U-Boot 启动及恢复说明](boot/README.md) · [同板备份迁移工具](boot/prepare-on-backup.py) · [本批模拟迁移日志](validation/candidate-migration-rehearsal.log)

## 接口证据与台架状态

从最终 FAT 取出的 DTB 的 SHA-256 为 `f3ffe4be977143990ff40bc1e9ecb63a43e7ec986892142540270dabc796137f`。逐项联结 Excel 单元格和核心板图中的球位，核对 82 个带 GPIO 的信号和 28 个 USB 专用信号。接口共 98 条，另有 12 条 eMMC 信号；含 PMIC 与 PHY 复位的 86 个已选 GPIO-bank 引脚无重复。矩阵列出对应 DT 节点、复用、驱动、实物端和待填测试项。[110 行接口矩阵](bench/接口矩阵.tsv) · [DTB DMA 通道](kernel/logs/dtb-dma.tsv)

| 对象 | 离线核对 | 现场责任及通过条件 |
|---|---|---|
| eMMC、UART0 | `mmc0` 指向 8 位不可移除 eMMC，核对 RK806 的 3.3 V/1.8 V 供电。UART0 M2 使用 AL29/AL28，UART2 FIQ debugger 已关闭。 | 板卡和 FPGA 负责人提供板号、映射和容量。台架做 3 次冷启动与 3 次热重启，保存 UART0 登录、J56 早期日志和 eMMC 文件持久化结果。 |
| UART1–9 | UART0–9 的复用顺序为 M2/M1/M0/M2/M1/M1/M1/M0/M0/M2。UART0 采用控制台传输路径。 | 夹具负责人确认各路引出。逐路核对 TX/RX 字节数及 CRC，单列业务口 DMA 运行证据。 |
| I²C、SPI | I²C2/3/4/6 对应 M3/M0/M4/M1，I²C4 经 U24。SPI0/1 均为 M2、各有两个片选；SPI2 保留给 RK806。rk3x I²C 使用中断或轮询。 | 各 I²C 访问已知寄存器，各 SPI 片选用已知器件或回环夹具验波形与数据。器件、模式、速率及 DMA 须登记。 |
| USB | USB0/1 的双角色控制器、USB2/USBDP PHY 已启用。USB2/3 的两组 Host 对应 U8/U9 CH397A。 | USB0/1 逐口做正反插、角色、速率和数据核验，USB0 另验恢复识别。J194 目前只证实 D+/D−，硬件方须提供 USB1 SuperSpeed 出口或版次资料。 |
| 以太网 | GMAC1 → RTL8211FI → NET1；GMAC0 → RTL8211FI → RK2。两个 MDIO 总线 PHY 地址各为 1，低有效复位为 GPIO3_B7、GPIO3_C7。 | NET1 用千兆对端，GMAC0 用 RK2，NET2/NET3 各自验 100 Mbit/s、双向及并发传输并记录错误数。 |

## 轻量化、扩展与实时性

对照版与轻量版使用相同的内核、DTB、initrd、22 个模块、板型、维护入口和分区计算规则。RPM 数量排除导入公钥形成的虚拟记录。ext4 实占按文件系统总块数减空闲块数计算，含元数据和 journal。[轻量版原始测量](rootfs/light.final.metrics) · [对照版原始测量](rootfs/full.final.metrics) · [对照整盘测量](validation/full-control-layout.json)

| 指标 | 对照版 | 轻量版 |
|---|---:|---:|
| RPM 个数 | 260 | 169 |
| ext4 实占字节 | 610,435,072 | 356,667,392 |
| ext4 逻辑字节 | 869,269,504 | 532,676,608 |
| ext4 可用字节 | 258,834,432 | 176,009,216 |
| 原始整盘字节 | 937,426,944 | 600,834,048 |
| 压缩整盘字节 | 143,899,128 | 82,776,020 |

轻量版 ext4 实占节省 253,767,680 字节（41.57%），压缩整盘节省 61,123,108 字节。保留较大的 Python 运行库供 DNF 维护，保留 glibc、coreutils 和 util-linux 支持启动与故障处理。容量为持久日志、运行和升级分别预留 32、16、64 MiB。journald 单文件上限为 4 MiB，内存日志上限为 8 MiB。实际增长、冷启动时长、空闲内存及默认服务运行集待同板测量。[逐包清单](rootfs/light.final.rpm.tsv) · [最大软件包](rootfs/light.largest-rpms.tsv) · [目录用量](rootfs/light.final.dirs.txt) · [已启用单元](rootfs/light.final.enabled.txt)

台架工具独立安装，增量为 10,399,744 字节。可选 CPU 图像包按 JPEG 场景选取，安装树增加 1,273,856 字节，在目标用户态对固定 8×8 样图完成编码和解码比对。基础版保留 C/C++ 运行环境，libpng 由已有依赖引入；OpenCV、RKNN、训练框架和 NPU 运行时均未预装。[台架工具包](rootfs/bench-offline.tar.xz) · [可选图像包](rootfs/image-offline.tar.xz) · [扩展实测日志](rootfs/extensions.log)

双核 AArch64 QEMU 已验证 `/sys/kernel/realtime=1`、FIFO 调度、绝对定时器、CPU1 热插拔和任务迁移。系统启动验证使用 virtio 块设备和 PL011 串口并指定模拟机启动参数。该环境没有 RK1 的电源、温度和 IRQ 拓扑。RK1 空载 30 分钟、负载 2 小时的直方图、P99、P99.9 和最大延迟目前均无实测值；已有的最坏延迟预算也未取得。台架单给出采集参数、并发负载和分位数计算口径。[QEMU RT 原始日志](kernel/logs/qemu-virt-serial.log) · [实际用户空间启动日志](validation/qemu-userspace-serial.log) · [台架采集脚本](bench/collect.sh)

## 复建与签发

从本仓库根目录执行以下命令。复建目标使用新的空路径；完整入口会还原两份冻结 Git 仓库，应用补丁，使用锁定工具链和 RPM，生成目标 initrd、镜像及回读 JSON。实测宿主为 Ubuntu 24.04 x86_64，需可用的本机 Docker、GNU 构建工具、设备树/FAT/ext4/GPT 工具、Python 3.11+、openpyxl、pdftotext、xz 和 zstd。脚本将 mtools 与用户目录构建工具展开到新工作区。原始 SRPM、原厂参考、Excel、原理图、编译器和所用容器均随交付提供。

```bash
D="$PWD/deliverables/rk1-oe2203sp3-rt62/20261128-0245"
(cd "$D" && sha256sum -c SHA256SUMS)
bash "$D/rebuild/rebuild.sh" "$PWD/tmp/rk1-fresh-workspace"
```

独立复建得到逐字节一致的 Image、DTB、内核配置、符号表、模块和 initrd，两次整盘都通过离线验收。另一轮全新 RPM 事务产生的 ext4 与本批容量、已用块数和包清单一致；13,212 条路径中 13,206 条的类型、权限、属主、属组和内容一致。6 条差异位于 RPM/DNF 数据库及 Java 信任库，已核实 145 个证书一致。新生成 ext4 的文件系统元数据及事务内容会改变整盘哈希，因此实机验收绑定本报告首表的压缩件。隔离负对照逐一检出了 x86-64 initrd、非 RT 嵌入配置、旧 ttyS2、缺 RK3588 eMMC 匹配、错 ABI 模块及备用 GPT 损坏。[内核复建比对](kernel/logs/rebuild-compare.tsv) · [根文件系统逐路径差异](validation/rootfs-content-comparison.json) · [复建整盘回读](validation/rebuild-readback.json) · [负对照结果](validation/negative-controls.txt)

已在全新目录直接运行交付的 `rebuild/rebuild.sh`，从离线源码、工具链与 RPM 构建到镜像回读，全程退出码为 0。要重新得到本批**相同的压缩件哈希**，可以使用独立复建的内核和随包保存的 `rootfs/light.final.img.xz`、`rootfs/initrd.img` 重打包；本次已实际比对，镜像哈希与分区清单均一致。整盘清单用于验镜像，材料清单用于验全部随件。[完整入口执行日志](validation/end-to-end-rebuild.log) · [完整入口回读](validation/end-to-end-readback.json) · [固定载荷重打包验证](validation/exact-repack.log) · [交付材料哈希](MATERIALS.sha256)

本机构建时仅发现宿主 NVMe，未发现 RK1 USB 串口或 eMMC，也未取得远程台架接入信息。硬件负责人须补齐板号、容量、FPGA 映射及 USB1 出口，台架负责人登记 I²C/SPI 夹具、四路网口对端并回填测量。项目负责人确认镜像与延迟预算后，按同一哈希核实冷启动、接口结果与剩余限制，再签发正式版本。[台架探测记录](baseline/bench-discovery.txt) · [逐项实测记录表](bench/台架记录.tsv)
