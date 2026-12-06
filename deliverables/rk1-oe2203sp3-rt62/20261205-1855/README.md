# RK1 CPU 调频版镜像 20261205-1855

**文档目的**　说明本批相对 `20261205-0343` 改了什么、依据是什么、上板怎样确认，以及怎样重建。

**适用读者**　烧写和台架测试人员、编写实时应用的工程师、维护内核设备树和根文件系统的构建人员。

**所属部门（项目分工）**　内核与实时移植组维护设备树和内核配置，根文件系统组维护 CPU 频率策略服务，系统集成与验收组负责实板验证和温升测试。

**主要内容**　CPU 调频修正、频率上限的取值、开机提速、上板检查项、产物与校验和构建步骤。

> **2026-12-06 已由 [20261206-2053](../20261206-2053/README.md) 取代。** 实板上本批的 CPU 调频没有生效（温度传感器未启用，频率表报 `no supported OPPs`），且处理器经确认为 RK3588J，本批按标准 RK3588 电压编写的频率表和 1608/2016 MHz 上限不适用于它。请改用新批次。

## 1. 与 20261205-0343 的差别

| 项目 | 0343 的情况 | 本批做法 |
|---|---|---|
| CPU 供电描述（设备树） | 设备树没有描述大核的两路电源，CPU 节点也没有 `cpu-supply`。Rockchip 调频驱动报 `Failed to initialize dvfs info cpu0`，不能调电压，8 个核心一直停在设备树给的 816 MHz 开机频率 | 新增内核补丁 `0004-rk1-cpu-dvfs.patch`：启用 I2C0（M2 组引脚 GPIO0_D1/D2），加入 RK8602（0x42，`vdd_cpu_big0_s0`）和 RK8603（0x43，`vdd_cpu_big1_s0`），三组 CPU 分别指定 `cpu-supply` 和 `mem-supply`。小核用 RK806 的 DCDC2（`vdd_cpu_lit_s0`） |
| CPU 频率策略 | 无 | 新增 `rk1-cpufreq.service`，开机按 `/etc/rk1/cpufreq.conf` 设置调速策略和各组上限：策略 `performance`，Cortex-A55 上限 1704 MHz（实际取 1608 MHz 档），Cortex-A76 上限 2016 MHz |
| 开机自检 | 每次开机运行 RAID6 算法测速（约 0.28 秒）和 WireGuard 自检（约 0.30 秒） | 内核配置关闭 `CONFIG_RAID6_PQ_BENCHMARK` 和 `CONFIG_WIREGUARD_DEBUG`，其余配置不变 |

内核版本号仍为 `5.10.0-rk1-rt62`，编译时间改为 `2026-12-05 05:55:00 UTC`，可用 `uname -v` 区分。22 个驱动模块与 0343 逐字节相同。initrd、U-Boot、DDR loader、分区位置和 `extlinux.conf` 都与 0343 相同。根文件系统只多出频率策略服务的 4 个文件和链接。

## 2. 依据

- **实测。** 0343 在实板上用 bash 循环测得 cpu0 13.09 秒、cpu4 3.58 秒、cpu6 3.49 秒，两组大核一致。设备树里 SCMI 时钟节点把三组 CPU 的 `assigned-clock-rates` 都设为 816 MHz，调频驱动失败后不再改变。
- **电路图。** 核心板原理图上，`VDD_CPU_BIG0_S0` 由 RK860-2、`VDD_CPU_BIG1_S0` 由 RK860-3 供电，二者接 I2C0_SCL_M2/I2C0_SDA_M2，与 Rockchip 参考设计一致。
- **板厂设备树。** 板厂提供的 `board-input/evb7/rk3588_evb7.dts` 包含 `rk3588-evb7-v11.dtsi`（I2C0 上的 RK8602@42、RK8603@43）和 `rk3588-evb.dtsi`（三组 CPU 的 `cpu-supply`/`mem-supply`）。本批的寄存器地址、电压范围、`rockchip,suspend-voltage-selector` 等参数照抄板厂文件。原 openEuler 设备树只取了部分板级内容，漏掉了这两处。
- **频率上限。** 同一份板厂设备树给 SylixOS 设定的最高工作点为 Cortex-A55 1704 MHz/937.5 mV、Cortex-A76 2016 MHz/950 mV。本批的默认上限取这组板厂已用的值。芯片频率表最高到 1800 MHz（A55）和 2400 MHz（A76），超出板厂工作点前需要先做温升测试。
- **引脚。** GPIO0_D1/D2 在本批设备树中只被 I2C0 使用，也没有被当作普通 GPIO 引用。全部已启用节点共选用 97 个引脚，无冲突。接口工作簿核对（98 条接口信号与 12 条 eMMC 信号）同样通过。

## 3. 上板检查

1. 开机日志中不再出现 `Failed to initialize dvfs info cpu0`，也没有 `raid6:` 测速和 `wireguard: ... self-tests` 行。

   ```
   dmesg | grep -i -E 'dvfs|rk860|cpufreq'
   ```

2. 频率策略服务成功，三组 CPU 的当前频率依次为 1608000、2016000、2016000（kHz）。

   ```
   systemctl status rk1-cpufreq
   cat /sys/devices/system/cpu/cpufreq/policy*/scaling_cur_freq
   cat /sys/class/regulator/*/name
   ```

3. 重跑上次的 bash 循环。频率提高后，cpu0 预计约 6.6 秒，cpu4、cpu6 预计约 1.4 秒。

4. 温升：8 个核心同时满载 10 分钟以上，观察 `cat /sys/class/thermal/thermal_zone*/temp`（单位 0.001 °C），确认 SoC 温度在机箱散热条件下留有余量。实时应用再用 cyclictest 复测延迟。

5. 若出现死机或不稳定，先把 `/etc/rk1/cpufreq.conf` 里的两项上限都改为 `816000`，执行 `systemctl restart rk1-cpufreq`，即回到 0343 的频率，再保留日志排查。

调整上限或改用随负载变化的 `schedutil` 策略，只需编辑 `/etc/rk1/cpufreq.conf` 并重启该服务，不需要重新烧写。上调前请先完成第 4 项温升测试。

## 4. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。82,994,040 字节，SHA-256 `3882356ccaffb8ed5158063bb160e2bb7fbb8b1a46fc7497efc71720f6d19cfe`。 |
| `SHA256SUMS` | 整盘压缩件的 SHA-256。 |
| Windows 烧写包 | [20261205-1855-win1](../20261205-1855-win1/)。“升级固件”页选其中的 `update.img`（SHA-256 `24059ca1a447c030fb9c00ec2c94bf41a185d4e5e9b83f7d8ba04bbe0384f220`）。ZIP 的 SHA-256 为 `d758fd828ac70d5e4a3347f31a4f51e09284ecc2a7dda350394402024dfe9c66`。 |
| `kernel/` | DTB、内核配置、补丁 0001–0004、`rt.fragment`、`rebuild.sh`、与 0343 的比对表（`compare.tsv`）、配置差异（`config-diff-20261205-0343.txt`）、设备树差异（`dtb-diff-20261205-0343.txt`）和编译、引脚核对日志。 |
| `rootfs/` | 本批根文件系统、initrd、包清单、锁定表和构建日志。 |
| `boot/` | 分区、启动文件和容量的回读记录，打包日志。 |
| `validation/` | 发布回读和模拟首次启动的结果。 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游提交 `521f1ae` 的全部改动。比 0343 多 `configs/rk1/rk1-cpufreq`、`configs/rk1/cpufreq.conf`，`inside.sh` 增加安装和启用频率策略服务。 |

## 5. 已完成的检查

| 检查 | 结果 |
|---|---|
| 内核配置 | 与 0343 相比只有 `CONFIG_RAID6_PQ_BENCHMARK` 和 `CONFIG_WIREGUARD_DEBUG` 两项由开启改为关闭。`rebuild.sh` 编译后检查这两项。 |
| 设备树 | 反编译比对（忽略句柄重新编号）只有：I2C0 由 disabled 改为 okay 并改用 M2 引脚组、新增 RK8602@42 和 RK8603@43、三组 CPU 新增 `cpu-supply`/`mem-supply`。逐项核对句柄：cpu@0 指向 RK806 DCDC2，cpu@400 指向 RK8602，cpu@600 指向 RK8603。[差异](kernel/dtb-diff-20261205-0343.txt) |
| 引脚 | 全部已启用节点的引脚无冲突，GPIO0_D1/D2 只由 I2C0 使用。接口工作簿核对通过。[日志](kernel/logs/stage1.log) |
| 根分区 | 包清单与 0343 相同，启用的服务多 `rk1-cpufreq.service`。逐文件比较：新增的脚本、配置、服务及其启用链接，以及系统账户密码更改日期、Java 证书库、包管理数据库（构建日期带来的差异）。initrd 与 0343 逐字节相同。在模拟的 sysfs 上测试了频率策略脚本：按 CPU 型号区分 A55/A76，无调频时报错退出。 |
| 整盘回读 | GPT、FAT、ext4、启动文件、内核嵌入配置、模块版本和 110 个原理图球位全部通过。[回读记录](validation/readback.json) |
| Windows 固件包 | 重新解包核对通过。DDR loader、U-Boot、分区位置和名称、开机命令与已在实板上烧写并启动成功的 `20261205-0343-win1` 相同。[核对记录](../20261205-1855-win1/verification.json) |
| 模拟首次启动 | QEMU 虚拟机两次启动通过：首次设置密码（误按回车、两次不一致、CR+LF 终端）、登录、系统状态 running、无失败服务。日志中 RAID6 改为 `skip pq benchmark`，WireGuard 自检不再运行。模拟机没有 CPU 调频，频率策略服务按条件跳过。[结果](validation/qemu-userspace.result.json) |

尚未做的：真实 RK1 上的调频、RK860 读写、温升和实时延迟测试，见第 3 节。

## 6. 构建步骤

在项目根目录执行。

```bash
id=20261205-1855
new=deliverables/rk1-oe2203sp3-rt62/$id
prev=deliverables/rk1-oe2203sp3-rt62/20261205-0343
export RK1_WORK=$PWD/tmp/rk1-$id RK1_DELIVERY=$PWD/$new TZ=UTC
mkdir -p $RK1_WORK/rootfs $RK1_WORK/pack $RK1_DELIVERY/{rootfs,validation}
JOBS=12 bash $new/kernel/rebuild.sh $RK1_WORK/kernel-build     # 应用 0001–0004，编译 Image、模块和 DTB
for k in src out modules; do ln -s $RK1_WORK/kernel-build/$k $RK1_WORK/kernel-$k; done
python3 tools/validate_evb7_stage1.py --kernel-tree $RK1_WORK/kernel-src \
    --dtb $RK1_WORK/kernel-out/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dtb \
    --kernel-config $RK1_WORK/kernel-out/.config
cp -a tmp/rk1-20261205-0343/pack/tools $RK1_WORK/pack/                  # 本地 mtools
cp -al $prev/rootfs/rpms $RK1_DELIVERY/rootfs/
cp -a $prev/rootfs/{*.lock.tsv,base-tools,base-src} $RK1_DELIVERY/rootfs/
for phase in verify userspace finalize initrd; do
    RK1_PHASE=$phase bash openeuler-sbc-sig/scripts/build_rootfs.sh --spec rk1-light
done
RK1_BUILD_ID=$id bash openeuler-sbc-sig/scripts/build.sh --board evb7-openEuler
cp $new/boot/image.sha256 $new/SHA256SUMS
```

发布回读、模拟首次启动和 Windows 固件包的命令与 [20261205-0343 说明第 6 节](../20261205-0343/README.md)相同，把 `id` 换成本批即可。构建容器不在本机时，按该节从冻结输入载入。

## 变更记录

- 2026-12-05　首版，取代 `20261205-0343`。启用 CPU 调频（补齐 I2C0 上的大核电源和三组 CPU 的供电描述），新增按配置文件设置频率上限的服务，关闭开机时的 RAID6 测速和 WireGuard 自检。
