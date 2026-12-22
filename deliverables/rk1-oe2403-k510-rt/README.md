# RK2603 RK1 · openEuler Embedded 24.03 · V3 至 V5.1

**V5.1 实板记录**　[标准测试与其他实测摘要](validation/20261221-v5.1/README.md) · [网页版离线报告](validation/20261221-v5.1/rk1-rtbench-20261221-234011.html)。RTBench 1.5.0-V5 标准模式完成 27 项，648 万次正式采样，零跳周期。下载 HTML 后用浏览器打开。

**V5 交接**请先阅读[构建与实板验收](docs/V5.md)及[验证记录](validation/20261221-v5/README.md)。从 V4 升级前必须把原根分区上的 `/data` 备份到板外。V5 的独立数据卷在新介质上需手动初始化。

默认构建入口沿用 2026-12-17 的单系统 V3。目标为 openEuler Embedded 24.03 LTS SP3，实板报告的系统版本为 24.03-LTS。SP3 发行清单仍待核对。构建基线以 [源码版本锁](yocto/sources.lock) 为准。

| 要做的事 | 入口 |
| --- | --- |
| 生成 V5.1 对照镜像，取得配套程序并保存下一轮测试 | [V5.1 构建](docs/V5.md#v51-cpu-分组对照镜像) · [测试程序与报告归档](docs/V5.md#测试程序与报告归档) |
| 构建 V5，检查系统启动、数据保留和标准测试 | [V5 构建与验收](docs/V5.md) · [板端检查](scripts/v5/board-check.sh) · [标准报告核验](scripts/v5/check-report.py) |
| 查看 V4 的频点、内核裁剪和新增依赖 | [V4 关键改动](docs/V4.md) · V4 独立构建待验证 |
| 在独立目录准备 V3 构建和封装 | [构建说明](docs/BUILD.md) |
| 修改设备树、驱动或实时配置 | [开发说明](docs/DEVELOP.md) |
| 核对板级引脚与节点 | [自建主版 DTS](devicetree/working/rk3588-rk2603-rk1-linux.dts) |
| 检查单网口与首次登录策略 | [网络脚本](yocto/meta-rk3588-fc/recipes-connectivity/rk1-ssh/rk1-network) · [SSH 配置](yocto/meta-rk3588-fc/recipes-connectivity/rk1-ssh/sshd_config) |

### V3 实际范围

- machine 为 `rk3588-fc`，内核为 `5.10.0-openeuler`，启用 PREEMPT_RT、HZ=1000 和 performance。RK1 的八个 CPU 和选定外设都由 openEuler 管理。设备树启用状态与实际外设功能须分别验证。
- J56 使用 UART2，1500000 8N1。GMAC1 按设备树节点识别，设为 `eth0` 和 `192.168.137.100/24`，网关为 `192.168.137.1`。GMAC0 不配地址。仅调试地址允许 root 密码 SSH，首次登录须改密。仅在隔离链路首启。
- 原工作区已构建 Wic 和 Rockchip 升级包，完成离线回读与 QEMU 用户态测试。实板已从 eMMC 启动，取得短时实时线程数据，GMAC1 多次掉链。实板 SSH 掉电持久性、外设闭环和长期时延仍待验证。
- 本目录只交付构建输入、脚本及测试资料。新整理的独立构建入口尚未完成全新环境整机重建。原版未签名，无视觉导航软件包。

### 历史实板测试

[V4 九场景、DDR 与软中断追踪](validation/20261218-v4/README.md)

[V3 九场景结果](validation/20261217-v3/README.md) · [测试方法与 irtos-1.1 对照](docs/REALTIME.md)

在本目录执行 `python3 scripts/check-rt.py` 可独立复算 V3 的 216 万个正式样本和 GMAC1 掉链区间。
