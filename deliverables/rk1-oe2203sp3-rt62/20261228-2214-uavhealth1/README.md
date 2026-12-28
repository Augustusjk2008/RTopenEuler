# RK1 健康服务安装包 0.2.2（20261228-2214-uavhealth1）

**文档目的**　说明本安装包的内容、适用的镜像、校验方法、已经做过的检查和构建方法。

**适用读者**　把健康服务装到板上的测试和集成人员、使用它的应用开发人员、维护镜像的构建人员。

**主要内容**　安装包内容、相对 0.2.1 的变化、适用范围、文件与校验、已完成的检查、构建步骤。

## 1. 安装包内容

健康服务看护登记过的应用，报告它们挂起、崩溃和报错，同时检查芯片温度、`/data` 分区和指定的网口。应用的接入方法、故障的含义、配置和运维见包内 `README.md`（即仓库的 `tools/uav-health/README.md`）。

| 路径 | 内容 |
|---|---|
| `usr/libexec/rk1-uav-healthd` | 健康服务 |
| `usr/bin/rk1-healthctl` | 查看健康报告，也能模拟一个应用 |
| `usr/local/lib64/libRK1_UAV_Health.so.0.2.2` | 客户端库，SONAME `libRK1_UAV_Health.so.0.2`，只依赖 libc |
| `usr/local/include/rk1/` | 应用的头文件 `uav_health.h`，报告和协议的格式 `uav_health_protocol.h` |
| `usr/local/lib64/cmake/RK1UAVHealth/` | CMake 包 |
| `etc/` | 默认配置、两个 systemd 单元、动态库路径 |
| `install.sh`、`uninstall.sh` | 安装或升级、卸载 |
| `tests/` | 在板上运行的测试：`board_test.py`（功能检查和延迟对比）和两个自检程序 |
| `README.md`、`manifest.json`、`SHA256SUMS` | 使用说明、版本信息、包内文件的校验值 |

协议版本为 2。同一协议版本的客户端库和服务可以互相配合。

## 2. 相对 0.2.1 的变化

- **故障什么时候结束**：挂起的应用恢复心跳，并按时保持一个时限以上，“心跳停止”的故障就结束，与之前停了多久无关；一直略微超过时限的应用始终保持故障状态。
- **延迟对比测试**（`board_test.py latency`）：有 8 个应用的几种场景在测量期间运行同样的检查命令，服务关闭时也一样，测得的差别只来自服务本身和它的重启。

客户端库的接口、协议和配置都没有变化，已经编译好的应用不必重新编译。

## 3. 适用范围

| 环境 | 用法 |
|---|---|
| 镜像 `20261228-2214` | 已经预装，文件与本包逐字节相同，不需要安装 |
| 镜像 `20261227-0355`、`20261228-1644` | 预装 0.2.0 和 0.2.1，用 `install.sh` 升级 |
| 镜像 `20261225-2000` | 用 `install.sh` 安装 |
| Linux 交叉编译 | SDK [20261228-2214-sdk1](../20261228-2214-sdk1/) 的 sysroot 里已有客户端库 |
| Windows 开发包 | [20261228-2214-win2](../20261228-2214-win2/) 的 sysroot 带报告的头文件和 `rk1-healthctl.ps1` |

## 4. 文件与校验

| 文件 | SHA-256 |
|---|---|
| `rk1-uav-health-0.2.2-rk1-aarch64.tar.gz`（200,011 字节） | `3ba99ff785806bd1340635fdaaf7e14d0349913ecf6ccec9f0b567b93e6ae147` |

包内文件的日期统一为 2026-12-26。板上的时钟早于这一天时，`tar` 会提示时间在将来，不影响使用。

## 5. 已完成的检查

| 检查 | 结果 |
|---|---|
| 电脑上的测试（`tests/run_tests.sh`） | 通过：判断逻辑 1376 项，客户端库 1852 项，真实的服务和进程 288 项，板端测试脚本 13 项（[记录](validation/pc-tests.txt)） |
| 同上，AddressSanitizer 和 UndefinedBehaviorSanitizer | 通过（[记录](validation/pc-tests-asan.txt)） |
| 同上，ThreadSanitizer | 通过（[记录](validation/pc-tests-tsan.txt)） |
| 重复运行 | `service_test.py` 和 `health_client_test` 在电脑忙时用普通编译和两种检查编译各再运行 4 次，全部通过（[记录](validation/pc-tests-repeated.txt)）。此前的一轮中 `service_test.py` 有一次失败，原因在测试脚本自己：启动服务时传递的 3 号描述符可能被另一个测试线程关掉。脚本改正后做了这里记录的运行，服务和客户端库没有改动 |
| 测试是否管用（`tests/faults.py`） | 在源码里逐个植入 136 处错误，136 处都被测试发现（[记录](validation/planted-faults.txt)） |
| 交叉编译 | 用 `20261128-0245-sdk2` 以 `-Werror` 编译通过；所需的 glibc 和 libstdc++ 版本不高于板上的 2.34 和 3.4.28；实时接口的机器码里没有函数调用（[记录](validation/cross-build.txt)） |
| 重复构建 | 在两个目录里各构建一次，安装包逐字节相同 |
| 镜像 `20261228-2214`（QEMU） | 随批次测试 `qemu-uav-health` 的 69 项全部通过，见 [20261228-2214 说明](../20261228-2214/README.md) |

虚拟机没有温度传感器，延迟数值也没有参考意义。板上的检查方法见 [20261228-2214 说明](../20261228-2214/README.md)第 4 节。

## 6. 构建步骤

```bash
tar -xJf deliverables/rk1-oe2203sp3-rt62/20261128-0245-sdk2/rk1-sdk-20261128-0245-linux-x86_64.tar.xz -C "$HOME"
tools/uav-health/build-rk1.sh "$HOME/rk1-sdk-20261128-0245-linux-x86_64" OUT
```

`OUT` 是源码目录以外的文件夹。需要 CMake 3.13 或更新版本。
