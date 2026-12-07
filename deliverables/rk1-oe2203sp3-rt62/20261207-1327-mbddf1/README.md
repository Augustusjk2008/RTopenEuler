# MB_DDF 共享库 1.0.0（20261207-1327-mbddf1）

> **已被取代**　请改用 `20261207-1327-mbddf2`（1.1.0）：消息校验和改用 ARMv8 CRC32 指令（原查表实现保留为可选方式），测试增加 CRC 比对和阻止深度睡眠后的对比测试。两版 SONAME 相同，可直接替换。

**文档目的**　说明本交付包是什么、怎样在 RK1 上测试和安装、相对 11 月 30 日版本改了什么，以及已经做过的检查。

**适用读者**　在 RK1 上使用 MB_DDF 的应用开发人员和测试人员，以及维护 MB_DDF 构建的人员。

**所属部门（项目分工）**　应用开发人员使用本库；MB_DDF 维护人员负责源码与构建；系统集成与验收组在板上运行测试。

**主要内容**　交付文件、快速使用、相对 11 月 30 日版本的变化、已完成的检查、未覆盖的内容、构建方法。

## 1. 交付文件

| 文件 | 内容 |
|---|---|
| `mb_ddf-1.0.0-rk1-aarch64.tar.gz` | 板上使用的包：`libMB_DDF.so.1.0.0`、头文件、CMake 与 pkg-config 描述、板端测试、安装脚本、示例。使用说明见包内 `README.md` |
| `MB_DDF-1.0.0-src.tar.gz` | 源码包：库源码、`CMakeLists.txt`、测试、示例和构建脚本 `build-rk1.sh` |
| `MB_DDF-shm-name-env.patch` | 相对 11 月 30 日 Linux 专用源码（`tmp/mbddf-linux-20261130/MB_DDF`）的源码改动 |
| `libMB_DDF.so.1.0.0.debug` | 未剥离调试信息的同一个库，用于分析崩溃转储 |
| `SHA256SUMS` | 以上文件的 SHA-256 |
| `validation/` | 在 QEMU 中运行 `20261207-1327` 镜像的测试记录 |

| 文件 | 字节 | SHA-256 |
|---|---|---|
| `mb_ddf-1.0.0-rk1-aarch64.tar.gz` | 312,191 | `006ab136b15ed323840786ed4fb724d220eaf8d50f5abfc87a641476674cf13c` |
| `MB_DDF-1.0.0-src.tar.gz` | 117,028 | `1cfa531c6a1fd65cc0881c75dc0c5cfe5aea85822d55888d2e11221a76ffc63a` |
| `MB_DDF-shm-name-env.patch` | 2,417 | `3dd7fb9279e8d4f7f6dcf80f79754e7588881720199f32cd571a6d5f228c53ba` |
| `libMB_DDF.so.1.0.0.debug` | 10,797,376 | `c568595af0c1bd3a93ee1ec1f00fb1a96bf72799a90a46452d6a7d75e67490d4` |

板上校验：`sha256sum mb_ddf-1.0.0-rk1-aarch64.tar.gz`，与上表比对。

## 2. 快速使用

```bash
# 电脑上
scp mb_ddf-1.0.0-rk1-aarch64.tar.gz root@192.168.137.100:/data/
# 板上（轻量镜像没有 tar，用 Python 3 解开）
cd /data
python3 -m tarfile -e mb_ddf-1.0.0-rk1-aarch64.tar.gz .
cd mb_ddf-1.0.0-rk1-aarch64
./tests/run_tests.sh          # 功能测试 18 项加性能测试，结果同时写入当前目录的日志
./install.sh                  # 需要时安装到 /usr/local/lib64
```

测试不需要先安装库，并使用自己的共享内存段，正在运行的 MB_DDF 应用不受影响。应用在电脑上用 RK1 SDK 编译：`$CXX -std=c++17 app.cpp -I<包>/include -L<包>/lib -lMB_DDF -pthread`，或在 CMake 中 `find_package(MB_DDF)`。测试项、性能结果的读法、配置与已知限制见包内 `README.md`。

## 3. 相对 11 月 30 日 Linux 专用版本的变化

| 方面 | 变化 |
|---|---|
| 库源码 | 只在 `DDS/DDSCore.cpp` 增加环境变量 `MB_DDF_SHM_NAME`（+27/−2 行）：进程可改用另一段共享内存，信号量与初始化锁文件随之改名。未设置时行为不变。其他源文件未改动 |
| 共享内存布局 | 仍为 `0x5003`，与 11 月 30 日的修复包和 Linux 专用版本可共用同一段 |
| 形式 | 共享库 `libMB_DDF.so.1.0.0`，SONAME `libMB_DDF.so.1`。库按 C++20 编译，应用按 C++17 或更新标准包含头文件。`-O2 -g -fPIC`，`-Wl,-z,defs`，完整 RELRO。符号保持默认可见性，使 `Logger::instance()` 等头文件单例在库与应用之间只有一份 |
| 新增 | CMake 构建与包配置（`MB_DDF::MB_DDF`）、pkg-config 描述、板端测试套件、安装与卸载脚本、示例程序 |

## 4. 已完成的检查

| 检查 | 结果 |
|---|---|
| 构建 | SDK `rk1-sdk-20261128-0245`（sdk2）。库最高需要 `GLIBC_2.34`、`GLIBCXX_3.4.26`，只依赖 `libstdc++.so.6`、`libgcc_s.so.1`、`libc.so.6`；SONAME `libMB_DDF.so.1`；测试程序的库搜索路径为 `$ORIGIN/../lib`（RUNPATH，可被 `LD_LIBRARY_PATH` 覆盖）。测试与示例编译无告警；库的告警只有 GCC 12 在 libstdc++ 10 `std::function` 内的已知误报（`Subscriber.cpp`、`SystemTimer.cpp`，11 月已记录）。见 `validation/build-checks.txt` |
| 源码包 | 从 `MB_DDF-1.0.0-src.tar.gz` 干净解开后运行 `build-rk1.sh` 成功，各项检查通过；包内 46 个库源文件与构建所用源码逐字节相同；补丁能打在 11 月 30 日的 Linux 专用源码上并得到同一文件 |
| 应用构建 | 示例分别用 CMake（`find_package(MB_DDF)` 加 `MB_DDF_DIR`）和直接编译命令针对本包构建成功 |
| QEMU 中的 `20261207-1327` 镜像 | 真实的 `5.10.0-rk1-rt62` 内核与发布根文件系统，4 个虚拟核，root 登录 SSH（`validation/`）：<br>用 `python3 -m tarfile` 解开，软链接与执行权限保留；<br>`run_tests.sh --quick` 与完整运行：功能 18/18 通过，性能 3/3 通过；<br>`install.sh` 后 `--installed --func`：加载的是 `/usr/local/lib64/libMB_DDF.so.1.0.0`，18/18 通过；<br>示例 `hello_mbddf` 用已安装的库，订阅端收到 5/5 条；<br>以 `nobody` 用户运行功能测试 18/18 通过；<br>`uninstall.sh` 后加载器不再列出该库，`/dev/shm` 没有残留的测试段；内核日志没有错误 |

验证所用的包与最终交付的包只在包内 `README.md` 上有差别，库、测试程序和脚本逐字节相同。QEMU 虚拟机没有设置时钟，日志中的日期显示为 1970 年。

## 5. 未覆盖

- 实板上的性能数值：QEMU 中的延迟和吞吐没有参考意义。请在 RK1 上运行 `./tests/run_tests.sh`，把日志作为这块板的基线。
- 真实 A55/A76 核上的内存访问顺序：QEMU 运行在 x86 主机上，内存模型比 ARM 强。11 月的测试同样没有覆盖这一项；功能测试里的跨进程项目在实板上能提供这方面的证据。
- 已知限制沿用 11 月 30 日版本，未改动：进程共享互斥锁没有优先级继承；`Subscriber::bind_to_cpu()` 未指定优先级时使用 SCHED_FIFO 99；`ChronoHelper` 的数据竞争（11 月审查第 7 项）。

## 6. 构建

在 x86-64 Linux 上，需要 RK1 SDK（`20261128-0245-sdk2`）与 CMake 3.16 或更新版本：

```bash
tar xzf MB_DDF-1.0.0-src.tar.gz
cd MB_DDF-1.0.0
./build-rk1.sh ~/rk1-sdk-20261128-0245-linux-x86_64 out
```

脚本编译库、测试与示例，检查目标架构、SONAME、测试程序的库搜索路径，以及所需 GLIBC/GLIBCXX 版本不超过板上版本，然后生成板上使用的包。

## 变更记录

- 2026-12-07　首版。
- 2026-12-07　标注已被 `20261207-1327-mbddf2`（1.1.0）取代。
