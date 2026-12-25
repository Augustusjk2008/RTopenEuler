# RK1 智能实时操作系统 1.2.1 测试版（irtos-1.2.1-beta）

**文档目的**　说明本发布是什么、实现了哪些功能、做过哪些测试，以及包含哪些文件。

**适用读者**　烧写与台架测试人员、在 Windows 或 Linux 上开发 RK1 应用的人员、编写内核驱动的人员、维护构建的人员。

**主要内容**　系统组成、主要功能、硬件接口、测试、发布文件、快速开始、源码与许可、校验。

本发布是测试版（GitHub 上标为预发布）。

## 1. 系统组成

| 项目 | 内容 |
|---|---|
| 镜像构建号 | `20261225-2000`（内核版本串 `#1+o2+jump-label SMP PREEMPT_RT 2026-12-25 07:00:00 UTC`） |
| 用户空间 | openEuler 22.03 LTS SP3（glibc 2.34、libstdc++ 10.3.1），172 个软件包 |
| 内核 | Linux 5.10 PREEMPT_RT（openEuler rt62），基于 openEuler rockchip-kernel，补丁 0001–0012；按速度优化（-O2）编译，启用跳转标签和 LSE 原子指令 |
| 内核参数 | `console=ttyS2,1500000n8 ro root=/dev/mmcblk0p2 rootfstype=ext4 init=/sbin/init rootwait cpufreq.default_governor=performance cgroup.memory=nokmem skew_tick=1 rodata=on` |
| 实时调度 | 不限制实时线程的运行时间（`kernel.sched_rt_runtime_us = -1`） |
| 处理器 | RK3588J，普通模式工作点：A55 最高 1296 MHz，A76 最高 1608 MHz |
| 内存 | LPDDR4X，固定工作在 2112 MHz |
| eMMC 分区 | 启动分区 44 MiB，根分区 509 MiB（已用 342 MiB），其后是 `uboot` 分区和首次开机建立的 `/data` |

## 2. 主要功能

- **完全可抢占实时内核**：PREEMPT_RT，时钟节拍 1000 Hz；修正了实时任务推送路径在 RK3588 上的内核错误（补丁 0006）。
- **按速度编译的内核**：
  - 按速度优化（-O2）编译；
  - 跳转标签：跟踪点、调度器和网络中的开关直接改写在代码里，不必每次读内存判断；
  - 原子操作使用 LSE 原子指令（A76 和 A55 都支持）。
- **错开的时钟节拍**：内核参数 `skew_tick=1`，第 n 号核的 1 ms 节拍在整毫秒后 n × 62.5 µs 到期，0 号核在整毫秒。在整毫秒醒来的周期线程放在 1–7 号核上时，不与所在核的节拍同时发生。
- **线性映射用大块**：内核参数 `rodata=on`，内核访问内存所用的线性映射使用 2 MiB 和 1 GiB 的块，查页表的次数少；内核与模块的代码和常量在各自的地址上保持只读。
- **实时线程不受时间限制**：`/etc/sysctl.d/90-rk1-rt.conf` 在每次开机时把 `kernel.sched_rt_runtime_us` 设为 -1，内核不运行每秒一次的实时带宽定时器，烧写后不需要另做设置。实时线程独占它的核，同一核上的普通程序、内核线程和在这个核上排队的定时器都要等它让出：每个实时循环在每个周期都必须睡眠或阻塞，看门狗要运行在别的核上。
- **定时器线程**：定时器软中断由每个核的 `ktimers` 线程（SCHED_FIFO，优先级 1）处理（补丁 0010）。经过这条路径的有 timerfd、POSIX 定时器、普通任务的 `nanosleep` 和内核软定时器。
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
  - 根分区带 `tar`、gzip、bzip2 和 zstd。
- **调试网口**：出厂地址 `192.168.137.100` 按 GMAC1 控制器（面板 NET1）识别，与网口名无关；只在该地址上允许 root 密码登录，其他地址使用公钥。
- **开发工具**：
  - Windows：sysroot 包、基础工程模板和综合工程模板，配合 Arm GNU Toolchain 11.3.rel1，支持编译、部署和 VS Code 远程调试；
  - 综合工程模板：一个可以直接编译运行的 1 kHz 电机位置闭环示例（电机为仿真），演示发布与接收、线程的 CPU 和优先级、MB_DDF 的工具、实时循环、看门狗和运行管理；看门狗运行在别的核上，实时任务停住或陷入死循环时结束整个程序；
  - Linux：交叉编译 SDK；
  - 驱动模块编译包：对应本发布的内核，编译外部驱动（`.ko`），不需要内核源码树。
- **MB_DDF 1.2.1 通信库**：
  - Topic 的写锁和 Topic 注册表的锁带优先级继承：持锁的线程临时按等待者中最高的优先级运行，写完手上的消息、放开锁后恢复；内核把锁直接交给优先级最高的等待者；内核不支持时自动改用普通的锁；
  - 实时线程可以直接用 `LOG_*` 写日志，由普通优先级的线程 `mbddf-log` 写出；
  - 等待消息的进程被强行结束后，其他进程照常发布和接收；
  - 使用硬件 CRC32；共享内存布局版本 `0x5004`；
  - 每个 Topic 宜只有一个发布者：几个发布者不停地向同一个 Topic 发布时，每次转交锁都要切换线程，合计每秒几千到几万条。
- **Topic 框架**：
  - 《MB_DDF 上层 Topic 框架设计》V4.0 规定 MB_DDF 帧头之后的统一格式和收发规则：16 字节业务头，状态 Topic 的全量与增量报文，事件 Topic，消息体标准格式；
  - 源码库 mbddf-topic 1.0.1（一个头文件）实现这套框架：应用用 `bus::StateWriter`、`bus::StateReader` 收发状态，库自己决定发全量还是增量，读取者随时知道手里的数据能不能用；用 `bus::EventWriter`、`bus::EventReader` 收发事件；状态和事件都可以非阻塞读取（`read()`、`next()`），也可以阻塞等待（`wait()`）。
- **实时性测试台 RTBench 1.5.1**：
  - 电脑端网页通过 SSH 自动完成部署、测试和报告；
  - 4 条测量路径、9 种压力工况；
  - 区分深度睡眠唤醒的样本；
  - 支持测量用 `isolcpus=` 隔离的核；
  - 记录 DDR 调频状态、内核配置、各核的睡眠状态设置和实时带宽设置；出现每秒一次的周期性延迟时，按板上的实时带宽设置判断原因；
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

本发布的测试都在构建电脑和 QEMU 模拟环境中完成。4.2 节的测试运行本发布的镜像；4.3 节的测试运行本发布的内核（`Image` 逐字节相同），或在它上面打开检查选项、只用于测试的内核。QEMU 中的时间由模拟器决定，内核的测量按执行的指令数计。

### 4.1 构建与镜像检查

- 内核配置检查：配置片段 `rt.fragment` 的 103 项和调优选项的 3 项逐行核对，全部在最终配置中成立；实时选项打开、调试选项关闭、诊断功能保留；编译出的设备树中 DDR 控制器为定频配置；内核中有 `ktimers` 线程。
- 内核可复现：在另一份源码树和输出目录中再编译一次，`Image`、配置、`System.map`、`Module.symvers`、`vmlinux`、设备树和 22 个模块逐字节相同。
- 编译告警：打开内核默认关闭的数据流告警完整编译一次，逐处对照源码检查，没有需要修改的代码。
- 设备树与接口需求表逐项核对：98 个接口信号与 12 个 eMMC 信号，110 个球位与原理图一致。
- 软件包：按锁定表的 SHA-256 取得，用 openEuler 公钥验签。
- 整盘回读检查：GPT、FAT、ext4、启动文件、内核嵌入配置、22 个模块的版本、`/sbin/init` 的加载器链；启动分区只有 `Image`、设备树和 `extlinux.conf`，其中的内核参数与设备树中的相同。
- 打包检查：内核参数含 `ro`、`cpufreq.default_governor=performance`、`cgroup.memory=nokmem`、`skew_tick=1`、`rodata=on`，`/etc/sysctl.d/90-rk1-rt.conf` 只设置 `kernel.sched_rt_runtime_us = -1`；启动分区和根分区的位置、长度不是固定值时，打包脚本和 Windows 烧写包的构建脚本拒绝打包。
- 设备树可复现：从发布的内核源码包用主机编译器重新编译，得到与镜像中逐字节相同的设备树。
- Windows 烧写包解包回读，引导程序和各分区内容与输入一致。

### 4.2 模拟启动（QEMU）

| 测试 | 结果 |
|---|---|
| 启动、首次设置密码与登录，两次启动；每次启动后核对实时设置，用 `tar` 和 `gzip` 打包、解包并核对内容 | 通过，无失败的服务，无内核错误 |
| 实时设置（8 个核）：开机后的实时带宽设置和各核节拍时刻；一个 SCHED_FIFO 线程不睡眠地运行 3.2 秒 | 开机后为 -1；各核节拍在整毫秒后 0、62.5……437.5 µs；带宽定时器运行 0 次，线程没有被停下。改为内核默认值 950000 再运行一次：定时器运行 3 次，线程被停下 2 次，说明测试分得出来 |
| 实时任务多于 CPU 时的推送压力 | 通过，无内核错误 |
| `/data` 的建立、保留、重新烧写后恢复、拒绝覆盖他用数据 | 通过 |
| 调试网口的地址与 SSH 登录规则，调试网卡被命名为 `eth1` 和 `eth0` 两种情形 | 通过，地址都在调试网卡上 |
| 根分区检查：断电后恢复；文件系统带错误标记时修复并自动重启一次；时钟早于文件系统时间 | 通过 |
| 逐个装载、卸载 22 个驱动模块；装载、卸载用驱动模块编译包编译的示例模块 | 通过，无内核错误 |

### 4.3 内核

- **错开的时钟节拍**（8 个核，按指令计数）：在整毫秒唤醒忙碌核上的实时线程，1–7 号核从定时器到期到线程开始运行执行 4,320 条指令，0 号核 6,704 条；不加 `skew_tick=1` 时各核为 6,608–6,704 条。
- **内存映射与保护**（2 GiB 内存）：线性映射中 1024 MiB 为 1 GiB 块、1022 MiB 为 2 MiB 块；改内核代码和常量、模块代码和常量（各自的地址）的写入都被拒绝；内核崩溃测试（LKDTM）中写只读数据、执行数据区和用户内存等 10 项都被拦下。
- **内核自带的测试模块**：32 个测试模块中 30 个全部通过（位操作、位图、哈希、字符串、排序、XArray、IDA、红黑树、CRC32、64 位原子操作、static key、ww_mutex 等）；`test_meminit` 和 `test_stackinit` 中检查自动初始化的项目失败，本内核没有打开自动初始化内存和栈变量的选项。锁压力测试 9 种都成功；密码算法按已知结果核对全部正确。
- **内核自测程序**（`tools/testing/selftests`）：87 个测试程序中 70 个通过、7 个跳过；10 个失败或在 60 秒内没有结束，它们与本发布的内核编译选项和参数无关（核对方法见批次 `20261225-2000` 的说明）。多核同时切换并收到信号时，FPSIMD 寄存器没有出现不一致。
- **检查内核**：在本内核上打开锁顺序检查（lockdep）、原子上下文中睡眠检查、抢占计数检查、对象检查和内存分配器检查，运行 MB_DDF 写锁压力和功能测试、RTBench 的 12 个工况、6 种锁的压力测试（同时让 CPU 不断下线、上线）、200 个内存控制组的建立与删除、全部驱动的加载与卸载：检查器没有报告。
- **深度睡眠策略**：在模拟的 RK1 sysfs（4 个 A55 加 4 个 A76，WFI 与 cpu-sleep）上测试 12 种配置，全部符合预期。

### 4.4 开发工具与测试台

- **RTBench 1.5.1**：
  - 41 项单元测试通过；
  - QEMU 端到端测试通过：本发布的镜像，加载本内核的测量模块，12 个工况；覆盖连接、认证、测试、实时进度、报告、中途停止、主机密钥变更；测试中两个网口各断开 2 秒，报告只在这两个工况标出断开。
- **Windows 开发包**：
  - sysroot 包的自检和模板工程在 CMake 4.5.1 与 3.13.5 下编译通过，没有告警；
  - Wine 中用 Windows 版 cmake、ninja、mingw32-make 和编译器编译通过；
  - 编出的 C、C++17、C++20、MB_DDF 程序和模板工程在 QEMU 中的本发布镜像上运行正确，`debug.ps1` 完成上传、运行并带回输出；
  - 已有的工程换用本包后，下一次编译时全部重新编译一次。
- **综合工程模板**：
  - Linux 版与 Windows 版工具、CMake 3.13.5 下编译通过，没有告警；
  - 板上功能 16 项在 QEMU 中的本发布镜像上全部符合预期，包括部署运行、实时线程不直接写终端、`kill -9` 之后重新启动、看门狗、各种信号、终端堵住、只运行一个实例、普通用户运行、与使用 MB_DDF 1.2.0 的程序同时运行；实时线程陷入死循环时，看门狗 2 秒后结束程序，再启动正常；
  - 两份程序经网关（UDP）互通；Windows 版 gdb.exe 按生成的 `launch.json` 远程调试；
  - 电脑上 ThreadSanitizer、AddressSanitizer 加 UBSan 没有报告。
- **MB_DDF 1.2.1**：
  - 功能测试 25 项、性能测试 6 项在 QEMU 中的本发布镜像上通过；安装、示例、卸载正常；
  - 持有写锁的普通进程被更高优先级的任务挡住时，实时线程的 `publish()` 只等它写完手上的消息：三轮各 2,000 次发布中，最长一次为 0.9–3.6 ms（QEMU）；
  - 发布进程在随机时刻被结束并重新启动，优先级 0–40，与使用 MB_DDF 1.2.0 的程序混用：消息没有损坏，被提高的优先级都已恢复；等待中的进程被结束后其他进程照常收发；
  - 内核不支持优先级继承时自动改用普通的锁，其余功能照常；按 MB_DDF 1.2.0 编译的程序可以直接使用 1.2.1 的库；
  - 电脑上的功能测试、随机结束进程、写锁压力、日志压力和退出测试在普通编译、ThreadSanitizer、AddressSanitizer 加 UBSan 下全部通过。
- **Topic 源码库 mbddf-topic 1.0.1**：配合 MB_DDF 1.2.1，电脑上全部检查通过，带地址和未定义行为检查时同样通过；用 Linux SDK 交叉编译后，在 QEMU 中的本发布镜像上自测通过。
- **驱动模块编译包**：解开后设为只读，用它编译的示例模块和 RTBench 测量模块与完整内核构建树的结果逐字节相同；示例模块在本发布的镜像上装载、卸载正常。
- **Linux SDK**：MB_DDF 1.2.1、Topic 源码库的自测程序和 RTBench 板端程序都用它交叉编译，并在以上 QEMU 测试中运行。

## 5. 发布文件

| 文件 | 大小 | 用途 |
|---|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 74 MB | 整盘镜像（Linux 上解压后写入 eMMC） |
| `RK1-openEuler-22.03-LTS-SP3-rt62-RKDevTool-Windows.zip` | 108 MB | Windows 烧写包：`update.img` 与烧写说明 |
| `rk1-sysroot-oe2203sp3-k5.10.zip` | 19 MB | Windows 开发：板子的头文件与库、MB_DDF 1.2.1、CMake 工具链文件、自检、Ninja、gdbserver（编译器使用 Arm GNU Toolchain 11.3.rel1，另行安装） |
| `rk1-app-template.zip` | 30 KB | Windows 基础工程模板：`config\*.psd1`、`build.bat`/`debug.bat`、VS Code 远程调试（CMake 3.13 或更新） |
| `rk1-app-template-full.zip` | 88 KB | Windows 综合工程模板：在基础模板上加入 1 kHz 闭环示例和说明 `docs/guide.md` |
| `rk1-sdk-20261128-0245-linux-x86_64.tar.xz` | 66 MB | Linux 主机交叉编译 SDK |
| `rk1-module-kit-5.10.0-rk1-rt62-20261225-0700-o2-jump-label.tar.xz` | 7.7 MB | 驱动模块编译包，对应本发布的内核（与 Linux SDK 的编译器一起使用） |
| `mb_ddf-1.2.1-rk1-aarch64.tar.gz`、`MB_DDF-1.2.1-UserGuide.docx` | 361 KB、48 KB | MB_DDF 1.2.1 板上运行库（含头文件、板端测试、安装脚本、示例）与使用说明 |
| `MB_DDF-Topic-Framework-V4.0.md` | 31 KB | 《MB_DDF 上层 Topic 框架设计》V4.0 |
| `mbddf-topic-1.0.1.zip` | 65 KB | Topic 框架的源码库：`include/mbddf_topic.h`、例子、自测、使用说明，并附框架设计文档 |
| `RK1-RTBench-1.5.1.zip` | 282 KB | 实时性测试台：电脑端网页与板端程序 |
| `linux-5.10.0-rk1-rt62-20261225-2000-src.tar.xz` | 135 MB | 内核完整源码（已打补丁 0001–0012），`RK1/` 中为配置与构建记录 |
| `SHA256SUMS` | — | 以上文件的 SHA-256 |

## 6. 快速开始

- **烧写**：
  - Windows：解压烧写包，按 `README-Windows.txt` 用 RKDevTool 烧写 `update.img`；
  - Linux：把 `.img.xz` 解压后写入 eMMC；
  - 首次启动在调试串口设置 root 密码。
- **实时应用**：
  - 实时线程用 SCHED_FIFO，以 `clock_nanosleep` 绝对时间定时，绑定到 A76 核（CPU 4–7）；在整毫秒醒来的线程避开 0 号核；
  - 每个实时循环在每个周期都要睡眠或阻塞；调试可能陷入死循环的程序时，可以用 `sysctl -w kernel.sched_rt_runtime_us=950000` 临时恢复内核默认的限制，重启后失效。
- **Windows 开发**：
  1. 解压 sysroot 包到 `D:\tc\`，运行 `setup.cmd`、`selftest.cmd`；
  2. 复制基础工程模板或综合工程模板为自己的工程，`build.bat debug` 编译；
  3. `debug.bat run` 传到板上运行，或在 VS Code 中按 F5 远程调试。
- **Linux 开发**：解开 SDK，`source environment-setup.sh` 后使用其中的交叉编译器或 CMake 工具链文件。
- **内核驱动**：在板上用 `uname -v` 核对内核版本串与第 1 节相同，解开驱动模块编译包，`source` SDK 的 `environment-setup.sh` 后运行包内的 `build-module.sh <驱动目录>`。外部驱动都要用本发布的编译包编译。
- **MB_DDF**：
  - 综合工程模板把运行库随程序一起部署，板上不必安装；
  - 要装到板上时，把 `mb_ddf-1.2.1-rk1-aarch64.tar.gz` 传到 `/data`，`tar -xzf` 解开后运行其中的 `install.sh`；
  - 换用 1.2.1 后重启一次板子：锁的种类在建立 Topic 时写进共享内存，共享内存重新建立后写锁的优先级继承才对全部 Topic 生效。
- **Topic 框架**：解压 `mbddf-topic-1.0.1.zip`，把 `include/mbddf_topic.h` 放进工程（Windows 模板工程放在 `src/` 或 `libs/include/`，并把 `config/user-libraries.cmake` 中的 `RK1_USE_MB_DDF` 设为 `ON`），用法见包内 `README.md`；报文格式和规则见 `MB_DDF-Topic-Framework-V4.0.md`。
- **实时性测试**：解压 RTBench，Windows 上双击 `start.bat`，在网页中填写板子地址后开始测试。

## 7. 源码与许可

- **内核**：
  - `linux-5.10.0-rk1-rt62-20261225-2000-src.tar.xz` 为完整的对应源码。
  - 底本为 openEuler rockchip-kernel，分支 `openEuler-22.03-LTS-RK3588`，提交 `2d3fca5f`。
  - 补丁、调优选项与构建脚本在仓库 `deliverables/rk1-oe2203sp3-rt62/20261225-2000/kernel/`。
- **用户空间**：
  - 全部来自 openEuler 22.03 LTS SP3 官方软件包，确切版本见仓库 `deliverables/rk1-oe2203sp3-rt62/20261225-2000/rootfs/*.lock.tsv`，对应源码包在 openEuler 官方源。
  - can-utils 2023.03 的源码在同目录 `rootfs/base-src/`。
- **引导固件**：引导程序、ATF、OP-TEE 为瑞芯微提供的二进制，随 `update.img` 分发。
- **MB_DDF**：MB_DDF 1.2.1 为本项目的通信库，源码在仓库 `tools/mb_ddf/`。
- **Topic 源码库**：以源码形式发布，`mbddf-topic-1.0.1.zip` 中即全部源码，仓库中在 `tools/mbddf-topic/`。

## 8. 校验

`SHA256SUMS` 列出全部文件的 SHA-256。
- Windows：`Get-FileHash <文件名> -Algorithm SHA256`
- Linux：`sha256sum -c SHA256SUMS`
