# EVB7 openEuler 第一阶段构建流程审计

第一阶段板型配置为 `openeuler-sbc-sig/scripts/boards/evb7-openEuler.conf`：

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

配置不设置 `local_uboot_dir`，也不把 `board-input/evb7-image-unpacked/uboot.img` 伪装成 `idbloader.img` 或 `u-boot.itb`。`POST_BOARD_OVERLAY` 只从 `scripts/bin/linux-firmware/ap6398s/` 覆盖 AP6398S 固件；缺失固件时保留构建警告。

## 最小入口

- DTS Makefile 已加入 `dtb-$(CONFIG_ARCH_ROCKCHIP) += rk3588-evb7-openEuler.dtb`。
- RK1 的 `PREPARE_BOARD_DTB` 在内核构建或缓存命中后，用当前板级源文件编译 DTB。打包脚本从该 DTB 的 `/chosen/bootargs` 生成 extlinux 的 `append`。RK1 使用 UART0 和 eMMC 第二分区，通用 Rockchip 模板仍用于其他板型。
- 第一阶段可执行当前 kernel 的 `make ARCH=arm64 rockchip/rk3588-evb7-openEuler.dtb`；完整批量检查使用 `make ARCH=arm64 dtbs`。若环境没有 Kconfig 依赖，再使用 `docs/evb7-kernel-compatibility.md` 中的 cpp/DTC 等价流程。
- boot 目录预期包含 `Image`、`initrd.img`、`rk3588-evb7-openEuler.dtb` 和 `extlinux/extlinux.conf`。本阶段只验证 boot 文件和 DTB，不生成最终 `update.img`。

## 只作参考或留到第二阶段

- `openeuler-sbc-sig/scripts/bin/u-boot/firefly-rk3588/idbloader.img`、`u-boot.itb`：仅作为脚本格式参考，现有 FIT 指向 Firefly/ROC 的板级 FDT。
- `board-input/evb7-image-unpacked/MiniLoaderAll.bin`、`uboot.img`、`syboot.img`、`syboot/boot.bin`、`syboot/boot.dtb`、`logo.bmp`、`package-file`、`parameter.txt`：可用于核对旧固件的 DDR/TPL、U-Boot 和分区布局。本版的 eMMC 布局由 openEuler 镜像构建脚本生成。
- `gen_image.sh`：第一阶段不调用；该脚本要求 `boot.img`/`rootfs.img` 并向磁盘写入 Rockchip U-Boot。

## 关键脚本位置

- `scripts/build_boot.sh:248-255` 复制 kernel Image/DTB 到 boot；`:263-287` 生成 initrd/extlinux；`:328` 定义通用 Rockchip Linux bootargs，RK1 通过板级函数从编译结果取值。
- `scripts/build.sh:206-234` 会串联 U-Boot、boot、rootfs 和最终镜像，不作为 DTB/boot-only 入口。
- `scripts/gen_image.sh:124-135,257-305` 负责分区镜像和 U-Boot 写盘，留到第二阶段。
