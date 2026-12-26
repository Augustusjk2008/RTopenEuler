# RK1 智能实时操作系统 1.2.2 测试版（irtos-1.2.2-beta）

## 文档目的

说明 RK1 智能实时操作系统 1.2.2 测试版的组成、健康服务能力、验证结果和交付文件。

## 适用读者

适用于 RK1 镜像烧写人员、实时应用开发者、驱动开发者和系统验证人员。

## 主要内容

本测试版使用系统批次 `20261226-1753`，内核版本串为 `#1+o2+jump-label SMP PREEMPT_RT 2026-12-25 07:00:00 UTC`，用户空间为 openEuler 22.03 LTS SP3。镜像保持 44 MiB boot、509 MiB rootfs 和 `/data` 分区几何，根文件系统包含 `rk1-uav-health-0.1.0` 系统健康服务 bundle。

## 系统健康服务

- `libRK1_UAV_Health.so` 提供 C API。注册完成后，实时线程只更新固定 memfd 状态块中的 lock-free 原子字段。
- `rk1-uav-healthd` 运行在普通调度策略和 A55 housekeeping CPU 1、2、3，使用 epoll、timerfd 和固定 64 槽位表采样客户端。
- `rk1-healthctl` 支持状态 JSON 查询和 heartbeat 客户端诊断。
- 健康聚合 Topic 为 `uav://system/health`，fault Topic 为 `uav://system/fault`。发布路径使用 MB_DDF 1.2.0 兼容运行时，每秒最多发布一次健康聚合，fault 仅在去抖后的状态改变时发布。
- 服务由 systemd 在 multi-user.target 前启动，失败时自动重启。应用在服务停止、重启或注册失败时保持 no-op 运行模式。

## Linux 与 Windows 开发接口

Linux SDK `rk1-sdk-20261226-1753-linux-x86_64.tar.xz` 在目标 sysroot 中包含 UAV health 客户端头文件、`libRK1_UAV_Health.so` 和 CMake package。应用可以使用 `RK1UAVHealth_DIR` 接入客户端库。

Windows sysroot 第一阶段包含 `uav_health_protocol.h` 和 `rk1-healthctl.ps1` SSH 诊断 wrapper，实时客户端库继续由 Linux SDK 和板上 bundle 提供。

## 验证结果

- 内核输出、配置、DTB、System.map、Module.symvers 和 22 个模块与来源批次一致。
- rootfs、固定分区几何、readback、QEMU 六组基础测试、QEMU UAV health 测试、rootfs 对比、Windows 固件打包和 module kit 记录均已生成。
- QEMU UAV health 测试覆盖服务启动、健康客户端注册、stale 检测、客户端退出回收、服务重启、socket 权限和 clean poweroff。
- 主机测试、AddressSanitizer、UndefinedBehaviorSanitizer 和 ThreadSanitizer 测试通过。ThreadSanitizer 测试使用 `setarch -R` 运行以避免主机地址空间布局限制。

## 交付文件

`SHA256SUMS` 列出镜像、Windows 烧写包、Linux SDK、开发模板、MB_DDF 1.2.0、RTBench、内核源码和 `rk1-uav-health-0.1.0-rk1-aarch64.tar.gz` 的 SHA-256。系统健康服务 bundle 的安装脚本会安装客户端头文件、CMake package、systemd 单元、配置文件、诊断 CLI 和 MB_DDF 1.2.0 兼容运行库。
