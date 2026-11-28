# EVB7 第一阶段启动目录核对

**文档目的**　说明第一阶段的启动目录验证了哪些设置，帮助现场人员识别历史暂存件和本批候选件。

**适用读者**　板级软件维护人员、启动镜像构建人员和准备上板的台架人员。

**所属部门（项目分工）**　启动与镜像组负责启动文件和参数，系统集成与验收组核对最终镜像中实际保存的文件。

**主要内容**　查看四个启动文件，沿着启动菜单追到设备树里的串口和根分区设置，再核对当前批次的发布证据。

## 从四个文件读懂启动过程

第一阶段的暂存目录为 `openeuler-sbc-sig/scripts/build/evb7-openEuler-boot/`，位于构建缓存中。文件清单如下。

```text
Image
initrd.img
rk3588-evb7-openEuler.dtb
extlinux/extlinux.conf
```

引导程序 U-Boot 先读 `extlinux.conf`。其中 `kernel` 选取 Linux 内核 `Image`，`initrd` 指向挂载根分区之前使用的小型文件系统 `initrd.img`，`fdt` 选取本板的二进制设备树（DTB）`rk3588-evb7-openEuler.dtb`。设备树告诉内核板上有哪些控制器、各用哪些引脚。

在仓库根目录可对照暂存 DTB 和启动菜单。两个读取命令均只查看文件。

```bash
BOOT=openeuler-sbc-sig/scripts/build/evb7-openEuler-boot
fdtget -t s "$BOOT/rk3588-evb7-openEuler.dtb" /chosen bootargs
cat "$BOOT/extlinux/extlinux.conf"
```

| 核对点 | 第一阶段已核对的配置 | 现场如何识别 |
|---|---|---|
| Linux 控制台 | 菜单 `append` 参数取自上述 DTB 的 `/chosen/bootargs`，其中有 `console=ttyS0,1500000n8`。 | `ttyS0` 对应 RK1 的 UART0 异步串口，经可编程逻辑器件（FPGA）引出。原调试座 J56 接 UART2。早期固件的输出口要单独从上电日志确认。 |
| 根文件系统 | DTB 的 `mmc0` 指向板载闪存 eMMC。`root=/dev/mmcblk0p2` 指定第二分区，`rootfstype=ext4` 指定文件系统，`rootwait` 让内核等待设备出现。 | 新布局用第一分区存启动文件、第二分区存 Linux 根目录。原厂旧盘的第二分区可能仍为 `syboot`。部署前应以原板分区表回读为准。 |

第一阶段确认了板级 DTB、引脚复用与菜单参数的对应关系。`Image` 和 `initrd.img` 当时沿用了此前的构建产物。后续解包发现旧 initrd 的 `/init` 最终指向 x86-64 版 systemd，RK1 的 64 位 Arm 处理器不能执行它。暂存目录仅用于回查历史配置。[第一阶段验证记录](evb7-stage1-validation.md) · [历史 initrd 的架构检查](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/validation/negative-controls.txt)

## 当前候选版从哪里取证

构建号 `20261128-0245` 的发布检查从压缩整盘的第一分区重新读出四个文件，并逐一对照同批构建输入。回读到的内核版本为 `5.10.0-rk1-rt62`，DTB 的 SHA-256 内容摘要为 `f3ffe4be977143990ff40bc1e9ecb63a43e7ec986892142540270dabc796137f`。此次 initrd 中核对了 113 个适用于 64 位 Arm 的可执行格式文件。模拟机已启动到登录提示，原板冷启动、实际根分区和早期串口出口仍待实测。[候选版整盘回读](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/validation/candidate-readback.json) · [同板备份与安装说明](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/boot/README.md) · [台架验收单](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/bench/台架验收.md)

## 变更记录

- 2026-11-28　补充文档用途、读者与项目分工，逐项解释启动菜单、设备树和分区参数，标明历史 initrd 的架构问题及本批候选版的回读证据。
