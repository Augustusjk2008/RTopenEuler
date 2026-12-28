# RK1 健康服务安装包 0.2.1（20261228-1644-uavhealth1）

**文档目的**　说明健康服务安装包的内容、校验、构建和测试。

**适用读者**　把健康服务装到 RK1 上的集成人员、应用开发人员和维护人员。

**主要内容**　安装包文件、客户端接口、故障判断、升级卸载、主机测试和板端测试。

## 1. 安装包内容

rk1-uav-health-0.2.1-rk1-aarch64.tar.gz 安装健康服务、客户端库、协议头文件、CMake 包、诊断命令、systemd 单元和板端测试。协议版本仍为 2，客户端 SONAME 仍为 libRK1_UAV_Health.so.0.2。库的实时接口保持原有二进制兼容性。

服务每个采样间隔查看两次应用状态，并同时核对心跳计数和经过时间。持续停止心跳、持续低于承诺速率、应用退出、进度停滞、温度、/data 和链路故障都会进入总体状态。首次等待 /data 挂载最多 30 秒，挂载后丢失持续 2 秒即报告。

## 2. 使用和校验

主机上执行 sha256sum -c SHA256SUMS，解开安装包后执行 ./install.sh。正常卸载使用 ./uninstall.sh，连同配置删除使用 ./uninstall.sh --purge。停用预装服务时同时停止 rk1-uav-health.socket 和 rk1-uav-health.service。

## 3. 构建和测试

主机测试由 tests/run_tests.sh 运行，包含普通、ASan/UBSan 和 TSan 配置。tests/faults.py 会逐一植入 130 处故障并确认测试发现。仓库源码中的 tests/test_workflows.py 检查板端测试的中断清理、重启验证、RTBench 工作负载校验、SDK 说明和安装包校验。

板端功能和延迟测试使用 tests/board_test.py。延迟测试会核对每个 RTBench 测量窗口内的服务重启、应用心跳推进和所有负载 worker。重启失败、负载失败或应用停滞都会使测试失败。
