# RK1 智能实时操作系统系统批次 20261226-1753

## 文档目的

记录从 20261225-2000 派生的 RK1 系统批次及其 UAV 系统健康服务集成范围。

## 适用读者

适用于负责 RK1 镜像构建、刷写验证、实时性测试和 UAV 应用集成的工程师。

## 主要内容

本批次保持 RK3588J 正常模式、44 MiB boot、509 MiB rootfs 和 `/data` 分区几何。rootfs 集成 `rk1-uav-health-0.1.0` bundle，提供普通调度策略的健康服务、C 客户端库和诊断 CLI。健康服务固定在 A55 housekeeping CPU 1、2、3，客户端 heartbeat 路径只更新独立 memfd 状态块中的无锁原子字段。

构建来源是 20261225-2000，内核输入和 `o2 jump-label` 调优保持该批次的固定身份。健康 bundle 单独记录在 `20261226-1753-uavhealth1`，使用 MB_DDF 1.2.0 兼容运行时。QEMU 的 `qemu-uav-health.py` 检查服务启动、客户端注册、stale 判断、进程退出回收和服务重启。

完整构建日志位于 `tmp/rk1-20261226-1753/logs/`。镜像、readback、QEMU、rootfs 对比、module-build kit 和 `sbc-rk1.patch` 由对应步骤生成。
