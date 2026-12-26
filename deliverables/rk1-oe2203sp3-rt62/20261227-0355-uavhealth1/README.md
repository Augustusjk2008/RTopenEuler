# RK1 健康服务安装包 0.2.0（20261227-0355-uavhealth1）

**文档目的**　说明本安装包的内容、适用的镜像、校验方法、已经做过的检查和构建方法。

**适用读者**　把健康服务装到板上的测试和集成人员、使用它的应用开发人员、维护镜像的构建人员。

**主要内容**　安装包内容、适用范围、文件与校验、已完成的检查、构建步骤。

## 1. 安装包内容

健康服务看护登记过的应用，报告它们挂起、崩溃和报错，同时检查芯片温度、`/data` 分区和指定的网口。应用的接入方法、故障的含义、配置和运维见包内 `README.md`（即仓库的 `tools/uav-health/README.md`）。

| 路径 | 内容 |
|---|---|
| `usr/libexec/rk1-uav-healthd` | 健康服务 |
| `usr/bin/rk1-healthctl` | 查看健康报告，也能模拟一个应用 |
| `usr/local/lib64/libRK1_UAV_Health.so.0.2.0` | 客户端库，SONAME `libRK1_UAV_Health.so.0.2`，只依赖 libc |
| `usr/local/include/rk1/` | 应用的头文件 `uav_health.h`，报告和协议的格式 `uav_health_protocol.h` |
| `usr/local/lib64/cmake/RK1UAVHealth/` | CMake 包 |
| `etc/` | 默认配置、两个 systemd 单元、动态库路径 |
| `install.sh`、`uninstall.sh` | 安装或升级、卸载 |
| `tests/` | 在板上运行的测试：`board_test.py`（功能检查和延迟对比）和两个自检程序 |
| `README.md`、`manifest.json`、`SHA256SUMS` | 使用说明、版本信息、包内文件的校验值 |

协议版本为 2。同一协议版本的客户端库和服务可以互相配合。

## 2. 适用范围

| 环境 | 用法 |
|---|---|
| 镜像 `20261227-0355` | 已经预装，文件与本包逐字节相同，不需要安装 |
| 镜像 `20261225-2000` | 用 `install.sh` 安装。已在虚拟机中检查安装、使用和卸载 |
| Linux 交叉编译 | SDK [20261227-0355-sdk1](../20261227-0355-sdk1/) 的 sysroot 里已有客户端库 |
| Windows 开发包 | [20261227-0355-win2](../20261227-0355-win2/) 的 sysroot 带报告的头文件和 `rk1-healthctl.ps1` |

## 3. 文件与校验

| 文件 | SHA-256 |
|---|---|
| `rk1-uav-health-0.2.0-rk1-aarch64.tar.gz`（189,645 字节） | `01e365511c2d067861f54c799edcfd3ec9170f868ee903614baa65302900b2ca` |

包内文件的日期统一为 2026-12-26。板上的时钟早于这一天时，`tar` 会提示时间在将来，不影响使用。

## 4. 已完成的检查

| 检查 | 结果 |
|---|---|
| 电脑上的测试（`tests/run_tests.sh`） | 通过：判断逻辑 737 项，客户端库 1837 项，真实的服务和进程 284 项（[记录](validation/pc-tests.txt)） |
| 同上，AddressSanitizer 和 UndefinedBehaviorSanitizer | 通过（[记录](validation/pc-tests-asan.txt)） |
| 同上，ThreadSanitizer | 通过（[记录](validation/pc-tests-tsan.txt)） |
| 重复运行 | 服务测试和客户端库测试再运行 22 次，含两种 Sanitizer 版本，电脑上同时有其他负载，全部通过（[记录](validation/pc-tests-repeated.txt)） |
| 测试是否管用（`tests/faults.py`） | 在源码里逐个植入 122 处错误，例如“挂起从不报告”“崩溃当作正常结束”“服务读取时卡住”，122 处都被测试发现（[记录](validation/planted-faults.txt)） |
| 交叉编译 | 用 `20261128-0245-sdk2` 以 `-Werror` 编译通过；所需的 glibc 和 libstdc++ 版本不高于板上的 2.34 和 3.4.28；四个实时接口的机器码里没有函数调用（[记录](validation/cross-build.txt)） |
| 重复构建 | 在不同的目录里用 CMake 3.13.5、3.15.7 和 4.5.1 各构建一次，其中一次换了 umask，三个安装包逐字节相同 |
| 镜像 `20261227-0355`（QEMU） | 随批次测试 `qemu-uav-health` 通过，见 [20261227-0355 说明](../20261227-0355/README.md) |
| 镜像 `20261225-2000`（QEMU） | 安装、开机自启的设置、应用崩溃的报告、两个自检程序和卸载都正确（[记录](validation/install-on-20261225-2000.txt)） |
| `tests/board_test.py`（QEMU） | 从解开的安装包运行，`check` 通过，`latency` 跑完并给出结果表，见 [20261227-0355 说明](../20261227-0355/README.md)。延迟对比的判断规则用模拟数据检验：服务没有影响时，每次测试出现误报的机会约 3%；P99.9 增加 3 µs 时，空闲场景有 99% 的机会发现，波动大的场景要增加 10 µs 左右（[记录](validation/latency-rule.txt)） |

虚拟机没有温度传感器，延迟数值也没有参考意义。板上的检查方法见 [20261227-0355 说明](../20261227-0355/README.md)第 3 节。

## 5. 构建步骤

```bash
tar -xJf deliverables/rk1-oe2203sp3-rt62/20261128-0245-sdk2/rk1-sdk-20261128-0245-linux-x86_64.tar.xz -C "$HOME"
tools/uav-health/build-rk1.sh "$HOME/rk1-sdk-20261128-0245-linux-x86_64" OUT
```

`OUT` 是源码目录以外的文件夹。需要 CMake 3.13 或更新版本。
