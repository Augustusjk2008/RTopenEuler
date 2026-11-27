# EVB7 Linux boot 目录验证

已生成独立验证目录：`openeuler-sbc-sig/scripts/build/evb7-openEuler-boot/`（构建目录按仓库约定忽略，不用于最终发布）。目录内容为：

```text
Image
initrd.img
rk3588-evb7-openEuler.dtb
extlinux/extlinux.conf
```

`extlinux.conf` 的 fdt 指向 `rk3588-evb7-openEuler.dtb`。其 append 直接取自本次编出的 DTB，指定 `console=ttyS0,1500000n8`、`root=/dev/mmcblk0p2`、ext4 和 rootwait。RK1 板级 DTB 将 mmc0 分配给 eMMC。SBC 镜像构建脚本在 GPT 的第一分区放 boot、第二分区放 ext4 根文件系统。

`Image` 和 `initrd.img` 沿用此前的构建产物。本次核对已编译的 DTB、extlinux 及引脚复用。实机启动、eMMC 实际分区和早期固件串口仍需在板上核验。上板检查项目见 [第一阶段验证记录](evb7-stage1-validation.md)。
