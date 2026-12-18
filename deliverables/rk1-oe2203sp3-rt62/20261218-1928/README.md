# RK1 镜像 20261218-1928（关闭内核对象内存记账，消除一处可能的死锁）

**文档目的**　说明本批相对 `20261218-1635` 修正了什么问题、怎样修正、没有改什么、上板怎样确认，以及已经做过的检查。

**适用读者**　烧写和台架测试人员、实时应用开发人员、维护内核与镜像的构建人员。

**主要内容**　问题与修正、没有改的、上板检查、产物与校验、已完成的检查、构建步骤。

## 1. 问题与修正

**问题**　内存控制组（memcg）给每个控制组记账它占用的内核对象内存（文件、目录项、网络套接字等）。这段记账代码在本项目的 PREEMPT_RT 内核上有两条路径以相反的顺序取两个锁：

| 路径 | 先取 | 再取 |
|---|---|---|
| `obj_cgroup_release()`：控制组删除后，它名下最后一批内核对象被释放 | `css_set_lock` | 本核的 `memcg_stock` 锁（经 `refill_stock()`） |
| `refill_obj_stock()` → `drain_obj_stock()`：释放内核对象时整理每核缓存 | 本核的 `memcg_stock` 锁 | `css_set_lock`（经 `obj_cgroup_release()`） |

PREEMPT_RT 上这两个锁都是可被抢占的睡眠锁。同一个核上的两个任务恰好交错走这两条路径时会互相等待，形成死锁。`css_set_lock` 是全局锁，此后创建和结束进程、SSH 登录、启停服务都会卡住，系统不会自行重启。触发需要两次释放在同一个核上交错，概率很低，多在停止服务、退出 SSH 会话、关机等大量释放对象的时候。12-18 在打开锁顺序检查（lockdep）的测试内核上，关机时报告了这个循环依赖；1327、2102、1147、1635 各批内核都有这段代码。

**修正**　内核参数增加 `cgroup.memory=nokmem`，关闭控制组对内核对象内存的记账。内核不再为控制组建立 `obj_cgroup`，也不打开内核对象记账，上面两条路径都不再执行。内核补丁 [0011-rk1-cgroup-nokmem.patch](kernel/patches/0011-rk1-cgroup-nokmem.patch) 只改设备树中的内核参数一行，打包时原样写入 `extlinux.conf`；打包脚本 `rk1_pack.py` 检查内核参数含 `cgroup.memory=nokmem`，没有则拒绝打包。本批的内核参数为：

```
console=ttyS2,1500000n8 ro root=/dev/mmcblk0p2 rootfstype=ext4 init=/sbin/init rootwait cpufreq.default_governor=performance cgroup.memory=nokmem
```

**影响**　控制组仍记账普通内存（进程的页面、页缓存），`MemoryMax=` 等限制照常起作用，只是内核为进程分配的对象不再计入其控制组。本项目没有用控制组限制内核内存，实时性和 CPU 性能不受影响。

## 2. 没有改的

| 项目 | 说明 |
|---|---|
| 内核程序与驱动模块 | 用补丁 0001–0011 重新编译，`Image`、内核配置、`System.map`、`Module.symvers` 和 22 个模块与 1635 逐字节相同，`uname -v` 仍为 `#1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC`（[比对表](kernel/compare.tsv)）。定时器线程 `ktimers` 照旧，实时性测试台 1.4.0（[20261218-1635-rtbench1](../20261218-1635-rtbench1/)）可直接使用 |
| 根分区 | 与 1635 逐字节相同，含深度睡眠策略服务 `rk1-cpuidle`（[比对记录](validation/compare-20261218-1635.json)） |
| 启动、CPU、DDR、分区 | 不用 initrd、根分区先只读挂载；CPU 为 RK3588J 普通模式，DDR 固定 2112 MHz；DDR loader、U-Boot、分区位置和名称与 1635-win1 相同，重新烧写后 `/data` 保留 |

## 3. 上板检查

```
cat /proc/cmdline                       # 末尾为 cgroup.memory=nokmem
uname -v                                # #1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC
cat /sys/fs/cgroup/memory/memory.kmem.usage_in_bytes   # 0（内核对象不再记账）
systemctl --failed                      # 没有失败的服务
```

1635 说明第 4、5 节的检查和对比测试同样适用于本批。

## 4. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。72,413,392 字节，SHA-256 `79cb00b187e670e3e8b096f607655a8045afca8d88d1487edda3df3047ae7248` |
| Windows 烧写包 | [20261218-1928-win1](../20261218-1928-win1/)。`update.img` 的 SHA-256 为 `04105c581eabf506ad806747af44f9cebb6d6b19d9e51214ccea787d069524f7`，ZIP 为 `4bf5aef5e72de5f131e7cef0c40eb766910d8dea50250bb3d079434377fff916`。[核对记录](../20261218-1928-win1/verification.json) |
| `kernel/` | 补丁 0001–0011、`rt.fragment`、`rebuild.sh`（与 1635 相同）、内核配置、DTB、[与 1635 的比对](kernel/compare.tsv)、[设备树差异](kernel/dtb-diff-20261218-1635.txt)、编译日志和接口表核对日志 |
| `rootfs/` | 与 1635 相同的根文件系统记录 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动。与 1635 相比：`rk1_pack.py` 检查内核参数含 `cgroup.memory=nokmem`；QEMU 测试的内核参数同样加上它 |
| `validation/` | 整盘回读、根分区比对、五个 QEMU 模拟测试、问题复现与修正验证（`memcg-lockdep/`） |

## 5. 已完成的检查

| 检查 | 结果 |
|---|---|
| 内核 | `Image`、配置、模块与 1635 逐字节相同，DTB 只有内核参数一行不同；接口表核对通过 |
| 问题复现与修正验证 | 用打开锁顺序检查（lockdep）的测试内核（1635 内核加调试选项，只用于测试），在 QEMU 中运行 400 轮：建立内存控制组，在其中创建文件和网络套接字，删除控制组后再释放这些对象。不加 `cgroup.memory=nokmem`：内核对象记账 3.8 MB，第 787 秒 lockdep 报告与实板问题相同的循环依赖（`css_set_lock` 与 `memcg_stock` 锁，这次发生在 RCU 回调线程中，即正常运行期间，不只在关机时）。加上 `cgroup.memory=nokmem`：内核对象记账为 0，400 轮和随后关机都没有任何锁报告，lockdep 全程有效（[脚本与结果](validation/memcg-lockdep/)） |
| 整盘回读 | 启动分区只有 `Image`、DTB、`extlinux.conf`，`extlinux.conf` 的内核参数与 DTB 相同；内核嵌入配置、22 个模块和 110 个原理图球位全部通过（[回读记录](validation/readback.json)） |
| Windows 包 | DDR loader、U-Boot、FIT 各组件、开机命令、分区位置和名称、根分区、内核 `Image` 与 1635-win1 相同 |
| 模拟启动（QEMU） | 五项全部通过，内核参数含 `cgroup.memory=nokmem`：首次设置密码和两次启动无失败服务；实时任务推送压力测试无内核错误；`/data` 的建立、保留、重新烧写后恢复和拒绝覆盖他用数据；调试网口地址与 SSH 规则；断电、文件系统错误标记和时钟落后时的根分区检查 |

实板上尚需确认：第 3 节的检查，以及 1635 说明第 4、5 节的检查。

## 6. 构建步骤

与 [20261218-1635 说明第 9 节](../20261218-1635/README.md)相同，换用本批的构建号 `20261218-1928`、`kernel/` 中的补丁 0001–0011 和本批的 `sbc-rk1.patch`。内核时间戳仍为 `2026-12-18 03:35:00 UTC`，`Image` 与 1635 相同；根分区直接使用 1635 的映像 `tmp/rk1-20261218-1635/rootfs/rootfs.img`。

```
JOBS=12 bash deliverables/rk1-oe2203sp3-rt62/20261218-1928/kernel/rebuild.sh tmp/rk1-20261218-1928/kernel-build
```
