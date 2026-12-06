# RK1 RK3588J 普通模式调频版镜像 20261206-2344（修正开机崩溃）

**文档目的**　说明 `20261206-2053` 在实板上开机崩溃的原因、本批的两处内核修正、上板怎样确认，以及怎样重建。

**适用读者**　烧写和台架测试人员、编写实时应用的工程师、维护内核和根文件系统的构建人员。

**所属部门（项目分工）**　内核与实时移植组维护内核配置和实时补丁，系统集成与验收组负责实板验证和温升测试。

**主要内容**　2053 的实板日志分析、实时调度推送问题、本批改动、上板检查、已烧 2053 的板子怎样处理、产物与校验、后续事项和构建步骤。

> **不要使用 20261206-2053。** 该批在实板上每次开机都会崩溃。

> **2026-12-07 已由 [20261207-0118](../20261207-0118/README.md) 取代。** 本批在实板上验证正常（无内核错误，调频 1296/1608/1608 MHz）。新批次只增加 /data 分区（eMMC 剩余约 28 GB），内核相同。

## 1. 2053 的实板结果

2053 的设备树改动在实板上按预期生效：温度传感器读到 25 °C，三组 CPU 的 RK3588J 频率表都已加载（`avs=0`、`EM: created perf domain`，没有 `no supported OPPs`）。调频一启用，内核在启动的初始内存文件系统阶段崩溃：

```
BUG: scheduling while atomic: (direxec)/234/0x00010001
  rt_spin_lock ← cpufreq_acct_update_power ← account_system_time ← account_process_tick ← tick_sched_timer
kernel BUG at source/kernel/locking/rtmutex.c:1332!
Kernel panic - not syncing: Oops - BUG: Fatal exception in interrupt
```

原因是内核配置 `CONFIG_CPU_FREQ_TIMES=y`（来自 `openeuler_rk3588_defconfig`）。这是 Android 的按任务调频时间统计（`/proc/<pid>/time_in_state`），它在每个时钟中断里用普通自旋锁（`spinlock_t`）累计时间。实时内核把 `spinlock_t` 换成会睡眠的互斥锁，硬中断里不能使用，多核同时争用时就会出错并崩溃。调频不可用时这段代码直接返回，所以 0237 到 1855 各批都没有触发；2053 让调频真正生效后才暴露出来。openEuler 不使用这项统计，本批将其关闭。

## 2. 实时调度推送问题（自最初版本起就存在）

本批模拟启动时日志中出现 `kernel BUG at kernel/sched/sched.h:2252`，调用链为 `irq_work/1 → rto_push_irq_work_func → push_rt_task → double_lock_balance`。查原有模拟日志，0343 也出现过同样的错误，只是当时的测试没有检查内核错误。

- **机制。** 实时任务多于可用核时，空闲下来的核通过 `rto_push_work` 请求繁忙的核把排队的实时任务推过来。本项目移植的 openEuler 实时补丁把未标记 `IRQ_WORK_HARD_IRQ` 的 irq_work 改到每核的 `irq_work/N` 线程中、开着中断执行，而推送逻辑要求在硬中断中运行，否则 `double_lock_balance()` 触发 BUG_ON，或出现自旋锁重入导致卡死。
- **来源。** 上游 5.10-rt17 在 `kernel/sched/topology.c` 给 `rto_push_work` 加了 HARD 标记。openEuler 打包进 kernel-rt 5.10.0-60.18.0.rt62.52 源码包的第二份补丁（`…rt62_openeuler_defconfig.patch`）没有这一处，它后来的版本（`rt-patches/openeuler-rt62-defconfig.patch`，2023-03-07）补上了，两版之间除配置外的代码差异只有这一行。本项目当初按源码包移植，所以缺了这处修正。
- **复现。** 新增的 `qemu-rt-push.py` 在模拟机中让轮转实时任务多于 CPU 且结束时间错开。未加修正的内核在该测试中出现 `kernel BUG at …/sched.h:2252`，另一次在开机阶段出现 `BUG: spinlock recursion on CPU#3, irq_work/3` 后卡死。加上修正后，连续 30 轮压力测试和两次开机都没有任何内核错误。
- **影响。** 实板上以往的开机日志没有出现过，但这是时序相关的问题，实时任务较多时可能出现内核 BUG 或卡死，修正是必要的。

修正为内核补丁 `0006-rk1-rt-rto-push-work-hard-irq.patch`，一行代码，与上游和 openEuler 后续版本相同。

## 3. 与 20261206-2053 的差别

| 项目 | 本批做法 |
|---|---|
| 内核配置 | 关闭 `CONFIG_CPU_FREQ_TIMES`，其余配置不变。`rebuild.sh` 编译后检查这一项 |
| 内核补丁 | 新增 `0006`：`rto_push_work` 以 `IRQ_WORK_INIT_HARD` 初始化 |
| 设备树 | 与 2053 逐字节相同（RK3588J 普通模式，A55 最高 1296 MHz，A76 最高 1608 MHz，不含超频档；温度传感器启用） |
| 驱动模块 | 22 个中 4 个随 `task_struct` 布局变化重新生成，`Module.symvers` 不变 |
| 根分区 | 包清单、启用的服务、频率策略配置与 2053 相同；initrd 逐字节相同 |
| 测试 | `qemu-userspace.py` 改为日志中出现任何内核错误（BUG、Oops、内核 WARNING、panic、RCU 停顿）即判失败；新增 `qemu-rt-push.py` 实时推送压力测试 |

内核编译时间为 `2026-12-06 09:54:00 UTC`（`uname -v` 可见）。

## 4. 上板检查

1. 开机后内核日志没有错误：`dmesg | grep -E 'BUG|Oops|WARNING|Call trace'` 应无输出。
2. 调频与温度：

   ```
   systemctl status rk1-cpufreq
   cat /sys/devices/system/cpu/cpufreq/policy*/scaling_cur_freq
   for z in /sys/class/thermal/thermal_zone*; do echo "$(cat $z/type): $(cat $z/temp)"; done
   cat /sys/kernel/debug/regulator/regulator_summary | grep -E 'vdd_cpu|vdd_ddr|vdd_log'
   ```

   预期当前频率依次为 1296000、1608000、1608000；各热区显示温度；满频时 `vdd_cpu_lit_s0` 约 775 mV，大核两路约 787.5 mV。
3. 重跑 bash 循环：cpu0 约 8.2 秒，cpu4、cpu6 约 1.8 秒。
4. 温升：8 个核心同时满载 10 分钟以上，记录各热区温度。
5. 实时：用 cyclictest 多线程测延迟，测试期间和结束后再查一次第 1 项。

若出现死机或不稳定，把 `/etc/rk1/cpufreq.conf` 两项上限都改为 `816000` 后执行 `systemctl restart rk1-cpufreq`；开机即出问题时，见第 5 节在启动参数中加 `cpufreq.off=1`。

## 5. 已烧 2053 的板子

用本批 [20261206-2344-win1](../20261206-2344-win1/) 的 `update.img` 重新升级即可（需进入 Loader 或 Maskrom 模式）。需要先让 2053 开起来时，按 [20261205-0343 说明第 3 节](../20261205-0343/README.md)的方法在 U-Boot 命令行手动启动，把 `bootargs` 换成：

```
setenv bootargs console=ttyS2,1500000n8 rw root=/dev/mmcblk0p2 rootfstype=ext4 rootwait cpufreq.off=1
```

`cpufreq.off=1` 关闭调频，CPU 停在 816 MHz，不会触发第 1 节的崩溃。

## 6. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。82,993,548 字节，SHA-256 `bddc4305ae4d0a7976e6cd2e6c83977612a9d74a08202ccdfaad9d1e6c63b24f`。 |
| Windows 烧写包 | [20261206-2344-win1](../20261206-2344-win1/)。`update.img` 的 SHA-256 为 `c778a8816a8d8790b97f2d26ce16777ce94665b949edb657f38a27e9ad558189`，ZIP 为 `26bde6fb6bf5d27501fc2593e036ea6cb2d890101aed804479fe23b0c28b3d66`。 |
| `kernel/` | 内核配置、DTB、补丁 0001–0006、`rt.fragment`、`rebuild.sh`、与 2053 的比对表和配置差异、编译与引脚核对日志。 |
| `rootfs/`、`boot/` | 根文件系统与构建日志、分区回读记录。 |
| `validation/` | 发布回读、模拟首次启动、实时推送压力测试的结果和串口日志。 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动，含两个模拟测试脚本。 |

## 7. 已完成的检查

| 检查 | 结果 |
|---|---|
| 内核 | 配置与 2053 只差 `CONFIG_CPU_FREQ_TIMES`；`System.map` 中已没有 `cpufreq_acct_update_power`；DTB 与 2053 相同。 |
| 整盘回读 | GPT、FAT、ext4、启动文件、内核嵌入配置、模块版本和 110 个原理图球位全部通过。 |
| Windows 固件包 | 重新解包核对通过；DDR loader、U-Boot、分区、开机命令、DTB、initrd 与 2053-win1 相同。 |
| 模拟首次启动 | 两次启动通过，系统状态 running，无失败服务，日志中无内核错误。 |
| 实时推送压力 | 30 轮通过，无内核错误。同一测试在不含 0006 的内核上出现 kernel BUG 或开机卡死。 |

模拟机没有 CPU 调频，第 1 节的崩溃只能在实板上验证，请按第 4 节检查。

## 8. 后续事项

openEuler 实时补丁主体（`openeuler-rt62.patch`）的较新版本（2023-04-11）与本项目所依据的源码包版本，在 arm64 相关文件上还有差异：`arch/arm64/kernel/entry.S`、`arch/arm64/include/asm/thread_info.h`、`kernel/printk/printk.c`、`kernel/softirq.c`、`kernel/workqueue.c`、`kernel/irq/manage.c`、`crypto/cryptd.c` 等。这些可能是修正，也可能只是基线不同，本批未合入，建议另行逐项审查。

## 9. 构建步骤

内核在 `tmp/rk1-20261206-2254/kernel-build` 中按本目录 `kernel/rebuild.sh` 编译（应用 0001–0006）。批次号 2254 首次打包时用的是不含 0006 的内核，按打包工具“已发布产物不覆盖”的规则改用新批次号 2344 发布，2254 的产物已移出交付目录。

```bash
id=20261206-2344
new=deliverables/rk1-oe2203sp3-rt62/$id
prev=deliverables/rk1-oe2203sp3-rt62/20261206-2053
export RK1_WORK=$PWD/tmp/rk1-$id RK1_DELIVERY=$PWD/$new TZ=UTC
mkdir -p $RK1_WORK/rootfs $RK1_WORK/pack $RK1_DELIVERY/{rootfs,validation}
JOBS=12 bash $new/kernel/rebuild.sh $RK1_WORK/kernel-build
for k in src out modules; do ln -s $RK1_WORK/kernel-build/$k $RK1_WORK/kernel-$k; done
cp -a tmp/rk1-20261206-2053/pack/tools $RK1_WORK/pack/
cp -al $prev/rootfs/rpms $RK1_DELIVERY/rootfs/
cp -a $prev/rootfs/{*.lock.tsv,base-tools,base-src} $RK1_DELIVERY/rootfs/
for phase in verify userspace finalize initrd; do
    RK1_PHASE=$phase bash openeuler-sbc-sig/scripts/build_rootfs.sh --spec rk1-light
done
RK1_BUILD_ID=$id bash openeuler-sbc-sig/scripts/build.sh --board evb7-openEuler
cp $new/boot/image.sha256 $new/SHA256SUMS
k=$RK1_WORK/kernel-out/arch/arm64/boot/Image
python3 openeuler-sbc-sig/scripts/configs/rk1/qemu-userspace.py $k $RK1_WORK/rootfs/initrd.img \
    $RK1_WORK/rootfs/rootfs.img $new/validation/qemu-userspace.serial.log > $new/validation/qemu-userspace.result.json
python3 openeuler-sbc-sig/scripts/configs/rk1/qemu-rt-push.py $k $RK1_WORK/rootfs/initrd.img \
    $RK1_WORK/rootfs/rootfs.img $new/validation/qemu-rt-push.serial.log 30 > $new/validation/qemu-rt-push.result.json
```

发布回读和 Windows 固件包的命令见 [20261205-0343 说明第 6 节](../20261205-0343/README.md)。

## 变更记录

- 2026-12-06　首版，取代 `20261206-2053`。关闭 `CONFIG_CPU_FREQ_TIMES`（2053 开机崩溃），新增补丁 0006 修正实时调度推送，模拟测试改为检查内核错误并新增实时推送压力测试。
