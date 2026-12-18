# RK1 实时增强版镜像 20261218-1635（定时器线程、实时核不进深度睡眠）

**文档目的**　说明本批相对 `20261218-1147` 在实时性上做了哪两项改动、为什么改、没有改什么、上板怎样确认和对比，以及怎样调整深度睡眠策略。

**适用读者**　烧写和台架测试人员、实时应用开发人员、维护内核与镜像的构建人员。

**主要内容**　本批改动、没有改的、实时性测试台、上板检查、实时性对比测试、调整深度睡眠策略、产物与校验、已完成的检查、构建步骤。

## 1. 本批改动

| 项目 | 1147 | 本批 | 为什么改 |
|---|---|---|---|
| 定时器软中断 | 与其他软中断一样，由中断线程、`ksoftirqd` 或重新打开软中断的任务处理。某个核上有普通任务关闭着软中断时，`ksoftirqd` 不被唤醒，挂起的定时器软中断要等这个任务再次被调度、打开软中断时才处理 | 每个核一个 `ktimers` 线程（SCHED_FIFO 1）专门处理定时器软中断。中断退出时就唤醒它；遇到关闭着软中断的普通任务，通过优先级继承让该任务先运行完那一段，不再等调度器轮到它 | 12-09 实板测试（2102 镜像，内核与 1147 相同）：内核软定时器在 A76 核综合压力下 P99.9 7–13 ms、最大 25 ms，错过 4,245 个周期；同样条件下实时线程只有 19–22 µs |
| 深度睡眠 | 所有核空闲时都可进入 cpu-sleep（关掉核心电源，退出延迟 220 µs） | Cortex-A76 核（CPU 4–7）不进入 cpu-sleep，只用 WFI；Cortex-A55 核不变。由新服务 `rk1-cpuidle.service` 在开机早期按 `/etc/rk1/cpuidle.conf` 设置 | 实板测得从 cpu-sleep 唤醒的第一次延迟 118–131 µs，平时 7–31 µs；MB_DDF 的 1 kHz 扇出在阻止深度睡眠后由 66 µs 降到 7–10 µs（中位数）。A76 核是实时任务应当放置的核 |

**定时器线程**　内核补丁 [0010-rk1-rt-ktimers-thread.patch](kernel/patches/0010-rk1-rt-ktimers-thread.patch) 移植自 PREEMPT_RT 6.1 版补丁队列（`patches-6.1.195-rt75`）中的 4 个补丁：0012 建立定时器线程，0013 只取其中把 `timersd` 改为非静态的一行（5.10 的 rcutorture 没有相应的提升代码），0014 修正 nohz 判断定时器软中断的位置，0015 修正软中断处理期间到期的定时器不唤醒线程的问题。改动集中在 `kernel/softirq.c`，另有 `include/linux/interrupt.h`、`kernel/time/hrtimer.c`、`kernel/time/timer.c`、`kernel/time/tick-sched.c` 各一两行；5.10-rt62 中这些位置的代码与 6.1-rt 相同，逐处核对过。经过定时器软中断的有：timerfd、POSIX 定时器、`setitimer`、普通任务的 `nanosleep`/`clock_nanosleep`、内核里的 `timer_list` 和软 hrtimer。SCHED_FIFO 任务自己的 `clock_nanosleep` 一直在硬中断里唤醒，不受影响。

`ktimers` 的优先级 1 高于所有普通任务，低于其他实时任务和中断线程（默认 50）。依赖 timerfd 或 POSIX 定时器定时的实时程序，如果同一核上有更高优先级的实时任务或繁忙的中断线程，可提高该核 `ktimers` 的优先级，例如 `chrt -f -p 60 $(pgrep -x ktimers/4)`（重启后恢复为 1）。实时程序仍以在 SCHED_FIFO 线程中用 `clock_nanosleep` 定时最为稳妥。

**深度睡眠策略**　`/etc/rk1/cpuidle.conf` 中 `NO_DEEP_SLEEP_CPUS=a76` 表示 Cortex-A76 核不进入退出延迟超过 `DEEP_LATENCY_US`（10 µs）的睡眠状态，其他核保持内核默认。按 CPU 型号而不是编号识别核。代价是这些核空闲时功耗和温度略高，增加多少还没有在实板上测过（第 5 节给出了测量方法）。修改方法见第 6 节。

## 2. 没有改的

| 项目 | 说明 |
|---|---|
| 内核配置、驱动模块、设备树 | 内核配置、`Module.symvers`、22 个驱动模块和 DTB 与 1147 逐字节相同，只有内核程序 `Image` 和 `System.map` 不同（[比对表](kernel/compare.tsv)） |
| 启动方式与内核参数 | 与 1147 相同：不用 initrd，根分区先只读挂载、检查后改为读写，开机即用 performance 调速策略 |
| CPU、DDR、隔离核 | CPU 为 RK3588J 普通模式的工作点，DDR 固定在 2112 MHz，内核命令行没有 `isolcpus=`，`NO_HZ_FULL` 和 `RCU_NOCB_CPU` 未打开 |
| 根分区的软件包 | 按同一份包锁定表重新构建，软件包与 2102 完全相同。逐文件比较，只多了深度睡眠策略的 5 个文件和链接，另有构建日期带来的差异（Java 证书库、`/etc/shadow` 的密码更改日期、软件包数据库）（[比对结果](validation/rootfs-compare-20261208-2102.json)） |
| 引导程序和分区 | DDR loader、U-Boot、开机命令、分区位置和名称与 1147-win1 相同，从以前的批次重新烧写后 `/data` 保留 |

## 3. 实时性测试台

本批内核的版本串是 `#1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC`，与以前各批不同。测量模块按版本串选用，所以要用实时性测试台 1.4.0（[20261218-1635-rtbench1](../20261218-1635-rtbench1/)），旧版本在本批上只能测“实时线程”路径。1.4.0 在软定时器和 timerfd 路径提升 `ktimers`（以前的内核仍提升 `ksoftirqd`），并记录每个睡眠状态在哪些核上被关闭。

## 4. 上板检查

```
uname -v                                   # #1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC
ps -eo pid,cls,rtprio,comm | grep ktimers  # ktimers/0 到 ktimers/7 共 8 个，调度类 FF，优先级 1
systemctl status rk1-cpuidle               # active (exited)，日志中 cpu4–cpu7 为 cpu-sleep ... off
grep . /sys/devices/system/cpu/cpu*/cpuidle/state1/disable   # cpu0–3 为 0，cpu4–7 为 1
grep . /sys/devices/system/cpu/cpu*/cpuidle/state1/usage     # 隔一段时间再看：cpu4–7 不再增加
systemctl --failed                         # 没有失败的服务
```

## 5. 实时性对比测试

1. 同一块板、同样的散热和室温，分别在 1147（或 2102）和本批上用测试台 1.4.0 跑“标准”计划。
2. **定时器线程**：看“内核软定时器”和“实时线程 · timerfd”两条路径在综合压力、间歇突发下 A76 核的 P99.9、最大值和错过的周期。预计从毫秒级降到与“实时线程”路径接近，“内核软定时器在压力下的表现”一条结论不再出现。
3. **深度睡眠**：标准计划的周期是 1000 µs，CPU 两次唤醒之间本来就不会进入 cpu-sleep，看不出差别。在计划中加入 2000 µs 或更长的周期再测：1147 上 A76 核“空载”会有从深度睡眠唤醒的样本，本批没有。也可以把 MB_DDF 的 `mbddf_perf` 绑定到 CPU 4–7 运行（例如 `taskset -c 4-7`），比较两版镜像的 1 kHz 扇出延迟。
4. **功耗和温度**：两版镜像各空载 10 分钟后读 `cat /sys/class/thermal/thermal_zone*/temp`，比较 `bigcore0-thermal`、`bigcore1-thermal`；有条件时测整板电流。如果升温不可接受，可按第 6 节把 `NO_DEEP_SLEEP_CPUS` 改为 `none`，改由程序运行期间阻止深度睡眠。

## 6. 调整深度睡眠策略

编辑 `/etc/rk1/cpuidle.conf` 后执行 `systemctl restart rk1-cpuidle`，立即生效，重启后保持：

| 写法 | 含义 |
|---|---|
| `NO_DEEP_SLEEP_CPUS=a76` | 默认。CPU 4–7 不进入深度睡眠 |
| `NO_DEEP_SLEEP_CPUS=all` | 所有核都不进入深度睡眠 |
| `NO_DEEP_SLEEP_CPUS=none` | 恢复内核默认，所有核都可进入深度睡眠 |
| `NO_DEEP_SLEEP_CPUS=0,4-7` | 列出的核不进入深度睡眠，可与 `a55`、`a76` 混写 |

写错时服务报错退出，不改变任何核的设置（`systemctl status rk1-cpuidle` 可看到原因）。

程序也可以只在自己运行期间阻止所有核进入深度睡眠：打开 `/dev/cpu_dma_latency`，写入 32 位整数 0，并保持文件打开，程序退出时自动恢复（需要 root 权限）：

```c
int fd = open("/dev/cpu_dma_latency", O_WRONLY | O_CLOEXEC);
int32_t zero = 0;
write(fd, &zero, sizeof zero);   /* 程序退出或 close(fd) 前一直有效 */
```

## 7. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。72,413,380 字节，SHA-256 `222c7453581fd33e227d49a1dc526ebc810ea483e4b748cf41ad2bab7e0789f3` |
| Windows 烧写包 | [20261218-1635-win1](../20261218-1635-win1/)。`update.img` 的 SHA-256 为 `31cbcebe3da54c53c62725ad0e98c47074b4a36a756a10aa9938597541ce2303`，ZIP 为 `dee4d2957d75c75472dd0f391e9299cf8ad5629dd079d63f1c3d4c27a0c13354`。[核对记录](../20261218-1635-win1/verification.json) |
| `kernel/` | 补丁 0001–0010、`rt.fragment`、`rebuild.sh`、内核配置、DTB、[与 1147 的比对](kernel/compare.tsv)、编译日志和接口表核对日志 |
| `rootfs/` | 根文件系统的包锁定表、RPM、can-utils 源码与构建结果、各阶段的记录和压缩映像 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动。与 1147 相比：`inside.sh` 安装并启用深度睡眠策略服务，新增 `rk1-cpuidle`、`cpuidle.conf` 和测试 `cpuidle-test.py` |
| `validation/` | 整盘回读、根分区比对、深度睡眠脚本测试、五个 QEMU 模拟测试、定时器线程的对比测试（`ktimers-qemu/`）和调试内核测试（`debug-kernel/`） |

## 8. 已完成的检查

| 检查 | 结果 |
|---|---|
| 内核 | 用补丁 0001–0010 编译，涉及文件没有编译警告；配置、模块、`Module.symvers`、DTB 与 1147 相同（[比对表](kernel/compare.tsv)）；`rebuild.sh` 检查编译出的内核含 `ktimers` 线程；接口表核对（`validate_evb7_stage1.py`）通过 |
| 定时器线程对比（QEMU） | 同一个根分区、4 个虚拟核，分别用 1147 与本批的内核运行测试台的空载和综合压力工况。空载时两版内核三条路径相同。综合压力下，1147 的内核软定时器和 timerfd P99.9 为 12.3 ms，timerfd 错过约 2.5 万个周期，是同一条件下“实时线程”路径的 4 倍；本批两条路径与“实时线程”路径相同（P99.9 1.2–3.5 ms，错过的周期与“实时线程”路径相同量级）。QEMU 的绝对数值由模拟器决定，没有参考意义，只看三条路径之间的关系（[逐项结果](validation/ktimers-qemu/summary.txt)） |
| 调试内核（QEMU，只用于测试，不交付） | 在本批内核上打开锁顺序检查（lockdep）、原子上下文中睡眠检查、抢占计数检查和定时器对象检查，编译测试用内核，在 QEMU 中启动本批根分区，空载、综合压力、间歇突发下各运行 timerfd 与“实时线程”路径 60 秒：没有任何锁、睡眠或定时器报告，lockdep 全程有效（检查过的锁依赖链由 109,550 增至 129,071）。用同样配置编译 1147 的内核做对照：综合压力和间歇突发下 timerfd 的 P99.9 为 32.8 ms 和 59.4 ms，本批都是 3.5 ms；空载时两者都约有一半周期被跳过，这是调试选项在模拟器中的开销，与补丁无关（[本批](validation/debug-kernel/result.json) · [对照](validation/debug-kernel/old-kernel-result.json)） |
| 深度睡眠脚本 | 在模拟的 RK1 sysfs（4 个 A55 + 4 个 A76，WFI 与 cpu-sleep）上测试 12 种配置：默认、`all`、`none`、编号与范围、型号与编号混写、前导零、不存在的核、错误写法、反向范围、错误门限、高门限；写错时不改动任何核，WFI 从不被关闭（[结果](validation/cpuidle-test.json)）。QEMU 的 PSCI 模拟不支持带睡眠状态的设备树（加上 cpu-sleep 后虚拟机在控制台初始化后停住），实际 sysfs 上的效果需在实板上按第 4 节确认 |
| 根分区 | 构建自检确认服务、脚本、配置和启用链接都在；与 2102 逐文件比较只有第 2 节所列差异 |
| 整盘回读 | GPT 与以前各批的分区位置相同；启动分区只有 `Image`、DTB、`extlinux.conf`；内核嵌入配置、22 个模块和 110 个原理图球位全部通过（[回读记录](validation/readback.json)） |
| Windows 包 | DDR loader、U-Boot、FIT 各组件、开机命令、分区位置和名称与 1147-win1 相同 |
| 模拟启动（QEMU） | 五项全部通过，都不用 initrd 启动：首次设置密码和两次启动无失败服务；实时任务推送压力测试无内核错误；`/data` 的建立、保留、重新烧写后恢复和拒绝覆盖他用数据；调试网口地址与 SSH 规则；断电、文件系统错误标记和时钟落后时的根分区检查 |

**调试内核发现的已有问题**　对照用的 1147 调试内核在关机时报告了一处锁顺序问题：内存控制组的内核对象记账中，`obj_cgroup_release` 持有 `css_set_lock` 再取每核缓存锁 `memcg_stock`，`refill_obj_stock` 则按相反顺序取这两个锁（[日志](validation/debug-kernel/old-kernel-serial.log.xz)）。这段代码与定时器补丁无关，本批内核中相同，只是这次运行没有走到。PREEMPT_RT 上这两个锁都会睡眠，同一个核上的两个任务交错时可能互相等待，概率很低，多在停止服务、关机等大量释放对象的时候。需要时另出一批处理：移植新版 RT 内核对内存控制组记账的修正，或加内核参数 `cgroup.memory=nokmem` 关闭内核对象记账。

实板上尚需确认：第 4 节的检查，第 5 节的对比测试和温度。

## 9. 构建步骤

与 [20261218-1147 说明第 9 节](../20261218-1147/README.md)相同，换用本批的构建号 `20261218-1635`、`kernel/` 中的补丁 0001–0010、`rt.fragment`、`rebuild.sh` 和本批的 `sbc-rk1.patch`，不同之处：

1. 根文件系统按 verify、userspace、finalize 三个阶段重新构建（深度睡眠策略服务在 userspace 阶段安装）。
2. 内核时间戳固定为 `2026-12-18 03:35:00 UTC`，重新编译得到相同的内核版本串，测试台 1.4.0 的测量模块可以加载。

```
JOBS=12 bash deliverables/rk1-oe2203sp3-rt62/20261218-1635/kernel/rebuild.sh tmp/rk1-20261218-1635/kernel-build
python3 openeuler-sbc-sig/scripts/configs/rk1/cpuidle-test.py
```
