# RK1 实时性调整版镜像 20261208-2102（DDR 定频、关闭内核调试选项）

**文档目的**　说明本批相对 `20261207-1327`（智能实时操作系统 1.0 的镜像）做了哪两项改动、为什么改、没有改什么、上板怎样确认、怎样做前后对比测试，以及怎样临时打开隔离核做测试。

**适用读者**　烧写和台架测试人员、实时应用开发人员、维护内核与设备树的构建人员。

**所属部门（项目分工）**　内核与 BSP 组维护内核配置与设备树；系统集成与验收组负责实板确认和实时性对比测试。

**主要内容**　本批改动、没有改的、上板检查、实时性对比测试、临时打开隔离核、启动分区大小固定、产物与校验、已完成的检查、构建步骤。

## 1. 本批改动

与 1327 相比只有两项改动，都在内核：

| 项目 | 1327 | 本批 | 为什么改 |
|---|---|---|---|
| DDR 频率 | 动态调频：DDR 控制器驱动（dmc）按系统状态和每 50 ms 采样的访存负载，在 528、1068、1560、2112 MHz 之间切换，平时为 1560 MHz | 固定在 2112 MHz，不再切换 | 每次切换频率时所有核的访存都要暂停。12-07 在 1327 上的实测中，间歇突发压力下有 4 次 8 个核在同一毫秒同时变慢（硬中断定时器 53–76 µs，实时线程 68–107 µs），符合 DDR 变频的特征 |
| 内核调试选项 | 打开 17 项 | 全部关闭 | 这些选项在加锁、开关抢占、调度、内存分配等热点路径上增加检查和统计 |

**DDR 定频**　内核补丁 [0008-rk1-ddr-fixed-frequency.patch](kernel/patches/0008-rk1-ddr-fixed-frequency.patch) 只改设备树的 dmc 节点：去掉 `system-status-level`，`auto-freq-en` 改为 0。瑞芯微 dmc 驱动在这两项都没有时不建立调频设备（启动日志 `don't add devfreq feature`），只把 DDR 电压设成当前频率对应的值，此后既不采样负载，也不切换频率。DDR 保持启动时引导程序训练的频率 2112 MHz，这是本板 DDR 的最高工作点，引导程序本来就工作在这个频率，不是超频。代价是 DDR 一直工作在最高频率，空闲时的功耗和温度比动态调频略高，需在实板上观察温度。

**关闭的调试选项**　`DEBUG_PREEMPT`、`DEBUG_SPINLOCK`、`DEBUG_CREDENTIALS`、`DEBUG_DEVRES`、`DEBUG_MISC`、`SCHED_DEBUG`、`SCHEDSTATS`、`TASK_DELAY_ACCT`、`SLUB_DEBUG`、`RCU_TRACE`、`PM_DEBUG`、`REGULATOR_DEBUG`、`MMC_TEST`、`DMABUF_DEBUG`、`SW_SYNC_DEBUG`、`USB_GADGET_DEBUG_FILES`、`CIFS_DEBUG`，以及随之关闭的依赖项（[配置差异](kernel/config-diff-20261207-1327.txt)）。其中开销较明显的是 `DEBUG_PREEMPT`（每次开关抢占都变成带检查的函数调用）、`DEBUG_SPINLOCK`、`SCHEDSTATS` 和 `TASK_DELAY_ACCT`（调度时记录统计）。保留了不用时几乎没有开销的诊断功能：ftrace 及其跟踪点（实时性测试台的内核模块要用）、perf、debugfs、动态调试、SysRq。[rt.fragment](kernel/rt.fragment) 末尾一节列出这些设置，[rebuild.sh](kernel/rebuild.sh) 在编译前检查它们，有一项不对即停止。内核 `Image` 由 27,081,216 字节减为 26,444,288 字节。

## 2. 没有改的

| 项目 | 说明 |
|---|---|
| CPU 频率 | 与 1327 相同：RK3588J 普通模式的工作点，A55 最高 1296 MHz、A76 最高 1608 MHz，调频设置不变。没有使用 overdrive 工作点（A55 1704 MHz、A76 2016 MHz，瑞芯微说明会缩短芯片寿命） |
| 隔离核 | 内核命令行与 1327 逐字节相同，没有 `isolcpus=`。测试隔离核的效果见第 5 节 |
| 其他 | 根文件系统的软件包、U-Boot、DDR 引导程序和分区布局都与 1327 相同。根分区只有内核模块（22 个模块和 `modules.builtin*`）与构建时间有关的记录不同（[比对结果](validation/rootfs-compare-20261207-1327.json)） |

## 3. 上板检查

```
uname -v                                   # #1 SMP PREEMPT_RT 2026-12-08 08:02:00 UTC
dmesg | grep dmc                           # 有一行 "dmc: don't add devfreq feature"
ls /sys/class/devfreq/                     # 没有 dmc（GPU、NPU 等其他设备可能还在）
grep -i ddr /sys/kernel/debug/clk/clk_summary   # DDR 时钟一行的频率应为 2112000000
zcat /proc/config.gz | grep -E 'CONFIG_(DEBUG_PREEMPT|DEBUG_SPINLOCK|SCHEDSTATS|TASK_DELAY_ACCT)[ =]'   # 均为 "is not set"
```

DDR 时钟的名称由固件决定，`grep -i ddr` 找不到或频率不是 2112000000 时，把输出发给构建人员。连续运行一段时间后看一下温度：`cat /sys/class/thermal/thermal_zone*/temp`。

## 4. 实时性对比测试

用实时性测试台 1.3.0（[20261208-2102-rtbench1](../20261208-2102-rtbench1/)）。它的测量模块同时带有 1327 和本批两个内核的版本，按板上内核自动选用，因此两版镜像都能测全部测量路径。

1. 同一块板、同样的散热和室温，先在 1327 上跑“标准”计划，再烧写本批后跑同一计划。原来 1327 的报告（1.0.0、1.2.0 生成）也可以直接对比，测量方法没有变；用 1.3.0 `--reanalyze` 重新分析可得到新版的报告格式，但旧数据没有记录 DDR 调频状态和内核配置，这两条结论不会出现。
2. 重点看：间歇突发下“多核同时出现的延迟”是否消失（报告会写明测试时 DDR 是否在变频）；调度切换、网络协议栈两个工况的压力强度（“压力强度”一节的往返次数、报文数）和延迟；“结论”中的“内核调试选项”一条，1327 应列出 6 项开销较小的选项，本批应为“没有有运行开销的调试选项”。
3. 每秒一次的周期性延迟和内核软定时器在综合压力下的毫秒级延迟，与这两项改动无关，预计仍会出现。

与供应商板对比时注意它与本批仍有两处不同：供应商板 CPU 工作在 overdrive 频率，并用 `isolcpus=1-3` 隔离了 3 个核。要比较隔离的效果，按第 5 节在本批上临时打开同样的隔离核。

## 5. 临时打开隔离核

`isolcpus=` 把指定的核排除在普通任务的调度之外，只运行明确绑定上去的任务。测试步骤（在板上执行）：

```
cp /boot/extlinux/extlinux.conf /boot/extlinux/extlinux.conf.orig
sed -i 's/ rootwait$/ rootwait isolcpus=1-3 irqaffinity=0,4-7/' /boot/extlinux/extlinux.conf
cat /boot/extlinux/extlinux.conf           # 确认 append 一行末尾多了这两个参数
sync; reboot
cat /sys/devices/system/cpu/isolated       # 重启后应为 1-3
```

`irqaffinity=0,4-7` 让设备中断默认不送到隔离核。测完恢复：`cp /boot/extlinux/extlinux.conf.orig /boot/extlinux/extlinux.conf; sync; reboot`。改坏 `extlinux.conf` 会导致无法启动，只能重新烧写，所以改完先 `cat` 确认。

测试台 1.3.0 默认测量全部在线核（包括隔离核），压力只放在未隔离的核上（高级设置中压力核为 `auto`），即“实时任务独占隔离核”的用法。报告中增加“隔离核”“非隔离核”两组和一条比较结论，A55 隔离核还会与同为 A55 的 CPU 0 比较。

本内核没有打开 `NO_HZ_FULL` 和 `RCU_NOCB_CPU`，所以 `nohz_full=`、`rcu_nocbs=` 两个参数在本批上不起作用（供应商板用了 `rcu_nocbs=all`）。隔离核上仍有每毫秒一次的时钟节拍（任务运行时）和 RCU 回调。需要这两项时要改内核配置，另出一批。

## 6. 启动分区大小固定为 44 MiB

本批内核变小后，启动分区按内容计算会从 44 MiB 变为 43 MiB，其后的根分区、`uboot` 分区和首次启动时建立的 `/data` 都会前移 1 MiB。从 1327 重新烧写到这样的镜像后，`/data` 的建立脚本在新位置找不到原来的文件系统，会在那里新建一个，原 `/data` 的内容就丢了。Windows 烧写包的构建脚本检查分区位置，在打包时发现了这个问题。

现在 SBC 构建脚本 `rk1_pack.py` 把启动分区固定为 44 MiB（内容放不下时报错，而不是改变分区位置），本批的分区位置与 1327 完全相同，从 1327 重新烧写后 `/data` 保留。这一改动在本批的 [sbc-rk1.patch](sbc-rk1.patch) 中；1327 的内容按原算法也正好是 44 MiB，所以重新构建 1327 的结果不变。

## 7. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。82,872,296 字节，SHA-256 `f8fe1611c6256b252e48c600763cd8586f089bbb8dbe43be4e868ee5d330b379` |
| Windows 烧写包 | [20261208-2102-win1](../20261208-2102-win1/)。`update.img` 的 SHA-256 为 `e0707fda2f12e54e77d6cdc4a53befdaf3e93cd31116aef233f190edeee21697`，ZIP 为 `3f54f14df184ae30c8485bb7d4a549b3bc6cf9cc9db008c8358956fb02b4ed27`。[核对记录](../20261208-2102-win1/verification.json) |
| `kernel/` | 补丁 0001–0008、`rt.fragment`、`rebuild.sh`、内核配置、DTB、[与 1327 的比对](kernel/compare.tsv)、[配置差异](kernel/config-diff-20261207-1327.txt)、[设备树差异](kernel/dtb-diff-20261207-1327.txt)、编译日志 |
| `rootfs/` | 根文件系统的包锁定表、RPM、can-utils 源码与构建结果，与 1327 相同 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动；与 1327 相比只有 `rk1_pack.py` 的启动分区大小（第 6 节） |
| `validation/` | 整盘回读、根分区比对、四个 QEMU 模拟测试的结果与串口日志 |

## 8. 已完成的检查

| 检查 | 结果 |
|---|---|
| 内核配置 | 与 1327 相比只有第 1 节列出的调试选项及其依赖项不同；`rebuild.sh` 检查这些选项已关闭、ftrace/跟踪点/perf/debugfs 仍打开 |
| 设备树 | 与 1327 只差 dmc 节点的两行；`rebuild.sh` 检查编译出的 DTB 中 dmc 没有 `system-status-level`、`auto-freq-en` 为 0；接口表核对（`validate_evb7_stage1.py`）通过 |
| 内核产物 | `Image`、配置、`System.map`、`Module.symvers`、DTB 和 22 个模块都与 1327 不同，符合预期（[比对表](kernel/compare.tsv)） |
| 整盘回读 | GPT、FAT、ext4、启动文件、内核嵌入配置、模块版本和 110 个原理图球位全部通过（[回读记录](validation/readback.json)） |
| 分区与 Windows 包 | 分区位置、名称、引导程序、U-Boot 及其 ATF/OP-TEE 组件、`extlinux.conf` 与 1327-win1 相同；不同的是启动分区中的内核、DTB、initrd，根分区中的模块，以及由构建号生成的分区 GUID |
| 模拟启动（QEMU） | 四项通过：启动与首次设置密码、两次启动无失败服务（`qemu-userspace`）；实时任务推送压力测试无内核错误（`qemu-rt-push`）；`/data` 的建立、保留、重新烧写后恢复、拒绝覆盖他用数据（`qemu-data-partition`）；调试网口地址与 SSH 规则（`qemu-debug-port`）。QEMU 不加载 RK1 设备树，DDR 定频需在实板上按第 3 节确认 |
| 隔离核（QEMU） | 以 `isolcpus=2-3` 启动本批镜像，测试台 1.3.0 测到了隔离核、压力只在未隔离的核上；压力核改为 `all` 后压力也放到隔离核上（见测试台交付包的 `validation/`） |

实板上尚需确认：第 3 节的检查、温度，以及第 4 节的对比测试。

## 9. 构建步骤

与 [智能实时操作系统 1.0 的构建手册](../../irtos-1.0/) 相同（`build/rebuild-all.sh` 的 kernel、rootfs、image、windows 四步），换用本批的构建号 `20261208-2102`、`kernel/` 中的补丁 0001–0008、`rt.fragment`、`rebuild.sh` 和本批的 `sbc-rk1.patch`。内核：

```
JOBS=12 bash deliverables/rk1-oe2203sp3-rt62/20261208-2102/kernel/rebuild.sh tmp/rk1-20261208-2102/kernel-build
```

内核时间戳固定为 `2026-12-08 08:02:00 UTC`，同一输入重新编译得到相同的内核版本串，实时性测试台的测量模块才能加载。
