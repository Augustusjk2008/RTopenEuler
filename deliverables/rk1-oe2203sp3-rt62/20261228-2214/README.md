# RK1 镜像 20261228-2214（健康服务 0.2.2，irtos-1.2.2-beta）

**文档目的**　说明本批系统的改动、没有改的部分、配套的包、怎样上板测试，以及已经做过的检查。

**适用读者**　烧写和台架测试人员、应用开发人员、驱动开发人员、维护镜像的构建人员。

**主要内容**　本批改动、没有改的、配套的包、上板测试、产物和校验、已完成的检查、构建步骤。

## 1. 本批改动

预装的健康服务由 0.2.1 换成 [0.2.2](../20261228-2214-uavhealth1/)：

- 挂起的应用恢复心跳，并按时保持一个时限以上，“心跳停止”的故障就结束，与之前停了多久无关；一直略微超过时限的应用始终保持故障状态。
- 板端的延迟对比测试在各个场景中运行同样的检查命令，测得的差别只来自服务本身和它的重启。

健康服务看护登记过的应用，同时检查芯片温度、`/data` 分区和指定的网口：

```bash
rk1-healthctl                    # 健康报告；退出状态 0 正常，1 只有警告，2 有错误，3 服务没有应答
journalctl -u rk1-uav-health     # 应用的登记和离开，故障的出现和结束
```

它是普通优先级的单线程进程，只在 CPU 1–3 上运行，不使用 MB_DDF。停用时两个单元都要停：`systemctl disable --now rk1-uav-health.socket rk1-uav-health.service`。

## 2. 没有改的

| 项目 | 说明 |
|---|---|
| 内核 | `Image`、配置、DTB、`System.map`、`Module.symvers` 和 22 个模块与 `20261228-1644` 逐字节相同（也就是 `20261225-2000` 的内核），`uname -v` 相同。为该内核编译的外部驱动可以直接使用 |
| 启动 | 启动分区的 3 个文件和启动参数相同 |
| 软件包 | 7 张锁定表相同（[锁定表变化](validation/locks-vs-20261228-1644.diff)为空），172 个软件包 |
| 根分区的其他内容 | 13,295 个路径中有 13 个不同：7 个属于健康服务，6 个每次构建都会变（软件包数据库、dnf 历史、Java 证书库）（[比对记录](validation/compare-20261228-1644.json)） |
| 分区 | 位置、长度和名称相同，重新升级后 `/data` 保留 |

## 3. 配套的包

| 包 | 内容 |
|---|---|
| [20261228-2214-win1](../20261228-2214-win1/) | 本批的 Windows 烧写包 |
| [20261228-2214-uavhealth1](../20261228-2214-uavhealth1/) | 健康服务安装包 0.2.2，含上板测试脚本 |
| [20261228-2214-mbddf1](../20261228-2214-mbddf1/) | MB_DDF 1.2.2 |
| [20261228-2214-topic1](../20261228-2214-topic1/) | Topic 框架源码库 1.1.0（框架文档 V4.1） |
| [20261228-2214-sdk1](../20261228-2214-sdk1/) | Linux SDK，含健康服务 0.2.2 的客户端库 |
| [20261228-2214-win2](../20261228-2214-win2/) | Windows 开发包，含 MB_DDF 1.2.2 和健康报告的查询脚本 |
| [20261225-2000-modkit1](../20261225-2000-modkit1/) | 驱动模块编译包。内核没有变，沿用 |
| [20261225-2000-rtbench1](../20261225-2000-rtbench1/) | 实时性测试台 1.5.1。内核没有变，沿用 |

镜像中没有预装 MB_DDF：由应用随程序部署，或者用它的 `install.sh` 安装。

## 4. 上板测试

### 4.1 烧写并确认版本

1. 烧写前在板上写一个记号，用来确认 `/data` 保留：`date > /data/before-flash`。
2. 用 RKDevTool 写入 [20261228-2214-win1](../20261228-2214-win1/) 的 `update.img`，步骤见其中的 `README-Windows.txt`。第一次启动时在串口控制台（`ttyS2`，1500000 波特）按提示设置 root 密码。
3. 电脑网口设为 `192.168.137.1/24`，网线接面板 NET1，登录 `ssh root@192.168.137.100`，确认：

```bash
uname -v                    # #1+o2+jump-label SMP PREEMPT_RT 2026-12-25 07:00:00 UTC
cat /data/before-flash      # 烧写前写的时间还在
systemctl --failed          # 没有失败的服务
rk1-healthctl               # 第一行 RK1 health: HEALTHY (service 0.2.2)，temperature 是芯片温度
```

### 4.2 健康服务

把安装包传到板上解开，在其中运行。镜像已经预装了服务，不需要运行 `install.sh`：

```bash
cd /data && tar -xzf rk1-uav-health-0.2.2-rk1-aarch64.tar.gz && cd rk1-uav-health-0.2.2-rk1-aarch64
python3 tests/board_test.py check --link eth2    # 约 1 分钟；eth2（面板 NET2）要插着网线，按提示拔下再插上
python3 tests/board_test.py latency              # 约 1 小时；先在电脑上用实时性测试台对这块板子做一次快速检查
```

`check` 的最后一行应为 `… 0 failed`；`latency` 的结果表里没有行尾标记 `<--`，最后一句以 `good:` 开头。结果保存在 `/data/rk1-health-test`。

### 4.3 MB_DDF 和 Topic 框架

```bash
cd /data && tar -xzf mb_ddf-1.2.2-rk1-aarch64.tar.gz && cd mb_ddf-1.2.2-rk1-aarch64
./tests/run_tests.sh        # 功能 26 项和性能测试
```

Topic 框架：在电脑上运行 [mbddf-topic-1.1.0](../20261228-2214-topic1/) 的 `tests/build-rk1.sh`，把生成的目录传到板上，运行其中的 `run_on_board.sh`，最后一行应为 `ALL PASSED`。

## 5. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。74,178,400 字节，SHA-256 `55e11336b3159489ec759d3f8b8c475d5c696052c3ab09e369c01544867d8198` |
| Windows 烧写包 | [20261228-2214-win1](../20261228-2214-win1/)。`update.img` 的 SHA-256 为 `1bb9bc82f7c1c06bb092fe9accd20ed95987750d4204338e2248be98e4770b05`，ZIP 为 `94c789a82f9dcc91d7df081fdbb43c5621a190d19a2b489cbbfbd595adb875a7`。[核对记录](../20261228-2214-win1/verification.json) |
| `kernel/` | 补丁 0001–0012、`rt.fragment`、调优选项、`rebuild.sh`、内核配置和 DTB，[与 20261228-1644 的比对](kernel/compare.tsv)、编译日志 |
| `rootfs/` | 软件包锁定表、各阶段记录、can-utils，`uav-health.json` 为所用的健康服务安装包 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动 |
| `validation/` | 锁定表变化、整盘回读、与 `20261228-1644` 的比对、七个 QEMU 测试、驱动模块编译包的位置、构建汇总 `build-summary.json` |

## 6. 已完成的检查

下列检查都在构建电脑上和 QEMU 中完成。虚拟机没有温度传感器和网线，延迟数值没有参考意义，这些由第 4 节在板上完成。

| 检查 | 结果 |
|---|---|
| 内核 | 重新编译，与 `20261228-1644` 的 `Image`、配置、DTB、`System.map`、`Module.symvers` 和 22 个模块逐字节相同（[记录](kernel/compare.tsv)） |
| 根分区 | 172 个软件包；509 MiB，剩余 167 MiB。健康服务的文件与安装包相同 |
| 整盘回读 | 启动分区只有 `Image`、DTB、`extlinux.conf`；内核嵌入配置、22 个模块的 `vermagic` 和 110 个原理图球位通过；分区位置和长度与 `20261228-1644` 相同（[回读记录](validation/readback.json)） |
| Windows 包 | DDR loader、U-Boot、`package-file`、启动命令、分区位置和名称与 `20261228-1644-win1` 相同；只有 `boot.img`、`parameter.txt` 和 `rootfs.img` 不同 |
| 模拟启动（QEMU） | 七项全部通过：首次设置密码、两次启动无失败服务且实时设置正确；实时任务推送压力测试；实时设置；`/data` 的建立、保留、重新升级后恢复和拒绝覆盖他用数据；调试网口；根分区检查；健康服务（[结果](validation/qemu/)） |
| 健康服务（QEMU，69 项） | 比服务更早启动的应用都登记成功；崩溃、挂起、停滞、正常结束的报告正确；服务重启、被 `kill -9`、停用期间应用照常运行；`/data` 和网口断开后报告并恢复；两个自检程序通过；卸载后不留文件，重新安装后恢复，已有的配置保留（[结果](validation/qemu/qemu-uav-health.json)） |
| 配套的软件 | MB_DDF 1.2.2、Topic 框架和 Windows 工程模板都在本镜像的虚拟机中运行过，见各包的说明 |

## 7. 构建步骤

```bash
tools/uav-health/build-rk1.sh "$HOME/rk1-sdk-20261128-0245-linux-x86_64" OUT      # 生成健康服务安装包
H=deliverables/rk1-oe2203sp3-rt62/20261228-2214-uavhealth1/rk1-uav-health-0.2.2-rk1-aarch64.tar.gz
JOBS=12 bash tools/build_rk1_batch.sh --from 20261228-1644 --id 20261228-2214 --uav-health $H
python3 tools/build_rk1_health_sdk.py $H 20261228-2214 deliverables/rk1-oe2203sp3-rt62/20261228-2214-sdk1
```

Windows 开发包的构建见[它的说明](../20261228-2214-win2/README.md)。`openeuler-sbc-sig` 须是上游 `521f1ae` 加本批的 `sbc-rk1.patch`。`windows` 步骤之前，`docs/rk1-rkdevtool-windows.txt` 要写明本批次。各步日志在 `tmp/rk1-20261228-2214/logs/`。
