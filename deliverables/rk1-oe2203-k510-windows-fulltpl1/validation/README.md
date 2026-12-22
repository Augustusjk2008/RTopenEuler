# 综合工程模板的检查记录

**文档目的**　说明交付前对综合工程模板做了哪些检查、结果如何，以及每份记录的来源。

**适用读者**　验收人员、维护工程模板的人员。

**主要内容**　测试环境、检查与结果、板上功能测试、MB_DDF 的问题、尚需确认的部分、记录文件。

## 1. 测试环境

- **板子**：QEMU 中运行 20261222-0355 镜像，即真实的 `5.10.0-rk1-rt62` PREEMPT_RT 内核和发布的根文件系统，8 个虚拟核（`scripts/vmd.py`）。QEMU 用软件模拟 CPU，又与其他工作共用主机，所以记录中的延迟和错过的周期很大，没有参考意义。
- **Windows 一侧**：工程脚本 `build.ps1`、`debug.ps1` 由 Linux 上的 PowerShell 7 运行，配合 Linux 版 Arm GNU Toolchain 11.3.rel1 和 Ninja（`scripts/ps.sh`）。Windows 版的 cmake.exe、ninja.exe、mingw32-make.exe、Arm GNU Toolchain 和 gdb.exe 在 Wine 中运行。
- **被测的文件**：见 `binaries.sha256`。交付的 `rk1-app-template-full.zip` 就是测试所用的那一份。

## 2. 检查与结果

| 检查 | 记录 | 结果 |
|---|---|---|
| 生成 | — | `build_rk1_full_template.py` 三次生成的压缩包逐字节相同（`31c21c82…`），共 56 个文件；脚本、`CMakeLists.txt` 和 `.vscode` 与基础模板相同 |
| 编译：Linux 版工具链，经 `build.ps1` | `build-debug.log`、`build-release.log` | Debug、Release 无告警，`check-binary` 通过；程序的运行库搜索路径为 `$ORIGIN/lib` |
| 编译：CMake 3.13.5 | `build-cmake-3.13.5-*.log` | Debug、Release 成功，MB_DDF 照常复制到 `libs/lib` |
| 编译：Windows 版工具，Wine | `wine-build.log` | cmake.exe + ninja.exe 的 Debug、Release，mingw32-make 的 Debug，均成功、无告警 |
| `RK1_DEPLOY_MB_DDF OFF` | `deploy-off.txt` | `libs/lib` 中的副本删除，程序不带运行库搜索路径。板上没有 MB_DDF 时一启动就失败（退出码 127），指出缺少 `libMB_DDF.so.1`；`install.sh` 安装后正常运行；同一目录中残留的 `lib/libMB_DDF.so.1` 不被使用 |
| 板上功能，10 项 | `vmtest.json` | 见第 3 节，全部符合预期 |
| 网关 | `gateway.txt` | 两个网络命名空间中各运行一份（域号 1 和 2）。一边 `set 33`，两边都收到；62 秒内从一边经 UDP 发出 617 个包（约每秒 10 个），两个 `rt://` Topic 合计每秒 2000 条消息没有过网；第三方地址发来的 50 个包没有引起错误；两边退出码 0 |
| 调试：Windows 版 gdb.exe | `gdbtest.json`、`gdb.log` | 按生成的 `launch.json` 连接 Windows 编出的 Debug 版：停在 `main`、执行器回调和控制线程，看到解码后的消息；9 个线程名都正确，MB_DDF 的符号已加载；在断点上停住后继续运行，看门狗不误报；正常退出并显示报告。调试中被结束后再运行：删除残留的共享内存，退出码 0 |
| 主机上的检查 | `host-checks.txt` | 严格告警（`-Wall -Wextra -pedantic -Wshadow -Wconversion`）无告警；ThreadSanitizer 两次 0 个数据竞争；AddressSanitizer 加 UBSan 无错误、无泄漏；直方图、无锁队列、日志限流、周期跳过的单项测试通过；数据记录到上限时只告警一次、丢失 0；主程序暂停期间另一个程序照常发布，继续后主程序照常收到 |
| 命令行 | — | `set nonsense`、`set 12x`、`set 400`、`run abc`、未知命令、缺参数、多参数：都显示用法，退出码 2 |
| MB_DDF 的问题 | `mbddf-killed-waiter/` | 见第 4 节 |

## 3. 板上功能测试（`vmtest.json`）

每项都经工程的 `debug.ps1` 部署，或在板上直接运行部署好的 Release 版。

| 项 | 做法 | 结果 |
|---|---|---|
| `deploy_and_run` | 板上没有 MB_DDF，`debug.ps1 -Run -ProgramArgs "run 6"` | 退出码 0；库随程序上传；8 个线程的策略、优先级和 CPU 与线程表一致；两个实时循环堆分配 0、缺页 0；记录 5976 条、丢失 0，读回正常；结束后没有残留进程 |
| `kill9_then_restart` | 运行中 `kill -9`，再启动 | 删除残留的共享内存，退出码 0 |
| `kill9_while_segment_in_use` | 运行中 `kill -9`，这时 `monitor` 还开着，再启动 | 共享内存保留并列出 `monitor`；看门狗报出停住的 `rt-control`、`tmr-status`，退出码 3。结束 `monitor` 后再启动：删除重建，退出码 0 |
| `signals` | SIGINT、SIGTERM、SIGHUP、终端 Ctrl+C、SSH 断开 | 前四种退出码 0 并显示报告，下一次运行正常；SSH 断开后程序结束，没有残留 |
| `stop_time` | 从 SIGTERM 到进程退出 | 1.2 秒（`debug.ps1` 重新部署时最多等 3 秒） |
| `other_processes` | 主程序运行时 `set 45`、`monitor 4`、错误参数；结束后 `dump` | 主程序收到 45° 并停发演示目标；`monitor` 列出 5 个 Topic 和状态；错误参数显示用法；`dump` 导出 3 条记录，8 个字段齐全；MD5 与板上 `md5sum` 一致 |
| `monitor_killed_many_times` | `monitor` 连续 5 次被 `kill -9` | 主程序退出码 0，实时循环堆分配 0、缺页 0 |
| `only_one_instance` | 运行中再启动一个 | 第二个退出码 1，显示 `already running`；第一个退出码 0 |
| `ordinary_user` | 以 `nobody` 运行 | 退出码 0，告警没有实时权限、内存不锁定 |
| `started_from_another_directory` | 在 `/root` 中启动 `/data/app/rk1_app` | 日志和数据记录在 `/data/app` 中，`/root` 中没有 |

## 4. MB_DDF 的问题（`mbddf-killed-waiter/`）

`killwait.cpp` 是最小的复现程序：`killwait victim` 带回调订阅一个 Topic 后一直等待；`killwait run 20` 是新的进程，自己也带回调订阅这个 Topic，再发布 20 条，5 秒内发不完就报告 `HANG`。`kw.sh` 在板上依次：在全新的共享内存上运行一次；启动 victim，1.5 秒后用 SIGKILL（第二轮用 SIGTERM）结束它；再运行一次；删除共享内存后再运行一次。

结果（`result.txt`，20261222-0355 镜像，glibc 2.34，发布的 MB_DDF 1.1.0）：两种结束方式结果相同。全新时发出 20 条、收到 20 条；victim 被结束后，发出 1 条就停住；删除共享内存后又是 20 条。

模板的对策见包内 `docs/guide.md` 第 3 节；上面 `kill9_*`、`signals`、`monitor_killed_many_times` 各项和调试中被结束的一项检查了这些对策。

## 5. 尚需确认

- **实板**：延迟、错过的周期和阻止深度睡眠的效果以实板为准；真实设备（SPI、CAN、串口）的读写只有写法说明，没有运行过。
- **真实的 Windows 电脑**：在 Windows PowerShell 5.1 下运行脚本，VS Code 中的 F5 和任务。脚本与 `rk1-oe2203-k510-windows` 中的基础模板逐字节相同，那里的检查记录列出了在 Windows 上尚需确认的项目。

## 6. 记录文件

| 文件 | 内容 |
|---|---|
| `binaries.sha256` | 被测程序和库的 SHA-256 |
| `vmtest.json` | 板上功能测试（第 3 节） |
| `gateway.txt` | 网关测试的输出 |
| `gdbtest.json`、`gdb.log` | 调试测试的结果和 gdb.exe 的全部输出 |
| `deploy-off.txt` | `RK1_DEPLOY_MB_DDF OFF` 的编译输出与板上运行 |
| `build-*.log`、`wine-build.log` | 各种方式的编译输出 |
| `host-checks.txt` | 主机上的检查 |
| `mbddf-killed-waiter/` | MB_DDF 问题的复现程序、脚本和结果 |
| `scripts/` | 测试用的脚本。它们在仓库的 `tmp/apptpl/` 中运行，用到本地的工具链和镜像；路径中的仓库位置写成 `$REPO`。`vmd.py` 启动并保持虚拟机，`vmtest.py` 板上功能，`gdbtest.py` 调试，`gw.sh` 网关，`nb.sh` 与 `native_session.sh` 主机上的检查，`limits.cpp` 单项测试，`pack.sh` 生成并编译，`ps.sh`、`vm.sh` 运行工程脚本和登录虚拟机，`wine-build.sh` Wine 中的编译，`stage_validation.py` 收集本目录 |
