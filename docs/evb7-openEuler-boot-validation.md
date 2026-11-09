# EVB7 Linux boot 目录验证

已生成独立验证目录：`openeuler-sbc-sig/scripts/build/evb7-openEuler-boot/`（构建目录按仓库约定忽略，不用于最终发布）。目录内容为：

```text
Image
initrd.img
rk3588-evb7-openEuler.dtb
extlinux/extlinux.conf
```

`extlinux.conf` 的 `fdt` 行明确指向 `rk3588-evb7-openEuler.dtb`，没有引用 Firefly、ROC 或 SylixOS DTB。`Image`/`initrd.img` 复用当前工作区已有 openEuler boot 构建产物；EVB7 DTB 是本阶段按当前 5.10 kernel 预处理和 DTC 生成的版本。

该目录只验证 DTB 名称、bootargs 和文件布局，不执行 `gen_image.sh`，也不写入 EVB7 `MiniLoaderAll.bin`、`uboot.img` 或 `update.img`。
