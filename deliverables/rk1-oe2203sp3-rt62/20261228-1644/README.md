# RK1 镜像 20261228-1644（健康服务 0.2.1）

**文档目的**　说明本批系统、构建产物、健康服务修复和验证结果。

**适用读者**　烧写和台架测试人员、应用开发人员、驱动开发人员和镜像维护人员。

**主要内容**　本批改动、内核和分区、健康服务、验证记录、上板步骤和构建命令。

## 1. 本批改动

系统预装 rk1-uav-health 0.2.1。客户端协议版本为 2，实时接口仍然只对应用自己的 256 字节状态块做原子写。服务同时核对心跳计数和经过时间，避免采样时恰好收到心跳而遗漏持续超时。首次挂载 /data 等待 30 秒，已经挂载后丢失持续 2 秒即报告。

应用故障和板端故障即使超过历史报告的 256 项容量，也会计入 active_faults 和总体状态。额外的异常退出归入 additional exits，重启服务后清除。

板端功能测试会在中断时恢复配置和 systemd 单元。延迟测试核对每个 RTBench 测量窗口中的心跳推进、服务重启和所有负载 worker。失败的重启、丢失的模拟应用、负载失败和零吞吐负载都会使测试失败。

## 2. 内核、分区和配套文件

内核、DTB、配置、System.map、Module.symvers 和 22 个模块与来源批次 20261227-0355 逐字节相同。内核版本串为：

    #1+o2+jump-label SMP PREEMPT_RT 2026-12-25 07:00:00 UTC

boot 分区位置为 0xA000，长度 44 MiB。rootfs 位于 0x20000，长度 509 MiB。GPT 边界与来源批次相同，/data 的位置保持不变。

配套文件包括 Windows 烧写包、Linux SDK、Windows 开发包、健康服务安装包和来源批次的模块编译包。健康服务安装包位于 20261228-1644-uavhealth1，协议头文件和 Windows 查询脚本位于 20261228-1644-win2。

## 3. 验证结果

普通主机测试通过：logic 816 checks、client 1852 checks、service 288 checks。ASan/UBSan 和 TSan 测试通过。故障植入测试发现 130 of 130 faults。工作流回归测试 9 项通过。

QEMU 七项测试全部通过，包括 qemu-uav-health。健康服务测试覆盖早于服务启动的应用、普通用户登记、服务重启和杀死、停用服务、/data 丢失和恢复、网口断开和恢复、安装包自检、卸载和重新安装。qemu-uav-health 还验证了挂载后的 /data 丢失不再使用启动宽限期。

rootfs 与来源批次相比有健康服务文件和每次构建会变化的 RPM 数据库、证书库和 shadow 文件。boot 文件和 GPT 边界相同。详细结果见 validation/build-summary.json、validation/compare-20261227-0355.json、validation/qemu 和 validation/readback.json。

## 4. 上板测试

烧写前将需要保留的内容放到其他介质，并记录 /data。使用本批 win1 包烧写后，在串口设置 root 密码，通过调试网口登录，确认 uname -v、systemctl --failed、rk1-healthctl 和 /data 保留。

在板上从健康服务安装包目录执行：

    python3 tests/board_test.py check --link eth2
    python3 tests/board_test.py latency

check 会请求拔插指定网口。latency 需要 /data/rk1-rtbench，并比较服务关闭、服务开启、八个应用和服务重启场景。正式发布前仍需完成真实板卡测试。

## 5. 构建命令

    B=deliverables/rk1-oe2203sp3-rt62/20261228-1644-uavhealth1/rk1-uav-health-0.2.1-rk1-aarch64.tar.gz
    JOBS=3 bash tools/build_rk1_batch.sh --from 20261227-0355 --id 20261228-1644 --uav-health $B

健康服务安装包由 tools/uav-health/build-rk1.sh 构建。Linux SDK 和 Windows 包分别由 build_rk1_health_sdk.py 和 build_rk1_health_win2.py 构建。工作目录在 tmp/rk1-20261228-1644，日志在 tmp/rk1-20261228-1644/logs。
