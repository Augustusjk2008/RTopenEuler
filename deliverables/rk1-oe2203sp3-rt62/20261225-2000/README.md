# RK1 镜像 20261225-2000（内核 -O2 与跳转标签、错开时钟节拍、线性映射用大块、实时线程不限时）

**文档目的**　说明本批相对 `20261222-0355` 改了什么、为什么改、没有改什么、上板怎样确认，以及已经做过的检查。

**适用读者**　烧写和台架测试人员、编写实时应用和内核驱动的开发人员、维护内核与镜像的构建人员。

**主要内容**　本批改动、没有改的、上板检查、产物和校验、已完成的检查、构建步骤。

## 1. 本批改动

四项改动都是为了让实时线程醒来后更快开始运行：1.1 改内核程序，1.2 和 1.3 改内核参数，1.4 改系统设置。

### 1.1 内核用 -O2 编译，并启用跳转标签

`kernel/TUNING` 为 `o2 jump-label`，`rebuild.sh` 据此加入 `kernel/tuning/o2.cfg` 和 `kernel/tuning/jump-label.cfg`，构建时间改为 `2026-12-25 07:00:00 UTC`。`uname -v` 为 `#1+o2+jump-label SMP PREEMPT_RT 2026-12-25 07:00:00 UTC`。内核配置只有下面四行与 0355 不同：

| 配置 | 作用 |
|---|---|
| `CONFIG_CC_OPTIMIZE_FOR_PERFORMANCE=y`（原为 `CONFIG_CC_OPTIMIZE_FOR_SIZE`） | 按速度优化（-O2），不再按代码长度优化（-Os） |
| `CONFIG_JUMP_LABEL=y` | 跟踪点、调度器和网络中的开关（static key）改写在代码里，不再每次读内存判断 |
| `CONFIG_ARM64_USE_LSE_ATOMICS=y`、`CONFIG_ARM64_LSE_ATOMICS=y` | 随 `JUMP_LABEL` 自动打开：原子操作在支持的核上用 LSE 原子指令（RK3588 的 A76 和 A55 都支持），不再用 LL/SC 循环 |

在 QEMU 中按指令计数比较两版内核（每条指令计 1 ns，只表示执行了多少条指令，不是芯片上的时间）：

| 操作（1 个核） | 0355 内核 | 本批内核 | 变化 |
|---|---|---|---|
| 唤醒忙碌核上的线程，不在时钟节拍时刻（中位数） | 5,776 | 4,144 | −28% |
| 同上，正好遇上时钟节拍 | 9,264 | 6,592 | −29% |
| 系统调用 `getppid()` | 433 | 370 | −15% |
| 两个线程经管道各切换一次 | 17,077 | 13,821 | −19% |
| 向本机发送并收回一条 64 字节 UDP 报文 | 15,980 | 12,173 | −24% |

代价：`Image` 由 26,444,288 字节增大到 29,946,368 字节（多 3.5 MB），44 MiB 的启动分区仍剩 15.3 MB。

**外部驱动必须重新编译。** 跳转标签改变了内核结构体的布局，原子操作的代码也变了。为以前的内核编译的模块仍能加载（`vermagic` 相同，`CONFIG_MODVERSIONS` 关闭），但会破坏内存。外部驱动用 [20261225-2000-modkit1](../20261225-2000-modkit1/) 重新编译；实时性测试台用 1.5.1（[20261225-2000-rtbench1](../20261225-2000-rtbench1/)），其中有本内核的测量模块。

### 1.2 错开各核的时钟节拍（`skew_tick=1`）

以前 8 个核的 1 ms 时钟节拍都在整毫秒到期。按绝对时间调用 `clock_nanosleep()` 的周期线程大多也在整毫秒醒来，这时它所在的核要先处理时钟节拍（调度统计、RCU、定时器），线程随后才开始运行。`skew_tick=1` 让第 n 号核的节拍在整毫秒后 n × 62.5 µs 到期，8 个核分布在半毫秒内；0 号核仍在整毫秒。

在 QEMU 中（8 个核，按指令计数），在整毫秒唤醒一个线程：

| | 0 号核 | 1–7 号核 |
|---|---|---|
| 不加 `skew_tick` | 6,704 | 6,608–6,704 |
| `skew_tick=1` | 6,704 | 4,320 |

在整毫秒醒来的周期线程放在 1–7 号核上受益最多。在 0 号核上，或者醒来时刻正好是所在核的节拍时刻（整毫秒后 n × 62.5 µs），与以前相同。

### 1.3 线性映射用大块（`rodata=on`）

内核通过“线性映射”访问全部内存。以前各批用默认的 `rodata=full`：模块的代码和常量在线性映射中的第二个地址也设为只读，为此整个线性映射只能用 4 KiB 的页，内存访问多时查页表的次数多。`rodata=on` 不保护这个第二地址，线性映射可以用 2 MiB 和 1 GiB 的块。

在 2 GiB 内存的虚拟机中查看页表，并用内核的崩溃测试（LKDTM）检查保护：

| | `rodata=full`（以前的默认值） | `rodata=on`（本批） |
|---|---|---|
| 线性映射 | 2,076,672 KiB 为 4 KiB 页，20 MiB 为 2 MiB 块 | 1024 MiB 为 1 GiB 块，1022 MiB 为 2 MiB 块，4 KiB 页只有 512 KiB |
| 写内核代码和常量（本身地址和线性映射） | 拒绝 | 拒绝 |
| 写模块代码和常量（本身地址） | 拒绝 | 拒绝 |
| 写模块代码和常量（线性映射中的第二地址） | 拒绝 | **允许** |
| LKDTM：写只读数据、写 `ro_after_init` 数据、写内核代码，执行数据、栈、kmalloc、vmalloc、只读数据、用户内存和空指针处的代码 | 10 项都被拦下 | 10 项都被拦下 |

允许的一项只有内核代码（例如有缺陷的驱动）才会用到。

`skew_tick=1` 和 `rodata=on` 加在设备树的 `/chosen/bootargs` 中（补丁 `0012-rk1-rt-tick-skew-block-mappings.patch`），`rk1_pack.py` 把它们复制到 `extlinux.conf`，并在打包时检查两处都有。完整的命令行：

```
console=ttyS2,1500000n8 ro root=/dev/mmcblk0p2 rootfstype=ext4 init=/sbin/init rootwait cpufreq.default_governor=performance cgroup.memory=nokmem skew_tick=1 rodata=on
```

### 1.4 实时线程不再受时间限制（`kernel.sched_rt_runtime_us = -1`）

内核默认只允许实时线程（SCHED_FIFO、SCHED_RR）每秒使用 0.95 秒（`kernel.sched_rt_runtime_us = 950000`）。为执行这个限制，内核每秒运行一次带宽定时器，逐个查看所有核的运行队列，在这一刻醒来的实时线程晚开始。在 RK1 的一次实测中，内存压力下最坏的 25 个样本中有 14 个落在每秒的同一个毫秒，即带宽定时器运行的时刻；不计这些样本，A55 核的最坏值由 89 µs 降到约 79 µs。

本批根分区带 `/etc/sysctl.d/90-rk1-rt.conf`，每次开机由 `systemd-sysctl.service` 设为 -1：不再限制，定时器不再运行。烧写后不需要再做设置。`rk1_pack.py` 检查该文件只设置这一项。

**应用必须注意：** 没有限制之后，一个从不睡眠的实时线程会一直占着它的核，这个核上的普通程序和内核线程都不再运行，系统可能卡住，只能复位。内核线程中也有处理定时器的 `ktimers`（SCHED_FIFO 1）：在这个核上排队的定时器（`timeout`、`alarm()`、timerfd、普通线程的 `nanosleep` 等，设定时线程在哪个核上就排在哪个核上）也不再到期。每个实时循环在每个周期都必须睡眠或阻塞；看门狗要运行在别的核上。镜像本身不带看门狗。综合工程模板（`rk1-oe2203-k510-windows-fulltpl3`）的看门狗运行在别的核上。在本镜像的 QEMU 测试中让模板的实时线程 `rt-control` 进入死循环：它占满了所在的核，测量用的一个普通进程最长约 2.4 秒没有得到运行；看门狗在 2 秒没有进展后结束整个程序（退出码 3），之后再启动一切正常。

调试可能陷入死循环的程序时，可以临时恢复限制（重启后失效）：

```bash
sysctl -w kernel.sched_rt_runtime_us=950000     # 恢复内核默认值，到下次开机为止
sysctl -p /etc/sysctl.d/90-rk1-rt.conf          # 改回 -1
```

### 1.5 构建脚本与 QEMU 测试

- 新增 QEMU 测试 `qemu-rt-settings`：以板上的命令行启动 8 个核的发布根分区，检查开机后的设置和各核节拍时刻；一个 SCHED_FIFO 线程不睡眠地运行 3.2 秒，在本批的设置下内核既不运行带宽定时器、也不停下这个线程；改回内核默认值再运行一次，两件事都发生，说明测试分得出来。
- `qemu-userspace` 在两次启动后都检查以上设置；`qemu-rt-push`（`init=/bin/bash`，不运行 systemd）自己设为 -1 后再做推送压力测试。
- 所有 QEMU 测试改用 `cortex-a76` 处理器模型，它和板子一样有 LSE 原子指令。
- `tools/build_rk1_batch.sh` 的 `qemu` 步骤运行六项测试，默认一次只运行一个虚拟机（`QEMU_JOBS=N` 可同时运行 N 个）。

### 1.6 配套的包

| 包 | 内容 |
|---|---|
| [20261225-2000-win1](../20261225-2000-win1/) | 本批的 Windows 烧写包 |
| [20261225-2000-modkit1](../20261225-2000-modkit1/) | 本批内核的驱动模块编译包 |
| [20261225-2000-rtbench1](../20261225-2000-rtbench1/) | 实时性测试台 1.5.1，含本批内核的测量模块 |
| [20261225-2000-mbddf1](../20261225-2000-mbddf1/) | MB_DDF 1.2.1：Topic 的写锁带优先级继承 |
| `rk1-oe2203-k510-windows-v3`、`rk1-oe2203-k510-windows-fulltpl3` | Windows 开发包和综合工程模板，含 MB_DDF 1.2.1 |

## 2. 没有改的

| 项目 | 说明 |
|---|---|
| 内核源码 | 补丁 0001–0011 不变；新增的 0012 只改设备树中的启动参数 |
| 软件包 | 7 张锁定表与 0355 相同（[锁定表变化](validation/locks-vs-20261222-0355.diff)），172 个软件包 |
| 根分区的其他内容 | 13,275 个路径中有 31 个与 0355 不同：22 个内核模块、新增的 `/etc/sysctl.d/90-rk1-rt.conf`，以及每次构建都会变的软件包数据库、dnf 历史、Java 证书库、`/etc/shadow` 和 `/etc/shadow-`（[比对记录](validation/compare-20261222-0355.json)） |
| 启动、CPU、DDR、分区 | 不用 initrd，根分区先只读挂载；CPU 为 RK3588J 普通模式，DDR 固定 2112 MHz，A76 核默认不进入深度睡眠；`ktimers` 线程和 `cgroup.memory=nokmem` 照旧。DDR loader、U-Boot、分区位置、长度和名称与 20261222-0355-win1 相同，重新升级后 `/data` 保留 |

## 3. 上板检查

```
uname -v                                    # #1+o2+jump-label SMP PREEMPT_RT 2026-12-25 07:00:00 UTC
cat /proc/cmdline                           # 末尾为 cgroup.memory=nokmem skew_tick=1 rodata=on
cat /proc/sys/kernel/sched_rt_runtime_us    # -1
for c in 0 1 7; do taskset -c $c awk -v c=$c '/^cpu: /{n=$2} /tick_sched_timer/ && n==c {getline; split($4,a,"-"); print "CPU" c, a[1] % 1000000, "ns"}' /proc/timer_list; done
                                            # CPU0 0 ns，CPU1 62500 ns，CPU7 437500 ns
dmesg | grep -i "RT throttling"             # 没有输出
lsblk -o NAME,SIZE,PARTLABEL /dev/mmcblk0   # p2 rootfs 509M，p4 data 仍在
systemctl --failed                          # 没有失败的服务
```

以前各批在板上测得的延迟不适用于本内核，要用实时性测试台 1.5.1 重新测量。外部驱动用 `20261225-2000-modkit1` 重新编译后再装。[20261218-2036 说明](../20261218-2036/README.md)第 4 节、[1635 说明](../20261218-1635/README.md)第 4、5 节和 [1928 说明](../20261218-1928/README.md)第 3 节的检查同样适用于本批。

## 4. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。74,124,644 字节，SHA-256 `3c09c0fb0af64abf4a486a4ee3252138649ee5451624ad07227f894f4d3245ca` |
| Windows 烧写包 | [20261225-2000-win1](../20261225-2000-win1/)。`update.img` 的 SHA-256 为 `1ad14594c458b9c1dbcd329d1c7560ac3408447512c0e7098fe5b0c6876a9215`，ZIP 为 `5121d5ea170bba6089c3726d6308fc1a21a49a01c52cfb52a8cde355a11ef865`。[核对记录](../20261225-2000-win1/verification.json) |
| 驱动模块编译包 | [20261225-2000-modkit1](../20261225-2000-modkit1/)，`rk1-module-kit-5.10.0-rk1-rt62-20261225-0700-o2-jump-label.tar.xz`，SHA-256 `545d75f5d82acc6afdf585e6a3ed1cdf4967721e535253deb6d7fb70ea258664` |
| `kernel/` | 补丁 0001–0012、`rt.fragment`、调优选项 `tuning/`、本批的选择 `TUNING`（`o2 jump-label`）、`rebuild.sh`、内核配置、DTB、[与 0355 的比对](kernel/compare.tsv)、DTB 差异、编译日志 |
| `rootfs/` | 软件包锁定表、各阶段记录和 can-utils |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动。与 0355 相比：新增 `configs/rk1/rt-sysctl.conf`（即 `90-rk1-rt.conf`），`configs/rk1/inside.sh` 安装它；`rk1_pack.py` 检查 `skew_tick=1`、`rodata=on` 和该文件；新增 `configs/rk1/qemu-rt-settings.py`；`qemu-userspace.py` 检查实时设置并定义处理器模型，`qemu-rt-push.py`、`qemu-data-partition.py`、`qemu-debug-port.py`、`qemu-root-fsck.py` 使用它 |
| `validation/` | 锁定表变化、整盘回读、与 0355 的比对、六个 QEMU 测试、驱动模块编译包的位置、构建汇总 `build-summary.json`；`kernel-tests/` 为第 5 节的内核检查记录，`kernel-tests/src/` 是所用的程序和脚本（`$REPO` 表示仓库根目录） |

## 5. 已完成的检查

下列检查都在构建电脑上和 QEMU 中完成；QEMU 中的时间没有参考意义，所以比较的是指令数。

| 检查 | 结果 |
|---|---|
| 软件包锁定表 | 按冻结的 SP3 索引重新求解，7 张表与 0355 相同 |
| 内核 | 用 `rebuild.sh` 编译，接口表核对通过。在另一份源码树和输出目录中再编译一次，`Image`、配置、`System.map`、`Module.symvers`、`vmlinux`、DTB 和 22 个模块逐字节相同（[记录](validation/kernel-tests/second-build.txt)） |
| 编译告警 | 打开内核默认关闭的数据流告警，-Os 和 -O2 各完整编译一次：-O2 多出 15 种。4 种出自 `atomic_lse.h`：LSE 的比较交换内联汇编把 1、2、4 字节的对象声明为 8 字节的内存操作数，编译器因此认为汇编可能读写相邻的字节，只会更保守；按对象的实际长度改写后再编译，约 54,000 个函数中只有 29 个改变了寄存器的分配，没有改变执行的操作，所以不修改。其余 11 种是“可能未初始化”，涉及 6 处代码，逐处对照源码：4 处的变量只在已赋值的同一条件下使用（`mem_cgroup_iter`、ubifs `do_rename`、vxlan、SCMI `version_get`）；ext4 `ext4_zeroout_es` 读取了未赋值的字段，但长度为 0 时不使用它们；`mte.c` 的一处只在带 MTE 的处理器上可达，RK3588 没有 MTE。这 6 处代码在 -Os 下相同，只是编译器没有报告（[记录](validation/kernel-tests/compiler-warnings.txt)） |
| 根分区 | 172 个软件包；509 MiB，已用 342 MiB、剩余 167 MiB |
| 整盘回读 | 启动分区只有 `Image`、DTB、`extlinux.conf`，与内核构建一致；内核嵌入配置、22 个模块的 `vermagic` 和 110 个原理图球位通过；分区位置和长度与 0355 相同（[回读记录](validation/readback.json)） |
| Windows 包 | DDR loader、U-Boot（含 ATF、OP-TEE 和 U-Boot 的设备树）、`package-file`、U-Boot 启动命令、分区位置和名称与 20261222-0355-win1 相同；只有 `boot.img`、`parameter.txt` 和 `rootfs.img` 不同 |
| 模拟启动（QEMU） | 六项全部通过：首次设置密码、两次启动无失败服务且实时设置正确；实时任务推送压力测试无内核错误；实时设置（见下一行）；`/data` 的建立、保留、重新升级后恢复和拒绝覆盖他用数据；调试网口；根分区检查（[结果](validation/qemu/)） |
| 实时设置（QEMU，8 个核） | 开机后为 -1；各核节拍在整毫秒后 0、62,500、125,000……437,500 ns。SCHED_FIFO 线程不睡眠地运行 3.2 秒：设为 -1 时带宽定时器运行 0 次，线程没有被停下；改为 950000 时定时器运行 3 次，线程被停下 2 次、各约 50 ms，内核记录 `RT throttling activated`（[结果](validation/qemu/qemu-rt-settings.json)） |
| 指令数 | 见 1.1、1.2 节（[记录](validation/kernel-tests/instruction-counts.txt)） |
| 内存保护 | 见 1.3 节（[记录](validation/kernel-tests/memory-protection.txt)） |
| 内核自带的测试模块（QEMU，两版内核对比） | 两版结果相同。32 个测试模块中 30 个全部通过（位操作、位图、哈希、字符串、排序、XArray、IDA、红黑树、CRC32、64 位原子操作、static key、ww_mutex 等）；`test_meminit`（本批 69 项、0355 内核 70 项，共 130 项）和 `test_stackinit`（23 项和 22 项）在两版上都有失败项，原因是内核没有打开自动初始化内存和栈变量的选项。锁压力测试 9 种都成功；密码算法按已知结果核对全部正确（[记录](validation/kernel-tests/kernel-test-modules.txt)） |
| 内核自测程序（`tools/testing/selftests`，QEMU） | 87 个测试程序（每个最多 60 秒）：70 个通过，7 个跳过，5 个失败（`ipc/msgque`、`mincore`、`ptrace/vmaccess`、`vm/map_hugetlb`、`vm/on-fault-limit`），5 个在 60 秒内没有结束（`dnotify_test`、`pidfd_test`、`rseq/basic_percpu_ops_test`、`timers/nsleep-lat`、`timers/set-timer-lat`）。这 10 个在 0355 的内核上逐个重做，退出码完全相同，与本批的改动无关。多核同时切换并收到信号时，FPSIMD 寄存器没有出现不一致；运行中没有内核错误（[记录](validation/kernel-tests/selftests.txt)） |
| 检查内核（QEMU） | 本批内核加上锁顺序检查（lockdep）、原子上下文中睡眠检查、抢占计数检查、定时器/工作/RCU 对象检查和内存分配器检查（`src/checker/dbg.cfg`），用本批根分区分四次运行。开机自测（64 位原子操作、CRC32、69 种密码算法）全部通过；MB_DDF 1.2.1 写锁压力、随机结束进程和 25 项功能测试，RTBench 1.5.1 的 12 个工况，一个不睡眠地运行 3 秒的 SCHED_FIFO 线程，6 种锁的压力测试（同时让 CPU 不断下线、上线），200 个内存控制组的建立、使用和删除（内核对象记账为 0），逐个加载、卸载全部驱动：检查器没有任何报告，最后 lockdep 仍处于开启状态。内核自带的 RCU 压力测试和 ww_mutex 锁压力测试模块在这份 5.10-rt 源码中本身有缺陷（前者的读者嵌套方式在 PREEMPT_RT 上不允许，后者在解锁之前就结束了加锁上下文），运行时内核报错并停止，这两项不作结论。第一次运行中，`timeout 3` 结束不了在 CPU 2 上不睡眠的 SCHED_FIFO 50 循环：它的定时器排在 CPU 2 上，而 CPU 2 的 `ktimers` 得不到运行（见 1.4 节）（[记录](validation/kernel-tests/checker-kernel.txt)） |
| 驱动 | 在 QEMU 中用本批镜像逐个加载、卸载 22 个模块，没有内核错误；用编译包编译的示例模块 `rk1_hello` 加载成功，显示的内核为 `#1+o2+jump-label SMP PREEMPT_RT 2026-12-25 07:00:00 UTC`（[记录](validation/kernel-tests/drivers-and-kit.txt)） |
| 驱动模块编译包 | 解开后设为只读，用它编译的 `rk1_hello` 和实时性测试台测量模块与完整内核构建树的结果逐字节相同，测量模块与测试台 1.5.1 随附的相同（[记录](validation/modkit.json)） |

MB_DDF 1.2.1、实时性测试台 1.5.1 和 Windows 包在本镜像上的检查见各自目录。实板上尚需完成第 3 节的检查和延迟测量。

## 6. 构建步骤

```bash
bash tools/build_rk1_batch.sh --from 20261222-0355 --id 20261225-2000 --tuning "o2 jump-label" prepare
# 在 deliverables/rk1-oe2203sp3-rt62/20261225-2000/kernel/ 中加入 patches/0012-rk1-rt-tick-skew-block-mappings.patch，
# 并把 rebuild.sh 中的 KBUILD_BUILD_TIMESTAMP 改为 '2026-12-25 07:00:00 UTC'
JOBS=12 bash tools/build_rk1_batch.sh --from 20261222-0355 --id 20261225-2000
```

`openeuler-sbc-sig` 须是上游 `521f1ae` 加本批的 `sbc-rk1.patch`。各步日志在 `tmp/rk1-20261225-2000/logs/`。
