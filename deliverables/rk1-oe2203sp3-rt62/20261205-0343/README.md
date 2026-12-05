# RK1 串口登录修正版镜像 20261205-0343

**文档目的**　说明本批相对 `20261201-0237` 修了什么、为什么修、已烧 0237 的板子怎么处理，以及怎样核对和重建。

**适用读者**　烧写和台架测试人员、维护根文件系统和启动配置的构建人员。

**所属部门（项目分工）**　根文件系统组维护首次设置密码和串口登录配置，系统集成与验收组负责实板烧写和冷启动验收。

**主要内容**　实板首测发现的问题与修正、已烧旧版板子的处理办法、产物与校验、构建步骤和上板先测的项目。

> **2026-12-05 已由 [20261205-1855](../20261205-1855/README.md) 取代。** 本批串口登录与首次设置密码在实板上验证正常，但 CPU 调频不可用，8 个核心都停在 816 MHz。新批次补齐了 CPU 供电描述并关闭开机自检。

## 1. 与 20261201-0237 的差别

只改根文件系统里的三个文件。内核、驱动模块、设备树、initrd、启动分区里的文件和分区位置都与 `20261201-0237` 相同，接口设备名见[该批说明第 2 节](../20261201-0237/README.md)。

| 项目 | 0237 的情况 | 本批做法 |
|---|---|---|
| 串口登录 `serial-getty@ttyS2` | 配置写成 `agetty --noclear -L - 1500000 vt100`。`-` 让 agetty 使用标准输入，服务给它的是空设备，agetty 报 `-: not open for read/write` 后约每 15 秒重启一次，`ttyS2` 一直不出现 `rk1 login:`，键入什么都没有反应 | 改为 `agetty --noclear -L 1500000 %I vt100`，由 agetty 自己打开 `ttyS2` |
| 首次设置密码 `rk1-enroll.service` | 直接运行一次 `passwd root`。提示夹在开机消息里，一次输错服务就失败，串口登录又依赖它，本次开机无法登录 | 改为运行 `/usr/libexec/rk1-enroll`：提示前丢弃已键入的按键，提示期间暂停内核消息和开机状态行；直接回车、两次不一致都会重新提示，直到设好为止；能接受回车发 CR+LF 的终端；设好后写盘再放行登录提示。密码不回显，也不出现在进程参数里 |
| 模拟启动测试 `qemu-userspace.py` | 屏蔽了 `rk1-enroll` 和 `serial-getty@ttyS2`，登录提示来自模拟机自带的串口服务，没有覆盖板上的配置，这是问题没被发现的原因 | 把镜像里的 `ttyS2` 登录配置原样装到模拟串口上，实际跑首次设置密码（含误按回车、两次不一致、CR+LF 三种情况）和登录，再重启确认不再提示 |

根分区已用空间比 0237 多 4,096 字节（新增的设置密码脚本）。根分区与 0237 的逐文件比较中，除上述三个文件外，只有构建日期带来的差异：系统账户的密码更改日期、Java 证书库和包管理数据库，与以往重建时相同。

## 2. 0237 实板首测情况（2026-12-05）

`20261201-0237-win1` 在一块 RK1 上用 RKDevTool 烧写并冷启动，串口日志显示：

- DDR 初始化为 LPDDR4X、2112 MHz、4 通道共 4 GiB。早期引导程序在 eMMC 上找到 p3 的 uboot（LBA 0x11e800），校验 ATF、U-Boot、OP-TEE 后跳入 U-Boot。
- U-Boot 从 p1 读 `/extlinux/extlinux.conf`，载入内核、initrd 和设备树。内核 `5.10.0-rk1-rt62`（PREEMPT_RT），控制台 `ttyS2`，8 核全部启动，根目录挂载自 p2，`/boot` 挂载自 p1。
- 进入多用户模式，NetworkManager 与 sshd 启动，`eth0` 千兆全双工连接。两路 CH397 USB 网卡识别为 `eth2`、`eth3`。
- 问题：首次设置密码第一次输入为空，两次不一致，服务失败，本次开机没有登录提示。重启后密码设好，但因第 1 节的 agetty 配置错误仍没有登录提示，板子无法登录。

其余提示不影响启动：早期引导程序在空 SD 卡槽上报 `Invalid GPT`、未装 SPI 闪存时报 `unrecognized JEDEC id`；原厂 U-Boot 先找 SylixOS 设备树失败，再按 extlinux 启动；`drm-logo` 保留内存、`usb2-phy illegal mode`、`autofs4` 缺失；约 32 秒时关闭未用的 SD 卡和 GPU 电源。

日志中还有 `Failed to initialize dvfs info cpu0`，CPU 调频可能未启用，CPU 停在启动频率（U-Boot 显示 1008 MHz）。这一项第 5 节要求上板确认。

## 3. 已烧 0237 的板子怎么处理

**办法一：重新烧写。** 用 [20261205-0343-win1](../20261205-0343-win1/) 的 ZIP 按其中 `README-Windows.txt` 升级。会清空 eMMC，第一次启动重新设置密码。

**办法二：就地修正（不清空 eMMC）。** 以下第 2、3 步在同一根分区和 initrd 的 QEMU 副本上演练通过，改完重启即出现 `rk1 login:`。第 1 步进入 U-Boot 命令行的按键只能在实板上确认。

1. 串口终端（1500000 8N1）里按住 `Ctrl+C` 再给板子上电，直到出现 U-Boot 提示符 `=>`。
2. 逐行输入下列命令。initrd 必须最后载入，因为 `${filesize}` 取的是最后一次载入的文件大小。几秒后出现 `bash-5.1#`，提示没有作业控制属正常现象。

   ```
   fatload mmc 0:1 0x00400000 /Image
   fatload mmc 0:1 0x08300000 /rk3588-evb7-openEuler.dtb
   fatload mmc 0:1 0x0a200000 /initrd.img
   setenv bootargs console=ttyS2,1500000n8 rw root=/dev/mmcblk0p2 rootfstype=ext4 rootwait init=/bin/bash
   booti 0x00400000 0x0a200000:${filesize} 0x08300000
   ```

3. 修改登录配置并写盘。`cat` 的输出中应有 `ExecStart=-/sbin/agetty --noclear -L 1500000 %I vt100`。

   ```
   sed -i 's/ - 1500000/ 1500000 %I/' /etc/systemd/system/serial-getty@ttyS2.service.d/baud.conf
   cat /etc/systemd/system/serial-getty@ttyS2.service.d/baud.conf
   sync
   ```

4. 断电再上电，正常启动后出现 `rk1 login:`，用 root 和已设的密码登录。连续输错 3 次密码，root 会被锁定 60 秒。

办法二只改登录配置，首次设置密码仍是 0237 的单次提示版本。已经设好密码的板子不受影响。如果密码还没设好，改完后的那次启动仍按 0237 的方式只提示一次：直接输入密码、回车、再输入一遍，不要先按回车；输错就断电重来，设好之前不会出现登录提示。

## 4. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件：第 1 分区为启动 FAT（内核、DTB、initrd、extlinux），第 2 分区为 ext4 根文件系统。82,998,580 字节，SHA-256 `d63edef85b9bb7fef4c3817a071f631630dbfb7e737db06e606806e5349aa85b`。 |
| `SHA256SUMS` | 整盘压缩件的 SHA-256。 |
| Windows 烧写包 | [20261205-0343-win1](../20261205-0343-win1/)。RKDevTool 的“升级固件”页只接受其中的 `update.img`（SHA-256 `14ff44685a9abfb1bea7abc9d156cd2d329acd120e0e518cbea85cc2ce27ecc4`），不能选这里的 `.img.xz` 或解压出的 `.img`。ZIP 的 SHA-256 为 `012c20aea89c852cf72b22bced617d0f4e2a52bce628ca05b3def79f0bb810bb`。 |
| `kernel/` | 沿用 `20261201-0237` 的内核产物与说明（DTB、配置、补丁、比对表）。 |
| `rootfs/` | 本批根文件系统、initrd、包清单、锁定表、can-utils 与构建日志。 |
| `boot/` | 分区、启动文件和容量的回读记录，打包日志。 |
| `validation/` | 发布回读（`readback.json`）和模拟首次启动（`qemu-userspace.result.json`、串口日志）。 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游提交 `521f1ae` 的全部改动。比 0237 多 `configs/rk1/rk1-enroll`，并改了 `inside.sh` 和 `qemu-userspace.py`。 |

## 5. 已完成的检查

| 检查 | 结果 |
|---|---|
| 包与 initrd | 170 个 RPM 校验 SHA-256 和 openEuler 签名后重新安装。包清单、启用的服务列表与 0237 相同。initrd 重新生成，与 0237 逐字节相同（SHA-256 `f1d40877…`）。 |
| 根分区比对 | 13,248 条路径中 11 条不同：第 1 节的三个文件，以及系统账户密码更改日期、Java 证书库、包管理数据库（构建日期带来的差异）。root 账户仍为锁定状态，等待首次设置。 |
| 整盘回读 | GPT、FAT、ext4、启动文件、内核嵌入配置、模块版本和 110 个原理图球位全部通过。与 0237 的回读结果相比，只有整盘校验值和两个由批次号生成的分区标识不同。[回读记录](validation/readback.json) |
| Windows 固件包 | 打包后重新解开 RKFW 与 RKAF，引导程序和六个成员与输入一致。DDR loader、U-Boot、分区位置和名称、开机命令与已在实板启动成功的 `20261201-0237-win1` 相同。RKDevTool 本批未在 Wine 中重测，构建机上已没有该程序。[核对记录](../20261205-0343-win1/verification.json) |
| 模拟首次启动 | QEMU 虚拟机用发布的根分区启动两次。第一次：误按回车、两次不一致后重新提示，CR+LF 终端输入成功，经板上同一份 `ttyS2` 登录配置出现 `rk1 login:` 并登录，系统状态 running、无失败服务。第二次：不再提示设置密码，直接登录。串口日志中没有密码。[结果](validation/qemu-userspace.result.json) · [串口日志](validation/qemu-userspace.serial.log) |

## 6. 构建步骤

在项目根目录执行。内核沿用 `20261201-0237` 的编译输出，根文件系统重新安装。

```bash
id=20261205-0343
new=deliverables/rk1-oe2203sp3-rt62/$id
old=deliverables/rk1-oe2203sp3-rt62/20261201-0237
export RK1_WORK=$PWD/tmp/rk1-$id RK1_DELIVERY=$PWD/$new TZ=UTC
mkdir -p $RK1_WORK/rootfs $RK1_WORK/pack $RK1_DELIVERY/{kernel,rootfs,validation}
for k in kernel-src kernel-out kernel-modules; do ln -s "$(readlink tmp/rk1-20261201-0237/$k)" $RK1_WORK/$k; done
cp -a tmp/rk1-20261201-0237/pack/tools $RK1_WORK/pack/                  # 本地 mtools
cp -a $old/kernel/. $RK1_DELIVERY/kernel/
cp -al $old/rootfs/rpms $RK1_DELIVERY/rootfs/
cp -a $old/rootfs/{*.lock.tsv,base-tools,base-src} $RK1_DELIVERY/rootfs/
# 构建容器不在本机时，从冻结输入载入
zstd -dc deliverables/rk1-oe2203sp3-rt62/20261128-0245/baseline/offline/rootfs-builder-images.tar.zst | docker image load
for phase in verify userspace finalize initrd; do
    RK1_PHASE=$phase bash openeuler-sbc-sig/scripts/build_rootfs.sh --spec rk1-light
done
RK1_BUILD_ID=$id bash openeuler-sbc-sig/scripts/build.sh --board evb7-openEuler
cp $new/boot/image.sha256 $new/SHA256SUMS
export PATH=$RK1_WORK/pack/tools/usr/bin:$PATH
k=$RK1_WORK/kernel-out
python3 tools/validate_rk1_release.py --kernel-tree $RK1_WORK/kernel-src --kernel-out $k \
    --modules-root $RK1_WORK/kernel-modules --dtb $k/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dtb \
    --image $k/arch/arm64/boot/Image --initrd $RK1_WORK/rootfs/initrd.img \
    --schematics "deliverables/rk1-oe2203sp3-rt62/20261128-0245/baseline/offline/3588资料（公开）.zip" \
    --disk $new/rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz --sha256sums $new/SHA256SUMS \
    --scratch-dir $RK1_WORK --json $new/validation/readback.json
python3 openeuler-sbc-sig/scripts/configs/rk1/qemu-userspace.py $k/arch/arm64/boot/Image \
    $RK1_WORK/rootfs/initrd.img $RK1_WORK/rootfs/rootfs.img $new/validation/qemu-userspace.serial.log \
    > $new/validation/qemu-userspace.result.json
PYTHONPATH=tools python3 tools/build_rk1_rkdevtool.py $new-win1 --release $new
```

## 7. 上板先测什么

1. 串口线接 J56（UART2 M0），1500000 8N1。第一次启动出现 `RK1 first boot: set the root password` 后，先直接按一次回车，确认提示“No password was entered”并重新要求输入；再正常设置密码，确认出现 `rk1 login:` 并能登录。重启一次，确认不再提示设置密码、直接出现 `rk1 login:`。
2. `cat /sys/devices/system/cpu/cpu*/cpufreq/scaling_cur_freq`，确认 CPU 频率是否符合实时应用的要求（见第 2 节的调频提示）。
3. 0237 说明第 5 节的接口项：三个 spidev 读 WHO_AM_I、`can0`/`can1` 收发、USB1 主机枚举、`i2cdetect -y 2`、`-y 3`。

## 变更记录

- 2026-12-05　首版，取代 `20261201-0237`。修正 `ttyS2` 串口登录配置，首次设置密码改为出错后重新提示，模拟启动测试改为实际跑板上的登录配置和首次设置密码。
