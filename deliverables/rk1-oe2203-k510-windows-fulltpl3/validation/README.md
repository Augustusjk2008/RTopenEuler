# 综合工程模板的检查记录

**文档目的**　说明交付前对综合工程模板（2026-12-25，MB_DDF 1.2.1）做了哪些检查、结果如何，以及每份记录的来源。

**适用读者**　验收人员、维护工程模板的人员。

**主要内容**　测试环境、检查与结果、板上功能测试、尚需确认的部分、记录文件。

## 1. 测试环境

- **板子**：QEMU 中运行 20261225-2000 镜像，即真实的 `#1+o2+jump-label SMP PREEMPT_RT 2026-12-25 07:00:00 UTC` 内核和发布的根文件系统，8 个虚拟核，处理器模型 Cortex-A76（`scripts/vmd.py`）。这个镜像不限制实时线程的运行时间（`sched_rt_runtime_us` 为 -1）。QEMU 用软件模拟 CPU，又与其他工作共用主机，所以记录中的延迟和错过的周期没有参考意义。
- **Windows 一侧**：工程脚本 `build.ps1`、`debug.ps1` 由 Linux 上的 PowerShell 7 运行，配合 Linux 版 Arm GNU Toolchain 11.3.rel1、Ninja 和 `rk1-oe2203-k510-windows-v3` 的 sysroot 包（`scripts/ps.sh`）。Windows 版的 cmake.exe、ninja.exe、mingw32-make.exe、Arm GNU Toolchain 和 gdb.exe 在 Wine 中运行。
- **被测的文件**：见 `binaries.sha256`。`build_rk1_full_template.py` 两次生成的压缩包逐字节相同（`ae3c48dc…`），共 54 个文件，交付的就是这一份。Wine 中编译和调试所用的工程解自最终版之前的一份压缩包，两者逐个文件比较只有 `README.md` 不同。

## 2. 检查与结果

| 检查 | 记录 | 结果 |
|---|---|---|
| 与 fulltpl2 的差别 | — | 只有 `README.md`、`config/user-libraries.cmake`（版本说明）和 `docs/guide.md`（实时线程不再受时间限制、写锁带优先级继承）不同；源码、脚本、`CMakeLists.txt` 和 `.vscode` 相同 |
| 编译：Linux 版工具链，经 `build.ps1` | `build-debug.log`、`build-release.log` | Debug、Release 无告警，`check-binary` 通过 |
| 编译：CMake 3.13.5 | `build-cmake-3.13.5-*.log` | Debug、Release 成功，无告警 |
| 编译：Windows 版工具，Wine | `wine-build.log` | cmake.exe + ninja.exe 的 Debug、Release，mingw32-make 的 Debug，均成功、无告警 |
| 编译：电脑上还是带 MB_DDF 1.1.0 的旧 sysroot 包 | `build-old-sysroot.log` | CMake 停下并指出需要 1.2、找到的是 1.1.0 |
| `RK1_DEPLOY_MB_DDF OFF` | `deploy-off.txt` | 板上没有 MB_DDF 时一启动就失败（退出码 127），指出缺少 `libMB_DDF.so.1`；`install.sh` 安装 1.2.1 后正常运行，退出码 0 |
| 板上功能，16 项 | `vmtest.json` | 见第 3 节，全部符合预期；内核日志没有错误 |
| 与 MB_DDF 1.2.0 的程序同时运行，再做四次 | `vmtest-mixed-*.json`、`vmtest-mixtl-*.json` | 两版都互通，退出码 0，没有 `version mismatch`。第一次运行（`vmtest.json`）中，本模板的程序在 1.2.1 建立的共享内存中运行时错过约 9,000 个周期，`fulltpl2` 的 `monitor` 在 3 秒内没有收到状态。为判断这是否与两版混用有关，重做两次（`vmtest-mixed-*.json`，带两边程序的输出），并按秒记录错过的周期数，在同一时刻分别运行 `fulltpl2` 和本模板的 `set`、`monitor` 各两次（`vmtest-mixtl-*.json`）：`monitor` 都收到 5 次状态；错过的周期集中在 1–4 秒的突发中，突发在客户端启动之前和运行期间都出现过，与客户端是哪一版无关，是虚拟机在繁忙的主机上停顿所致 |
| 网关 | `gateway.txt` | 两个网络命名空间中各运行一份（域号 1 和 2）。一边 `set 33`，两边都收到；34 秒内从一边经 UDP 发出 326 个包，两个 `rt://` Topic 合计每秒 2000 条消息没有过网；两边退出码 0 |
| 调试：Windows 版 gdb.exe | `gdbtest.json`、`gdb.log` | 按生成的 `launch.json` 连接 Windows 编出的 Debug 版：停在 `main`、执行器回调和控制线程，看到解码后的消息；10 个线程名都正确（包括 `mbddf-log` 和 `watchdog`），MB_DDF 的符号已加载；在断点上停住后继续运行，看门狗不误报；正常退出并显示报告。调试中被结束后再运行：删除残留的共享内存，退出码 0 |
| 死循环测试工程 | `build-endless-loop.log` | 让 `rt-control` 在第 6000 个周期进入死循环的工程副本（`scripts/loop-proj.sh`），Release 编译无告警 |
| 主机上的检查 | `host-checks.txt` | 严格告警（`-Wall -Wextra -pedantic -Wshadow -Wconversion`）无告警；ThreadSanitizer 两次 0 个数据竞争；AddressSanitizer 加 UBSan 无错误、无泄漏；直方图、周期跳过、采样过期告警的单项测试通过；数据记录到上限时只告警一次、丢失 0；主程序暂停期间另一个程序照常发布，继续后主程序照常收到，看门狗没有误报 |

## 3. 板上功能测试（`vmtest.json`）

`deploy_and_run` 经工程的 `debug.ps1` 部署，其余各项在板上直接运行部署好的 Release 版。

| 项 | 做法 | 结果 |
|---|---|---|
| `deploy_and_run` | 板上没有 MB_DDF，`debug.ps1 -Run -ProgramArgs "run 6"` | 退出码 0；库随程序上传，日志显示 `MB_DDF 1.2.1, shared memory layout 0x5004`；9 个线程的策略、优先级和 CPU 与线程表一致，日志输出线程 `mbddf-log` 是普通优先级，在 A55 核上；两个实时循环堆分配 0、缺页 0；记录 5,951 条、丢失 0，读回正常；结束后没有残留进程 |
| `realtime_threads_write_nothing` | 运行中反复让 `rt-sensor` 停 20 毫秒，`rt-control` 因采样过期写告警；用内核跟踪统计每个线程调用 `write()` 的次数 | 实时线程调用 0 次，由 `mbddf-log` 等普通线程写出；`rt-sensor` 被停 60 次，告警写了 8 行，间隔都在 1 秒以上 |
| `kill9_then_restart` | 运行中 `kill -9`，再启动 | 删除残留的共享内存，退出码 0 |
| `kill9_while_segment_in_use` | 运行中 `kill -9`，这时 `monitor` 还开着，再启动 | 共享内存保留并列出使用它的进程；程序在同一段共享内存上正常运行，退出码 0，两个实时循环缺页 0，`monitor` 显示新一次运行的状态。结束 `monitor` 后再启动：删除重建，退出码 0 |
| `program_with_mbddf_1_1_0_running` | 板上还有按 MB_DDF 1.1.0 编译的程序（`fulltpl1` 的 `monitor`）在运行时启动 | 2.1 秒后退出，退出码 1，列出那个程序，并显示 `DDS version mismatch` 和处理方法；结束它之后再启动：退出码 0 |
| `watchdog_ends_a_stuck_program` | 让 `rt-control` 停住不动 | 看门狗 2 秒后指出 `rt-control`，退出码 3；再启动正常 |
| `together_with_mbddf_1_2_0`（新增） | 已发布的 `fulltpl2`（MB_DDF 1.2.0）编出的程序与本模板的程序同时运行，两种次序：本模板的程序先建立共享内存，`fulltpl2` 的程序 `set 45`、`monitor 3`；反过来再做一次 | 两种次序都互通：`set 45` 被对方的主程序收到，`monitor` 显示对方的状态；两边退出码 0，没有 `version mismatch` |
| `endless_loop_in_a_realtime_thread`（新增） | 死循环测试工程：`rt-control`（CPU 5，SCHED_FIFO 80）从第 6000 个周期起不再返回；板上 `sched_rt_runtime_us` 为 -1 | `rt-control` 占满它的核，测量用的普通进程最长约 2.4 秒没有得到运行；看门狗 2 秒后指出 `rt-control` 并结束程序，退出码 3；再启动正常，删除残留的共享内存；内核日志没有错误 |
| `signals` | SIGINT、SIGTERM、SIGHUP、终端 Ctrl+C、SSH 断开 | 前四种退出码 0 并显示报告，下一次运行正常；SSH 断开后程序结束，没有残留 |
| `terminal_stuck` | 运行中不再有人读程序的输出，管道写满，相当于在终端里按了 Ctrl+S（`scripts/stall.py`）。再分三种情形：终端恢复；终端不恢复，发送 SIGTERM；终端不恢复，`rt-control` 停住 3 秒 | 终端堵着时，写日志的普通线程停在 `write()` 上，`rt-control` 仍每秒运行约 1,000 个周期。终端恢复后结束：退出码 0，共 11,017 个周期，错过 0，堆分配 0、缺页 0。发送 SIGTERM：两个实时循环立即停止，10.3 秒后看门狗结束程序，退出码 4。`rt-control` 停住：看门狗照常结束程序，退出码 3。之后再启动正常 |
| `stop_time` | 从 SIGTERM 到进程退出 | 0.7 秒（`debug.ps1` 重新部署时最多等 3 秒） |
| `other_processes` | 主程序运行时 `set 45`、`monitor 4`、错误参数；结束后 `dump` | 主程序收到 45° 并停发演示目标；`monitor` 列出 5 个 Topic 和状态；错误参数显示用法；`dump` 导出 3 条记录，8 个字段齐全；MD5 与板上 `md5sum` 一致 |
| `monitor_killed_many_times` | `monitor` 连续 5 次被 `kill -9` | 主程序退出码 0，实时循环堆分配 0、缺页 0 |
| `only_one_instance` | 运行中再启动一个 | 第二个退出码 1，显示 `already running`；第一个退出码 0 |
| `ordinary_user` | 以 `nobody` 运行 | 退出码 0，告警没有实时权限、内存不锁定 |
| `started_from_another_directory` | 在 `/root` 中启动 `/data/app/rk1_app` | 日志和数据记录在 `/data/app` 中，`/root` 中没有 |

## 4. 尚需确认

- **实板**：延迟、错过的周期和阻止深度睡眠的效果以实板为准；真实设备（SPI、CAN、串口）的读写只有写法说明，没有运行过。
- **真实的 Windows 电脑**：在 Windows PowerShell 5.1 下运行脚本，VS Code 中的 F5 和任务。脚本与 `rk1-oe2203-k510-windows-v3` 中的基础模板逐字节相同，那里的检查记录列出了在 Windows 上尚需确认的项目。

## 5. 记录文件

| 文件 | 内容 |
|---|---|
| `binaries.sha256` | 被测程序和库的 SHA-256 |
| `vmtest.json`、`vmtest-mixed-*.json`、`vmtest-mixtl-*.json` | 板上功能测试（第 3 节）；与 MB_DDF 1.2.0 的程序同时运行的重做，带两边程序的输出和按秒记录的错过周期数 |
| `gateway.txt` | 网关测试的输出 |
| `gdbtest.json`、`gdb.log` | 调试测试的结果和 gdb.exe 的全部输出 |
| `deploy-off.txt` | `RK1_DEPLOY_MB_DDF OFF` 的编译输出与板上运行 |
| `build-*.log`、`wine-build.log` | 各种方式的编译输出 |
| `host-checks.txt` | 主机上的检查 |
| `scripts/` | 测试用的脚本。它们在仓库的 `tmp/mbddf-1.2.1/tpl/` 中运行，用到本地的工具链和镜像；路径中的仓库位置写成 `$REPO`。`vm-all.sh` 依次运行板上的各项测试，`vmd.py` 启动并保持虚拟机，`vmtest.py`、`run-vmtest.sh`、`hold.py`、`stall.py`、`writes.sh` 板上功能，`loop-proj.sh` 死循环测试工程，`vm-mixed.sh`、`vm-mixtl.sh` 两版同时运行的重做，`gdbtest.py` 调试，`where.sh`、`stuck.py` 终端堵着时各线程的位置，`gw.sh` 网关，`off.sh` `RK1_DEPLOY_MB_DDF OFF`，`nb.sh`、`native_session.sh`、`misc-host.sh`、`limits.cpp` 主机上的检查，`ps.sh`、`vm.sh` 运行工程脚本和登录虚拟机，`wine-prep.sh`、`wine-run.sh`、`wine-build.sh` Wine 中的编译，`stage_validation.py` 整理本目录 |
