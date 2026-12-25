# RK1 综合工程模板

**文档目的**　说明这个模板演示了什么、怎样编译和运行、每项功能在哪个文件里，以及怎样把它改成自己的程序。

**适用读者**　在 Windows 上为 RK1 开发实时应用的人员。

**主要内容**　演示内容、准备、第一次运行、工程脚本、源码导览、读懂输出、改成自己的程序、MB_DDF 的配置、常见问题。线程、优先级、实时循环和 MB_DDF 的使用规则及其原因见 `docs/guide.md`。

## 1. 演示内容

程序是一个 1 kHz 的电机位置闭环：采样、控制、执行各由一个实时线程完成，线程之间用 MB_DDF 的 Topic 传数据。电机是仿真的，不接任何硬件就能运行；换成真实设备只需改 `src/app/hardware.cpp`。

### 1.1 线程

| 线程 | CPU | 调度 | 做什么 |
|---|---|---|---|
| `rt-sensor` | 4 | FIFO 85 | 周期任务：每 1 ms 采样，发布到 `rt://motor/sensor` |
| `rt-control` | 5 | FIFO 80 | 周期任务，比采样晚 250 µs：取最新的采样和目标，PID 计算，发布到 `rt://motor/actuator` |
| `dds-actuator` | 6 | FIFO 75 | MB_DDF 的回调线程：指令一到就写执行器，并统计从采样到写出用了多久 |
| `tmr-status` | 1 | FIFO 30 | MB_DDF 的 SystemTimer：每 100 ms 汇总一次状态，零拷贝发布 |
| `dds-status` | 2 | 普通 | 回调：每秒在终端打印一行状态 |
| `dds-setpoint` | 2 | 普通 | 观察者：显示目标值的序列号和是谁发的 |
| `recorder` | 3 | 普通 | 每 10 ms 取一批指令，写入数据记录文件 |
| `watchdog` | 1 | 普通 | 任一实时任务 2 秒没有进展，就报出它的名字并结束程序 |
| `mbddf-log` | 0–3 | 普通 | MB_DDF 的日志输出线程：把实时线程写的日志写到终端和文件 |
| 主线程 `rk1_app` | 0–3 | 普通 | 处理结束信号；每 2 秒发一个演示目标（0° 与 90° 交替），收到其他进程发来的目标后停发 |

CPU 0–3 是 Cortex-A55，4–7 是 Cortex-A76。实时线程各占一个 A76 核，普通线程都在 A55 核上；CPU 7 空着，留给新增的实时任务。线程表在 `src/app_config.h`。启动时程序打印每个线程实际的调度策略、优先级和可用 CPU，可以与线程表核对。

### 1.2 Topic

| Topic | 谁发布 | 谁接收，怎样接收 |
|---|---|---|
| `rt://motor/sensor` | `rt-sensor` | `rt-control`：`poll`，只取最新一条 |
| `rt://motor/actuator` | `rt-control` | `dds-actuator`：回调；`recorder`：`poll`，按顺序逐条 |
| `cmd://motor/setpoint` | `rk1_app set`、主线程的演示目标 | `rt-control`：`poll`，只取最新一条；`dds-setpoint`：观察者 |
| `telemetry://motor/status` | `tmr-status` | `dds-status`：回调；`rk1_app monitor`：`poll` |
| `log://events` | 所有线程的告警和错误（经 Logger 的回调） | `rk1_app monitor`：`poll` |

`rt://` 开头的 Topic 只由实时线程发布；普通线程用 `poll()` 旁听，不在上面等待（原因见 `docs/guide.md` 第 3 节）。

### 1.3 用到的 MB_DDF 接口

| 用途 | 接口 | 文件（`src/` 下） |
|---|---|---|
| 发布 | `create_publisher`、`publish`、`publish_and_get_sequence` | `app/motor_loop.cpp`、`app/commands.cpp` |
| 零拷贝发布 | `publish_fill` | `app/status.cpp` |
| 非阻塞读：最新一条或按顺序逐条 | `Subscriber::poll` | `messages.h`、`app/motor_loop.cpp`、`app/recorder.cpp` |
| 回调订阅，只收启动之后的新消息 | `create_reader_after_current_sequence(topic, true, 回调)` | `app/motor_loop.cpp`、`app/status.cpp` |
| 回调线程的名字、CPU 和优先级 | `get_thread`、`bind_to_cpu(cpu, 优先级, 策略)` | `app/dds_thread.cpp` |
| 观察者：回调还拿到 Topic 名和序列号 | `create_observer`、`LocalMessageView` | `app/status.cpp` |
| Topic 列表、丢失的消息数 | `list_topics`、`skipped_messages` | `app/commands.cpp`、`app/recorder.cpp` |
| 定时器 | `SystemTimer::start`（CPU、策略、优先级、`user_data`）、`workerHandle` | `app/status.cpp` |
| 计时 | `ChronoHelper::record_string`、`timingAverageReturn` | `app/status.cpp`、`app/report.cpp` |
| 日志 | `Logger`：写文件、等级、回调；`LOG_BOX`、`LOG_SEPARATOR` | `app/logging.cpp`、`app/report.cpp` |
| 实时线程里的日志 | `LOG_WARN`、`LOG_ERROR`；`Logger::flush` | `app/motor_loop.cpp` |
| 数据记录 | `SelfDescribingLogWriter`（字段、位字段）、`SelfDescribingLogReader`（读回、导出 JSON） | `app/recorder.cpp`、`app/commands.cpp` |
| 文件校验 | `MD5` | `app/recorder.cpp` |
| 消息校验和 | `crc32_implementation_name`、`crc32_hardware_available`、`crc32_reflected_with` | `app/report.cpp` |
| 版本 | `get_version`、`DDSCore::VERSION` | `app/report.cpp` |
| 与另一块板子互通 | `DomainGateway`、`DdsGatewayLocalBus`，自己实现的 `ExternalEndpoint`（UDP） | `app/gateway.cpp` |

### 1.4 实时部分

| 内容 | 文件（`src/` 下） |
|---|---|
| 线程表：名字、CPU、调度策略、优先级 | `app_config.h` |
| 创建时就设好名字、CPU、优先级和栈大小的线程；没有权限时退回普通优先级并告警 | `rt/thread.*` |
| 按绝对时刻运行的周期任务，统计唤醒延迟、执行时间、错过的周期、堆分配、缺页和被抢占次数 | `rt/periodic_task.*` |
| 锁定内存、调整 malloc、把普通线程限定在 A55 核、运行期间阻止深度睡眠、检查内核和调频、打印线程表 | `rt/process.*` |
| 统计每个线程的堆分配 | `rt/heap_count.*` |
| 不加锁的延迟直方图 | `rt/latency.h` |
| 看门狗 | `app/watchdog.*` |
| 结束信号、只运行一个、启动时重建共享内存 | `main.cpp`、`app/startup.*` |

## 2. 准备

每台电脑一次：

- Arm GNU Toolchain 11.3.rel1（aarch64-none-linux-gnu），它的 `bin` 已加入 PATH；
- CMake 3.13 或更新版本，已加入 PATH；
- RK1 sysroot 包 `rk1-sysroot-oe2203sp3-k5.10.zip`（在 `rk1-oe2203-k510-windows-v3` 交付包中）：解压（例如到 `D:\tc\rk1-sysroot`），运行其中的 `setup.cmd` 和 `selftest.cmd`。包里有板子的头文件和库、MB_DDF 1.2.1、Ninja 和 gdbserver。电脑上已经有带旧版 MB_DDF 的包时，先删掉旧的 `rk1-sysroot` 文件夹，再解压这一版；
- Windows 自带的 OpenSSH 客户端（命令窗口中能运行 `ssh -V`）；
- 推荐 VS Code 和它的 C/C++ 扩展。

板子：RK1 的系统镜像，电脑接调试网口（`192.168.137.100`，用户 root）。板上不必另外安装任何东西：MB_DDF 随程序一起上传。

## 3. 第一次运行

1. 把 `rk1-app-template-full` 文件夹复制一份并改名（例如 `D:\work\motor`），在其中打开命令窗口（cmd）。
2. 编译：

   ```bat
   build.bat debug
   ```

   最后有两行 `[通过]`：程序和 `libs\lib\libMB_DDF.so.1`。程序那一行下面黄色的“提示：需要 libMB_DDF.so.1 ……”不用管：本模板编译时已把它复制到 `libs\lib\`，部署时随程序上传。
3. 在板子上运行 10 秒：

   ```bat
   debug.bat run -ProgramArgs "run 10"
   ```

   第一次连接时输入一次板子的密码，以后不再需要。脚本编译 Release 版，把程序和 `lib/libMB_DDF.so.1` 传到板上的 `/data/app`，运行并显示输出：启动信息、每秒一行状态、最后的实时性报告和“（程序退出码 0）”。参数要加引号。
4. 调试：用 VS Code 打开工程文件夹，按 F5。程序停在 `main` 的第一行，继续运行后输出显示在终端面板中。这时程序不带参数运行，一直到停止调试为止。停止调试会强行结束程序：数据记录和日志可能缺最后一小段，执行器也不会回到安全状态。下次启动不受影响。
5. 程序运行时，在另一个命令窗口中：

   ```bat
   ssh root@192.168.137.100 "/data/app/rk1_app set 45"
   ssh root@192.168.137.100 "/data/app/rk1_app monitor 5"
   ```

   第一条把目标改为 45°：主程序显示 `new target 45 deg from process ...`，此后不再发演示目标。第二条列出板上的 Topic 和各自的消息数，再显示 5 秒的状态和告警。它们与主程序是同一个程序文件，只通过 Topic 与主程序打交道。
6. 程序结束后，导出数据记录的前 5 条：

   ```bat
   ssh root@192.168.137.100 "/data/app/rk1_app dump /data/app/rk1_app.sdl 0 5"
   ```

   说明写到 stderr，stdout 上只有 JSON，可以在 cmd 中用 `> rec.json` 存成文件（不要在 Windows PowerShell 5.1 中这样重定向，见第 9 节）。

## 4. 工程脚本

脚本、`CMakeLists.txt` 和 `.vscode` 与 `rk1-oe2203-k510-windows-v3` 交付包中的基础模板 `rk1-app-template` 完全相同，全部选项见那份模板的 README 和 `debug.ps1` 开头的说明。常用的：

```bat
build.bat debug                        rem Debug 版：带调试信息，不优化
build.bat release                      rem Release 版：-O3，编译器默认给出的告警都算错误
build.bat clean                        rem 删除编译输出
debug.bat                              rem 编译 Debug 版，传到板子，在 gdbserver 下启动；再在 VS Code 中连接
debug.bat run -ProgramArgs "run 10"    rem 编译 Release 版，传到板子并运行，显示输出和退出码
debug.bat run -DryRun                  rem 只显示将要做什么
```

VS Code 中：Ctrl+Shift+B 编译 Debug 版；F5 编译、部署、启动 gdbserver 并连接。

| 设置 | 写在哪里 |
|---|---|
| 程序名、板子地址、登录用户、板上目录 | `config\project.config.psd1`：`Project.Name`、`Debug.RemoteHost`、`Debug.RemoteUser`、`Debug.RemoteDir` |
| 只在本机不同的设置（sysroot 包、编译器的位置） | 把 `config\project.local.example.psd1` 复制为 `config\project.local.psd1` 再改 |
| MB_DDF、额外的库 | `config\user-libraries.cmake`（第 8 节） |
| 额外的头文件目录 | `config\user-includes.cmake` |

## 5. 源码导览

| 要做什么 | 看哪里 |
|---|---|
| 改线程的 CPU 和优先级，改周期、Topic 名 | `src/app_config.h` |
| 改消息的内容 | `src/messages.h` |
| 接真实设备（SPI、CAN、串口） | `src/app/hardware.cpp` |
| 改控制算法 | `src/app/motor_loop.cpp` 的 `control()` |
| 新增一个周期任务 | `rt::PeriodicTask`：`src/rt/periodic_task.h` 开头的用法，`MotorLoop::start()` 中的实例 |
| 新增一个回调 | 实时回调照 `MotorLoop::start()`，普通回调照 `StatusReporter::start()`；创建后马上 `apply_plan()` |
| 在实时线程里写日志 | 直接用 `LOG_WARN` 等宏，只在情况改变时写：`src/app/motor_loop.cpp` 的 `control()` |
| 把实时线程的数据交给普通线程 | 发布到 Topic，普通线程像 `recorder` 那样 `poll`：`src/app/recorder.cpp` |
| 启动和停止的顺序 | `src/main.cpp` 的 `run()` |
| 在另一个进程中收发 Topic | `src/app/commands.cpp` |
| 接到另一块板子 | `src/app/gateway.cpp`，运行 `rk1_app run 0 gateway 域号 对端IP 端口` |

建议的阅读顺序：`app_config.h`、`messages.h`、`app/motor_loop.cpp`、`main.cpp`、`app/status.cpp`，然后是 `docs/guide.md`。

命令行：

| 命令 | 作用 |
|---|---|
| `rk1_app` | 运行控制程序，Ctrl+C 结束（F5 调试时就是这样运行） |
| `rk1_app run 10` | 运行 10 秒后自动结束 |
| `rk1_app run 0 gateway 1 192.168.1.20 15000` | 一直运行，并经 UDP 与对端互通：本机域号 1、对端地址、端口 |
| `rk1_app set 45` | 把目标角度改为 45°（范围 −170° 到 170°） |
| `rk1_app monitor 5` | 列出 Topic，显示 5 秒状态和告警；不写秒数则一直显示 |
| `rk1_app dump 文件 0 5` | 把数据记录从第 0 条起的 5 条导出为 JSON；不写条数则导出全部 |

## 6. 读懂输出

启动时依次显示：

- 共享内存的处理：`removed shared memory ... left by an earlier run`（以前运行留下的，已删除，由 MB_DDF 重新创建），或 `is kept, in use by: ...`（有其他程序在用，保留）；
- MB_DDF 的版本、共享内存布局，消息校验和用 CPU 指令（`hardware`）还是查表（`table`），以及两种方式计算 1 KiB 的耗时；
- 内核版本、是否 PREEMPT_RT、CPU 数和用户号。有不适合实时运行的地方会逐条告警，例如不是 root、调频不是 `performance`；
- 线程表：每个线程实际的调度策略、优先级和可用 CPU。

运行中每秒一行状态：

```
angle   45.0 ->   45.0 deg, output  0.05 | missed 0, wake-up A/B us, total C/D us
```

| 项 | 含义 |
|---|---|
| `angle 当前 -> 目标` | 角度，度 |
| `output` | 控制输出，−1 到 1 |
| `missed` | 控制任务错过的周期数，应为 0 |
| `wake-up A/B` | 控制任务醒来比计划晚多少：99.9% 的周期不超过 A，最大为 B，单位 µs |
| `total C/D` | 从采样到写执行器的时间，同样是 99.9% 值与最大值。其中包括控制任务固定晚于采样的 250 µs |

这些统计从启动后第 100 个周期起累计，所以开头一两行是 0。

结束时显示实时性报告：

| 列 | 含义 |
|---|---|
| `cycles`、`missed` | 执行了多少周期、错过了多少，`missed` 应为 0 |
| `wake-up latency` | 醒来比计划晚多少（中位数、99.9% 值、最大值）。硬实时线程最重要的指标 |
| `loop body` | 每周期的计算用了多久，应远小于周期 |
| `heap alloc`、`page faults` | 循环中的堆分配和缺页次数，应为 0；不为 0 时下面有一行告警说明可能的原因 |
| `preempted` | 被更高优先级的线程抢占的次数 |
| 最后两行 | 从发布指令到进入回调、从采样到写执行器的延迟 |

延迟要在实板上看：在虚拟机或普通 Linux 上运行，延迟大、有错过的周期都是正常的。

板上的文件都在程序旁边（`/data/app`）：`rk1_app.log` 是本次运行的日志（上一次的是 `rk1_app.log.1`），`rk1_app.sdl` 是数据记录，每次运行重新生成，结束时显示条数和 MD5。拷到 Windows 后可用 `certutil -hashfile rk1_app.sdl MD5` 核对。

退出码：

| 码 | 含义 |
|---|---|
| 0 | 正常结束 |
| 1 | 启动失败，或板上已有一个在运行 |
| 2 | 命令行参数不对 |
| 3 | 看门狗：有实时任务停住了 |
| 4 | 结束时 10 秒内没能停下来（例如终端一直堵着） |

## 7. 改成自己的程序

1. 复制模板，在 `config\project.config.psd1` 中改 `Project.Name`；`src/app_config.h` 中的日志和记录文件名一并改。
2. 在 `src/app_config.h` 中定好线程表、周期和 Topic 名，在 `src/messages.h` 中定义消息。
3. 在 `src/app/hardware.cpp` 中接真实设备。
4. 把 `MotorLoop` 换成自己的算法，保留它的结构：发布者和订阅者在 `start()` 中先建好，循环里只用 `poll()` 和 `publish()`，日志用 `LOG_*`，只在情况改变时写。
5. 删掉不需要的部分：演示目标（`main.cpp` 的 `wait_until_stopped()` 中注明的几行）、网关（`app/gateway.*` 和 `main.cpp` 中用到它的几行）、小工具（`app/commands.*` 和 `main()` 中对应的分支）。删掉的文件不必从别处去掉：`src/` 下的源文件自动参与编译。
6. 保留：结束信号的处理、`only_instance()`、`remove_unused_segment()`、`lock_memory()`、`confine_to_cpus()` 和看门狗。原因见 `docs/guide.md`。
7. 每次改动后用 `debug.bat run` 看报告：错过的周期、堆分配和缺页都应为 0。

## 8. MB_DDF 的配置

在 `config\user-libraries.cmake` 中：

- `RK1_USE_MB_DDF ON`：使用 sysroot 包中的 MB_DDF 1.2.1。本模板的代码都用到它，保持 ON。要 1.2.0 或更新版本：实时线程直接用 `LOG_*` 写日志，更早的版本会让它们等终端和锁。
- `RK1_DEPLOY_MB_DDF`：
  - `ON`（默认）：编译时把 sysroot 包中的 `libMB_DDF.so.1` 复制到 `libs\lib\`，部署时随程序传到板上程序目录的 `lib/`，板上不必安装 MB_DDF。复制出来的文件不必提交；
  - `OFF`：用板上已经安装的 MB_DDF（`mb_ddf` 包的 `install.sh`，装在 `/usr/local/lib64`），同样要 1.2.0 或更新版本。`libs\lib\` 中的那份随之删除。如果 `libs\lib\` 中还有别的 `.so`，还要删掉板上程序目录中残留的 `lib/libMB_DDF.so.1`，否则程序仍用它。

同一块板子上互相通信的程序，要用共享内存布局相同的 MB_DDF（启动时显示的 `shared memory layout`：1.2.0 和 1.2.1 是 `0x5004`，可以混用；1.0.0 和 1.1.0 是 `0x5003`，不能与它们混用），以及同样的共享内存设置：`/etc/mb_ddf/dds.ini`（没有这个文件时用默认值：共享内存 128 MiB，每个 Topic 1 MiB）和环境变量 `MB_DDF_SHM_NAME`。

## 9. 常见问题

- **编译时程序下面有黄色的“提示：需要 libMB_DDF.so.1”**：正常，见第 3 节。
- **CMake 报 `Could not find a configuration file for package "MB_DDF" that is compatible with requested version "1.2"`**：电脑上装的还是带 MB_DDF 1.1.0 的旧 sysroot 包。按第 2 节换成新的，再编译。
- **Release 版编译报 `stringop-overread` 之类的错误，Debug 版没有**：Release 版把编译器默认给出的告警当作错误，而 GCC 11 在 -O3 下对 `"文字" + std::string` 这类字符串拼接有已知的误报，改动同一文件中别处的代码也可能引出它。改写报错的那一行，例如 `LOG_INFO << "running for " << seconds << " s"` 分段输出；或者在 `config\user-libraries.cmake` 末尾加一行 `add_compile_options(-Wno-error=stringop-overread)`，让它只作为告警显示。
- **`rk1_app is already running on this board`，退出码 1**：板上已经有一个在运行（另一个窗口启动的，或者调试会话中的）。用 `ssh root@192.168.137.100 "pgrep -a rk1_app"` 查看。`debug.bat` 部署时会先结束同一程序文件的旧进程。
- **启动时显示 `removed shared memory ... left by an earlier run`**：正常。共享内存在程序退出后仍然保留；每次启动时，如果没有其他程序在用，就删掉旧的，由 MB_DDF 重新创建。
- **`DDS version mismatch`，退出码 1**：板上还有程序在用 MB_DDF 1.1.0 或更早的版本，它们的共享内存布局不同。结束它们再启动；要与它们互相通信，就把它们的 `libMB_DDF.so.1` 也换成 1.2.1。
- **`[watchdog] no progress for 2 s: ...`，退出码 3**：列出的实时任务停住了：卡在设备读写或等锁上，进入了死循环，或者同一个 CPU 上有别的实时线程一直在运行。按 F5 调试，在 `src/app/watchdog.cpp` 输出这行信息的地方设断点，停下后看列出的线程停在哪一行。
- **`the program did not stop within 10 s`，退出码 4**：结束时有线程停住了，处理同上。终端堵着（按了 Ctrl+S，或者在窗口里选中了文字）也会这样，这时执行器已经先回到安全状态。
- **启动时一串告警：`real-time scheduling not permitted`、`memory is not locked` 等**：不是以 root 运行。程序照常运行，但没有实时优先级、内存不锁定，只适合调试功能。
- **报告中 `missed` 不为 0，或延迟很大**：先看启动时的告警（不是 PREEMPT_RT 内核、调频不是 `performance`）；确认板上没有其他实时程序占用 CPU 4–6；看 `loop body` 是否接近周期。
- **改了 `messages.h` 后其他程序收不到数据**：用到这个结构的所有程序都要重新编译、部署；长度不符的消息会被丢弃（报告中的 `unexpected size`）。
- **在 PowerShell 中重定向得到的 JSON 文件打不开**：Windows PowerShell 5.1 的 `>` 把文件存成 UTF-16。改在 cmd 中重定向。
