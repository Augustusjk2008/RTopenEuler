# 智能实时操作系统 1.0 基线

**文档目的**　说明 1.0 基线包含哪些东西、各自的版本和校验值、放在哪里、怎样使用，以及已经验证到哪一步。

**适用读者**　烧写和台架测试人员、应用开发人员、接手构建与维护的工程人员、验收人员。

**所属部门（项目分工）**　系统集成与验收组保管基线并核对校验值。内核与实时移植组、根文件系统组、启动与镜像组、工具链组分别维护对应部分，操作步骤见《构建手册》（`智能实时操作系统1.0-构建手册.docx`），技术细节见[构建技术细节](构建技术细节.md)。

**主要内容**　组成与版本、目录、使用入口、验证状态、与以往批次的关系、校验方法。

## 1. 组成与版本

智能实时操作系统 1.0 运行在 RK1（RK3588J）上，基于 openEuler 22.03 LTS SP3 AArch64 和 PREEMPT_RT 实时内核。

| 部分 | 版本 | 主要文件 | SHA-256 |
|---|---|---|---|
| 系统镜像 | 构建号 `20261207-1327` | `image/rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz`（82,996,276 字节） | `a8e4c0d6d6807a029a7dff41b918f786e7d6c6a20e14c48a497045eae92979cb` |
| Windows 烧写包 | 同上 | `image/windows/update.img`（585,007,690 字节） | `422c839406ae0f8dd813d98965f1907a264850833155de0e75269faf09bd344f` |
| | | `image/windows/RK1-openEuler-22.03-LTS-SP3-rt62-RKDevTool-Windows.zip` | `14ba00a0cd06fec5594a9862425a717cca8ec01fd89774c7fa88f5f922ce59d2` |
| 内核 | `5.10.0-rk1-rt62`，`uname -v` 为 `#1 SMP PREEMPT_RT 2026-12-06 09:54:00 UTC` | `kernel/artifacts/Image` | `c6ecd43b53365e3af76ad7016ec9b2134cf1020a9bb0ec9b5aa22e2f5190a884` |
| | | `kernel/linux-5.10.0-rk1-rt62-src.tar.xz`（打完补丁的完整源码） | `6fb08288bc2c3c291af81255982fcfa3c3e384bc57b02ff2422af469093a7c27` |
| 设备树 | 补丁 0001–0007 后的 RK1 板级设备树 | `device-tree/rk3588-evb7-openEuler.dtb` | `3f1fbbea7c56508ca116402ccc464dad9e505e71f1e097655ee78c150d26a6fb` |
| 根文件系统 | openEuler 22.03 LTS SP3 轻量版，170 个包 | `rootfs/light.final.img.xz`、`rootfs/initrd.img` | 见 `SHA256SUMS` |
| 交叉编译 SDK | `rk1-sdk-20261128-0245`（sdk2），GCC 12.3.1，glibc 2.34，`GLIBCXX_3.4.28` | `sdk/rk1-sdk-20261128-0245-linux-x86_64.tar.xz` | `64380ca7643bb7a2853df9c6a1e0926bec91313c4b59526fe5fe64dfae8b648c` |
| 实时性测试台 | RTBench 1.2.0 | `rt-test/RK1-RTBench-1.2.0.zip` | `36a553a850ae2c2732d2761d07c2d22ac498442d9c26082073ec29352966cdca` |
| MB_DDF | 1.1.0（`libMB_DDF.so.1`） | `mb_ddf/mb_ddf-1.1.0-rk1-aarch64.tar.gz` | `61b20305c6c4933bfaee2186ed14c7ffd53ae173fbc15a73c534ecc91f42fc31` |
| | | `mb_ddf/MB_DDF-1.1.0-src.tar.gz` | `0f1d045c0db18789856f984820d6c3ab2a2fe1fff79e27ec1b7a4c23be816d80` |

## 2. 目录

| 目录或文件 | 内容 |
|---|---|
| `智能实时操作系统1.0-构建手册.docx` | 构建手册（Word），面向非专业人员：常用名词、一步步的复建操作、常见问题、各部分的来源和修改原因、复建结果 |
| `构建技术细节.md` | 面向维护工程师：每一步的命令、补丁和配置项的技术说明 |
| `image/` | 整盘镜像、分区与启动文件清单 `image-layout.json`、读回核对结果 `readback.json`；`windows/` 为 RKDevTool 烧写包（`update.img`、ZIP、`parameter.txt`、Windows 说明） |
| `device-tree/` | 最终的 `.dts`/`.dtsi` 源码、DTB、由 DTB 反编译的完整设备树、接口与引脚对照表；`inputs/` 为接口表、原理图和板厂 EVB7 设备树 |
| `kernel/` | 补丁 0001–0007、配置片段 `rt.fragment`、构建脚本 `rebuild.sh`、最终配置 `config`、完整源码包；`artifacts/` 为 `Image`、模块、`System.map`、`Module.symvers`；`upstream/` 为 openEuler 源码包里的原始实时补丁；`porting/` 为实时补丁移植的逐文件记录 |
| `rootfs/` | SBC 构建脚本补丁 `sbc-rk1.patch`、包锁定表、278 个官方 RPM、can-utils 源码与程序、最终根文件系统和 initrd 及其清单 |
| `sdk/` | 交叉编译 SDK、离线构建用的补充开发包、使用说明 |
| `rt-test/` | 实时性测试台 ZIP、说明、样例报告（合成数据）、端到端测试记录 |
| `mb_ddf/` | 板上包、源码包、调试符号、使用手册 `MB_DDF-1.1.0-UserGuide.docx`、`patches/`（从原始源码到 1.1.0 的两个补丁）、测试记录 |
| `sources/` | 冻结的外部原始材料：BSP 与 SBC 源码仓库、实时内核源码包、交叉编译器、构建容器、主机工具、SP3 仓库索引、板厂资料、原厂引导程序、MB_DDF 原始源码 |
| `build/` | 一条命令复建脚本 `rebuild-all.sh`、根分区逐文件比较脚本 `compare-rootfs.sh`、2026-12-07 的复建记录 `复建记录-20261207.txt`，以及复建所用的项目脚本快照 `workspace/` |
| `MANIFEST.tsv` | 每个文件的大小、SHA-256 和来源（原批次中的路径或生成方式） |
| `SHA256SUMS` | 除自身外全部文件的 SHA-256 |

## 3. 使用入口

| 要做的事 | 看哪里 |
|---|---|
| 用 Windows 烧写 | `image/windows/README-Windows.txt`：RKDevTool 加载 `update.img` 升级。首次开机在调试串口 `ttyS2`（主板 J56，1500000 8N1）设置 root 密码；剩余 eMMC 空间自动建成 `/data` |
| 网络登录 | 调试网口 `eth1`（面板 NET1）出厂地址 `192.168.137.100/24`，电脑设为同网段（如 `192.168.137.1`）后可用密码 SSH 登录；其他网口用 DHCP，只接受公钥。轻量镜像没有 `tar` 和 `scp` 程序：电脑端用 sftp 传文件（OpenSSH 9.0 起的 `scp` 默认也走 sftp），板上用 `python3 -m tarfile -e` 解包 |
| 编译应用 | `sdk/README.md` |
| 使用 MB_DDF | `mb_ddf/MB_DDF-1.1.0-UserGuide.docx`，板上测试见 `mb_ddf/README.md` |
| 测实时性 | `rt-test/README.md` 和 ZIP 内的 `README.md` |
| 了解来源和改动、复建 | 《构建手册》`智能实时操作系统1.0-构建手册.docx`（面向非专业人员，含一步步的操作）；工程人员另见[构建技术细节](构建技术细节.md) |

## 4. 验证状态

| 项目 | 已有的结果 |
|---|---|
| 内核、调频、实时调度 | 与 1.0 相同的内核在实板上启动无内核错误，RK3588J 普通模式调频生效（A55 1296 MHz，A76 1608 MHz）。实时任务推送修正（补丁 0006）在 QEMU 压力测试中 30 轮无错误 |
| 根文件系统 | 与 1.0 相同的根文件系统在实板上启动正常：首次设置密码和串口登录、`/data` 自动建立并挂载 |
| 网口 `tx_delay 0x43` | 在前一版镜像上用运行时设置验证：设置后 NET1 的 ARP 和 ping 正常。**1.0 镜像本身待上板确认**：开机日志中两个 GMAC 应各有 `TX delay(0x43)`；NET1 长时间收发；`eth0` 与 RK2 互通 |
| SDK | 用它编译的 MB_DDF 和测试台程序在实板上运行正常 |
| MB_DDF 1.1.0 | 实板 20 项功能测试全部通过；CRC32 指令比查表快 11–55 倍 |
| 实时性测试台 1.2.0 | QEMU 中端到端流程全部通过；1.0.0 版已在实板完成一轮 27 个工况的测量。1.2.0 的实板测量待进行 |
| 复建 | 2026-12-07 在新目录中用 `build/rebuild-all.sh` 从 `sources/` 完整复建：内核、设备树、模块、initrd、启动分区、SDK 和测试台程序与基线逐字节相同；根分区除构建日期字段和 CAN 工具的调试文件指纹外一致；复建的系统在 QEMU 中启动和首次登录通过。详见《构建手册》第 7 章和 `build/复建记录-20261207.txt` |

## 5. 与以往批次的关系

1.0 由以下交付合成，原批次目录仍保留在 `deliverables/rk1-oe2203sp3-rt62/` 中：

| 1.0 中的部分 | 原批次 |
|---|---|
| 系统镜像、内核、设备树、根文件系统 | `20261207-1327`（根文件系统与 `20261207-0250` 相同，内核与 `20261206-2344` 相同，只有设备树不同） |
| Windows 烧写包 | `20261207-1327-win1` |
| SDK | `20261128-0245-sdk2` |
| 实时性测试台 | `20261207-1327-rtbench3` |
| MB_DDF | `20261207-1327-mbddf2` |
| 原始材料 | `20261128-0245/baseline/offline/` 等，逐项见 `MANIFEST.tsv` |

基线中的大文件是原批次文件的硬链接，不额外占用磁盘空间。请不要原地修改，改动后以新的构建号或新版本号另行发布。

早期的板上测试工具 `20261128-0245-rt-tools1`（cyclictest）和定时器抖动套件 `20261207-0118-jitter1` 没有放入 1.0：它们的测量方法（实时线程定时、硬中断和软中断定时器）都已包含在实时性测试台中。

## 6. 校验

```bash
cd deliverables/irtos-1.0
sha256sum -c SHA256SUMS
```

## 变更记录

- 2026-12-07　加入 Word 版《构建手册》（面向非专业人员）；原《构建过程说明》改名为《构建技术细节》；加入 2026-12-07 的复建记录。
- 2026-12-07　首版。
