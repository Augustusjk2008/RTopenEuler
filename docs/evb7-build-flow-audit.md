# EVB7 第一阶段构建流程核查

**文档目的**　说明第一阶段怎样把 RK1 的板级配置接入 openEuler 构建脚本，以及哪些旧步骤在当前批次已经替换。

**适用读者**　维护板型配置、排查设备树或接手镜像构建的工程人员。

**所属部门（项目分工）**　启动与镜像组负责板型配置和打包流程。内核与实时移植组提供板卡描述，系统集成与验收组核对输出。

**主要内容**　沿着“板型配置 → 编译硬件描述 → 生成启动菜单 → 检查启动目录”追踪第一阶段的输入和输出，并给出当前候选版的入口。

## 第一阶段怎样选板

单板计算机（SBC）的构建脚本支持多个板型。第一阶段选择 `evb7-openEuler`，让脚本使用 RK3588 主处理器 RK1 对应的设备树。设备树描述内核应当怎样使用板上的硬件。源码文件扩展名为 `.dts`，编译出的二进制设备树称为 DTB。

以下节选来自第一阶段板型配置的冻结副本。原文件位于 `openeuler-sbc-sig/scripts/boards/evb7-openEuler.conf`。[第一阶段配置原文](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/baseline/evb7-openEuler.conf)

```sh
ubootconfig=
dtb_name=rk3588-evb7-openEuler
platform=rockchip
soc_name=rk3588
arch=arm64
bootmode=extlinux
part_table=gpt
boot_size=256
```

`arch=arm64` 选择 64 位 Arm 架构。`bootmode=extlinux` 让引导程序 U-Boot 按文本配置选择内核及其参数。GUID 分区表（GPT）负责记录分区位置。这里的 `boot_size=256` 是第一阶段的启动分区大小配置，单位为 MiB。板型当时没有设置预编译 U-Boot 的来源目录 `local_uboot_dir`。`POST_BOARD_OVERLAY` 会从 `scripts/bin/linux-firmware/ap6398s/` 补入 AP6398S 无线固件，缺少该目录时给出构建警告。

## 哪些步骤能核对板级配置

1. 在内核设备树目录的 Makefile 中，`dtb-$(CONFIG_ARCH_ROCKCHIP) += rk3588-evb7-openEuler.dtb` 把 RK1 加入 Rockchip 编译目标。在已准备好配置和交叉工具链的内核源目录，可用 `make ARCH=arm64 rockchip/rk3588-evb7-openEuler.dtb` 检查单板目标，用 `make ARCH=arm64 dtbs` 批量检查。缺少内核配置工具时，另有 C 预处理器和设备树编译器（DTC）的核对方法。[第一阶段内核兼容性说明](evb7-kernel-compatibility.md)
2. 第一阶段 `scripts/build_boot.sh` 在内核构建或命中旧缓存后调用 `PREPARE_BOARD_DTB`，将工作区里的 RK1 板级源文件带入内核树并重新编译 DTB。它读取该文件的 `/chosen/bootargs`，写入 `extlinux.conf` 的 `append` 行，让 Linux 使用 UART0 串口控制台和板载闪存（eMMC）的第二分区。
3. 核对启动目录中的 `Image`（内核）、`initrd.img`（挂载根分区前使用的小型文件系统）、RK1 的 DTB 和 `extlinux/extlinux.conf`（启动菜单）。当时的验证范围是设备树与启动菜单的对应关系。暂存内核和 initrd 的来源及限制另有记录。[第一阶段启动目录核对](evb7-openEuler-boot-validation.md)

## 为什么第一阶段停在启动目录

旧 `scripts/build.sh` 会串联 U-Boot、启动分区、根文件系统和整盘合成。旧 `scripts/gen_image.sh` 需要 `boot.img` 和 `rootfs.img`，其 Rockchip 分支还会把固件写到镜像的固定位置。第一阶段核查板级配置时未调用这个整盘步骤，也未生成原厂升级格式 `update.img`。两类本地材料有不同用途。

| 材料 | 当时用来核对的内容 |
|---|---|
| `openeuler-sbc-sig/scripts/bin/u-boot/firefly-rk3588/` 下的 `idbloader.img`、`u-boot.itb` | 对照旧脚本所需的文件形式。其 FIT 固件包内的设备树指向 Firefly/ROC 板型。 |
| `board-input/evb7-image-unpacked/` | `MiniLoaderAll.bin` 用于分析早期内存初始化。`uboot.img`、`syboot.img`、`syboot/boot.bin`、`syboot/boot.dtb`、`syboot/logo.bmp` 对应原厂启动过程。`package-file` 和 `parameter.txt` 给出包内文件关系和旧分区位置。 |

## 当前候选版怎样接续

构建号 `20261128-0245` 的 RK1 入口仍为 `bash openeuler-sbc-sig/scripts/build.sh --board evb7-openEuler`。现在它只取该构建号下的内核、DTB、模块、目标架构 initrd 和根文件系统，启动分区按文件实占计算。RK1 配置已去除 AP6398S 固件覆盖。候选版已从压缩整盘回读启动文件和两个分区。实板部署还需保留本板原厂引导区，并在台架核验冷启动。复建、部署请按本批说明执行。[候选版引导交接](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/boot/README.md)

## 变更记录

- 2026-11-28　补充文档用途、读者与项目分工，按构建顺序说明第一阶段的输入输出，并区分历史固定分区、固件覆盖与当前候选版入口。
