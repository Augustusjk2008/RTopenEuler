# RK1 eMMC 引导与整盘打包交接 · 20261128-0245

候选载荷的 p1 是 FAT32/extlinux，p2 是 ext4 根文件系统。镜像保留前部固件空间，文件内该区填零。原厂 eMMC 迁移使用同一台设备的完整备份生成私有副本，再核对两个分区的哈希。**将通用候选文件从扇区 0 整盘覆盖会擦除原有启动链。空白 eMMC 恢复及无人值守冷启动尚待台架验证。**

## 原厂材料能确定什么

本节基于工作区的升级包和解包文件。交接时没有取得实际板卡环境、CID、EXT_CSD 或冷启动日志。

| 证据 | 实际读到的内容 | 部署影响 |
|---|---|---|
| 原厂包 | `board-input/evb7/rk3588-sylixos-update.img`，33,561,162 字节，SHA-256 `81fc10ee55b4916c744b66bd0e2344ee9bdf1a02d14e17dd879968252c53b1c2` | 保留原包及配套原厂工具。恢复前核对板号、DDR 配置、USB0 恢复通路和工具版本。 |
| `MiniLoaderAll.bin` | 471,488 字节，`LDR ` 容器。用 rkdeveloptool 1.0.0 的文件解包命令读出 6 项，含 USB DDR、USB plug、FlashHead、FlashData、FlashBoot。FlashData 内含 DDR V1.13，FlashBoot 内含 U-Boot SPL 2017.09-g5f53abfa1e。 | 容器内偏移只描述打包格式。设备上的 IDB 位置、副本和 eMMC boot0/boot1 配置要从板上回读。打包器不把这个容器写进预留区。 |
| `uboot.img` | 4 MiB，前后两个 2 MiB 槽完全相同。每槽含 U-Boot、三段 ATF、OP-TEE 和 U-Boot DT，六段 SHA-256 与各 FIT 子节点逐一吻合。默认配置 `conf`。签名节点有算法与 key hint，缺 `value`。 | 内容哈希通过。secure-boot 熔丝、实际验签策略和该机固件匹配情况须另外取证。 |
| 板型字符串 | U-Boot DT 为 `Rockchip RK3588 Evaluation Board`，syboot 的 DT 为 `Rockchip RK3588 CORE LP4 V10 Board`。 | 字符串不足以给实装 RK1 硬件版次签发兼容结论。 |
| 默认环境 | U-Boot 2017.09-gad4f289-dirty；`bootdelay=0`；`bootcmd` 执行 `gpt fixup`，从旧 p2 FAT 读取 `boot.dtb`、`boot.bin` 后跳转；同时嵌有 `sysboot`、`booti` 和 `boot_extlinux`。 | 新 p2 是 ext4。首先确认可以中断启动，读取设备实际环境与内存布局，使用一次性命令验证。 |
| **SPL 引导入口** | FlashBoot 的 eMMC 代码引用字符串 `uboot` 查询分区，成功路径用返回的起始扇区。错误路径打印 `spl: partition error`，再带参数 `0x4000` 尝试加载。原厂 FIT 在 `0x2000`，`0x4000` 是旧 syboot。 | 同板备份迁移保留原 `uboot` GPT 条目的名字、范围、类型、GUID、属性，放在 p3；Linux 仍使用 p1/p2。只保存原 FIT 字节并删除名字无法据此保证启动。实际执行分支待串口观测。 |

原始证据见 `factory-readback.txt`、`factory-fit.txt`、`factory-syboot-fat.txt`、`miniloader-unpack.txt`、`spl-lookup.txt`。六个包级解出文件逐字节匹配原 RKFW 升级容器中的数据；syboot FAT 回读的三个文件也与解包目录逐字节一致。原厂环境的持久化后端、偏移、大小、冗余策略尚未确定；使用 `saveenv` 前须证明这些范围与 p1、p2、GPT 两端互不重叠。

若验收条款要求“实板 user area 整区与交付文件同一哈希”，需另行签发并复测具体设备的恢复镜像。保留每台板的固件/环境会使同板私有副本的整区哈希有别于通用候选包；分区级验收应同时记录候选压缩件、p1、p2 和实机私有副本的哈希。

## 扇区布局和容量

逻辑扇区均为 512 字节，端点包含在区间内。原厂信息来自包内 `parameter.txt`，安装时以该设备的回读为准。

| LBA | 原厂声明或作用 | 候选文件或同板副本 |
|---|---|---|
| 0–33 | PMBR、主 GPT 和分区项 | 新建主 GPT；私有副本保留原始前 446 字节。 |
| 34–8191 | 厂包未声明的原始区域，可能含 IDB、厂商状态等 | 候选文件全零；迁移副本逐字节核对原数据。 |
| 8192–16383 | `uboot`，4 MiB | 副本保留两个原厂 FIT 槽，并保留 p3 名称 `uboot`。 |
| 16384–40959 | 原 `syboot`，12 MiB FAT，含 `boot.dtb` 和 `boot.bin` | 候选保留空间，私有副本保留原字节。恢复旧系统还需恢复原分区表及 filesys。 |
| 40960 起 | 原 `filesys:grow` 从此开始 | 新 p1 FAT32（标签 BOOT，GPT 项标记可启动），紧接 p2 ext4；原 filesys 位于转换范围。 |
| p2 末端之后 | 视实际容量而定 | 候选文件向上取整到 MiB，末 33 扇区为备用分区项和 GPT 头。私有副本把备用 GPT 定位到真实容量末端，逐字节核对间隙。 |

p1 含 `/Image`、`/rk3588-evb7-openEuler.dtb`、`/initrd.img` 和 `/extlinux/extlinux.conf`。`append` 来自此次 DTB 的 `/chosen/bootargs`，检查唯一的 `console=ttyS0,1500000n8`、`root=/dev/mmcblk0p2`、`rootfstype=ext4` 和 `rootwait`。p1 容量按有效文件字节加 10% 和 4 MiB、向上对齐为 MiB；40 MiB 下限用于容纳 FAT32 两份 FAT 和簇数要求。p2 使用根文件系统组提供的完整 ext4 容器。打包阶段未重复增加根分区余量。正式输入合成成功后，`image-layout.json` 记录精确区间、镜像逻辑大小、压缩大小、FAT 可用空间、ext4 已用/空闲/保留字节和分区哈希。最小实装 eMMC 的扇区数须在真板确认。

## 复建与验证

从工作区根执行。需要 Python 3.11+、xz、mtools、dosfstools、gdisk、util-linux、e2fsprogs、dtc 和同一修订的 `tools/rk1_userspace.py`、`tools/validate_rk1_release.py`。本构建使用的版本见 `tools.txt`。两个普通文件临时目录分别在 W/pack 与 D 下创建；无 mount、loop、设备写入和全局解除映射。

```bash
export RK1_BUILD_ID=20261128-0245
W="$PWD/tmp/rk1-$RK1_BUILD_ID"
D="$PWD/deliverables/rk1-oe2203sp3-rt62/$RK1_BUILD_ID"
S="$PWD/openeuler-sbc-sig/scripts"
export PATH="$W/pack/tools/usr/bin:$PATH"
python3 "$D/boot/inspect-factory.py" board-input/evb7-image-unpacked
python3 "$D/boot/test-pack.py"
```

恢复 SBC 脚本时，以 `../baseline/repositories.tsv` 中实际冻结的 SBC 提交 `521f1ae01de979bf4c18d577be2c18cd1f2e9824` 为起点。在新检出目录按顺序应用 `git apply "$D/baseline/sbc-before.patch"`，将 `$D/baseline/evb7-openEuler.conf` 复制到 `scripts/boards/evb7-openEuler.conf`，再执行 `git apply "$D/boot/rk1-sbc-pack.patch"`。此补丁仅覆盖引导与打包的六个文件。另按 rootfs 交接材料还原其脚本。

宿主缺少 mtools 时，可在 `$W/pack/tools` 中运行 `apt-get download mtools=4.0.43-1build1`，再执行 `dpkg-deb -x mtools_4.0.43-1build1_amd64.deb .`。工作区已解出该版本，板型打包入口在系统无 mcopy 时会使用这份用户级工具。复查 MiniLoader 时，在新建临时目录中运行 `rkdeveloptool unpack "$REPO/board-input/evb7-image-unpacked/MiniLoaderAll.bin"`，其中 `REPO` 是工作区绝对路径。使用交叉工具链的 `objdump -D -b binary -m aarch64 FlashBoot` 可重读上述 SPL 指令。

内核和 rootfs 构建完成后执行下列命令。输入是 W/kernel-src，W/kernel-out 中的 ARM64 Image、DTB、.config 和内核版本，W/kernel-modules，D/kernel/KERNELRELEASE，以及 W/rootfs 下的 rootfs.img、initrd.img。该入口消费这些已完成的交接物。内核树的 `kernel-out/source` 必须指回本次 worktree。

```bash
set -o pipefail
bash "$S/build.sh" --board evb7-openEuler 2>&1 | tee "$W/pack/production-pack.log"
(cd "$D" && sha256sum -c boot/image.sha256)
```

单独生成 FAT 可用 `bash "$S/build_boot.sh" --board evb7-openEuler`，输出 W/pack/boot.img。独立整盘入口是 `bash "$S/gen_image.sh" --board evb7-openEuler`。打包器检查 ARM64 内核、嵌入配置、release、对应模块索引、initrd 与根系统 ELF 解释链和 fstab，压缩后执行 `xz -t`，再从压缩件解出并回读两套 GPT、原厂预留区、两个分区的完整内容以及 FAT 四个文件。最后才公布 D 下的候选文件和 D/boot 下的哈希、布局记录。相同构建号下已存在且内容不同的输出会导致明确报错。D 根的总 `SHA256SUMS` 由集成端签发。

`fixture-readback.log` 是小文件试验。两次独立合成使用同一份 ext4 输入、固定构建号和时间，FAT、原始整盘和 xz 各自同哈希。较大容量的模拟原厂盘只含虚构用户数据和原包的两个已知分区；迁移试验核验了 p3、保留区域及盘尾 GPT。`entry-incomplete.txt` 记录正常构建入口在正式 Image 缺失时的拒绝结果。上述记录不代替正式输入整盘回读和冷启动证据。

## 同板安装与恢复

1. 在原厂系统正常可用时登记 RK1 板号、DDR、eMMC 容量和 CID、FPGA 版本、U-Boot 版本、供电与串口。记录 `version`、`bdinfo`、`mmc list`、`mmc info`、`mmc part`、`help sysboot`、`help booti`，用选择性 `printenv bootcmd bootdelay devtype devnum kernel_addr_r ramdisk_addr_r fdt_addr_r scriptaddr` 保存启动所需字段。J56 与 FPGA 转接 UART0 分开采集。实测 ROM/loader 进入方式，并由原厂确认恢复工具、环境区域及需要另外备份的 boot0/boot1 或其他介质。
2. 从独立救援系统、卸载所有目标分区后，确认 `EMMC` 指向该板 eMMC 用户区，`SAFE` 指向独立备份盘的私有目录。示例中的读取应在授权台架执行。boot0/boot1 若存在，分别保存；RPMB 的访问和恢复按原厂流程另行核定。获取容量与两次相同的读回哈希后，保留原件只读。示例不写 eMMC。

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
# 独立、尚无同名文件的备份目录；从这里起必须有完整设备读取权限。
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

3. 若回读与已分析的原厂三分区、FIT 和 syboot 哈希完全一致，且环境后端、两端 GPT 与目标分区均通过地址审核，可先在**普通备份文件**上演练转换。脚本检查备份和候选 SHA-256，仅在新文件中替换 GPT 与 p1/p2，并验证 p3 原厂条目、两个文件系统、未写区域及备用 GPT。副本含该板原有数据，留在该板私有备份盘。工具拒绝设备文件和已有输出。布局不匹配时，先取得相应版次固件和分区图；不套用固定偏移。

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

4. 满足恢复链路、同板身份、原厂材料和容量条件后，由授权台架负责人依该设备已验证的恢复工具，将**同板私有副本**写回匹配的 user area。先审查旧 filesys 范围被替换的影响。回读主、备 GPT 以及整段 p1、p2，核对 `image-layout.json` 的哈希，另核对原厂 FIT 和启动区。通用候选哈希与同板私有副本哈希分别登记。可先减少硬件变量，用板商提供的 RAM/外部救援启动链进入 U-Boot 后临时引导。
5. 中断 U-Boot，核实 eMMC 的 U-Boot 编号、当前用户区和 FAT 内容。根据 `bdinfo`、固件保留内存与本次各文件的**真实字节数**划出互不重叠的 kernel、DTB、initrd、PXE 配置接收区。内置样本 `kernel_addr_r=0x00400000` 与 `scriptaddr=0x00500000` 相隔仅 1 MiB，必须核对。若需要调节这些变量，使用一次性 `setenv`。下例中 `devnum` 和 `scriptaddr` 应先置为该板已核实的值，且 `help sysboot` 显示对应语法。

```text
mmc dev ${devnum} 0
mmc info
mmc part
fatls mmc ${devnum}:1 /
fatls mmc ${devnum}:1 /extlinux
sysboot mmc ${devnum}:1 any ${scriptaddr} /extlinux/extlinux.conf
```

6. 串口确认 `/proc/cmdline`、`uname -r`、`findmnt /`、`findmnt /boot` 和设备树 model。保存 UART0 日志，测试重启与掉电。首轮使用临时环境；出现失败时回到已验证的 USB0/救援入口。若需回退，从独立救援环境用既有恢复工具还原**同一设备已验证的原始 user area 全备份**，回读全区哈希，并恢复实际被更改过的其他引导介质或环境。只恢复旧 GPT 会使旧 filesys 指向已改写的内容。环境持久化方案、SPL/FIT 查找实测和多轮断电冷启动全部通过之后，才能签发自动启动配置。

### 已授权同板的 user area 回退命令

以下是从独立 Linux 救援系统执行的回退步骤。前提是生产负责人已批准回退，原板上所有 eMMC 分区均已卸载、交换区已停用，`SAFE` 在独立介质，原始备份哈希已存于可信位置。命令核对原板 CID、设备类型、整盘字节数及备份哈希。整区覆盖只针对能够从完整副本回退的原板。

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

上述回退以已校验的原始备份的内容为准；复验包括原厂系统登录、原分区表、环境及旧业务数据回读。boot0/boot1 等单独介质的恢复须依本机原配置执行。本工作未对任何物理板执行上述操作。
