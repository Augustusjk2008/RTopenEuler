# RK1 综合工程模板

> **已被取代**　请改用 `rk1-oe2203-k510-windows-fulltpl2`：使用 MB_DDF 1.2.0，实时线程直接用 `LOG_*` 写日志，不再自带无锁日志；下文“MB_DDF 的问题”已在 1.2.0 中解决。
>
> 已经用本模板建立的工程请注意：程序的终端堵住时（按了 Ctrl+S，在窗口里选中了文字，网络断开），发送 SIGTERM 不能停止控制循环，看门狗也不能结束程序，要等终端恢复。请按 `fulltpl2` 修改 `src/main.cpp` 的停止顺序和 `src/app/watchdog.cpp`，并把 `RtLog` 换成 `LOG_*`（需要 MB_DDF 1.2.0）。

**文档目的**　说明本目录中的综合工程模板演示了什么、需要什么、怎样开始使用，以及测试中发现的 MB_DDF 问题。

**适用读者**　在 Windows 上为 RK1 开发实时应用的人员；维护工程模板的人员、验收人员。

**主要内容**　组合与版本、文件、模板内容、快速开始、校验、检查记录、MB_DDF 的问题、重新生成。

## 组合与版本

| 部分 | 版本 |
|---|---|
| 板子 | RK1 openEuler 22.03 LTS SP3 镜像（Linux 5.10 PREEMPT_RT），不必另外安装软件 |
| 编译环境 | `rk1-oe2203-k510-windows` 中的 sysroot 包 `rk1-sysroot-oe2203sp3-k5.10.zip`（含 MB_DDF 1.1.0、Ninja、gdbserver）；Arm GNU Toolchain 11.3.rel1；CMake 3.13 或更新版本 |
| 工程脚本 | 与 `rk1-oe2203-k510-windows` 中的基础模板 `rk1-app-template` 相同 |

## 文件

| 文件 | 内容 |
|---|---|
| `rk1-app-template-full.zip` | 综合工程模板。每个新工程复制一份。说明见包内 `README.md`，规则与原因见包内 `docs/guide.md` |
| `SHA256SUMS` | 压缩包的 SHA-256 |
| `validation/` | 交付前的检查记录，见其中的 `README.md` |

## 模板内容

一个可以直接编译运行的 1 kHz 电机位置闭环，电机是仿真的。三个实时线程各占一个 A76 核，完成采样、控制和执行，经 MB_DDF 的 Topic 传递数据；状态、数据记录和日志由 A55 核上的普通线程完成。演示的内容：

- **发布与接收**：普通发布、带序列号的发布、零拷贝发布；只取最新一条和按顺序逐条的非阻塞读、回调订阅、观察者、只收启动之后的新消息；
- **线程的 CPU、调度策略和优先级**：自己的线程创建时就设好，MB_DDF 的回调线程和定时器线程创建后设定；启动时打印每个线程实际的设置；
- **MB_DDF 的工具**：SystemTimer、ChronoHelper、Logger（写文件，告警经回调发布到 Topic）、SelfDescribingLog（记录、读回、导出 JSON）、MD5、CRC32、版本信息、DomainGateway（UDP）；
- **实时性**：按绝对时刻运行的周期任务和它的统计（唤醒延迟、执行时间、错过的周期、堆分配、缺页、被抢占次数），锁定内存，运行期间阻止深度睡眠，实时线程用的无锁日志和队列，看门狗；
- **运行管理**：正常处理 Ctrl+C、重新部署和 SSH 断开；只运行一个实例；清理被强行结束的程序留下的共享内存；严格检查命令行参数；
- **小工具**：`set`（改目标）、`monitor`（Topic 列表、状态和告警）、`dump`（数据记录导出为 JSON），在另一个进程中与主程序互通。

## 快速开始

1. 按 `rk1-oe2203-k510-windows` 的说明装好 sysroot 包（`setup.cmd`、`selftest.cmd`）、Arm GNU Toolchain 和 CMake；
2. 解压 `rk1-app-template-full.zip`，把 `rk1-app-template-full` 复制为自己的工程（如 `D:\work\motor`）；
3. 在工程目录运行 `build.bat debug`，再运行 `debug.bat run -ProgramArgs "run 10"`：程序传到板子运行 10 秒，最后显示实时性报告；或用 VS Code 打开工程按 F5 调试。

## 校验

`SHA256SUMS` 列出压缩包的 SHA-256。在 PowerShell 中核对：`Get-FileHash rk1-app-template-full.zip`。

## 检查记录

交付前做过的检查、结果和尚需在实板与 Windows 电脑上确认的部分，见 `validation\README.md`。

## MB_DDF 的问题

测试中发现 MB_DDF 1.1.0 的一个问题：一个进程在等待消息时被强行结束（`kill -9`、停止调试、崩溃、没有处理的 SIGTERM）后，以后在同一 Topic 上发布、又有订阅者在等待时，`publish()` 不再返回，删除共享内存之后才恢复。已在 20261222-0355 镜像（glibc 2.34）上用最小程序复现，见 `validation\mbddf-killed-waiter\`。模板用正常退出、启动时清理、小工具不等待和看门狗避开它，做法见包内 `docs/guide.md` 第 3 节；MB_DDF 本身没有改动。

## 重新生成

```bash
python3 tools/build_rk1_full_template.py 新目录
```

模板由仓库中的 `tools/rk1-app-template/`（基础模板）加上 `tools/rk1-app-template-full/` 组成，生成时检查两者只在预定的 4 个文件上重叠。同样的输入两次生成的压缩包逐字节相同。
