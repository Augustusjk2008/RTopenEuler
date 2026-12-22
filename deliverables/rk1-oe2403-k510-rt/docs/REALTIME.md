# RK1 实时线程测试与复算

当前分支的 [V5.1 实板标准报告](../validation/20261221-v5.1/README.md)覆盖三条测量路径。配套 RTBench 1.5.0-V5 的获取和记录步骤见[测试程序与报告归档](V5.md#测试程序与报告归档)。

## V3 实时线程基线

[实板记录](../validation/20261217-v3/README.md)使用 RK1-RTBench 1.3.0 的 `20261217-195519` 批次。内核报告 realtime=1，定时周期 1 ms，SCHED_FIFO 优先级 80，测试与负载覆盖 CPU0–7。未启用 CPU 隔离，默认 IRQ 掩码为 ff，未采集每个 IRQ 的实际路由。

### 离线复算

从本板目录运行以下命令，只需 Python 3 标准库，无需板卡、编译产物或完整原始日志。

```bash
python3 scripts/check-rt.py
```

九个场景为 idle、idle-nodeep、cpu、memory、sched、udp、disk、mixed 和 burst。每场景测试 30 秒，单轮，预热单独统计。负载、预热和采样参数见 [plan.json](../validation/20261217-v3/rtbench/plan.json)。

- [cases](../validation/20261217-v3/rtbench/cases/) 保存脱敏后的逐核直方图、峰值、计数及必要遥测。每核正式样本数 30,000。按核组合并直方图，累计到 `ceil(0.999 × 样本数)` 所在桶的上界即 P99.9，单位 µs。逐核峰值的原始单位是 ns。
- summary.csv 中的 9 个 all 行用于交叉检查。统计总样本数时仅累加各 CPU 一次。
- [link-events.csv](../validation/20261217-v3/rtbench/link-events.csv) 来自测试期间 fe1c0000.ethernet 的链路事件。事件和测量区间都以同一原点的相对纳秒记录。对每次 Down 至下一次 Up 的区间与测量窗口求交，按场景累计，与 link-timeline.csv 核对。
- 公开资料中已去除主机标识、设备序列号、登录信息和原始串口内容。只保留复算所需的统计量。

### 与 irtos-1.1 的对照

参照 [irtos-1.1 发布资料](https://github.com/Augustusjk2008/RTopenEuler/releases/tag/irtos-1.1) 的 `20261209-143516` 报告及 [309e43a8 时的配置](https://github.com/Augustusjk2008/RTopenEuler/tree/309e43a8c348340830511716fd5a871ca3e95337/deliverables/rk1-oe2203sp3-rt62/20261208-2102)。只比较共同覆盖的 rt 后端。下表为各场景中的最大正式延迟，排除预热。

| 核组 | irtos-1.1 | V3 |
| --- | ---: | ---: |
| A55 | 75.1 µs | 68.0 µs |
| A76 | 48.4 µs | 31.5 µs |

两轮频率策略及链路状态有差异。V3 的 A76 在空载和磁盘场景仍有更高峰值。单轮结果不支持将差异单独归因于编译方式、内核裁剪或 CPU 频率。
