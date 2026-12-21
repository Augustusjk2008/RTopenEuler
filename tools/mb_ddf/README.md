# MB_DDF 共享库 1.1.0（RK1）

**文档目的**　说明怎样在 RK1 上运行随包测试、检查 MB_DDF 的功能与性能，怎样把库装到板上，以及怎样在电脑上编译链接它的应用。

**适用读者**　在 RK1 上使用 MB_DDF 的应用开发人员和测试人员。

**所属部门（项目分工）**　应用开发人员使用本库；MB_DDF 维护人员负责源码与构建；系统集成与验收组在板上运行测试。

**主要内容**　包内容与适用系统、在板上运行测试、测试项与结果的读法、安装、编译应用、共享内存与配置、消息校验和、从源码构建、已知限制。

## 1. 包内容与适用系统

| 路径 | 内容 |
|---|---|
| `lib/libMB_DDF.so.1.1.0` | 共享库，SONAME 为 `libMB_DDF.so.1`；`libMB_DDF.so.1`、`libMB_DDF.so` 是指向它的软链接 |
| `include/MB_DDF/` | 头文件，应用按 C++17 或更新标准包含 |
| `lib/cmake/MB_DDF/`、`lib/pkgconfig/MB_DDF.pc` | CMake 包配置（导入目标 `MB_DDF::MB_DDF`）与 pkg-config 描述 |
| `etc/dds.ini.example` | 运行配置示例 |
| `tests/` | 板端测试：`run_tests.sh`、功能测试 `mbddf_selftest`、性能测试 `mbddf_perf` |
| `examples/` | 最小示例 `hello_mbddf.cpp` 及其 CMake 工程 |
| `install.sh`、`uninstall.sh` | 在板上安装或卸载库 |

适用于 RK1 openEuler 22.03 SP3 轻量镜像 `20261128-0245` 及由它派生的各批镜像（包括 `20261207-1327`），这些镜像的 C/C++ 运行库相同：glibc 2.34、`libstdc++.so.6.0.28`（提供到 `GLIBCXX_3.4.28`）。本库最高需要 `GLIBC_2.34` 与 `GLIBCXX_3.4.26`，只依赖 `libstdc++`、`libgcc_s` 和 `libc`。库与测试程序用 SDK `rk1-sdk-20261128-0245`（sdk2）交叉编译。

## 2. 在板上运行测试

测试不需要先安装库：测试程序通过 `$ORIGIN/../lib` 找到包内的库。用 root 运行时，测量线程使用实时优先级。

```bash
# 电脑上
scp mb_ddf-1.1.0-rk1-aarch64.tar.gz root@192.168.137.100:/data/
# 板上（20261222-0355 及以后的镜像带 tar；更早的镜像没有 tar，改用注释里的 Python 3 命令）
cd /data
tar -xzf mb_ddf-1.1.0-rk1-aarch64.tar.gz
# python3 -m tarfile -e mb_ddf-1.1.0-rk1-aarch64.tar.gz .
cd mb_ddf-1.1.0-rk1-aarch64
./tests/run_tests.sh
```

| 选项 | 作用 |
|---|---|
| 不带选项 | 功能测试加完整性能测试；root 运行时再阻止深度睡眠重测一遍并对比，在 RK1 上约 1 分钟 |
| `--quick` | 性能测试减少样本、缩短时长，约为完整测试的三分之一 |
| `--func`、`--perf` | 只做功能测试或只做性能测试 |
| `--installed` | 测试 `install.sh` 装到 `/usr/local/lib64` 的库，而不是包内的库 |
| `--cpus 4,5,6,7` | 性能测试使用的 CPU。默认用 A76 大核 4–7；第一个核运行发布者，其余运行订阅者 |
| `--rt 80`、`--no-rt` | 测量线程的 SCHED_FIFO 优先级（root 默认 80），或不用实时优先级 |
| `--crc table` | 性能测试改用原来的查表校验和，用于与 CRC32 指令对比 |
| `--deep-sleep-pass never` | 不做阻止深度睡眠后的第二轮测试（`always`：没有深度睡眠状态时也做） |

输出同时写入当前目录的 `mbddf-test-<日期时间>.log`。最后一行为 `SUMMARY functional: PASS, performance: PASS` 时全部通过，脚本退出码为 0。

测试使用自己的共享内存段 `/dev/shm/MB_DDF_SELFTEST_<进程号>_F/_P`，结束时删除，不会碰正在运行的应用所用的 `/dev/shm/MB_DDF_V2_SHM`，应用可以照常运行。测试需要 `/dev/shm` 至少有 140 MiB 空闲空间，不够时脚本直接退出。

## 3. 测试项与结果的读法

**功能测试**（`mbddf_selftest`，20 项，每项一行 `PASS` 或 `FAIL`，失败时下一行写明原因；单项超过 60 秒判为失败并结束）：

| 序号 | 检查内容 |
|---|---|
| 01 | 配置文件解析：示例配置读出 128 MiB / 1 MiB；含未知键的配置被拒绝 |
| 02 | 初始化、共享内存段已创建、库版本号 |
| 03 | 同进程 200 条 16–1024 字节的消息按顺序送达，逐字节核对内容 |
| 04 | 读取最新消息 |
| 05 | 读缓冲区小于消息时按缓冲区大小截断 |
| 06 | 发布者与读取者的校验和开关四种组合都能送达 |
| 07 | 阻塞读：无数据时按时超时，有数据时及时唤醒 |
| 08 | 零拷贝发布：`begin_message`/`commit`、`cancel`、`publish_fill` |
| 09 | 回调订阅者按顺序收到全部 500 条消息 |
| 10 | 观察者与 `publish_and_get_sequence` 的序列号一致且递增 |
| 11 | 读得慢的读取者被写入者追上：从仍保留的最早消息继续，`skipped_messages()` 等于丢失数 |
| 12 | 超过环形缓冲区的消息被拒绝；Topic 名必须形如 `域://地址` 且不超过 63 字节；`list_topics()` |
| 13 | 另一进程发布的 800 条消息按顺序、内容正确地送达 |
| 14 | 一个发布者对 3 个订阅进程，各自收到全部 800 条 |
| 15 | 持有注册锁的进程异常退出后，其他进程仍能注册新 Topic（robust 锁恢复） |
| 16 | 发布中的进程被 `kill -9` 后，同一 Topic 仍能发布和读取 |
| 17 | `shutdown()` 后旧实体失效，重新初始化后恢复工作 |
| 18 | `SystemTimer` 10 ms 周期在 500 ms 内触发约 50 次 |
| 19 | CRC32 指令与查表结果逐位相同：标准校验值 `CBF43926`，长度 0–1100 及 4 KiB–64 KiB 在 8 种地址对齐下逐一比对 |
| 20 | 两种实现互相校验：同一进程中一种实现写、另一种读；另一进程用查表（`MB_DDF_CRC32=table`）发布 300 条，本进程用指令校验 |

第 15、16 项有意让进程在持锁时退出。库接手这把锁时可能打印 `WARN ... recovering robust mutex after owner death`，这正是被检查的恢复动作，属正常。

**性能测试**（`mbddf_perf`，数值单位为微秒或每秒条数）：

- `[crc32]`：单线程计算校验和的速度，CRC32 指令与原来的查表实现对比（64 B–64 KiB）。
- `[latency]`：两个进程分别固定在两个核上，往返传递 ping/pong，统计往返时间的最小值、P50、P90、P99、P99.9 与最大值，单程约为往返的一半。`blocking` 用阻塞读（等待进程间条件变量，root 时为 SCHED_FIFO），反映实际应用的唤醒延迟；`polling` 用忙轮询（SCHED_OTHER），反映共享内存本身的开销。`deep` 列是测量期间这两个核进入深度睡眠的次数（cpuidle 统计中退出延迟不小于 10 µs 的状态）。
- `[throughput]`：一个进程尽快发布 64 B–64 KiB 的消息，另一进程阻塞读取，给出每秒发布条数、MB/s、读取比例和丢失数。MB_DDF 的发布者从不等待读取者，读取者落后超过一圈环形缓冲区时丢失最旧的消息，这是设计行为。
- `[fanout]`：发布者以 1 kHz 发布 256 字节消息，3 个订阅进程各自统计从发布前到读出的单程延迟和丢失数，并给出测量期间所用各核进入深度睡眠的次数。这一项接近实时控制应用的用法，任何丢失都判为失败。
- `[deep sleep]`：root 运行时，在 `/dev/cpu_dma_latency` 保持为 0 期间（空闲的核只用 WFI）把阻塞往返和 fan-out 再测一遍，最后列表对比两轮的 P50、P99、最大值和深度睡眠次数。第二轮明显更快，说明唤醒时退出深度睡眠增加了延迟；文件关闭后限制自动解除，系统设置不受影响。

数值随板卡、温度和其他负载变化，可用作同一块板前后对比的基线。需要实时性时，应用线程宜固定在 A76 核（CPU 4–7），并避开 CPU 0（设备中断默认在 CPU 0 处理）；消息间隔较长（例如 1 kHz）而又要求唤醒快的程序，运行期间可打开 `/dev/cpu_dma_latency` 写入 0 并保持打开，或关闭所用核的深度睡眠状态。

## 4. 安装到板上

```bash
cd /data/mb_ddf-1.1.0-rk1-aarch64
./install.sh        # 库装到 /usr/local/lib64，写入 /etc/ld.so.conf.d/mb_ddf.conf 并执行 ldconfig
./uninstall.sh      # 卸载
```

`install.sh` 同时把配置示例放到 `/etc/mb_ddf/dds.ini.example`。`DDSCore::initialize()` 读取 `/etc/mb_ddf/dds.ini`，该文件不存在时使用内置默认值（共享内存 128 MiB，每个新 Topic 的环形缓冲区 1 MiB）。需要改动时把示例复制为 `dds.ini` 再修改。安装后可用 `./tests/run_tests.sh --installed` 测试已安装的库。

## 5. 在电脑上编译应用

板上没有编译器，应用在电脑上用 RK1 SDK 交叉编译。头文件要求 C++17 或更新标准。

```bash
source ~/rk1-sdk-20261128-0245-linux-x86_64/environment-setup.sh
B=~/mb_ddf-1.1.0-rk1-aarch64          # 解开的本包
"$CXX" -std=c++17 -O2 app.cpp -I$B/include -L$B/lib -lMB_DDF -pthread -o app
```

CMake 工程使用导入目标，见 `examples/CMakeLists.txt`：

```bash
cmake -S $B/examples -B build-hello -DCMAKE_TOOLCHAIN_FILE=$RK1_SDK_ROOT/rk1-toolchain.cmake \
      -DMB_DDF_DIR=$B/lib/cmake/MB_DDF
cmake --build build-hello
```

SDK 的工具链文件只在 SDK 目录内查找软件包，因此需要用 `MB_DDF_DIR` 指明本包的位置。SDK 环境设置了 `PKG_CONFIG_SYSROOT_DIR`，`pkg-config` 会把 SDK 路径加在本包路径前面，所以在 SDK 环境中请使用上面两种方式。程序复制到板上后，库已用 `install.sh` 安装时可直接运行；未安装时设置 `LD_LIBRARY_PATH=<包目录>/lib`。示例程序在板上开两个终端：一个运行 `./hello_mbddf sub`，另一个运行 `./hello_mbddf pub 5`，前者应显示 `received: hello 0` 到 `hello 4`。示例使用默认共享内存段，用完后可删除 `/dev/shm/MB_DDF_V2_SHM`。

## 6. 共享内存与配置

- 所有使用 MB_DDF 的进程共用一段共享内存 `/dev/shm/MB_DDF_V2_SHM`（编译时的默认名），段大小必须一致。段在最后一个进程退出后仍然保留，直到被删除或重启。
- 新增环境变量 `MB_DDF_SHM_NAME=/名字`：进程改用另一段共享内存，信号量和初始化锁文件随之改名。测试用它与应用隔离；也可用来运行互不相干的几组进程。名字须以 `/` 开头、不含其他 `/`，不合法时忽略并沿用默认值。
- 布局版本为 `0x5003`，与 11 月 30 日修复包及 Linux 专用版本相同，可共用同一段。来自更早原始代码（`0x5002`）的进程不能共用，需先停掉所有进程，再删除 `/dev/shm/MB_DDF_V2_SHM` 与 `/dev/shm/sem.MB_DDF_V2_SHM_sem`。
- Topic 名的格式为 `域://地址`（例如 `sensor://imu`），两部分都不能为空，总长不超过 63 字节，否则创建发布者或订阅者时返回空指针。
- 容量：每段最多 128 个 Topic，每个 Topic 最多 64 个订阅者，单条消息不能超过该 Topic 的环形缓冲区。
- 新建的读取者会先收到该 Topic 仍保留的历史消息；只要新消息时使用 `create_reader_after_current_sequence()`。

## 7. 消息校验和

校验和是标准反向 CRC-32（IEEE 802.3，多项式 `0xEDB88320`）。1.1.0 起默认用 ARMv8 的 CRC32 指令计算（RK3588 的 A55、A76 均支持；只有这一个函数按 `+crc` 编译，库的其余部分仍是通用 ARMv8-A 代码，CPU 不支持时自动退回查表）。原来的逐字节查表实现保留为可选方式：

- 环境变量 `MB_DDF_CRC32=table`：进程第一次计算校验和时读取，整个进程使用查表；`MB_DDF_CRC32=hardware` 或不设置时用指令。
- 程序中调用 `MB_DDF::DDS::set_crc32_implementation(MB_DDF::DDS::Crc32Implementation::Table)`（头文件 `MB_DDF/DDS/Crc32.h`）；`crc32_implementation()` 返回当前方式。

两种实现的结果逐位相同，消息格式与共享内存布局都不变：1.0.0、1.1.0 的进程以及用查表方式运行的进程可以共用同一段共享内存，互相校验对方的消息。

## 8. 从源码构建

源码包 `MB_DDF-1.1.0-src.tar.gz` 包含库源码、`CMakeLists.txt`、测试、示例和 `build-rk1.sh`。在 x86-64 Linux 电脑上，需要 RK1 SDK 与 CMake 3.16 或更新版本（`pip install cmake` 亦可）：

```bash
./build-rk1.sh ~/rk1-sdk-20261128-0245-linux-x86_64 out
```

脚本编译库和测试，核对目标架构、SONAME 以及所需的 GLIBC/GLIBCXX 版本不超过板上版本，生成 `out/mb_ddf-1.1.0-rk1-aarch64.tar.gz`，并保留未剥离调试信息的 `libMB_DDF.so.1.1.0.debug`，用于分析崩溃转储。

库按 C++20 编译（源码用到少量 C++20 接口），选项 `-O2 -g -fPIC`，链接时用 `-Wl,-z,defs` 确保没有未解析的符号，并启用完整 RELRO。符号保持默认可见性：`Logger::instance()` 等头文件中的单例必须在库与应用之间共用一份。默认共享内存名可用 `-DMBDDF_SHM_NAME=/名字` 修改。

## 9. 已知限制

以下沿用 11 月 30 日版本，本次未改动：

- 进程共享互斥锁没有优先级继承。
- `Subscriber::bind_to_cpu()` 未指定优先级时使用 SCHED_FIFO 99。
- `ChronoHelper` 存在数据竞争（11 月审查的第 7 项）。

## 变更记录

- 2026-12-07　1.1.0：消息校验和默认改用 ARMv8 CRC32 指令，原查表实现保留为可选方式（`MB_DDF_CRC32=table` 或 `set_crc32_implementation()`）；新增 `Crc32.h`。测试新增第 19、20 项与 `[crc32]` 速度对比；性能测试给出各项测量期间的深度睡眠次数，并在 root 运行时阻止深度睡眠重测、列表对比。
- 2026-12-07　1.0.0：首个共享库版本。基于 11 月 30 日的 Linux 专用源码，新增环境变量 `MB_DDF_SHM_NAME`、CMake 构建与包配置、板端测试套件、安装脚本和示例。
