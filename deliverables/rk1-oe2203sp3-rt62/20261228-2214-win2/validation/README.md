# 20261228-2214-win2 检查记录

**文档目的**　记录本 Windows 包做过的检查，以及尚需在 Windows 电脑和实际板卡上确认的部分。

**适用读者**　验收人员、维护发布包的人员。

**主要内容**　检查方法、已完成的检查、综合工程模板的板上功能、尚需确认的部分、记录文件。

## 1. 检查方法

- **脚本**：Linux 上的 PowerShell 7 运行全部 Windows 脚本，编译器是 Arm GNU Toolchain 11.3.rel1 的 Linux 版。
- **Windows 版工具**：cmake.exe、ninja.exe、mingw32-make.exe、Arm GNU Toolchain 11.3.rel1 和 gdb.exe 在 Wine 中运行。
- **板子**：QEMU 中运行 `20261228-2214` 镜像，8 个虚拟核。QEMU 用软件模拟 CPU，又与其他工作共用电脑，记录中的延迟和错过的周期没有参考意义。

## 2. 已完成的检查

| 检查 | 结果 | 记录 |
|---|---|---|
| 重复构建 | 两次构建的三个压缩包逐字节相同 | — |
| `setup.ps1`、`selftest.ps1` | 通过：编出的 9 个程序都通过 `check-binary`；全部脚本没有语法错误 | `sysroot-selftest.txt` |
| 用两个工程模板编译 | CMake 4.5.1 和 3.13.5，各编译 Debug 和 Release，没有告警；已发布的旧版模板建立的工程换用本包后同样编译通过 | `template-builds.txt` |
| 换用本包 | 用旧包编译过的工程，下一次编译时全部重新编译一次，再编译时不重复；Ninja 和 Makefile、两个 CMake 版本都是如此 | `package-replaced.txt` |
| Windows 版工具（Wine） | 两个模板工程：ninja.exe 的 Debug、Release，mingw32-make 的 Debug；`gcc.exe` 加选项文件编译内核头文件测试；sysroot 包的自检工程。全部成功，没有告警 | `wine-windows-tools.txt` |
| Windows 版工具编出的程序在板子镜像上运行 | 安装 MB_DDF 1.2.2 后，C、C++17、C++20、MB_DDF（3/3 条）、内核头文件测试和基础模板工程都正确，退出码 0；`debug.ps1 -Run -ProgramArgs "one two"` 上传、运行并带回输出 | `windows-built-programs.json` |
| 综合工程模板的板上功能 | 18 项全部符合预期，见第 3 节 | `template-functions.json` |
| 综合工程模板的网关 | 两个网络命名空间中各运行一份（域号 1 和 2），经 UDP 互通；一边 `set 33`，两边都收到；两边退出码 0 | `template-gateway.txt` |
| `RK1_DEPLOY_MB_DDF OFF` | 板上没有 MB_DDF 时一启动就失败（退出码 127），指出缺少 `libMB_DDF.so.1`；`install.sh` 安装 1.2.2 后正常运行，退出码 0。电脑上还是带 MB_DDF 1.1.0 的旧 sysroot 包时，CMake 停下并指出版本不够 | `template-mbddf-not-deployed.txt` |
| 用 Windows 版 gdb.exe 远程调试 | 按生成的 `launch.json` 连接 Windows 编出的 Debug 版：停在 `main`、执行器回调和控制线程，看到解码后的消息；10 个线程名都正确，MB_DDF 的符号已加载；在断点上停住后继续运行，看门狗不误报；正常退出并显示报告。调试中被结束后再运行：删除残留的共享内存，退出码 0 | `gdb-windows.json`、`gdb-windows.txt` |
| `tools\rk1-healthctl.ps1` | 用一个显示参数的 `ssh` 代替真正的 `ssh`：地址、选项、退出代码，以及找不到 `ssh` 和板上没有服务时的提示，8 项都正确 | `healthctl-wrapper.txt` |

## 3. 综合工程模板的板上功能（`template-functions.json`）

第一项经工程的 `debug.ps1` 部署，其余各项在板上直接运行部署好的 Release 版。

| 项 | 结果 |
|---|---|
| 部署并运行（`deploy_and_run`） | 退出码 0；库随程序上传，日志显示 `MB_DDF 1.2.2, shared memory layout 0x5004`；各线程的策略、优先级和 CPU 与线程表一致；实时循环堆分配 0、缺页 0；数据记录读回正常 |
| 实时线程不直接写终端（`realtime_threads_write_nothing`） | 实时线程调用 `write()` 0 次，由 `mbddf-log` 等普通线程写出 |
| `kill -9` 之后重新启动，有无别的程序占用共享内存（`kill9_*`） | 都能启动，退出码 0；没有程序占用时删除残留的共享内存，有程序占用时保留并列出它 |
| 看门狗（`watchdog_ends_a_stuck_program`、`endless_loop_in_a_realtime_thread`） | 实时循环停住或陷入死循环 2 秒后，看门狗指出 `rt-control` 并结束程序，退出码 3；再启动正常 |
| 板上还有 MB_DDF 1.1.0 的程序在运行（`program_with_mbddf_1_1_0_running`） | 拒绝启动，退出码 1，列出那个程序并显示 `DDS version mismatch`；结束它之后启动正常 |
| 与 MB_DDF 1.2.0 的程序同时运行（`together_with_mbddf_1_2_0`、`mix_*`） | 无论由哪一版建立共享内存都互通，退出码 0 |
| 信号和终端（`signals`、`terminal_stuck`、`stop_time`） | SIGINT、SIGTERM、SIGHUP、Ctrl+C 之后正常结束并显示报告，SSH 断开后没有残留；终端堵住时实时循环照常运行；从 SIGTERM 到退出 1.2 秒 |
| 其他（`other_processes`、`monitor_killed_many_times`、`only_one_instance`、`ordinary_user`、`started_from_another_directory`） | `set`、`monitor`、`dump` 正常；`monitor` 反复被 `kill -9`，主程序不受影响；只运行一个实例；普通用户可以运行并得到告警；在别的目录启动时，文件仍写在程序目录 |

测试后内核日志没有错误。

## 4. 尚需确认

| 项目 | 方法 |
|---|---|
| Windows PowerShell 5.1 和 `cmd` | 在 `rk1-sysroot` 目录运行 `tools\rk1-healthctl.cmd`，看到板子的报告；`echo %ERRORLEVEL%` 与报告一致 |
| 设置和自检 | 双击 `setup.cmd`，再双击 `selftest.cmd`，看到“自检通过” |
| VS Code | 打开一个模板工程，按 F5 调试 |
| 实际板卡 | 延迟、错过的周期以实板为准；真实设备（SPI、CAN、串口）的读写没有运行过 |

## 5. 记录文件

各记录见第 2 节的表。`src/` 是检查用的脚本，在仓库的 `tmp/mbddf-1.2.2/` 中运行，用到本地的工具链和镜像；路径中的仓库位置写成 `$REPO`。
