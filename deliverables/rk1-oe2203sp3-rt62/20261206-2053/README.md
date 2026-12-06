# RK1 RK3588J 普通模式调频版镜像 20261206-2053

**文档目的**　说明本批相对 `20261205-1855` 改了什么、为什么改、上板怎样确认，以及怎样重建。

**适用读者**　烧写和台架测试人员、编写实时应用的工程师、维护设备树和根文件系统的构建人员。

**所属部门（项目分工）**　内核与实时移植组维护设备树，根文件系统组维护 CPU 频率策略服务，系统集成与验收组负责实板验证和温升测试。

**主要内容**　1855 上板结果与原因、RK3588J 工作点、本批改动、上板检查项、产物与校验和构建步骤。

> **2026-12-06 已由 [20261206-2344](../20261206-2344/README.md) 取代，不要使用本批。** 实板上本批的 RK3588J 频率表和温度传感器都已生效，但调频一启用内核就在开机时崩溃（`cpufreq_acct_update_power` 在时钟中断中取了实时内核下会睡眠的锁，来自 `CONFIG_CPU_FREQ_TIMES`）。新批次关闭了该选项，并修正了实时调度推送问题。

## 1. 为什么有这一批

`20261205-1855` 在实板上启动正常，两路大核电源 RK8602/RK8603 都已识别，开机自检也已去掉，但 CPU 调频仍未生效，8 个核心停在 816 MHz。日志在调频驱动初始化时给出：

```
cpu cpu0: _of_add_opp_table_v2: no supported OPPs
cpu cpu0: OPP table can't be empty
```

- **直接原因：温度传感器未启用。** 设备树中 TSADC 为 disabled。Rockchip 调频驱动要先读温度，测出芯片的电压等级（PVTM），再据此标记频率表中可用的档位。读不到温度时这一步静默失败，所有带 `opp-supported-hw` 的档位都被判为不可用，调频驱动注册失败。从 0237 起各批 Linux 都没有温度读数，也没有过热降频。
- **更重要的发现：处理器是 RK3588J。** ATF 开机打印 `spec: 0xa`，用户在板上读 OTP 第 6 字节也确认为 0x0a。Rockchip 较新的内核把 0x0a 判为 RK3588J（工业级）。本项目的 5.10 内核不能识别 J 型号，频率表也是标准 RK3588 的。板厂提供的 `board-input/evb7/rk3588s.dtsi` 为 J 型号单列了工作点（`opp-j-*`），同频率下电压更高，例如 A55 1608 MHz 需 887.5 mV（标准表 850 mV），A76 2016 MHz 需 950 mV（标准表 925 mV）。若只启用温度传感器，1855 会让 RK3588J 以低于要求的电压运行在 1.6/2.0 GHz。
- **工作模式。** 板厂的 `rk3588j.dtsi` 注明：RK3588J 普通模式最高 1296 MHz（A55）、1608 MHz（A76）；1704/2016 MHz 为超频模式，长期运行会缩短芯片寿命，高温下更明显。按用户要求，本批只用普通模式，不含超频档。
- **DDR 也受影响。** DDR 控制器的调频在各批中一直生效，但用的是标准表：528 MHz 时 `vdd_ddr` 为 675 mV，RK3588J 要求 750 mV。本批一并改为 J 工作点。

## 2. 与 20261205-1855 的差别

只改设备树（内核补丁 `0005-rk1-rk3588j-normal-mode-opp.patch`）和频率策略的默认上限。内核程序、22 个驱动模块、initrd、U-Boot、DDR loader、分区位置和 `extlinux.conf` 与 1855 逐字节相同。

| 项目 | 本批做法 |
|---|---|
| 温度传感器 | TSADC 启用，提供热区温度，参与过热降频，120 °C 时硬件复位。使用的停机引脚 GPIO0_A1 不与其他功能冲突 |
| CPU 工作点 | 三组 CPU 的频率表换成板厂 RK3588J 普通模式工作点。A55：408、600、816、1008、1200、1296 MHz；A76：408、600、816、1008、1200、1416、1608 MHz。不含 1416 MHz 以上的 A55 档和 1800 MHz 以上的 A76 档 |
| 电压取值 | 每档取板厂为各电压等级给出的最高值，例如 A55 1296 MHz 为 775 mV，A76 1608 MHz 为 787.5 mV。这样不依赖电压等级测定，去掉了测定步骤（它会让 A55 短暂运行在 1416 MHz）和 `opp-supported-hw` 筛选 |
| DDR 工作点 | 528、1068 MHz 两档的 `vdd_ddr`/`vdd_log` 改为 750/750 mV，1560、2750 MHz 两档取 J 表的最高值（与原表相同） |
| 重启频率 | `rockchip,reboot-freq` 由 1416/1800 MHz 改为 1296/1608 MHz，不超过普通模式上限 |
| 频率策略默认值 | `/etc/rk1/cpufreq.conf`：策略 `performance`，A55 上限 1296000，A76 上限 1608000。设备树没有更高的档，配置只能往下调 |

## 3. 上板检查

1. 调频和温度：

   ```
   dmesg | grep -i -E 'opp|cpufreq|tsadc|thermal'
   systemctl status rk1-cpufreq
   cat /sys/devices/system/cpu/cpufreq/policy*/scaling_available_frequencies
   cat /sys/devices/system/cpu/cpufreq/policy*/scaling_cur_freq
   for z in /sys/class/thermal/thermal_zone*; do echo "$(cat $z/type): $(cat $z/temp)"; done
   ```

   预期：没有 `no supported OPPs`；可用频率 A55 最高 1296000、A76 最高 1608000；当前频率依次为 1296000、1608000、1608000；各热区显示温度（单位 0.001 °C）。

2. 电压：`cat /sys/kernel/debug/regulator/regulator_summary | grep -E 'vdd_cpu|vdd_ddr|vdd_log'`。满频时 `vdd_cpu_lit_s0` 约 775 mV，`vdd_cpu_big0_s0`、`vdd_cpu_big1_s0` 约 787.5 mV。

3. 重跑 bash 循环。按频率换算，cpu0 预计约 8.2 秒（原 13.1 秒），cpu4、cpu6 约 1.8 秒（原 3.5 秒）。

4. 温升：8 个核心同时满载 10 分钟以上，记录 `soc-thermal` 等热区温度。

5. DDR：`cat /sys/class/devfreq/dmc/cur_freq` 和 `available_frequencies`，确认 DDR 调频正常。

若出现死机或不稳定，把 `/etc/rk1/cpufreq.conf` 两项上限都改为 `816000` 后执行 `systemctl restart rk1-cpufreq`，再保留日志排查。

## 4. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。82,993,532 字节，SHA-256 `754de7e4fa84dfde119858df250543192b406a00594aa4fcaeddcf50bf442412`。 |
| `SHA256SUMS` | 整盘压缩件的 SHA-256。 |
| Windows 烧写包 | [20261206-2053-win1](../20261206-2053-win1/)。“升级固件”页选其中的 `update.img`（SHA-256 `35a949057d461b1d30b0415be46e680b89e28963c78422843324403451b47310`）。ZIP 的 SHA-256 为 `6be32b550ea9f8674ad88741b9e1f59d44b850e4e717003494741709a795762e`。 |
| `kernel/` | DTB、内核配置、补丁 0001–0005、比对表、与 1855 的设备树差异（`dtb-diff-20261205-1855.txt`）、编译和引脚核对日志。 |
| `rootfs/`、`boot/`、`validation/` | 根文件系统与构建日志、分区回读记录、发布回读和模拟首次启动结果。 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游提交 `521f1ae` 的全部改动。比 1855 改了 `cpufreq.conf`、`rk1-cpufreq` 的默认上限，`qemu-userspace.py` 加入 virtio 随机数设备。 |

## 5. 已完成的检查

| 检查 | 结果 |
|---|---|
| 内核 | `Image`、配置、`System.map`、`Module.symvers`、22 个模块与 1855 逐字节相同。 |
| 设备树 | 反编译比对：TSADC 由 disabled 改为 okay；三组 CPU 频率表去掉 `rockchip,supported-hw`、`rockchip,pvtm-voltage-sel`、`rockchip,pvtm-pvtpll`，重启频率改为 1296/1608 MHz；原有工作点全部换成第 2 节所列 J 工作点，均不带 `opp-supported-hw`；DDR 表同样替换。逐档核对了频率和电压。[差异](kernel/dtb-diff-20261205-1855.txt) |
| 引脚 | 全部已启用节点共 98 个引脚，无冲突；新增的 GPIO0_A1 只由 TSADC 使用。接口工作簿核对通过。[日志](kernel/logs/stage1.log) |
| 根分区 | 包清单、启用的服务、initrd 与 1855 相同。逐文件比较只有频率策略的配置文件和脚本（默认上限改为 1296000/1608000），以及构建日期带来的差异。 |
| 整盘回读 | GPT、FAT、ext4、启动文件、内核嵌入配置、模块版本和 110 个原理图球位全部通过。[回读记录](validation/readback.json) |
| Windows 固件包 | 重新解包核对通过。DDR loader、U-Boot、分区位置、开机命令、内核和 initrd 与 1855-win1 相同。[核对记录](../20261206-2053-win1/verification.json) |
| 模拟首次启动 | QEMU 虚拟机两次启动通过：首次设置密码（误按回车、两次不一致、CR+LF 终端）、登录、系统状态 running、无失败服务，第二次不再提示设置密码。第一次运行时第二次启动在初始内存文件系统里等待随机数源而超时，这是模拟机缺少熵源所致（各批的模拟日志中随机数源都要约 20 秒才就绪）；测试脚本已加入 virtio 随机数设备，重跑后随机数源 3.6 秒就绪，两次启动均通过。模拟机不加载 RK1 设备树，不能检验调频和温度，这两项要在实板上按第 3 节确认。[结果](validation/qemu-userspace.result.json) |

## 6. 构建步骤

在项目根目录执行。

```bash
id=20261206-2053
new=deliverables/rk1-oe2203sp3-rt62/$id
prev=deliverables/rk1-oe2203sp3-rt62/20261205-1855
export RK1_WORK=$PWD/tmp/rk1-$id RK1_DELIVERY=$PWD/$new TZ=UTC
mkdir -p $RK1_WORK/rootfs $RK1_WORK/pack $RK1_DELIVERY/{rootfs,validation}
JOBS=12 bash $new/kernel/rebuild.sh $RK1_WORK/kernel-build     # 应用 0001–0005
for k in src out modules; do ln -s $RK1_WORK/kernel-build/$k $RK1_WORK/kernel-$k; done
cp -a tmp/rk1-20261205-0343/pack/tools $RK1_WORK/pack/
cp -al $prev/rootfs/rpms $RK1_DELIVERY/rootfs/
cp -a $prev/rootfs/{*.lock.tsv,base-tools,base-src} $RK1_DELIVERY/rootfs/
for phase in verify userspace finalize initrd; do
    RK1_PHASE=$phase bash openeuler-sbc-sig/scripts/build_rootfs.sh --spec rk1-light
done
RK1_BUILD_ID=$id bash openeuler-sbc-sig/scripts/build.sh --board evb7-openEuler
cp $new/boot/image.sha256 $new/SHA256SUMS
```

引脚核对、发布回读、模拟首次启动和 Windows 固件包的命令见 [20261205-1855 说明第 6 节](../20261205-1855/README.md)和 [20261205-0343 说明第 6 节](../20261205-0343/README.md)，把 `id` 换成本批即可。

## 变更记录

- 2026-12-06　首版，取代 `20261205-1855`。启用温度传感器，CPU 和 DDR 改用 RK3588J 普通模式工作点（A55 最高 1296 MHz，A76 最高 1608 MHz，不含超频档）。
