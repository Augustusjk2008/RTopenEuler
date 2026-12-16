# RK1 智能实时操作系统 1.1（irtos-1.1）

**文档目的**　说明本发布是什么、实现了哪些功能、做过哪些测试，以及包含哪些文件。

**适用读者**　烧写与台架测试人员、在 Windows 或 Linux 上开发 RK1 应用的人员、维护构建的人员。

**所属部门（项目分工）**　内核与 BSP 组、工具链组发布；系统集成与验收组负责实板测试。

**主要内容**　系统组成、主要功能、硬件接口、测试、发布文件、快速开始、源码与许可、校验。

## 1. 系统组成

| 项目 | 内容 |
|---|---|
| 镜像构建号 | `20261208-2102`（内核版本串 `#1 SMP PREEMPT_RT 2026-12-08 08:02:00 UTC`） |
| 用户空间 | openEuler 22.03 LTS SP3（glibc 2.34、libstdc++ 10.3.1） |
| 内核 | Linux 5.10 PREEMPT_RT（openEuler rt62），基于 openEuler rockchip-kernel，补丁 0001–0008 |
| 处理器 | RK3588J，普通模式工作点：A55 最高 1296 MHz，A76 最高 1608 MHz |
| 内存 | LPDDR4X，固定工作在 2112 MHz |

## 2. 主要功能

- **完全可抢占实时内核**：PREEMPT_RT，时钟节拍 1000 Hz；修正了实时任务推送路径在 RK3588 上的内核错误（补丁 0006）。
- **DDR 定频**：DDR 控制器不做动态调频，始终工作在 2112 MHz，避免调频时所有核的访存暂停。
- **精简内核**：关闭加锁、调度、内存分配路径上的调试检查与统计，保留 ftrace、perf、debugfs 等不用时没有开销的诊断功能。
- **板级支持**：按接口需求表配置 10 路串口、4 路外部 I2C、SPI、两路千兆网口（RGMII 发送时序已设定）、USB、eMMC、CAN 工具（can-utils）。
- **启动与存储**：extlinux 启动；首次启动在调试串口设置 root 密码；首次启动在 eMMC 剩余空间建立 `/data`，分区位置固定，重新烧写后 `/data` 中的数据保留。
- **调试网口**：eth1 固定地址 `192.168.137.100`，只在该地址上允许 root 密码登录，其他地址使用公钥。
- **开发工具**：
  - Windows：sysroot 包与工程模板，配合 Arm GNU Toolchain 11.3.rel1，支持编译、部署和 VS Code 远程调试；
  - Linux：交叉编译 SDK；
  - MB_DDF 1.1.0 通信库：使用硬件 CRC32。
- **实时性测试台 RTBench 1.3.0**：
  - 电脑端网页通过 SSH 自动完成部署、测试和报告；
  - 4 条测量路径、9 种压力工况；
  - 区分深度睡眠唤醒的样本；
  - 支持测量用 `isolcpus=` 隔离的核；
  - 记录 DDR 调频状态与内核配置。

## 3. 硬件接口

| 接口 | 设备 |
|---|---|
| 串口 UART0–UART9 | `/dev/ttyS0`–`/dev/ttyS9`（编号与 UART 号相同）；`ttyS2` 为系统控制台（1500000 波特），其余 9 个供应用使用 |
| 外部 I2C | `/dev/i2c-2`、`/dev/i2c-3`、`/dev/i2c-4`、`/dev/i2c-6`（100 kHz）；`/dev/i2c-0` 为板上电源芯片专用 |
| GPIO 与边沿中断 | `/dev/gpiochip0`–`4`（标签 `gpio0`–`gpio4`），GPIO 字符设备 v2 接口，应用可阻塞读取上升沿事件（带中断时刻的时间戳） |
| 调试网口 | eth1，`192.168.137.100` |
| 数据分区 | `/data` |

外部内核模块按本发布的内核源码（见第 7 节）编译。

## 4. 测试

### 4.1 实板实时性测试

2026-12-09 在 RK1 实板上用 RTBench 1.3.0 标准计划测试：9 种压力工况（空载、禁止深度睡眠、CPU 计算、内存带宽、调度切换、网络协议栈、eMMC 读写、综合压力、间歇突发）× 3 条测量路径，每工况 30 秒，定时周期 1000 µs，8 个核同时测量并加压。统计不含深度睡眠唤醒的样本。

| 测量路径 | 核 | 各工况 P99.9 | 各工况最坏值 |
|---|---|---|---|
| 实时线程（SCHED_FIFO + `clock_nanosleep`） | A76（CPU 4–7） | 6–24 µs | 48 µs |
| 实时线程 | A55（CPU 0–3） | 15–61 µs | 75 µs |
| 硬中断定时器 | A76 | 2–7 µs | 14 µs |
| 硬中断定时器 | A55 | 3–22 µs | 57 µs |

- 实时线程与硬中断定时器两条路径在全部 9 种工况中没有错过任何周期。
- 间歇突发压力下没有出现多核同时变慢；该工况的最大值为 A55 52 µs、A76 22 µs。
- 测试中芯片最高温度 44 °C。
- 完整报告见发布文件 `rtbench-report-20261209-143516.html`。

实时应用的建议做法：
- 实时线程用 SCHED_FIFO，以 `clock_nanosleep` 绝对时间定时，绑定到 A76 核（CPU 4–7）；
- 实时程序运行期间，打开 `/dev/cpu_dma_latency` 并写入 0。

### 4.2 构建与镜像检查

- 内核配置检查：实时选项打开、调试选项关闭、诊断功能保留；编译出的设备树中 DDR 控制器为定频配置。
- 设备树与接口需求表逐项核对：98 个接口信号与 12 个 eMMC 信号，110 个球位与原理图一致。
- 整盘回读检查：GPT、FAT、ext4、启动文件、内核嵌入配置、模块版本、`/sbin/init` 的加载器链。
- 设备树可复现：只用本仓库与公开的内核底本即可重新编译出与镜像中逐字节相同的设备树；从发布的内核源码包重新编译也得到相同结果。
- Windows 烧写包解包回读，引导程序和各分区内容与输入一致。

### 4.3 模拟启动（QEMU）

| 测试 | 结果 |
|---|---|
| 启动、首次设置密码与登录，两次启动 | 通过，无失败的服务，无内核错误 |
| 实时任务多于 CPU 时的推送压力 | 通过，无内核错误 |
| `/data` 的建立、保留、重新烧写后恢复、拒绝覆盖他用数据 | 通过 |
| 调试网口地址与 SSH 登录规则 | 通过 |
| 以 `isolcpus=2-3` 启动，RTBench 测量隔离核、压力只在未隔离的核上 | 通过 |

### 4.4 开发工具与测试台

- **RTBench 1.3.0**：
  - 33 项单元测试通过；
  - QEMU 端到端测试通过，覆盖连接、认证、测试、实时进度、报告、中途停止、主机密钥变更。
- **Windows 开发包**：
  - Wine 中用 Windows 版编译器、CMake、Ninja 编译；
  - QEMU 中部署、运行、gdbserver 远程调试；
  - 真实 Windows 电脑上自检、编译、免密登录、对时；
  - CMake 3.13 与 3.15 下自检与模板编译通过。
- **Linux SDK**：
  - C、C++17、MB_DDF 示例编译后在 RK1 根文件系统中运行通过；
  - 外部内核模块示例编译通过。

## 5. 发布文件

| 文件 | 大小 | 用途 |
|---|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 83 MB | 整盘镜像（Linux 上解压后写入 eMMC） |
| `RK1-openEuler-22.03-LTS-SP3-rt62-RKDevTool-Windows.zip` | 116 MB | Windows 烧写包：`update.img` 与烧写说明 |
| `rk1-sysroot-oe2203sp3-k5.10.zip` | 19 MB | Windows 开发：板子的头文件与库、MB_DDF 1.1.0、CMake 工具链文件、自检、Ninja、gdbserver（编译器使用 Arm GNU Toolchain 11.3.rel1，另行安装） |
| `rk1-app-template.zip` | 30 KB | Windows 工程模板：`config\*.psd1`、`build.bat`/`debug.bat`、VS Code 远程调试（CMake 3.13 或更新） |
| `rk1-sdk-20261128-0245-linux-x86_64.tar.xz` | 66 MB | Linux 主机交叉编译 SDK |
| `mb_ddf-1.1.0-rk1-aarch64.tar.gz`、`MB_DDF-1.1.0-UserGuide.docx` | 333 KB、44 KB | MB_DDF 1.1.0 板上运行库与使用说明（用到 MB_DDF 的程序连同运行库一起部署） |
| `RK1-RTBench-1.3.0.zip` | 256 KB | 实时性测试台：电脑端网页与板端程序 |
| `linux-5.10.0-rk1-rt62-20261208-2102-src.tar.xz` | 135 MB | 内核完整源码（已打补丁 0001–0008），`RK1/` 中为配置与构建记录 |
| `rtbench-report-20261209-143516.html` | 662 KB | 第 4.1 节的实板测试报告 |
| `SHA256SUMS` | — | 以上文件的 SHA-256 |

## 6. 快速开始

- **烧写**：
  - Windows：解压烧写包，按 `README-Windows.txt` 用 RKDevTool 烧写 `update.img`；
  - Linux：把 `.img.xz` 解压后写入 eMMC；
  - 首次启动在调试串口设置 root 密码。
- **Windows 开发**：
  1. 解压 sysroot 包到 `D:\tc\`，运行 `setup.cmd`、`selftest.cmd`；
  2. 复制工程模板为自己的工程，`build.bat debug` 编译；
  3. `debug.bat run` 传到板上运行，或在 VS Code 中按 F5 远程调试。
- **Linux 开发**：解开 SDK，`source environment-setup.sh` 后使用其中的交叉编译器或 CMake 工具链文件。
- **实时性测试**：解压 RTBench，Windows 上双击 `start.bat`，在网页中填写板子地址后开始测试。

## 7. 源码与许可

- **内核**：
  - `linux-5.10.0-rk1-rt62-20261208-2102-src.tar.xz` 为完整的对应源码。
  - 底本为 openEuler rockchip-kernel，分支 `openEuler-22.03-LTS-RK3588`，提交 `2d3fca5f`。
  - 补丁与构建脚本在仓库 `deliverables/rk1-oe2203sp3-rt62/20261208-2102/kernel/`。
- **用户空间**：
  - 全部来自 openEuler 22.03 LTS SP3 官方软件包，确切版本见仓库 `deliverables/rk1-oe2203sp3-rt62/20261208-2102/rootfs/*.lock.tsv`，对应源码包在 openEuler 官方源。
  - can-utils 2023.03 的源码在同目录 `rootfs/base-src/`。
- **引导固件**：引导程序、ATF、OP-TEE 为瑞芯微提供的二进制，随 `update.img` 分发。
- **MB_DDF**：MB_DDF 1.1.0 为本项目的通信库。

## 8. 校验

`SHA256SUMS` 列出全部文件的 SHA-256。
- Windows：`Get-FileHash <文件名> -Algorithm SHA256`
- Linux：`sha256sum -c SHA256SUMS`
