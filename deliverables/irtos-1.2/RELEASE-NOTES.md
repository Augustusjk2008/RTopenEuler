# RK1 智能实时操作系统 1.2（irtos-1.2）

**文档目的**　说明本发布是什么、实现了哪些功能、做过哪些测试，以及包含哪些文件。

**适用读者**　烧写与台架测试人员、在 Windows 或 Linux 上开发 RK1 应用的人员、编写内核驱动的人员、维护构建的人员。

**主要内容**　系统组成、主要功能、硬件接口、测试、发布文件、快速开始、源码与许可、校验。

## 1. 系统组成

| 项目 | 内容 |
|---|---|
| 镜像构建号 | `20261222-0355`（内核版本串 `#1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC`） |
| 用户空间 | openEuler 22.03 LTS SP3（glibc 2.34、libstdc++ 10.3.1），172 个软件包 |
| 内核 | Linux 5.10 PREEMPT_RT（openEuler rt62），基于 openEuler rockchip-kernel，补丁 0001–0011 |
| 内核参数 | `console=ttyS2,1500000n8 ro root=/dev/mmcblk0p2 rootfstype=ext4 init=/sbin/init rootwait cpufreq.default_governor=performance cgroup.memory=nokmem` |
| 处理器 | RK3588J，普通模式工作点：A55 最高 1296 MHz，A76 最高 1608 MHz |
| 内存 | LPDDR4X，固定工作在 2112 MHz |
| eMMC 分区 | 启动分区 44 MiB，根分区 509 MiB（已用 342 MiB），其后是 `uboot` 分区和首次开机建立的 `/data` |

## 2. 主要功能

- **完全可抢占实时内核**：PREEMPT_RT，时钟节拍 1000 Hz；修正了实时任务推送路径在 RK3588 上的内核错误（补丁 0006）。
- **定时器线程**：定时器软中断由每个核的 `ktimers` 线程（SCHED_FIFO，优先级 1）处理，不必等普通任务重新打开软中断。经过这条路径的有 timerfd、POSIX 定时器、普通任务的 `nanosleep` 和内核软定时器（补丁 0010）。
- **深度睡眠策略**：`rk1-cpuidle.service` 在开机早期按 `/etc/rk1/cpuidle.conf` 设置。默认 Cortex-A76 核（CPU 4–7）不进入 cpu-sleep，只用 WFI；Cortex-A55 核保持内核默认。
- **DDR 定频**：DDR 控制器不做动态调频，始终工作在 2112 MHz，避免调频时所有核的访存暂停。
- **精简内核**：关闭加锁、调度、内存分配路径上的调试检查与统计，保留 ftrace、perf、debugfs 等不用时没有开销的诊断功能。
- **启动**：
  - 不用 initrd：内核以只读方式挂载根分区，`systemd-fsck-root` 检查后由 `systemd-remount-fs` 改为读写；
  - 调频驱动一启动就使用 performance 调速策略；
  - 内核参数 `cgroup.memory=nokmem` 关闭控制组对内核对象内存的记账，避开实时内核上这段记账代码的一处锁顺序死锁；`MemoryMax=` 等对普通内存的限制照常起作用。
- **板级支持**：按接口需求表配置 10 路串口、4 路外部 I2C、SPI、两路千兆网口（RGMII 发送时序已设定）、USB、eMMC、CAN 工具（can-utils）。
- **存储**：
  - extlinux 启动；首次启动在调试串口设置 root 密码；
  - 首次启动在 eMMC 剩余空间建立 `/data`；启动分区和根分区的位置、长度固定，重新烧写后 `/data` 中的数据保留；
  - 根分区带 `tar`、gzip、bzip2 和 zstd，板上可以直接解开 `.tar.gz`、`.tar.bz2`、`.tar.zst` 包。
- **调试网口**：出厂地址 `192.168.137.100` 按 GMAC1 控制器（面板 NET1）识别，与网口名无关；只在该地址上允许 root 密码登录，其他地址使用公钥。
- **开发工具**：
  - Windows：sysroot 包、基础工程模板和综合工程模板，配合 Arm GNU Toolchain 11.3.rel1，支持编译、部署和 VS Code 远程调试；
  - 综合工程模板：一个可以直接编译运行的 1 kHz 电机位置闭环示例（电机为仿真），演示发布与接收、线程的 CPU 和优先级、MB_DDF 的工具、实时循环、看门狗和运行管理；
  - Linux：交叉编译 SDK；
  - 驱动模块编译包：编译外部驱动（`.ko`），不需要内核源码树。
- **MB_DDF 1.2.0 通信库**：
  - 实时线程可以直接用 `LOG_*` 写日志，由普通优先级的线程 `mbddf-log` 写出；
  - 等待消息的进程被强行结束后，其他进程照常发布和接收；
  - 使用硬件 CRC32；共享内存布局版本 `0x5004`。
- **Topic 框架**：
  - 《MB_DDF 上层 Topic 框架设计》V4.0 规定 MB_DDF 帧头之后的统一格式和收发规则：16 字节业务头，状态 Topic 的全量与增量报文，事件 Topic，消息体标准格式；
  - 源码库 mbddf-topic 1.0.1（一个头文件）实现这套框架：应用用 `bus::StateWriter`、`bus::StateReader` 收发状态，库自己决定发全量还是增量，读取者随时知道手里的数据能不能用；用 `bus::EventWriter`、`bus::EventReader` 收发事件；状态和事件都可以非阻塞读取（`read()`、`next()`），也可以阻塞等待（`wait()`）。
- **实时性测试台 RTBench 1.5.0**：
  - 电脑端网页通过 SSH 自动完成部署、测试和报告；
  - 4 条测量路径、9 种压力工况；
  - 区分深度睡眠唤醒的样本；
  - 支持测量用 `isolcpus=` 隔离的核；
  - 记录 DDR 调频状态、内核配置和各核的睡眠状态设置；
  - 记录测试期间各网口的链路变化，报告标出测量期间网口断开的工况。

## 3. 硬件接口

| 接口 | 设备 |
|---|---|
| 串口 UART0–UART9 | `/dev/ttyS0`–`/dev/ttyS9`（编号与 UART 号相同）；`ttyS2` 为系统控制台（1500000 波特），其余 9 个供应用使用 |
| 外部 I2C | `/dev/i2c-2`、`/dev/i2c-3`、`/dev/i2c-4`、`/dev/i2c-6`（100 kHz）；`/dev/i2c-0` 为板上电源芯片专用 |
| GPIO 与边沿中断 | `/dev/gpiochip0`–`4`（标签 `gpio0`–`gpio4`），GPIO 字符设备 v2 接口，应用可阻塞读取上升沿事件（带中断时刻的时间戳） |
| 调试网口 | eth1（面板 NET1），`192.168.137.100` |
| 数据分区 | `/data` |

外部内核模块用本发布的驱动模块编译包编译（见第 5、6 节）。

## 4. 测试

4.1 节的测试在 RK1 实板上完成，4.2–4.5 节的检查在构建电脑和 QEMU 模拟环境中完成。4.3 节的测试运行本发布的镜像；4.4 节的测试运行本发布的内核（`Image` 逐字节相同），或在它上面打开检查选项、只用于测试的内核。QEMU 中的延迟数值由模拟器决定，4.4 节只用它比较各条路径之间的关系。

### 4.1 实板实时性测试

2026-12-23 在 RK1 实板上运行本发布的镜像，用 RTBench 1.5.0 标准计划测试：9 种压力工况（空载、禁止深度睡眠、CPU 计算、内存带宽、调度切换、网络协议栈、eMMC 读写、综合压力、间歇突发）× 3 条测量路径，共 27 个工况，每工况 30 秒，定时周期 1000 µs，8 个核同时测量并加压。每个工况开头 1 秒为预热，单独记录，不计入下表。

| 测量路径 | 核 | 各工况 P99.9 | 各工况最坏值 |
|---|---|---|---|
| 实时线程（SCHED_FIFO + `clock_nanosleep`） | A76（CPU 4–7） | 6–22 µs | 47.5 µs |
| 实时线程 | A55（CPU 0–3） | 17–66 µs | 89 µs |
| 硬中断定时器 | A76 | 2–7 µs | 18.5 µs |
| 硬中断定时器 | A55 | 3–13 µs | 69.3 µs |
| 内核软定时器（测试期间 `ktimers` 的优先级提高到 80） | A76 | 9–32 µs | 81.3 µs |
| 内核软定时器 | A55 | 21–100 µs | 420 µs |

- 三条路径在全部 27 个工况中没有错过任何周期。
- 最坏值多出现在内存带宽工况。内核软定时器在 A55 核上的最坏值出现在 CPU 0，设备中断默认送到这个核；CPU 1–3 在各工况中最大 109 µs。
- 预热期间（含空闲几秒之后的第一次唤醒）的最大延迟：A76 核 48 µs，A55 核 125 µs。
- 报告记录的板子状态：内核版本串和内核参数与第 1 节相同；调速策略为 performance，A55 1296 MHz、A76 1608 MHz；DDR 没有动态调频；CPU 4–7 的 cpu-sleep 已关闭；定时器软中断由 `ktimers` 处理。
- 测试期间 eth0、eth1 的链路一直保持连接，芯片最高温度 49 °C。
- 完整报告见发布文件 `rtbench-report-20261223-201329.html`。

实时应用的建议做法：
- 实时线程用 SCHED_FIFO，以 `clock_nanosleep` 绝对时间定时，绑定到 A76 核（CPU 4–7）；
- 程序依赖 timerfd 或 POSIX 定时器，而同一个核上还有其他实时任务时，提高该核 `ktimers` 的优先级，例如 `chrt -f -p 60 $(pgrep -x ktimers/4)`（重启后恢复为 1）；
- 实时线程放在 A55 核上时避开 CPU 0，并在程序运行期间打开 `/dev/cpu_dma_latency` 写入 0，或在 `/etc/rk1/cpuidle.conf` 的 `NO_DEEP_SLEEP_CPUS` 中加入所用的核。

### 4.2 构建与镜像检查

- 内核配置检查：配置片段 `rt.fragment` 的 103 项逐行核对，全部在最终配置中成立；实时选项打开、调试选项关闭、诊断功能保留；编译出的设备树中 DDR 控制器为定频配置；内核中有 `ktimers` 线程。
- 设备树与接口需求表逐项核对：98 个接口信号与 12 个 eMMC 信号，110 个球位与原理图一致。
- 软件包：按锁定表的 SHA-256 取得，用 openEuler 公钥验签。
- 整盘回读检查：GPT、FAT、ext4、启动文件、内核嵌入配置、22 个模块的版本、`/sbin/init` 的加载器链；启动分区只有 `Image`、设备树和 `extlinux.conf`，其中的内核参数与设备树中的相同。
- 分区检查：启动分区和根分区的位置、长度不是固定值时，打包脚本和 Windows 烧写包的构建脚本拒绝打包。
- 设备树可复现：从发布的内核源码包用主机编译器重新编译，得到与镜像中逐字节相同的设备树。
- Windows 烧写包解包回读，引导程序和各分区内容与输入一致。

### 4.3 模拟启动（QEMU）

| 测试 | 结果 |
|---|---|
| 启动、首次设置密码与登录，两次启动；每次启动后用 `tar` 和 `gzip` 打包、解包并核对内容 | 通过，无失败的服务，无内核错误 |
| 实时任务多于 CPU 时的推送压力 | 通过，无内核错误 |
| `/data` 的建立、保留、重新烧写后恢复、拒绝覆盖他用数据 | 通过 |
| 调试网口的地址与 SSH 登录规则，调试网卡被命名为 `eth1` 和 `eth0` 两种情形 | 通过，地址都在调试网卡上 |
| 根分区检查：断电后恢复；文件系统带错误标记时修复并自动重启一次；时钟早于文件系统时间 | 通过 |
| 装载、卸载用驱动模块编译包编译的示例模块 | 通过，无内核错误 |

### 4.4 内核的实时特性

- **定时器线程**：4 个虚拟核，综合压力下内核软定时器、timerfd 两条路径的 P99.9 与实时线程路径相同，错过的周期在同一量级。
- **锁与睡眠检查**：打开锁顺序检查（lockdep）、原子上下文中睡眠检查、抢占计数检查和定时器对象检查，空载、综合压力、间歇突发下各运行 timerfd 与实时线程路径 60 秒，没有任何锁、睡眠或定时器报告。
- **控制组内存记账**：打开锁顺序检查，带 `cgroup.memory=nokmem` 运行 400 轮“建立内存控制组、在其中创建文件和网络套接字、删除控制组后再释放这些对象”：内核对象记账为 0，400 轮和随后的关机都没有锁报告。
- **深度睡眠策略**：在模拟的 RK1 sysfs（4 个 A55 加 4 个 A76，WFI 与 cpu-sleep）上测试 12 种配置；配置写错时不改动任何核，WFI 从不被关闭。

### 4.5 开发工具与测试台

- **RTBench 1.5.0**：
  - 在实板上完成标准计划的全部 27 个工况（见 4.1 节）；
  - 41 项单元测试通过；
  - QEMU 端到端测试通过（`20261218-2036` 镜像，内核与本发布逐字节相同），覆盖连接、认证、测试、实时进度、报告、中途停止、主机密钥变更；测试中两个网口各断开 2 秒，报告只在这两个工况标出断开。
- **Windows 开发包**：
  - sysroot 包的自检和模板工程在 CMake 4.5.1 与 3.13.5 下编译通过，没有告警；
  - Wine 中用 Windows 版 cmake、ninja、mingw32-make 和编译器编译通过；
  - 编出的 C、C++17、C++20、MB_DDF 程序和模板工程在 QEMU 中的本发布镜像上运行正确，`debug.ps1` 完成上传、运行并带回输出。
- **综合工程模板**：
  - Linux 版与 Windows 版工具、CMake 3.13.5 下编译通过，没有告警；
  - 板上功能 14 项在 QEMU 中的本发布镜像上全部符合预期，包括部署运行、实时线程不直接写终端、`kill -9` 之后重新启动、看门狗、各种信号、终端堵住、只运行一个实例、普通用户运行；
  - 两份程序经网关（UDP）互通；Windows 版 gdb.exe 按生成的 `launch.json` 远程调试；
  - 电脑上 ThreadSanitizer、AddressSanitizer 加 UBSan 没有报告。
- **MB_DDF 1.2.0**：
  - 功能测试 24 项、性能测试 6 项在 QEMU 中的本发布镜像上通过；安装、示例、卸载正常；
  - 终端堵住 1 秒时，实时线程写一行日志不到 1 毫秒返回；
  - 3 个等待中的订阅进程被结束后，发出 20 条、收到 20 条；随机结束等待和发布的进程 20 秒，另一对发布者和订阅者始终正常；
  - 电脑上的功能测试、随机结束进程、日志压力和退出测试在普通编译、ThreadSanitizer、AddressSanitizer 加 UBSan 下全部通过。
- **Topic 源码库 mbddf-topic 1.0.1**：
  - 电脑上 48 项检查通过，带地址和未定义行为检查时同样通过；
  - 在库里逐一制造 36 处错误，自测全部发现；
  - 用 Linux SDK 交叉编译后，在 QEMU 中的本发布镜像上配合发布的 MB_DDF 运行库，自测和四个例子通过；
  - 用 Windows 开发包的工具链文件编译、链接通过，没有告警。
- **驱动模块编译包**：解开后设为只读，用它编译的示例模块和 RTBench 测量模块与完整内核构建树的结果逐字节相同。
- **Linux SDK**：MB_DDF 1.2.0、Topic 源码库的自测程序和 RTBench 板端程序都用它交叉编译，并在以上 QEMU 测试中运行。

## 5. 发布文件

| 文件 | 大小 | 用途 |
|---|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 73 MB | 整盘镜像（Linux 上解压后写入 eMMC） |
| `RK1-openEuler-22.03-LTS-SP3-rt62-RKDevTool-Windows.zip` | 106 MB | Windows 烧写包：`update.img` 与烧写说明 |
| `rk1-sysroot-oe2203sp3-k5.10.zip` | 19 MB | Windows 开发：板子的头文件与库、MB_DDF 1.2.0、CMake 工具链文件、自检、Ninja、gdbserver（编译器使用 Arm GNU Toolchain 11.3.rel1，另行安装） |
| `rk1-app-template.zip` | 30 KB | Windows 基础工程模板：`config\*.psd1`、`build.bat`/`debug.bat`、VS Code 远程调试（CMake 3.13 或更新） |
| `rk1-app-template-full.zip` | 88 KB | Windows 综合工程模板：在基础模板上加入 1 kHz 闭环示例和说明 `docs/guide.md` |
| `rk1-sdk-20261128-0245-linux-x86_64.tar.xz` | 66 MB | Linux 主机交叉编译 SDK |
| `rk1-module-kit-5.10.0-rk1-rt62-20261218-0335.tar.xz` | 7.7 MB | 驱动模块编译包，对应本发布的内核（与 Linux SDK 的编译器一起使用） |
| `mb_ddf-1.2.0-rk1-aarch64.tar.gz`、`MB_DDF-1.2.0-UserGuide.docx` | 356 KB、47 KB | MB_DDF 1.2.0 板上运行库（含头文件、板端测试、安装脚本、示例）与使用说明 |
| `MB_DDF-Topic-Framework-V4.0.md` | 31 KB | 《MB_DDF 上层 Topic 框架设计》V4.0 |
| `mbddf-topic-1.0.1.zip` | 65 KB | Topic 框架的源码库：`include/mbddf_topic.h`、例子、自测、使用说明，并附框架设计文档 |
| `RK1-RTBench-1.5.0.zip` | 277 KB | 实时性测试台：电脑端网页与板端程序 |
| `linux-5.10.0-rk1-rt62-20261222-0355-src.tar.xz` | 135 MB | 内核完整源码（已打补丁 0001–0011），`RK1/` 中为配置与构建记录 |
| `rtbench-report-20261223-201329.html` | 682 KB | 第 4.1 节的实板测试报告 |
| `SHA256SUMS` | — | 以上文件的 SHA-256 |

## 6. 快速开始

- **烧写**：
  - Windows：解压烧写包，按 `README-Windows.txt` 用 RKDevTool 烧写 `update.img`；
  - Linux：把 `.img.xz` 解压后写入 eMMC；
  - 首次启动在调试串口设置 root 密码。
- **Windows 开发**：
  1. 解压 sysroot 包到 `D:\tc\`，运行 `setup.cmd`、`selftest.cmd`；
  2. 复制基础工程模板或综合工程模板为自己的工程，`build.bat debug` 编译；
  3. `debug.bat run` 传到板上运行，或在 VS Code 中按 F5 远程调试。
- **Linux 开发**：解开 SDK，`source environment-setup.sh` 后使用其中的交叉编译器或 CMake 工具链文件。
- **内核驱动**：在板上用 `uname -v` 核对内核版本串与第 1 节相同，解开驱动模块编译包，`source` SDK 的 `environment-setup.sh` 后运行包内的 `build-module.sh <驱动目录>`。
- **MB_DDF**：
  - 综合工程模板把运行库随程序一起部署，板上不必安装；
  - 要装到板上时，把 `mb_ddf-1.2.0-rk1-aarch64.tar.gz` 传到 `/data`，`tar -xzf` 解开后运行其中的 `install.sh`；
  - 同一块板上使用 MB_DDF 的程序都用 1.2.0。
- **Topic 框架**：解压 `mbddf-topic-1.0.1.zip`，把 `include/mbddf_topic.h` 放进工程（Windows 模板工程放在 `src/` 或 `libs/include/`，并把 `config/user-libraries.cmake` 中的 `RK1_USE_MB_DDF` 设为 `ON`），用法见包内 `README.md`；报文格式和规则见 `MB_DDF-Topic-Framework-V4.0.md`。
- **实时性测试**：解压 RTBench，Windows 上双击 `start.bat`，在网页中填写板子地址后开始测试。

## 7. 源码与许可

- **内核**：
  - `linux-5.10.0-rk1-rt62-20261222-0355-src.tar.xz` 为完整的对应源码。
  - 底本为 openEuler rockchip-kernel，分支 `openEuler-22.03-LTS-RK3588`，提交 `2d3fca5f`。
  - 补丁与构建脚本在仓库 `deliverables/rk1-oe2203sp3-rt62/20261222-0355/kernel/`。
- **用户空间**：
  - 全部来自 openEuler 22.03 LTS SP3 官方软件包，确切版本见仓库 `deliverables/rk1-oe2203sp3-rt62/20261222-0355/rootfs/*.lock.tsv`，对应源码包在 openEuler 官方源。
  - can-utils 2023.03 的源码在同目录 `rootfs/base-src/`。
- **引导固件**：引导程序、ATF、OP-TEE 为瑞芯微提供的二进制，随 `update.img` 分发。
- **MB_DDF**：MB_DDF 1.2.0 为本项目的通信库，源码在仓库 `tools/mb_ddf/`。
- **Topic 源码库**：以源码形式发布，`mbddf-topic-1.0.1.zip` 中即全部源码，仓库中在 `tools/mbddf-topic/`。

## 8. 校验

`SHA256SUMS` 列出全部文件的 SHA-256。
- Windows：`Get-FileHash <文件名> -Algorithm SHA256`
- Linux：`sha256sum -c SHA256SUMS`
