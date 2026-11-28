# RK1 板载存储引导、安装与恢复 · 20261128-0245

**文档目的**　帮助现场人员保留原板的启动固件，将这个批次的 openEuler 安装到板载闪存（eMMC），并能退回安装前的系统。

**适用读者**　负责原厂固件的板卡人员、负责安装与回退的台架人员，以及复建候选镜像的工程人员。

**所属部门（项目分工）**　启动与镜像组负责原厂引导分析、分区打包和恢复方法。系统集成与验收组负责上板操作和签发。

**主要内容**　先识别通用候选文件和同板副本，再核对原厂启动链、备份实盘、生成私有副本、临时启动和回退。最后说明构建端怎样复建这两个系统分区。

## 先分清手上的三个文件

**禁止把通用候选文件从扇区 0 整盘覆盖原板。** 该文件开头预留的固件区域填零，直接写入会擦掉原厂启动材料。候选已通过离线回读，具体 RK1 板号、最小实装容量、空白 eMMC 恢复和断电自动启动仍待现场验证。

| 文件 | 用途 | 怎样确认拿对了 |
|---|---|---|
| 通用候选 `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 提供第一分区 p1 的启动文件和第二分区 p2 的根文件系统。 | 压缩件 82,776,020 字节，解压后 600,834,048 字节。SHA-256 是按文件内容计算的校验值，本批压缩件为 `eeeddf13fa32679be30afb415e2cf2c89cce4b10bf1797b55253b501ec9df1d6`。 |
| 原板备份 `factory-user.img` | 保存这块 eMMC 安装前整个用户区，用于回退。 | 记录卡片识别码（CID）、字节数和整区校验值。原始备份放在独立介质，保持只读。 |
| 同板私有副本 `rk1-same-device.img` | 在原板备份的副本中装入候选 p1/p2，保留原板早期启动材料。仅用于生成它的那一块板。 | p1/p2 分别与候选的两个分区逐字节对应。另记私有副本的整区校验值，现场写后核对。这份文件可能含原板用户数据，存放在该板私有备份盘。 |

验收时分别登记压缩件、p1、p2 和同板私有副本的 SHA-256。若要求签发与实板整个用户区逐字节相同的镜像，需要以该板实际回读、通过冷启动的同一恢复镜像单独签发。[本批分区和文件校验值](image-layout.json) · [候选整盘回读](../validation/candidate-readback.json)

## 原厂引导如何找到下一步

1. **初始化内存。** 原厂升级包 `board-input/evb7/rk3588-sylixos-update.img` 为 33,561,162 字节，SHA-256 为 `81fc10ee55b4916c744b66bd0e2344ee9bdf1a02d14e17dd879968252c53b1c2`。其中 `MiniLoaderAll.bin` 有 471,488 字节。用 `rkdeveloptool` 1.0.0 解包得到六项，包含通用串行总线（USB）下载用的内存初始化程序、USB plug 以及 FlashHead、FlashData、FlashBoot。FlashData 含板载内存（DDR）初始化版本 V1.13。文件内的偏移是升级容器的位置。板上启动标识块（IDB）、冗余副本和独立 boot0/boot1 硬件区的实际配置仍需回读。[MiniLoader 解包记录](miniloader-unpack.txt)
2. **找到原厂固件。** FlashBoot 内含早期引导程序 SPL（U-Boot 的精简加载程序）2017.09-g5f53abfa1e。在分析到的 eMMC 代码路径中，SPL 按名称查询 `uboot` 分区，成功后用其起始扇区。失败时会输出 `spl: partition error`，尝试扇区 `0x4000`。本批原厂固件实际在 `0x2000`，`0x4000` 是旧 `syboot`。因此同板副本在 p3 保留原 `uboot` 分区的名称、范围、类型、全局唯一标识（GUID）和属性。p3 的物理位置仍在 p1 之前。实板实际经过的分支要用串口日志确认。[SPL 查询记录](spl-lookup.txt)
3. **装入 U-Boot。** 原厂 `uboot.img` 是 FIT（封装多个固件组件的镜像）。两个 2 MiB 槽内容相同，每槽含 U-Boot、三段 Arm 可信固件（ATF）、可信执行环境（OP-TEE）和 U-Boot 使用的设备树。六段 SHA-256 与 FIT 内记录相符。默认配置为 `conf`。签名节点有算法和密钥提示，缺签名值 `value`。板上是否启用安全启动以及验签策略仍须核实。设备树里的板型字符串分别为 `Rockchip RK3588 Evaluation Board` 和 `Rockchip RK3588 CORE LP4 V10 Board`，现场仍要登记实装板号和版次。[FIT 内容](factory-fit.txt) · [原包和解包件对应关系](factory-readback.txt)
4. **选择启动文件。** 包内的 U-Boot 2017.09-gad4f289-dirty 默认 `bootdelay=0`。默认启动命令 `bootcmd` 先执行 `gpt fixup`，再从旧 p2 读 `boot.dtb`、`boot.bin` 后跳转。原厂 `syboot` 文件系统中的这两个文件和 `logo.bmp` 已回读比对。包内另含 `sysboot`、`booti` 和 `boot_extlinux`，可据此在板上核查临时启动条件。原厂环境变量的实际保存介质、偏移、大小和冗余方式未知。只有证实保存范围与两个系统分区及两端分区表互不重叠后，才能考虑用 `saveenv` 持久化配置。[原厂启动文件回读](factory-syboot-fat.txt)

## 读懂候选分区图

GUID 分区表（GPT）记录各分区在哪里开始和结束。下表给出逻辑块地址（LBA），每扇区 512 字节，首尾扇区均计入。原厂布局依据包内 `parameter.txt`，实际安装以这块板的回读为准。MiB 为 1,048,576 字节。

| 扇区范围 | 原板材料或本批用途 | 同板迁移时怎样处理 |
|---|---|---|
| 0–33 | 保护性主引导记录（PMBR）、主 GPT 及分区项 | 更新分区表，保留原板前 446 字节。 |
| 34–8191 | 厂包未声明，可能含启动标识或厂商状态 | 保留原字节，逐段核对。 |
| 8192–16383 | 原厂 `uboot`，4 MiB | 原地保留两个 FIT 槽，作为名为 `uboot` 的 p3。 |
| 16384–40959 | 原厂 `syboot`，12 MiB | 保留原字节。若恢复旧系统，还需还原旧分区表与原 `filesys` 文件内容。 |
| 40960–131071 | 候选 p1，44 MiB 的 FAT32 启动文件系统，标签 BOOT，带可启动标志 | 从旧 `filesys:grow` 起点写入。p1 的 SHA-256 为 `45c3c160c84960f623ebf569affe33fefb144fa80ed00348abe751326eda4e5a`。 |
| 131072–1171455 | 候选 p2，508 MiB 的 ext4 根文件系统，保存运行时所见的 `/` | p2 的 SHA-256 为 `8cf9d01654635d3e3f38bb365637266bf0c5ad58ab749687352caef5eec5caf9`。 |
| p2 后至盘尾 | 候选按 MiB 对齐，最后 33 个扇区存备用分区项和 GPT 头 | 将备用 GPT 放到该板实际容量的末端，核对 p2 与备用表之间保留的字节。 |

U-Boot 从 p1 的 `/extlinux/extlinux.conf` 读菜单，载入内核 `/Image`、二进制设备树（DTB）`/rk3588-evb7-openEuler.dtb` 和初始根文件系统 `/initrd.img`。菜单的 `append` 行取自本次 DTB 的 `/chosen/bootargs`。`console=ttyS0,1500000n8` 选 Linux 串口控制台，`root=/dev/mmcblk0p2` 与 `rootfstype=ext4` 选第二分区，`rootwait` 要求内核等存储设备就绪。

p1 按文件总字节数增加 10% 和 4 MiB，再向上按 MiB 对齐，最低 40 MiB，以容纳 FAT32 的分配表和数据簇。p2 直接使用根文件系统组交接的完整 ext4 文件。本批回读 p1 可用 7,633,920 字节，p2 已用 356,667,392 字节、可用 176,009,216 字节，保留块为零。

## 现场一　识别原板和两个串口

在原厂系统可用时记录板号、硬件版次、DDR、eMMC 容量和 CID、可编程逻辑器件（FPGA）版本、供电、U-Boot 版本。核查 eMMC 扩展配置寄存器（EXT_CSD）中的启用启动区。确认 USB0 能进入原厂救援模式，取得匹配的恢复工具，弄清哪些引导介质须另作备份。

Linux 日志走 UART0 异步串口，经 FPGA 透传。原调试座 J56 接 UART2。给两条线分别贴上名称，在上电前开始采集。记录最早的固件输出、U-Boot 提示符和 Linux 登录提示分别出现在哪一路。若 `bootdelay=0` 导致无法进入提示符，先验证板商的救援入口，再安排迁移。

在实际 U-Boot 提示符下记录 `version`、`bdinfo`、`mmc list`、`mmc info`、`mmc part`、`help sysboot`、`help booti`。用 `printenv bootcmd bootdelay devtype devnum kernel_addr_r ramdisk_addr_r fdt_addr_r scriptaddr` 保存相关启动变量。U-Boot 的设备编号与 Linux 的设备名分别记录。

## 现场二　从独立救援系统备份

卸载目标 eMMC 上所有分区并停用其交换区。确认 `EMMC` 是这块板的 eMMC 用户区块设备，`SAFE` 是独立备份盘上的一个新私有目录。以下命令从目标读取数据。先比对卡片编号、字节数和实际扇区大小，再备份整个用户区。boot0/boot1 是独立硬件区，各自备份。防重放保护存储区（RPMB）需按原厂方案单独核定。

```bash
set -eu
: "${EMMC:?target eMMC user area}" "${SAFE:?external private backup directory}"
umask 077
lsblk -o NAME,PATH,TYPE,SIZE,RO,MOUNTPOINTS "$EMMC"
blockdev --getss "$EMMC"
blockdev --getsize64 "$EMMC"
cat "/sys/class/block/${EMMC##*/}/device/cid" > "$SAFE/factory.cid"
sfdisk --dump "$EMMC" > "$SAFE/factory.sfdisk"
sgdisk --backup="$SAFE/factory.gpt" "$EMMC"
# 使用新的独立备份目录。以下命令需要完整设备读取权限。
dd if="$EMMC" of="$SAFE/factory-user.img" bs=4M iflag=fullblock conv=excl,fsync status=progress
test "$(stat -c %s "$SAFE/factory-user.img")" = "$(blockdev --getsize64 "$EMMC")"
(cd "$SAFE" && sha256sum factory-user.img > factory-user.sha256)
test "$(sha256sum "$EMMC" | cut -d' ' -f1)" = "$(cut -d' ' -f1 "$SAFE/factory-user.sha256")"
for part in boot0 boot1; do
    if test -b "$EMMC$part"; then
        dd if="$EMMC$part" of="$SAFE/factory-$part.img" bs=1M conv=excl,fsync
        cmp "$EMMC$part" "$SAFE/factory-$part.img"
    fi
done
```

**继续条件**　备份文件大小等于实盘用户区大小，第二次从原盘读出的整区哈希与备份一致，所需引导区已经另存，能从独立介质找回原件及可信哈希。恢复入口未确认或哈希不一致时，先解决备份问题。

## 现场三　先在备份副本上转换

在控制主机上设置 `D` 为本批交付目录的绝对路径，使用同一块私有备份盘的 `SAFE`。转换脚本只接受普通文件和全新的输出路径。它核对原厂三分区、两个固件区的完整哈希、备份容量及主备 GPT，在私有副本中迁入 p1/p2 后再次回读。**布局、容量、固件哈希或环境范围与已分析板型有出入时，保留原盘和备份，向板卡负责人取得对应版次的分区图、固件与环境位置并复核。此时停在写板之前。**

```bash
IMG="$D/rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz"
(cd "$D" && sha256sum -c boot/image.sha256)
python3 "$D/boot/prepare-on-backup.py" --backup "$SAFE/factory-user.img" \
  --backup-sha256 "$(cut -d' ' -f1 "$SAFE/factory-user.sha256")" \
  --candidate "$IMG" --layout "$D/boot/image-layout.json" \
  --output "$SAFE/rk1-same-device.img"
sgdisk -p "$SAFE/rk1-same-device.img"
sgdisk -v "$SAFE/rk1-same-device.img"
```

## 现场四　核对写回并临时启动

只有备份和救援条件满足、授权台架负责人确认旧 `filesys` 可被替换时，才用该设备已验证的恢复工具把**同板私有副本**写回原 CID 对应的用户区。在系统首次启动修改根分区前，回读 GPT 两端、整个 p1/p2、原厂 FIT 和启动区。将 p1/p2 与本批分区哈希比对，固件区与原板备份比对，记录同板副本哈希及结果。

进入 U-Boot 后选择已识别的 eMMC 编号 `devnum`。根据 `bdinfo`、固件保留内存和文件的实际大小，分别确定内核、DTB、initrd、启动菜单的装载地址。样本内置的 `kernel_addr_r=0x00400000` 与菜单接收地址 `scriptaddr=0x00500000` 只差 1 MiB，必须检查整段内存是否重叠。用临时 `setenv` 设置本板已核实的值，保留原有持久环境。确认 `help sysboot` 的语法，再列目录和启动。

```text
mmc dev ${devnum} 0
mmc info
mmc part
fatls mmc ${devnum}:1 /
fatls mmc ${devnum}:1 /extlinux
sysboot mmc ${devnum}:1 any ${scriptaddr} /extlinux/extlinux.conf
```

登录后检查 `/proc/cmdline`、`uname -r`、`findmnt /`、`findmnt /boot` 和设备树 model。保留 UART0 登录日志，再按台架单做热重启与断电启动。若首次试启动失败，用已验证的救援入口返回。自动启动配置须等环境保存位置、SPL 取固件和多轮断电启动都在该板验证之后再签发。[台架验收单](../bench/台架验收.md)

## 现场五　需要回退时恢复原件

经授权后从独立 Linux 救援系统操作，卸载原板 eMMC 的所有分区并停用交换区。确认 `SAFE` 在独立介质，原始备份的可信哈希可核查。下列命令先比对设备类型、原板 CID、容量、挂载状态及备份哈希，然后整区写回 **`factory-user.img`**。任何核对失败即停止。这一步会覆盖当前用户区。

```bash
set -eu
: "${EMMC:?original user-area device}" "${SAFE:?external private backup directory}"
test -b "$EMMC"
test "$(lsblk -nd -o TYPE "$EMMC")" = disk
test -z "$(lsblk -nr -o MOUNTPOINTS "$EMMC" | tr -d '[:space:]')"
cmp "$SAFE/factory.cid" "/sys/class/block/${EMMC##*/}/device/cid"
test "$(stat -c %s "$SAFE/factory-user.img")" = "$(blockdev --getsize64 "$EMMC")"
(cd "$SAFE" && sha256sum -c factory-user.sha256)
dd if="$SAFE/factory-user.img" of="$EMMC" bs=4M iflag=fullblock conv=nocreat,fsync status=progress
test "$(sha256sum "$EMMC" | cut -d' ' -f1)" = "$(cut -d' ' -f1 "$SAFE/factory-user.sha256")"
```

写后核对整区哈希，并复验原厂系统登录、原始分区表、原厂环境和旧业务数据。只还原分区表会让旧 `filesys` 指向已覆盖的数据。若另行修改过 boot0/boot1 等引导介质，还须按本板原配置恢复相应介质。本文的实板步骤待现场执行。

## 构建人员怎样复建与查证

从仓库根执行。需要 Python 3.11+、xz、mtools、dosfstools、gdisk、util-linux、e2fsprogs、设备树编译器 dtc，以及同批的 `tools/rk1_userspace.py`、`tools/validate_rk1_release.py`。`W` 指本次工作目录，`D` 指交付目录，`S` 指单板构建脚本目录。打包流程仅在 W/pack 与 D 下创建普通临时文件，无须挂载或分配回环设备。[工具版本](tools.txt)

```bash
export RK1_BUILD_ID=20261128-0245
W="$PWD/tmp/rk1-$RK1_BUILD_ID"
D="$PWD/deliverables/rk1-oe2203sp3-rt62/$RK1_BUILD_ID"
S="$PWD/openeuler-sbc-sig/scripts"
export PATH="$W/pack/tools/usr/bin:$PATH"
python3 "$D/boot/inspect-factory.py" board-input/evb7-image-unpacked
python3 "$D/boot/test-pack.py"
```

恢复单板构建脚本时，从冻结的提交 `521f1ae01de979bf4c18d577be2c18cd1f2e9824` 新建检出目录。在其中运行 `git apply "$D/baseline/sbc-before.patch"`，将 `$D/baseline/evb7-openEuler.conf` 复制到 `scripts/boards/evb7-openEuler.conf`，再运行 `git apply "$D/boot/rk1-sbc-pack.patch"`。这份补丁涉及六个引导和打包文件，根文件系统的脚本另依该组交接材料还原。[冻结提交](../baseline/repositories.tsv) · [根文件系统交接](../rootfs/HANDOFF.md)

宿主缺少 mtools 时，可在 `$W/pack/tools` 中运行 `apt-get download mtools=4.0.43-1build1`，再执行 `dpkg-deb -x mtools_4.0.43-1build1_amd64.deb .`。本工作区已解出该版，系统没有 mcopy 时打包器会寻找这份副本。复查 MiniLoader，可将 `REPO` 设为仓库绝对路径，在新的临时目录运行 `rkdeveloptool unpack "$REPO/board-input/evb7-image-unpacked/MiniLoaderAll.bin"`。用交叉工具链的 `objdump -D -b binary -m aarch64 FlashBoot` 可核对 SPL 指令。

内核组交接 `$W/kernel-src`、`$W/kernel-out` 中的 Image、DTB、.config 与内核版本，另有 `$W/kernel-modules` 和 `$D/kernel/KERNELRELEASE`。`kernel-out/source` 必须指回本次源码工作树。根文件系统组交接 `$W/rootfs/rootfs.img` 和 `$W/rootfs/initrd.img`。文件齐备后运行以下命令。

```bash
set -o pipefail
bash "$S/build.sh" --board evb7-openEuler 2>&1 | tee "$W/pack/production-pack.log"
(cd "$D" && sha256sum -c boot/image.sha256)
```

仅生成 FAT 启动分区可用 `bash "$S/build_boot.sh" --board evb7-openEuler`，输出 `$W/pack/boot.img`。整盘也可从 `bash "$S/gen_image.sh" --board evb7-openEuler` 进入。脚本检查 Arm 64 位内核及内嵌配置、模块版本和索引、initrd 与根系统中可执行文件及其解释器、挂载配置 `fstab`。压缩后执行 `xz -t`，重新解压并回读两份 GPT、预留区、两个分区和四个启动文件。相同构建号下若已有内容不同的输出，脚本报错。交付目录的总校验清单由集成与验收负责人统一维护。

早期的小文件试验验证了重复打包、模拟迁移和异常输入的拒绝行为。随后用本批候选和 768 MiB 的模拟原厂盘验证了 p1/p2 的实际位置、原厂 p3 与盘尾 GPT。上述试验均在普通文件上进行。RK1 实板冷启动、恢复通路和持久环境仍须按现场步骤验收。[小文件试验](fixture-readback.log) · [缺少内核时的入口记录](entry-incomplete.txt) · [本批模拟迁移记录](../validation/candidate-migration-rehearsal.log)

## 变更记录

- 2026-11-28　按识别介质、同板备份、文件转换、写后核对、临时启动及回退的现场顺序重写说明，补入本批实际分区与哈希，标明项目分工及尚待真板确认的条件。
