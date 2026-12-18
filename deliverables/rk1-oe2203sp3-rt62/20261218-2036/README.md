# RK1 镜像 20261218-2036（调试网口按控制器识别，内核编译增加调优选项开关）

**文档目的**　说明本批相对 `20261218-1928` 改了什么、为什么改、没有改什么、上板怎样确认，以及已经做过的检查。

**适用读者**　烧写和台架测试人员、实时应用开发人员、维护内核与镜像的构建人员。

**主要内容**　本批改动、没有改的、实时性测试台、上板检查、产物和校验、已完成的检查、构建步骤。

## 1. 本批改动

### 1.1 调试网口的出厂地址按 GMAC1 控制器识别

**问题**　调试网口（面板 NET1，GMAC1，控制器地址 `fe1c0000`）的出厂静态地址 `192.168.137.100` 由 NetworkManager 的连接 `debug-eth1` 配置。1928 及以前各批，这个连接按网口名 `eth1` 绑定。网口名是内核按驱动加载的先后顺序分配的：正常时 GMAC0 为 `eth0`、GMAC1 为 `eth1`、两块 CH397A USB 网卡为 `eth2`、`eth3`。GMAC0 一旦没有出现（设备树中停用、PHY 初始化失败等），GMAC1 就成了 `eth0`，第一块 USB 网卡成了 `eth1`：出厂地址和只在这个地址上开放的密码登录都跑到 USB 网卡上，调试网口反而改用 DHCP，电脑连不上。QEMU 中模拟了这种情形（调试网卡被命名为 `eth0`），1928 的根分区确实把 `192.168.137.100` 配到了另一块网卡上（[对照记录](validation/debug-port-control/)）。

**修正**　连接 `debug-eth1` 不再写网口名，改为按网卡在系统中的物理位置匹配（udev 的 `ID_PATH`，GMAC1 为 `platform-fe1c0000.ethernet`）：

```
[match]
path=platform-fe1c0000.ethernet
```

无论 GMAC1 被命名为 `eth1` 还是别的名字，出厂地址都在面板 NET1 上，也不会落到其他网卡。连接名仍为 `debug-eth1`，`nmcli` 的用法不变；正常情况下 GMAC1 仍叫 `eth1`。SSH 的密码登录规则本来就按地址（`Match LocalAddress 192.168.137.100`）判断，不受影响。构建时检查该连接含这一行且没有 `interface-name`。

**在 QEMU 中运行本镜像**　QEMU 的 virtio 网卡不是 GMAC1，这个连接不会作用在它上面。本项目的 QEMU 测试脚本（`configs/rk1/qemu-debug-port.py`、实时性测试台的 `tests/qemu_vm.py`）在一次性副本中把这一行换成 virtio 网卡的路径，其余不变。

### 1.2 内核编译：调优选项开关

`kernel/rebuild.sh` 可以在 `rt.fragment` 之外再加入命名的调优选项，用于对比测试：

| 选项 | 文件 | 内容 |
|---|---|---|
| `o2` | `kernel/tuning/o2.cfg` | 内核用 `-O2` 编译，代替默认配置的 `-Os` |
| `jump-label` | `kernel/tuning/jump-label.cfg` | 打开静态键（`CONFIG_JUMP_LABEL`）：跟踪点、调度器和网络中的开关直接改写在代码里，不再每次调用时判断 |

- **选择**　默认读 `kernel/TUNING`（本批为空，即交付的内核）；对比测试时用环境变量覆盖，例如 `RK1_TUNING="o2 jump-label"`。选项名写错或重复时立即停止。
- **检查**　编译前逐行核对 `rt.fragment` 和所选选项文件中的每一行都在最终 `.config` 中成立（后面的文件覆盖前面的）。以前只核对其中几项；`merge_config.sh` 遇到依赖不满足、被 Kconfig 丢掉的选项只给警告，现在会停止编译。`rt.fragment` 的 103 项全部成立。
- **内核身份**　选了调优选项的内核，`uname -v` 变为 `#1+o2+jump-label SMP PREEMPT_RT 2026-12-18 03:35:00 UTC`（选项名写在版本号后）。`uname -r` 和模块的 vermagic 不变，而实时性测试台按 `uname -r` 加 `uname -v` 选择测量模块，所以为某一组选项编译的模块不会被装到另一组选项的内核上。`-O2` 和静态键会改变内核数据结构的布局，外部驱动同样必须按所用内核重新编译。
- **整盘打包**　驱动模块装在根分区中。对比用的内核要走完整的构建流程（内核、根分区 finalize、整盘、Windows 包），不能只替换启动分区里的 `Image`。

本批没有选调优选项，内核与 1928 逐字节相同。为确认开关可用，另外编译了 `RK1_TUNING="o2 jump-label"` 的内核（只编译，未打包）：106 项全部成立，`uname -v` 带选项名，`Image` 从 26,444,288 字节增大到 29,946,368 字节，`.config` 的差别只有这两项及其连带的 `ARM64_LSE_ATOMICS`（[记录](validation/kernel-tuning/)）。

### 1.3 实时性测试台 1.5.0

板端程序记录测试期间各网口的链路变化，报告列出测量期间网口断开的工况，见 [20261218-2036-rtbench1](../20261218-2036-rtbench1/)。

## 2. 没有改的

| 项目 | 说明 |
|---|---|
| 内核程序与驱动模块 | `Image`、内核配置、`System.map`、`Module.symvers`、设备树和 22 个模块与 1928 逐字节相同（[比对表](kernel/compare.tsv)），`uname -v` 仍为 `#1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC`。实时性测试台 1.4.0 和 1.5.0 的测量模块都可以加载 |
| 内核参数 | 与 1928 相同：`console=ttyS2,1500000n8 ro root=/dev/mmcblk0p2 rootfstype=ext4 init=/sbin/init rootwait cpufreq.default_governor=performance cgroup.memory=nokmem` |
| 根分区 | 按 verify、userspace、finalize 三个阶段重新构建。与 1635、1928 的根分区相比，13,263 个路径中只有调试网口的连接文件不同；另有软件包数据库、dnf 历史和 Java 证书库，这几项每次构建都会变（[比对记录](validation/compare-20261218-1928.json)） |
| 启动、CPU、DDR、分区 | 不用 initrd、根分区先只读挂载；CPU 为 RK3588J 普通模式，DDR 固定 2112 MHz，A76 核默认不进入深度睡眠；DDR loader、U-Boot、分区位置和名称与 1928-win1 相同，重新烧写后 `/data` 保留 |

## 3. 实时性测试台

使用 [20261218-2036-rtbench1](../20261218-2036-rtbench1/) 中的 1.5.0。1.4.0 仍可使用，只是不记录网口链路。

## 4. 上板检查

```
nmcli -t -f NAME,DEVICE connection show --active   # 含 debug-eth1:eth1
udevadm info -q property -p /sys/class/net/eth1 | grep ID_PATH   # ID_PATH=platform-fe1c0000.ethernet
ip -4 addr show eth1                                # 192.168.137.100/24
uname -v                                            # #1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC
systemctl --failed                                  # 没有失败的服务
```

[1635 说明](../20261218-1635/README.md)第 4、5 节和 [1928 说明](../20261218-1928/README.md)第 3 节的检查同样适用于本批。用测试台 1.5.0 做标准测试时，报告“结论”中应有“网口链路”一条（各网口一直保持连接）；若出现“测试期间网口断开”，先排查网线、电脑网口和供电，再重测列出的工况。

## 5. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。72,413,720 字节，SHA-256 `05fb5f75ce6c85d52ec03f61a67d03da7aabd2bfe7bf634a0d62de07d82058c7` |
| Windows 烧写包 | [20261218-2036-win1](../20261218-2036-win1/)。`update.img` 的 SHA-256 为 `6dfa009e652f4b9fb9dd833054e71f9f0f68b304a2ca4bcccf3349b187c97375`，ZIP 为 `e0aef17abe211503ed8260b72492a2214c5a2f4c69332ee62b1671af90ec0930`。[核对记录](../20261218-2036-win1/verification.json) |
| `kernel/` | 补丁 0001–0011、`rt.fragment`、调优选项 `tuning/`、本批的选择 `TUNING`（空）、`rebuild.sh`、内核配置、DTB、[与 1928 的比对](kernel/compare.tsv)、编译日志和接口表核对日志 |
| `rootfs/` | 本批根文件系统的软件包锁定表、各阶段记录和 can-utils |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动。与 1928 相比：`configs/rk1/inside.sh` 中调试网口连接改按控制器匹配并在构建时检查；`configs/rk1/qemu-debug-port.py` 改为两次启动（调试网卡分别命名为 `eth1` 和 `eth0`） |
| `validation/` | 整盘回读、与 1928 的比对、五个 QEMU 模拟测试、旧连接文件的对照测试（`debug-port-control/`）、调优选项开关的检查（`kernel-tuning/`） |

## 6. 已完成的检查

| 检查 | 结果 |
|---|---|
| 内核 | 用新的 `rebuild.sh`（未选调优选项）重新编译，`Image`、配置、模块、DTB 与 1928 逐字节相同；`rt.fragment` 103 项逐行核对通过；接口表核对通过 |
| 调优选项开关 | `RK1_TUNING="o2 jump-label"` 编译通过，106 项核对通过，`uname -v` 为 `#1+o2+jump-label …`；在副本中加入一个不存在的选项，编译前即停止并报告该行；写错、重复的选项名被拒绝（[记录](validation/kernel-tuning/result.json)） |
| 根分区 | 构建时检查调试网口连接含 `path=platform-fe1c0000.ethernet`、不含 `interface-name`；与 1928 比对只有该文件不同（见第 2 节） |
| 整盘回读 | 启动分区只有 `Image`、DTB、`extlinux.conf`，与 1928 逐字节相同；内核嵌入配置、22 个模块和 110 个原理图球位全部通过；分区位置与 1928 相同（[回读记录](validation/readback.json)） |
| Windows 包 | DDR loader、U-Boot、`package-file`、分区位置和名称与 1928-win1 相同；`rootfs.img` 为本批根分区；`boot.img` 中的文件与 1928 相同 |
| 模拟启动（QEMU） | 五项全部通过：首次设置密码和两次启动无失败服务；实时任务推送压力测试无内核错误；`/data` 的建立、保留、重新烧写后恢复和拒绝覆盖他用数据；调试网口（两次启动，调试网卡分别命名为 `eth1` 和 `eth0`，地址都在调试网卡上、另一块网卡只有 DHCP 地址，SSH 规则照旧）；断电、文件系统错误标记和时钟落后时的根分区检查（[结果](validation/qemu/)） |
| 旧连接文件的对照 | 同一调试网口测试用于 1928 的根分区：调试网卡名为 `eth1` 时通过；名为 `eth0` 时 `192.168.137.100` 被配到另一块网卡（`eth1`）上，调试网卡只拿到 DHCP 地址（[记录](validation/debug-port-control/)） |
| 实时性测试台 1.5.0 | 在 QEMU 中用本批镜像端到端测试，见 [20261218-2036-rtbench1](../20261218-2036-rtbench1/) |

实板上尚需确认：第 4 节的检查，以及 1635 说明第 4、5 节的检查。

## 7. 构建步骤

与 [20261218-1635 说明第 9 节](../20261218-1635/README.md)相同，换用本批的构建号 `20261218-2036`、`kernel/` 中的文件和本批的 `sbc-rk1.patch`。根文件系统按 verify、userspace、finalize 三个阶段重新构建（先运行 `configs/rk1/build-can-utils.sh`）；根分区的输入（`rootfs/` 中的锁定表、`rpms/`、`base-src/`）与 1635 相同。

```
JOBS=12 bash deliverables/rk1-oe2203sp3-rt62/20261218-2036/kernel/rebuild.sh tmp/rk1-20261218-2036/kernel-build
```

内核时间戳仍为 `2026-12-18 03:35:00 UTC`，`Image` 与 1635、1928 相同。对比测试用的内核：

```
RK1_TUNING="o2 jump-label" JOBS=12 bash deliverables/rk1-oe2203sp3-rt62/20261218-2036/kernel/rebuild.sh <新的空目录>
```

用它做整盘时，`RK1_WORK` 下的 `kernel-src`、`kernel-out`、`kernel-modules` 指向这次编译的输出，从根分区 finalize 阶段起重做，并换用新的构建号；实时性测试台的测量模块也要按这个内核重新编译（`tools/rk1-rtbench/board/build.sh`，文件名为 `rk1_rtbench-20261218-0335-o2-jump-label.ko`）。
