# MB_DDF 共享库 1.1.0（20261207-1327-mbddf2）

> **已被取代**　请改用 `20261222-0355-mbddf1`（1.2.0）：实时线程可以直接写日志；进程在等待消息时被强行结束，不再卡住同一 Topic 的发布者。SONAME 相同，可直接替换，但两版不能共用同一段共享内存，同一块板子上互相通信的程序要一起换。

**文档目的**　说明 1.1.0 相对 1.0.0 的改动（CRC32 指令校验和、深度睡眠对比测试）、怎样在 RK1 上测试和安装，以及已经做过的检查。

**适用读者**　在 RK1 上使用 MB_DDF 的应用开发人员和测试人员，以及维护 MB_DDF 构建的人员。

**所属部门（项目分工）**　应用开发人员使用本库；MB_DDF 维护人员负责源码与构建；系统集成与验收组在板上运行测试。

**主要内容**　交付文件、相对 1.0.0 的变化、快速使用、已完成的检查、未覆盖的内容、构建方法。

> 本包取代 `20261207-1327-mbddf1`（1.0.0）。两版 SONAME 相同（`libMB_DDF.so.1`），接口只增不减，按 1.0.0 编译的程序换用 1.1.0 无需重新编译。

## 1. 交付文件

| 文件 | 内容 |
|---|---|
| `mb_ddf-1.1.0-rk1-aarch64.tar.gz` | 板上使用的包：`libMB_DDF.so.1.1.0`、头文件、CMake 与 pkg-config 描述、板端测试、安装脚本、示例。使用说明见包内 `README.md` |
| `MB_DDF-1.1.0-src.tar.gz` | 源码包：库源码、`CMakeLists.txt`、测试、示例和构建脚本 `build-rk1.sh` |
| `MB_DDF-1.1.0-vs-20261130.patch` | 相对 11 月 30 日 Linux 专用源码的全部源码改动（`MB_DDF_SHM_NAME` 与 CRC32 指令） |
| `MB_DDF-1.0.0-to-1.1.0.patch` | 相对 1.0.0 的源码改动（只有 CRC32 指令部分） |
| `libMB_DDF.so.1.1.0.debug` | 未剥离调试信息的同一个库，用于分析崩溃转储 |
| `MB_DDF-1.1.0-UserGuide.docx` | 使用指南（Word）：API 用法、参数配置、推荐用法与板上实测参考 |
| `SHA256SUMS` | 以上文件的 SHA-256 |
| `validation/` | 在 QEMU 中运行 `20261207-1327` 镜像的测试记录；`board-1.1.0-summary.txt` 为实板运行结果摘要 |

| 文件 | 字节 | SHA-256 |
|---|---|---|
| `mb_ddf-1.1.0-rk1-aarch64.tar.gz` | 332,603 | `61b20305c6c4933bfaee2186ed14c7ffd53ae173fbc15a73c534ecc91f42fc31` |
| `MB_DDF-1.1.0-src.tar.gz` | 125,200 | `0f1d045c0db18789856f984820d6c3ab2a2fe1fff79e27ec1b7a4c23be816d80` |
| `MB_DDF-1.1.0-vs-20261130.patch` | 11,303 | `dc41cef6b80f5357ab86bfc010694ef6808b22ce03a406321848efaa522c51ab` |
| `MB_DDF-1.0.0-to-1.1.0.patch` | 8,886 | `a831e3015446b7361ec7d79a3fbe3d6e1d0029c39e95acd8d8f4dc71940dcd9d` |
| `libMB_DDF.so.1.1.0.debug` | 11,144,800 | `22f3c1e7015a308c4de8df91fd42c2656f5bebf6a1b422c4d96c8a747c33180a` |

| `MB_DDF-1.1.0-UserGuide.docx` | 44,036 | `bc418a9c64c26c68b907fa60941a1bc59b51bbb8004799669040bdeb4d6ff91d` |

板上校验：`sha256sum mb_ddf-1.1.0-rk1-aarch64.tar.gz`，与上表比对。

## 2. 相对 1.0.0 的变化

| 方面 | 变化 |
|---|---|
| 消息校验和 | 默认用 ARMv8 CRC32 指令计算（新文件 `DDS/Crc32.h`、`DDS/Crc32.cpp`；`MessageHeader::calculate_crc32_reflected()` 改为调用它）。只有计算函数按 `+crc` 编译，CPU 不支持时自动退回查表 |
| 原查表实现 | 原样保留为 `MessageHeader::calculate_crc32_reflected_table()`，作为可选方式：环境变量 `MB_DDF_CRC32=table`，或调用 `set_crc32_implementation(Crc32Implementation::Table)` |
| 兼容性 | 两种实现结果逐位相同，消息格式、共享内存布局（`0x5003`）不变。1.0.0、1.1.0 以及用查表方式运行的进程可以共用同一段共享内存、互相校验 |
| 功能测试 | 新增第 19 项（指令与查表在长度 0–64 KiB、8 种对齐下逐一比对，标准校验值 `CBF43926`）和第 20 项（两种实现在同一进程内、跨进程互相校验），共 20 项 |
| 性能测试 | 新增 `[crc32]`：两种实现的校验和速度对比。延迟与 fan-out 测量给出期间所用各核进入深度睡眠的次数。root 运行时在 `/dev/cpu_dma_latency` 保持为 0 期间把阻塞往返和 fan-out 再测一遍，最后列表对比两轮。`--crc table` 可让整个性能测试用查表，便于与指令对比 |

## 3. 快速使用

```bash
# 电脑上
scp mb_ddf-1.1.0-rk1-aarch64.tar.gz root@192.168.137.100:/data/
# 板上（轻量镜像没有 tar，用 Python 3 解开）
cd /data
python3 -m tarfile -e mb_ddf-1.1.0-rk1-aarch64.tar.gz .
cd mb_ddf-1.1.0-rk1-aarch64
./tests/run_tests.sh                     # 功能 20 项 + 性能测试，root 时自动加做阻止深度睡眠的第二轮
./tests/run_tests.sh --perf --crc table  # 需要时：性能测试改用原查表，与上一行对比
./install.sh                             # 需要时安装到 /usr/local/lib64，替换已安装的 1.0.0
```

测试项、结果的读法与配置见包内 `README.md`。

## 4. 已完成的检查

| 检查 | 结果 |
|---|---|
| 构建 | SDK `rk1-sdk-20261128-0245`（sdk2）。库最高需要 `GLIBC_2.34`、`GLIBCXX_3.4.26`，只依赖 `libstdc++.so.6`、`libgcc_s.so.1`、`libc.so.6`；SONAME 仍为 `libMB_DDF.so.1`。反汇编确认库中含 `crc32b/h/w/x` 指令（IEEE 多项式，不是 CRC-32C 的 `crc32c*`）。`Crc32.cpp`、测试与示例编译无告警；其余告警是 11 月已记录的 GCC 12 在 libstdc++ 10 `std::function` 内的误报。见 `validation/build-checks.txt` |
| 源码 | 两个补丁都能打在对应源码上；全量补丁打在 11 月 30 日源码上得到的目录与本版逐字节相同。源码包干净解开后 `build-rk1.sh` 构建成功，各项检查通过 |
| 应用构建 | 示例分别用 CMake（`find_package(MB_DDF)` 加 `MB_DDF_DIR`）和直接编译命令针对本包构建成功 |
| QEMU 中的 `20261207-1327` 镜像 | 真实 `5.10.0-rk1-rt62` 内核与发布根文件系统，4 个虚拟核，CPU 型号 Cortex-A72（有 CRC32 指令），root 经 SSH（`validation/`）：<br>快速与完整运行：功能 20/20，性能 4/4 通过，第 19、20 项在指令实现下通过；<br>`--deep-sleep-pass always`：阻止深度睡眠的第二轮与对比表正常输出（QEMU 没有深度睡眠状态，次数显示为“-”）；<br>`MB_DDF_CRC32=table` 下功能 20/20 通过，进程确认使用查表；`--crc table` 性能测试通过；<br>`install.sh` 后 `--installed --func` 加载 `/usr/local/lib64/libMB_DDF.so.1.1.0`，20/20 通过；<br>示例：默认订阅端收到默认发布端的 5 条和查表方式发布端的 3 条，共 8 条；<br>以 `nobody` 用户运行功能测试 20/20 通过；`uninstall.sh` 后无残留，内核日志没有错误 |

QEMU 用软件模拟 CRC32 指令，`[crc32]` 中的速度和加速比没有参考意义；QEMU 虚拟机没有设置时钟，日志日期显示为 1970 年。

## 5. 未覆盖

- 实板上的速度：QEMU 中的计时没有参考意义。CRC32 指令的实际加速比与阻止深度睡眠后的延迟变化，以板上运行 `run_tests.sh` 的 `[crc32]` 与 `[deep sleep]` 两段为准。
- 已知限制沿用前版，未改动：进程共享互斥锁没有优先级继承；`Subscriber::bind_to_cpu()` 未指定优先级时使用 SCHED_FIFO 99；`ChronoHelper` 的数据竞争（11 月审查第 7 项）。

## 6. 构建

在 x86-64 Linux 上，需要 RK1 SDK（`20261128-0245-sdk2`）与 CMake 3.16 或更新版本：

```bash
tar xzf MB_DDF-1.1.0-src.tar.gz
cd MB_DDF-1.1.0
./build-rk1.sh ~/rk1-sdk-20261128-0245-linux-x86_64 out
```

## 变更记录

- 2026-12-07　首版（1.1.0）。
- 2026-12-07　加入使用指南 `MB_DDF-1.1.0-UserGuide.docx` 与实板运行结果摘要：功能 20/20 通过；校验和比查表快 11–55 倍；阻止深度睡眠后 1 kHz fan-out 单程延迟从约 66 µs 降到 7–10 µs。
