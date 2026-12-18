# RK1 快速启动版镜像 20261218-1147（不用 initrd、开机即用 performance 调速）

**文档目的**　说明本批相对 `20261208-2102`（智能实时操作系统 1.1 的镜像）在启动上做了哪两项改动、为什么改、没有改什么、根文件系统检查有什么变化、上板怎样确认和计时，以及修改内核参数时要注意什么。

**适用读者**　烧写和台架测试人员、实时应用开发人员、维护内核与镜像的构建人员。

**主要内容**　本批改动、没有改的、根文件系统检查的变化、上板检查、开机计时与定位、修改内核参数、产物与校验、已完成的检查、构建步骤。

## 1. 本批改动

| 项目 | 2102 | 本批 | 为什么改 |
|---|---|---|---|
| 启动方式 | U-Boot 载入内核、设备树和 10.5 MB 的 initrd。initrd 里的 systemd 和 udev 找到 eMMC 第 2 分区，检查文件系统，以读写方式挂载，再切换到根分区 | 不用 initrd。内核直接以只读方式挂载第 2 分区，systemd 检查文件系统后按 `/etc/fstab` 改为读写 | initrd 里没有驱动模块（eMMC、ext4 驱动都编进了内核），只做挂载根分区这一件事，在 `20261205-0343` 的实板启动日志里却占约 3 秒（2.98 s）。systemd 和设备扫描在 initrd 和根分区里各运行一遍 |
| CPU 调速策略 | 开机时为 schedutil，启动后期 `rk1-cpufreq.service` 才改为 performance | 内核参数 `cpufreq.default_governor=performance`，调频驱动一启动就用 performance | 开机过程全程以最高频率运行，较早启动的应用程序也不会先在低频下运行 |

两项改动都在内核命令行。本批的内核命令行为：

```
console=ttyS2,1500000n8 ro root=/dev/mmcblk0p2 rootfstype=ext4 init=/sbin/init rootwait cpufreq.default_governor=performance
```

与 2102 相比，`rw` 改为 `ro`，末尾加了 `cpufreq.default_governor=performance`。内核命令行写在设备树的 `/chosen/bootargs` 中，打包时原样写进启动分区 `extlinux.conf` 的 `append` 一行。板上的瑞芯微 U-Boot 含有把设备树中的参数合并进命令行的代码，只改 `extlinux.conf` 时，设备树里旧的 `rw` 可能仍被加进命令行，所以两处一起改。内核补丁 [0009-rk1-boot-without-initrd.patch](kernel/patches/0009-rk1-boot-without-initrd.patch) 只改这一行设备树。

CPU 频率不变：设备树中的工作点仍是 RK3588J 普通模式，A55 最高 1296 MHz、A76 最高 1608 MHz，没有更高的档，performance 只是让 CPU 从调频驱动启动时起就运行在这一档。`rk1-cpufreq.service` 保留，仍按 `/etc/rk1/cpufreq.conf` 设置上限和调速策略。

启动分区现在只有 `Image`、`rk3588-evb7-openEuler.dtb` 和 `extlinux/extlinux.conf`，剩余空间由 8.3 MB 增加到 18.8 MB。分区大小和位置不变（启动分区仍为 44 MiB），从 2102 或更早的批次重新烧写后 `/data` 保留。

按 0343 的实板日志估计，开机到登录提示可缩短约 3 秒：0343 为约 9 秒，`20261205-1855` 起去掉开机自检后约 8.4 秒，本批去掉 initrd 阶段后约 5–5.5 秒。实际时间按第 5 节在实板上测量。

## 2. 没有改的

| 项目 | 说明 |
|---|---|
| 内核程序和驱动模块 | 用本批的补丁 0001–0009 重新编译，`Image`、内核配置、`System.map`、`Module.symvers` 和 22 个模块与 2102 逐字节相同（[比对表](kernel/compare.tsv)）。`uname -v` 仍为 `#1 SMP PREEMPT_RT 2026-12-08 08:02:00 UTC`，实时性测试台 1.3.0（[20261208-2102-rtbench1](../20261208-2102-rtbench1/)）的测量模块可直接加载。系统运行后的实时性与 2102 相同 |
| 根分区 | 与 2102 逐字节相同，第 2 分区的 SHA-256 为 `58edc78aafd7b97383c10f568884ae7849a3c01745c1b15de23779cd3c531367`（[比对记录](validation/compare-20261208-2102.json)） |
| CPU、DDR、隔离核 | CPU 为 RK3588J 普通模式的工作点，DDR 固定在 2112 MHz，内核命令行没有 `isolcpus=`，`NO_HZ_FULL` 和 `RCU_NOCB_CPU` 未打开，都与 2102 相同 |
| 引导程序和分区 | DDR loader、U-Boot 及其 ATF/OP-TEE、开机命令、分区位置和名称与 2102-win1 相同 |

## 3. 根文件系统检查的变化

2102 在 initrd 中检查根文件系统：那时根分区还没有挂载，检查完再以读写方式挂载。本批由内核先以只读方式挂载，`systemd-fsck-root.service` 对它运行 `fsck -a`，`systemd-remount-fs.service` 再按 `/etc/fstab`（`/dev/mmcblk0p2 / ext4 defaults,noatime 0 1`）改为读写。各种情况下的表现，均已在模拟环境中验证（第 8 节）：

| 情况 | 开机时发生什么 |
|---|---|
| 正常关机后 | e2fsck 只读超级块，报告 `rootfs: clean`。这与 2102 在 initrd 中做的检查相同，只是换到根分区里做，实板耗时可用第 5 节的 `systemd-analyze blame` 查看 |
| 断电后 | 内核挂载时回放日志，e2fsck 报告 clean，正常启动；断电前已 `sync` 的文件都在 |
| 文件系统带错误标记 | e2fsck 全面检查并修复。修复的是已挂载的根分区，systemd 随即自动重启一次，下一次启动正常。不会进入紧急模式，也不需要人工操作 |
| 时钟早于文件系统时间 | 板上没有 RTC，开机时钟从 1970 年开始，比文件系统记录的挂载和写入时间早。e2fsck 在时钟早于 2010 年时不比较这些时间，本文件系统也没有设置周期检查，所以不会因此修改文件系统或重启 |

`df` 等工具可能把根分区显示为 `/dev/root`，这是内核直接挂载根分区时使用的名称。`findmnt /` 和 `lsblk` 显示为 `mmcblk0p2`。首次开机建立 `/data` 的脚本按此方式找到 eMMC，已在模拟环境中验证。

## 4. 上板检查

```
cat /proc/cmdline                     # 第 1 节的内核命令行，含 ro 和 cpufreq.default_governor=performance
ls /boot                              # Image、rk3588-evb7-openEuler.dtb、extlinux，没有 initrd.img
dmesg | grep -E 'Mounted root|Run /sbin/init'   # "VFS: Mounted root (ext4 filesystem) readonly"，随后 "Run /sbin/init as init process"
systemctl status systemd-fsck-root systemd-remount-fs   # 两个服务均为 active (exited)
journalctl -b -o cat -u systemd-fsck-root               # rootfs: clean, ...
findmnt -no SOURCE,OPTIONS /          # /dev/mmcblk0p2  rw,noatime,...
cat /sys/devices/system/cpu/cpufreq/policy*/scaling_governor   # 三行均为 performance
cat /sys/devices/system/cpu/cpufreq/policy*/scaling_cur_freq   # 1296000、1608000、1608000
uname -v                              # #1 SMP PREEMPT_RT 2026-12-08 08:02:00 UTC
df -h /data                           # /data 仍在，数据保留
```

`systemctl --failed` 应没有失败的服务。

## 5. 开机计时与定位

**开机总时间**　用能给每行加时间戳的串口终端记录从上电到出现 `rk1 login:` 的时间。2102 与本批在同一块板上各测 3 次，取中位数比较。

**系统内的分段时间**　登录后运行：

```
systemd-analyze                       # Startup finished in …s (kernel) + …s (userspace)
systemd-analyze critical-chain        # 到登录提示的关键路径上各服务的耗时
systemd-analyze blame | head -20      # 耗时最长的服务
```

2102 的输出有 kernel、initrd、userspace 三段，本批只有 kernel 和 userspace 两段。上电到内核启动之前的约 0.7 秒（DDR 初始化、可信固件、U-Boot）不在其中。

**内核阶段逐项计时**　0343 的实板日志中，内核阶段有两段约 0.30 秒和 0.24 秒的空白，看不出在做什么。要找出原因，在 `append` 一行末尾临时加 `initcall_debug dd.dyndbg=+p log_buf_len=4M`（方法见第 6 节），重启后：

```
dmesg > /data/boot-initcall.txt
grep -E 'initcall .* after [0-9]+ usecs|probe .* after [0-9]+ usecs' /data/boot-initcall.txt |
    sed -E 's/.* after ([0-9]+) usecs.*/\1 &/' | sort -rn | head -30
cat /sys/kernel/debug/devices_deferred     # 推迟探测的设备
```

第一条命令保存全部内核消息，第二条列出最慢的 30 个初始化函数和驱动探测（每行开头为微秒数），第三条列出等待其他设备而推迟探测的设备。`initcall_debug` 记录每个初始化函数的耗时；本内核中驱动探测的耗时是一条调试消息，要靠 `dd.dyndbg=+p` 打开（它同时记录驱动核心的其他调试消息，如推迟探测的原因）。这些消息只写入内核日志，不刷屏。把 `boot-initcall.txt` 发给构建人员。测完删掉这两个参数。

## 6. 修改内核参数

板上的 U-Boot 会把设备树中的参数也合并进命令行，所以从 `append` 删去参数不一定生效。要临时加参数，在 `append` 一行末尾追加，不要删 `ro`，也不要加 `initrd` 行。

2102 说明第 5 节临时打开隔离核的 `sed` 命令按行尾的 `rootwait` 匹配，在本批上不再匹配，改用下面的命令：

```
cp /boot/extlinux/extlinux.conf /boot/extlinux/extlinux.conf.orig
sed -i '/^  append /s/$/ isolcpus=1-3 irqaffinity=0,4-7/' /boot/extlinux/extlinux.conf
cat /boot/extlinux/extlinux.conf           # 确认 append 一行末尾多了这两个参数
sync; reboot
```

第 5 节的 `initcall_debug dd.dyndbg=+p log_buf_len=4M` 也用同样的方法添加。恢复：`cp /boot/extlinux/extlinux.conf.orig /boot/extlinux/extlinux.conf; sync; reboot`。改坏 `extlinux.conf` 会导致无法启动，只能重新烧写，所以改完先 `cat` 确认。

## 7. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。72,412,292 字节，SHA-256 `f30bbfead9d2b0f63972d2efa2a02cb058d3aee8c6083901a19ecf5eb4458e9b` |
| Windows 烧写包 | [20261218-1147-win1](../20261218-1147-win1/)。`update.img` 的 SHA-256 为 `44e7204e8dfefdf5732c8a8f183decd9faff228032c85ac29e56c3562ce9b689`，ZIP 为 `65ea2aaccc825a8f3eb066a515d59c276955cd42490f7d868cc36500d5cca153`。[核对记录](../20261218-1147-win1/verification.json) |
| `kernel/` | 补丁 0001–0009、`rt.fragment`、`rebuild.sh`（与 2102 相同）、内核配置、DTB、[与 2102 的比对](kernel/compare.tsv)、[设备树差异](kernel/dtb-diff-20261208-2102.txt)、编译日志和接口表核对日志 |
| `rootfs/` | 根文件系统的包锁定表、RPM、can-utils 源码与构建结果，与 2102 相同；本批不用 initrd，不含 initrd 的记录 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动。与 2102 相比：`rk1_pack.py` 不再放 initrd，并检查内核命令行含 `ro`、不含 `rw` 和 `initrd=`、调速策略为 performance，`/etc/fstab` 的根分区为读写且检查顺序为 1；四个 QEMU 测试可不用 initrd 启动；新增 `qemu-root-fsck.py` |
| `validation/` | [整盘回读](validation/readback.json)、[与 2102 的比对](validation/compare-20261208-2102.json)、五个 QEMU 模拟测试的结果与串口日志（`qemu/`） |

## 8. 已完成的检查

| 检查 | 结果 |
|---|---|
| 内核产物 | 用补丁 0001–0009 重新编译，`Image`、配置、`System.map`、`Module.symvers` 和 22 个模块与 2102 逐字节相同；DTB 只有 `/chosen/bootargs` 一行不同；接口表核对（`validate_evb7_stage1.py`）通过 |
| 整盘回读 | GPT 与 2102 的分区位置相同；启动分区只有 `Image`、DTB 和 `extlinux.conf`；`extlinux.conf` 没有 initrd 行，`append` 与 DTB 中的参数相同且为 `ro`；`/etc/fstab` 的根分区为读写、检查顺序为 1；内核嵌入配置、22 个模块和 110 个原理图球位全部通过（[回读记录](validation/readback.json)） |
| Windows 包 | DDR loader、U-Boot、FIT 各组件、开机命令、分区位置和名称、根分区和内核 `Image` 与 2102-win1 相同；不同的只有启动分区（无 initrd、新的 `extlinux.conf` 和 DTB）、由构建号生成的分区 GUID 和包内说明 |
| 模拟启动（QEMU） | 五项全部不用 initrd 启动，内核以只读方式挂载根分区、`systemd-fsck-root` 成功、`systemd-remount-fs` 改为 `rw,noatime`：首次设置密码和两次启动无失败服务（`qemu-userspace`）；实时任务推送压力测试无内核错误（`qemu-rt-push`）；`/data` 的建立、保留、重新烧写后恢复和拒绝覆盖他用数据（`qemu-data-partition`）；调试网口地址与 SSH 规则（`qemu-debug-port`）；断电后自动恢复、错误标记修复后自动重启一次、时钟落后于文件系统时间时不修改也不重启（`qemu-root-fsck`） |
| 旧批次兼容 | 更新后的回读脚本带 `--initrd` 回读 2102 镜像，结果与 2102 的回读记录完全相同 |

实板上尚需确认：第 4 节的检查和第 5 节的开机计时。

## 9. 构建步骤

与 [智能实时操作系统 1.0 的构建手册](../../irtos-1.0/) 相同，换用本批的构建号 `20261218-1147`、`kernel/` 中的补丁 0001–0009、`rt.fragment`、`rebuild.sh` 和本批的 `sbc-rk1.patch`，并有三处不同：

1. 根文件系统不需要 `initrd` 阶段（只做 verify、userspace、finalize）。本批没有重新构建根文件系统，直接使用 2102 的映像 `tmp/rk1-20261208-2102/rootfs/rootfs.img`。
2. 整盘回读（`tools/validate_rk1_release.py`）不带 `--initrd` 参数。
3. QEMU 测试的 initrd 参数写 `-`，并多一项 `qemu-root-fsck.py`：

```
python3 openeuler-sbc-sig/scripts/configs/rk1/qemu-root-fsck.py <Image> - <rootfs.img> <串口日志>
```

内核：

```
JOBS=12 bash deliverables/rk1-oe2203sp3-rt62/20261218-1147/kernel/rebuild.sh tmp/rk1-20261218-1147/kernel-build
```

内核时间戳固定为 `2026-12-08 08:02:00 UTC`，与 2102 相同，因此重新编译得到与 2102 相同的内核，实时性测试台的测量模块可以加载。
