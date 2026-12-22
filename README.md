# RK2603 RK1 · openEuler Embedded 24.03 · PREEMPT_RT

本分支维护 RK1 的 Yocto 构建、镜像封装和实板验证。当前实板记录为 V5.1，配套测试工具为 RK1-RTBench 1.5.0-V5。

| 任务 | 入口 |
| --- | --- |
| 查阅最新实测 | [V5.1 结果与对照摘要](deliverables/rk1-oe2403-k510-rt/validation/20261221-v5.1/README.md) · [下载 HTML 后离线打开](deliverables/rk1-oe2403-k510-rt/validation/20261221-v5.1/rk1-rtbench-20261221-234011.html) |
| 构建、升级和验收 | [V5 与 V5.1 操作说明](deliverables/rk1-oe2403-k510-rt/docs/V5.md) |
| 导出配套程序、记录新一轮测试 | [测试程序与报告归档](deliverables/rk1-oe2403-k510-rt/docs/V5.md#测试程序与报告归档) |
| 查找早期版本、设备树和驱动 | [RK1 交付目录](deliverables/rk1-oe2403-k510-rt/README.md) |

V5 和 V5.1 共用内核版本号。复测时请同时记录 `update.img` 的 SHA-256 和 `user@0.service` 的控制器委派配置。
