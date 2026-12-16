# RK1 智能实时操作系统 1.1（irtos-1.1）

**文档目的**　说明本发布包含哪些文件、相对 1.0 改了什么、板上实测结果、已知限制，以及源码与校验。

**适用读者**　烧写与台架测试人员、在 Windows 或 Linux 上开发 RK1 应用的人员、维护构建的人员。

**所属部门（项目分工）**　内核与 BSP 组、工具链组发布；系统集成与验收组负责实板确认。

**主要内容**　发布文件、相对 1.0 的变化、板上实测、硬件接口速查、快速开始、已知限制、尚待确认、源码与许可、校验。

| 项目 | 内容 |
|---|---|
| 镜像构建号 | `20261208-2102`（内核版本串 `#1 SMP PREEMPT_RT 2026-12-08 08:02:00 UTC`） |
| 系统 | openEuler 22.03 LTS SP3 用户空间（glibc 2.34、libstdc++ 10.3.1），Linux 5.10 PREEMPT_RT（rt62） |
| 硬件 | RK3588J（普通模式工作点：A55 最高 1296 MHz，A76 最高 1608 MHz），LPDDR4X 固定 2112 MHz |
| 上一版 | 智能实时操作系统 1.0（镜像 `20261207-1327`，见仓库 `deliverables/irtos-1.0/`） |

## 1. 发布文件

| 文件 | 大小 | 用途 |
|---|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 83 MB | 整盘镜像（Linux 上用 `dd` 等写入 eMMC） |
| `RK1-openEuler-22.03-LTS-SP3-rt62-RKDevTool-Windows.zip` | 116 MB | Windows 烧写包：`update.img` 与烧写说明 |
| `rk1-sysroot-oe2203sp3-k5.10.zip` | 19 MB | Windows 开发：板子的头文件与库、MB_DDF 1.1.0、CMake 工具链文件、自检、Ninja、gdbserver（编译器用 Arm GNU Toolchain 11.3.rel1，另行安装） |
| `rk1-app-template.zip` | 30 KB | Windows 工程模板：`config\*.psd1`、`build.bat`/`debug.bat`、VS Code 远程调试（CMake 3.13 或更新） |
| `rk1-sdk-20261128-0245-linux-x86_64.tar.xz` | 66 MB | Linux 主机交叉编译 SDK（对本镜像仍然适用） |
| `mb_ddf-1.1.0-rk1-aarch64.tar.gz`、`MB_DDF-1.1.0-UserGuide.docx` | 333 KB、44 KB | MB_DDF 1.1.0 板上运行库与使用说明（镜像中不含 MB_DDF，用到它的程序需一并部署） |
| `RK1-RTBench-1.3.0.zip` | 256 KB | 实时性测试台：电脑端网页 + 板端程序，测量模块同时支持本镜像与 1.0 镜像 |
| `linux-5.10.0-rk1-rt62-20261208-2102-src.tar.xz` | 135 MB | 本镜像内核的完整源码（已打补丁 0001–0008），`RK1/` 中为配置与构建记录 |
| `rtbench-report-20261209-143516.html` | 662 KB | 2026-12-09 在实板上用 RTBench 1.3.0 测本镜像的报告（第 3 节） |
| `SHA256SUMS` | — | 以上文件的 SHA-256 |

## 2. 相对 1.0 的变化

| 项目 | 1.0（1327） | 1.1（2102） |
|---|---|---|
| DDR 频率 | 动态调频，528–2112 MHz 之间切换，平时 1560 MHz | 固定 2112 MHz（引导程序训练的频率，不是超频）；内核补丁 0008 |
| 内核调试选项 | 打开 17 项（`DEBUG_PREEMPT`、`DEBUG_SPINLOCK`、`SCHEDSTATS`、`TASK_DELAY_ACCT` 等） | 全部关闭；保留 ftrace、perf、debugfs |
| 启动分区 | 按内容计算大小（1327 为 44 MiB） | 固定 44 MiB，分区位置与 1.0 完全相同，从 1.0 重新烧写后 `/data` 保留 |
| CPU 频率、内核命令行、软件包、U-Boot | — | 与 1.0 相同（不使用 overdrive 频率，不设 `isolcpus=`） |
| 实时性测试台 | 1.2.0 | 1.3.0：可测 `isolcpus=` 隔离的核；记录 DDR 调频与内核配置；修正正常结束被误判为意外退出 |
| Windows 开发包 | — | sysroot 包与工程模板（openEuler 22.03 + Linux 5.10 + Arm GNU 11.3）；CMake 最低 3.13 |

外部内核模块必须按本镜像的内核源码重新编译：1.0 的模块虽然版本串相同、能被加载，但有 30 个导出符号已不存在，内核结构体布局也变了。

## 3. 板上实测

2026-12-09，RTBench 1.3.0 标准计划（9 种压力工况 × 3 条测量路径，每工况 30 秒，周期 1000 µs，8 个核都测量、都加压力），与同一块板上 1.0 镜像的两次测试（2026-12-07）对比。1.0 的两次测试之间 P99.9 相差 1–2 µs、压力强度相差 0.5% 以内，下面的差别都远大于这个波动。

| 指标（实时线程路径，不含深度睡眠唤醒） | 1.0 | 1.1 |
|---|---|---|
| 间歇突发下 8 个核在同一毫秒同时变慢 | 5 次（29–99 µs） | 0 次 |
| 间歇突发下最大值，A55 / A76 | 120 / 78 µs | 52 / 22 µs |
| 各压力下 A55 的 P99.9 | 25–73 µs | 15–61 µs |
| 各压力下 A76 的 P99.9 | 7–23 µs | 6–24 µs |
| 各压力下最坏值，A55 / A76 | 120 / 78 µs | 75 / 48 µs（均在内存带宽压力下） |
| 错过的周期（实时线程、硬中断定时器路径） | 0 | 0 |
| 每个压力进程的线程交接 / UDP / eMMC 速率 | — | +48% / +22% / +16–30% |

实时程序宜绑定到 A76 核（CPU 4–7），并避开 CPU 0（设备中断默认送到 CPU 0）。完整数据见 `rtbench-report-20261209-143516.html`。

## 4. 硬件接口速查

| 接口 | 设备 |
|---|---|
| 串口 UART0–UART9 | `/dev/ttyS0`–`/dev/ttyS9`（编号与 UART 号相同）；`ttyS2` 为系统控制台（1500000 波特），其余 9 个可供应用使用 |
| 外部 I2C | `/dev/i2c-2`、`/dev/i2c-3`、`/dev/i2c-4`、`/dev/i2c-6`（100 kHz）；`/dev/i2c-0` 为板上电源芯片，不要使用 |
| GPIO 与边沿中断 | `/dev/gpiochip0`–`4`（标签 `gpio0`–`gpio4`），GPIO 字符设备 v2 接口，可阻塞读取上升沿事件 |
| 调试网口 | eth1，`192.168.137.100`，只在该地址上允许 root 密码登录 |
| 数据分区 | `/data`（首次启动时在 eMMC 剩余空间建立） |

## 5. 快速开始

- **烧写**：Windows 上解压烧写包，按 `README-Windows.txt` 用 RKDevTool 烧写 `update.img`；Linux 上把 `.img.xz` 解压写入 eMMC。首次登录调试串口时设置 root 密码。
- **Windows 开发**：解压 sysroot 包到 `D:\tc\`，运行 `setup.cmd`、`selftest.cmd`；复制工程模板为自己的工程，`build.bat debug` 编译，`debug.bat run` 传到板上运行，或在 VS Code 中按 F5 远程调试。
- **Linux 开发**：解开 SDK，`source environment-setup.sh` 后用其中的交叉编译器或 CMake 工具链文件。
- **实时性测试**：解压 RTBench，Windows 双击 `start.bat`，在网页中填板子地址并开始测试。

## 6. 已知限制

- **内核软定时器在重压力下延迟可达毫秒级**：`timerfd`、POSIX 定时器、内核软定时器在 A76 核的综合压力下 P99.9 约 12 ms。实时程序应在 SCHED_FIFO 线程中用 `clock_nanosleep` 定时（同样压力下 P99.9 约 19 µs）。
- **每秒一次的小延迟**：部分工况下最坏样本集中在每秒的同一时刻（20–36 µs，多在 CPU 0、1），原因尚未查明。
- **从深度睡眠第一次唤醒约 120–130 µs**：之前空闲的实时任务会遇到；运行期间可打开 `/dev/cpu_dma_latency` 写入 0 阻止深度睡眠。
- **内存带宽压力是目前的最坏情形**（A55 最大 75 µs、A76 最大 48 µs），来自所有核共享的 DDR 与总线。
- **隔离核只支持 `isolcpus=`**：本内核没有 `NO_HZ_FULL`、`RCU_NOCB_CPU`，`nohz_full=`、`rcu_nocbs=` 不起作用。
- **DDR 一直工作在最高频率**，空闲功耗与温度比动态调频略高（12-09 测试中最高 44 °C）。

## 7. 尚待确认

- 打开 `isolcpus=` 后的实时性对比（RTBench 1.3.0 已支持，方法见仓库 `deliverables/rk1-oe2203sp3-rt62/20261208-2102/README.md` 第 5 节）。
- eth0（GMAC0，至 RK2）的收发需与对端联调确认。
- Windows 开发包在真实 Windows 电脑上的部署运行与 VS Code F5 远程调试（自检、编译、免密登录、对时已在真机确认；部署时空 `libs\lib` 的问题已修正，待真机复测）。

## 8. 源码与许可

- 内核：`linux-5.10.0-rk1-rt62-20261208-2102-src.tar.xz` 为完整的对应源码。底本为 openEuler rockchip-kernel（分支 `openEuler-22.03-LTS-RK3588`，提交 `2d3fca5f`），补丁与构建脚本在仓库 `deliverables/rk1-oe2203sp3-rt62/20261208-2102/kernel/`。只用仓库和公开的底本即可逐字节复现设备树（已验证）。
- 用户空间：全部来自 openEuler 22.03 LTS SP3 官方软件包，确切版本见仓库 `deliverables/rk1-oe2203sp3-rt62/20261208-2102/rootfs/*.lock.tsv`，对应源码包在 openEuler 官方源；can-utils 2023.03 的源码在同目录 `rootfs/base-src/`。
- 引导程序、ATF、OP-TEE 为瑞芯微提供的二进制，随 `update.img` 一同分发。
- MB_DDF 1.1.0 为本项目的通信库。

## 9. 校验

`SHA256SUMS` 列出全部文件的 SHA-256。Windows 上：`Get-FileHash <文件名> -Algorithm SHA256`；Linux 上：`sha256sum -c SHA256SUMS`。
