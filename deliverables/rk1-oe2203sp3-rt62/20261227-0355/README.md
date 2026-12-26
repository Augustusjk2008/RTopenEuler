# RK1 镜像 20261227-0355（预装健康服务 0.2.0）

**文档目的**　说明本批相对 `20261225-2000` 增加了什么、没有改什么、怎样上板测试，以及已经做过的检查。

**适用读者**　烧写和台架测试人员、应用开发人员、维护镜像的构建人员。

**主要内容**　本批改动、没有改的、上板测试、产物和校验、已完成的检查、构建步骤。

## 1. 本批改动

### 1.1 预装健康服务

系统带一个看护应用的服务。应用启动时登记一次，此后它的实时线程只写自己的一小块内存。服务每 250 ms 看一次，报告哪些应用挂起、崩溃或报错，同时检查芯片温度、`/data` 分区和指定的网口。

```bash
rk1-healthctl                    # 健康报告；退出状态 0 正常，1 只有警告，2 有错误，3 服务没有应答
journalctl -u rk1-uav-health     # 应用的登记和离开，故障的出现和结束
```

没有应用登记时，服务只检查板子本身。应用怎样登记、每种故障的含义和配置见[安装包](../20261227-0355-uavhealth1/)里的 `README.md`。

| 项目 | 说明 |
|---|---|
| 实时线程 | 与服务之间没有锁，没有应答。服务停顿、重启或停用时，应用照常运行 |
| 运行位置 | 普通优先级（nice 10）的单线程进程，只在 A55 核 CPU1–3 上运行 |
| 占用 | 虚拟机中常驻内存 3 MB，CPU 占用约为一个核的 0.3% |
| MB_DDF | 不使用，不建立共享内存段，对应用之间的 MB_DDF 通信没有影响 |
| 停用 | `systemctl disable --now rk1-uav-health.socket rk1-uav-health.service`，两个单元都要停 |

### 1.2 构建脚本与 QEMU 测试

- `tools/build_rk1_batch.sh` 新增选项 `--uav-health 安装包`，把 `deliverables/rk1-oe2203sp3-rt62/` 下的安装包原样装进镜像。`--uav-health none` 不带健康服务，不写这个选项时与上一批相同。`rootfs/uav-health.json` 记录所用的安装包和校验值。
- 新增 QEMU 测试 `qemu-uav-health`，镜像带健康服务时由 `qemu` 步骤自动运行：开机后服务和两个比它更早启动的应用，应用崩溃和挂起，服务重启、被杀和停用，`/data` 和网口断开，安装包的自检程序，以及卸载和重新安装。

### 1.3 配套的包

| 包 | 内容 |
|---|---|
| [20261227-0355-win1](../20261227-0355-win1/) | 本批的 Windows 烧写包 |
| [20261227-0355-uavhealth1](../20261227-0355-uavhealth1/) | 健康服务安装包 0.2.0，含上板测试脚本 |
| [20261227-0355-sdk1](../20261227-0355-sdk1/) | Linux SDK，加入健康服务的客户端库 |
| [20261227-0355-win2](../20261227-0355-win2/) | Windows 开发包，加入板上健康报告的查询脚本 |
| [20261225-2000-modkit1](../20261225-2000-modkit1/) | 驱动模块编译包。内核没有变，沿用 |
| [20261225-2000-rtbench1](../20261225-2000-rtbench1/) | 实时性测试台 1.5.1。内核没有变，沿用 |

## 2. 没有改的

| 项目 | 说明 |
|---|---|
| 内核 | `Image`、配置、DTB、`System.map`、`Module.symvers` 和 22 个模块与 `20261225-2000` 逐字节相同，`uname -v` 也相同。为该内核编译的外部驱动可以直接使用 |
| 启动 | 启动分区的 3 个文件和启动参数相同 |
| 软件包 | 7 张锁定表相同（[锁定表变化](validation/locks-vs-20261225-2000.diff)为空），172 个软件包 |
| 根分区的其他内容 | 13,294 个路径中有 28 个不同：20 个属于健康服务，8 个每次构建都会变（软件包数据库、dnf 历史、Java 证书库、`/etc/shadow` 和 `/etc/shadow-`）（[比对记录](validation/compare-20261225-2000.json)） |
| 分区 | 位置、长度和名称相同，重新升级后 `/data` 保留 |

## 3. 上板测试

分四步：烧写并确认版本，检查功能（约 1 分钟），比较延迟（约 1 小时，无人值守），接入自己的应用。第二、三步用安装包里的 `tests/board_test.py`，结果都写到板上的 `/data/rk1-health-test`。

### 3.1 烧写并确认版本

1. 烧写前在板上写一个记号，用来确认 `/data` 保留：`date > /data/before-flash`。
2. 用 RKDevTool 写入 [20261227-0355-win1](../20261227-0355-win1/) 的 `update.img`，步骤见其中的 `README-Windows.txt`。第一次启动时在串口控制台（`ttyS2`，1500000 波特）按提示设置 root 密码。
3. 电脑网口设为 `192.168.137.1/24`，网线接面板 NET1，登录 `ssh root@192.168.137.100`，确认：

```bash
uname -v                    # #1+o2+jump-label SMP PREEMPT_RT 2026-12-25 07:00:00 UTC
cat /data/before-flash      # 烧写前写的时间还在
systemctl --failed          # 没有失败的服务
rk1-healthctl               # 第一行 RK1 health: HEALTHY，temperature 是芯片温度
```

板上已经是 `20261225-2000` 时，也可以先不烧写：按 3.2 解开安装包后运行 `./install.sh`，得到同样的健康服务，后面的测试相同。发布之前仍要用烧写的镜像测试一次。

### 3.2 检查功能

把安装包传到板上并解开。镜像已经预装了服务，不需要运行 `install.sh`。`tar` 提示文件时间在将来时不用理会，那是板上的时钟还没有校准：

```bash
scp rk1-uav-health-0.2.0-rk1-aarch64.tar.gz root@192.168.137.100:/data/      # 在电脑上
cd /data && tar -xzf rk1-uav-health-0.2.0-rk1-aarch64.tar.gz                 # 以下在板上
cd rk1-uav-health-0.2.0-rk1-aarch64
python3 tests/board_test.py check --link eth2
```

运行前用一根网线把面板 NET2（`eth2`）接到电脑或交换机。程序最后提示拔下和插上这根网线，各在 60 秒内完成。没有第二根网线时去掉 `--link eth2`，其余检查照常进行。`eth0` 接的是板内的 RK2，没有可以拔的网线；`eth1`（面板 NET1）是登录所用的网口，要拔它就在串口控制台上运行。

**通过**：最后一行是 `32 checks, 0 failed`（不带 `--link` 时是 29 项）。

### 3.3 比较延迟

比较服务关闭和打开时实时线程的唤醒延迟。每一轮有五种情况，顺序逐轮轮换：没有应用时服务关闭、打开，有 8 个应用时服务关闭、打开，以及有 8 个应用并反复重启服务。每种情况测空闲、内存压力、本机 UDP 和综合负载四个场景。

1. 停掉自己的应用。
2. 在电脑上用实时性测试台 1.5.1 对这块板子运行一次“快速检查”（约 2 分钟）。板端测量程序由此留在 `/data/rk1-rtbench`。
3. 在板上运行，约 1 小时。断开 SSH 不影响测试，期间不要在板上做别的事：

```bash
cd /data/rk1-uav-health-0.2.0-rk1-aarch64
nohup python3 tests/board_test.py latency > /data/latency.txt 2>&1 &
tail -f /data/latency.txt
```

结果是三张表：没有应用、8 个应用、8 个应用并反复重启服务。每行一个场景和一组核，`服务关闭 -> 服务打开`，依次为 P99.9、每轮最高值、全部轮次的最高值（µs）和错过的周期数。

- 只有服务打开时的每一轮都比关闭时的每一轮差，并且中位数的差超过 1 µs 和 1%，或者错过的周期变多，行尾才有 `<--` 标记。
- **通过**：没有标记，最后一句是 `good: no line is marked, …`。
- 有标记时再运行一次。由服务引起的差别会在同一行再次出现，偶然的不会。
- 表下面一行是服务的 CPU 占用，应当小于 1%。

### 3.4 接入自己的应用

用 [Linux SDK](../20261227-0355-sdk1/) 编译，按安装包 `README.md` 第 2 节登记。运行一段有代表性的时间（建议不少于 1 小时）后检查：

| 操作 | 应当看到 |
|---|---|
| `rk1-healthctl` | 应用的 `STATE` 为 `ok`，`MISSED` 为 0，第一行 `HEALTHY` |
| 正常停止应用，再运行 `rk1-healthctl` | 应用从列表消失，没有新的故障 |
| `kill -9` 结束应用 | 1 秒内出现 `app-exited`，级别为错误 |
| 重新启动应用 | `app-exited` 变为已结束 |
| `systemctl stop rk1-uav-health.socket rk1-uav-health.service` | 应用照常运行，周期不变；`systemctl start` 同样两个单元后 5 秒内重新登记 |
| 应用之间的 MB_DDF 通信 | 服务运行、重启和停止时都正常 |

### 3.5 保存结果

```bash
scp -r root@192.168.137.100:/data/rk1-health-test .       # 在电脑上
```

其中的 `check-*.json` 和 `latency-*.json` 是两项测试的结果，`latency-*/` 是每次测量的原始数据。

## 4. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。74,177,108 字节，SHA-256 `9bbd9bdf7c4b6f2f2478ac7704c95a92582f1d953d9ae3556721219df6943610` |
| Windows 烧写包 | [20261227-0355-win1](../20261227-0355-win1/)。`update.img` 的 SHA-256 为 `1ab081f15cd8f460a3e407233bbdbe9b8fcf8a9c955872b4e9b41fee587f8558`，ZIP 为 `870771df349a71f02082ee3d68c1f92587643833f52d898def2d725cf71aa201`。[核对记录](../20261227-0355-win1/verification.json) |
| 健康服务安装包 | [20261227-0355-uavhealth1](../20261227-0355-uavhealth1/)，`rk1-uav-health-0.2.0-rk1-aarch64.tar.gz`，SHA-256 `01e365511c2d067861f54c799edcfd3ec9170f868ee903614baa65302900b2ca` |
| `kernel/` | 与 `20261225-2000` 相同的补丁 0001–0012、`rt.fragment`、调优选项、`rebuild.sh`、内核配置和 DTB，[与 20261225-2000 的比对](kernel/compare.tsv)、编译日志 |
| `rootfs/` | 软件包锁定表、各阶段记录、can-utils，`uav-health.json` 为所用的健康服务安装包 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动。与 `20261225-2000` 相比：`configs/rk1/inside.sh` 和 `run.sh` 安装健康服务，新增 `configs/rk1/qemu-uav-health.py` |
| `validation/` | 锁定表变化、整盘回读、与 `20261225-2000` 的比对、七个 QEMU 测试、上板测试脚本在虚拟机中的试运行、驱动模块编译包的位置、构建汇总 `build-summary.json` |

## 5. 已完成的检查

下列检查都在构建电脑上和 QEMU 中完成。虚拟机没有温度传感器和网线，延迟数值没有参考意义，这些由第 3 节在板上完成。

| 检查 | 结果 |
|---|---|
| 内核 | 重新编译，与 `20261225-2000` 的 `Image`、配置、DTB、`System.map`、`Module.symvers` 和 22 个模块逐字节相同（[记录](kernel/compare.tsv)） |
| 根分区 | 172 个软件包；509 MiB，剩余 167 MiB。健康服务的 11 个文件和 2 个链接与安装包相同 |
| 整盘回读 | 启动分区只有 `Image`、DTB、`extlinux.conf`；内核嵌入配置、22 个模块的 `vermagic` 和 110 个原理图球位通过；分区位置和长度与 `20261225-2000` 相同（[回读记录](validation/readback.json)） |
| Windows 包 | DDR loader、U-Boot、`package-file`、启动命令、分区位置和名称与 `20261225-2000-win1` 相同；只有 `boot.img`、`parameter.txt` 和 `rootfs.img` 不同 |
| 模拟启动（QEMU） | 七项全部通过：首次设置密码、两次启动无失败服务且实时设置正确；实时任务推送压力测试；实时设置；`/data` 的建立、保留、重新升级后恢复和拒绝覆盖他用数据；调试网口；根分区检查；健康服务（[结果](validation/qemu/)） |
| 健康服务（QEMU，59 项） | 比服务更早启动的两个应用都登记成功，其中一个以普通用户运行；崩溃、挂起、停滞、正常结束的报告正确；服务重启、被 `kill -9`、停用期间应用照常运行；`/data` 和网口断开后报告并恢复；两个自检程序通过；卸载后不留文件，重新安装后恢复，已有的配置保留（[结果](validation/qemu/qemu-uav-health.json)） |
| 上板测试脚本 | 在本镜像的虚拟机中从解开的安装包运行：`check` 的 32 项通过（临时文件系统代替 `/data` 分区和温度传感器，虚拟网卡代替网线）；`latency` 用实时性测试台 1.5.1 的板端程序跑完五种情况并给出结果表（[记录](validation/board-test-in-qemu.txt)） |
| 实时线程占满 CPU1–3 | 在本镜像的虚拟机中，3 个 SCHED_FIFO 循环占满 CPU1–3 共 6 秒，健康服务这段时间没有应答。期间一个应用被 `kill -9` 后重新启动，一个正常结束，一个一直运行。恢复后报告正确：第一个的 `app-exited` 已经结束，另外两个没有故障（[记录](validation/board-test-in-qemu.txt)） |
| SDK 编译的程序 | 用 `20261227-0355-sdk1` 编译的 C 和 C++ 程序在本镜像上登记、注销；没有注销就结束的被报告为异常退出（[记录](validation/board-test-in-qemu.txt)） |

客户端库和服务本身的测试见 [20261227-0355-uavhealth1](../20261227-0355-uavhealth1/)。实板上尚需完成第 3 节。

## 6. 构建步骤

```bash
B=deliverables/rk1-oe2203sp3-rt62/20261227-0355-uavhealth1/rk1-uav-health-0.2.0-rk1-aarch64.tar.gz
JOBS=12 bash tools/build_rk1_batch.sh --from 20261225-2000 --id 20261227-0355 --uav-health $B
python3 tools/build_rk1_health_win2.py $B deliverables/rk1-oe2203sp3-rt62/20261227-0355-win2
python3 tools/build_rk1_health_sdk.py $B 20261227-0355 deliverables/rk1-oe2203sp3-rt62/20261227-0355-sdk1
```

安装包的构建见它的说明。`openeuler-sbc-sig` 须是上游 `521f1ae` 加本批的 `sbc-rk1.patch`。`windows` 步骤之前，`docs/rk1-rkdevtool-windows.txt` 要写明本批次。最后一条命令需要 CMake 3.13 或更新版本。各步日志在 `tmp/rk1-20261227-0355/logs/`。
