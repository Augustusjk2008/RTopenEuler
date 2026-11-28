# EVB7 第一阶段设备树构建环境

**文档目的**　帮助维护人员在原构建机上找回工具，并重新编译 RK1 第一阶段使用的 EVB7 板级设备树。

**适用读者**　修改板级硬件描述、排查编译报错或复查第一阶段产物的工程人员。

**所属部门（项目分工）**　内核与实时移植组负责编译板卡的硬件描述，系统集成与验收组保存构建环境和验证记录。

**主要内容**　说明工具装在哪里、如何加载、三条编译命令分别做什么，以及设备树编译与后续 RK1 镜像验收的关系。

## 在原构建机上加载工具

设备树描述处理器与板上器件的连接。Linux 编译工具把文本源码（DTS）转换为内核启动时读取的二进制设备树（DTB）。本项目沿用 `rk3588-evb7-openEuler` 作为板级文件名，第一阶段在这套源码中核对 RK1 的接口。

原环境为 Ubuntu 24.04。构建账号当时不能免密码运行管理员命令 `sudo`，因此将所需软件解压在用户目录 `/home/jiangkai/.local/evb7-tools`。在同一个 Bash 终端中先执行以下命令。环境脚本把本地程序和库加入搜索路径，还设置了 Bison 的数据文件位置。

```bash
source /home/jiangkai/.local/evb7-tools/env.sh
command -v flex bison dtc mkimage dracut
```

| 工具 | 在本项目中的用途 |
|---|---|
| flex 2.6.4、bison 3.8.2 | 生成内核配置工具使用的解析器。如果编译停在 `scripts/kconfig` 并提示缺少 flex 或 bison，先核对上面命令返回的路径。 |
| dtc | 设备树编译器。原主机已有此命令，可用于单独编译或查看 DTB。 |
| u-boot-tools 2025.10 | 包含 `mkimage`，供处理 U-Boot 启动镜像的步骤使用。 |
| dracut 060、dracut-core、dracut-install | 主机侧的早期启动文件系统工具，保留用于历史启动流程核查。正式 RK1 的 initrd（内核加载的临时根文件系统）在 AArch64 目标环境中生成。 |
| cpio、gzip、kmod、udev | 分别用于归档、压缩、处理内核模块和处理设备事件，供检查启动文件时使用。 |

## 编译并定位输出

下面三条 `make` 命令沿用第一阶段已经配置过的内核源码目录，并会更新该目录中的配置和编译产物。先用 `olddefconfig` 在现有配置基础上补全选项默认值，再编译 RK1 对应的板级目标，最后编译这套配置选中的全部设备树。`ARCH=arm64` 指定 64 位 ARM 目标架构。

```bash
cd /home/jiangkai/apps/agents/general-guotaihaitong/openEuler-RK3588-kernel
make ARCH=arm64 olddefconfig
make ARCH=arm64 rockchip/rk3588-evb7-openEuler.dtb
make ARCH=arm64 dtbs
```

第一阶段记录显示板级目标和 `dtbs` 均已编译通过。板级输出为 `arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dtb`。编译结果能说明源码可生成 DTB，接口接线和通信仍需查接口矩阵并上板测量。需要核查当时的命令和静态检查结果，可查第一阶段记录。[第一阶段验证记录](evb7-stage1-validation.md) · [设备树兼容记录](evb7-kernel-compatibility.md)

如果要复建构建号 `20261128-0245` 的 RK1 候选镜像，应使用该次交付冻结的源码、配置、独立输出目录和软件包。正式早期启动程序的架构，可在根文件系统交接记录中核查。[RK1 实施与验收报告](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/RK1-openEuler-RT实施与验收报告.md) · [根文件系统复建说明](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/rootfs/重建说明.md)

## 在其他 Ubuntu 主机准备依赖

有管理员权限且需要系统级安装时，可用以下命令安装这些构建工具。软件源当前提供的版本可能与上述用户目录中的版本不同。复核原构建时，请查对应批次的环境记录。[构建主机与工具版本](../deliverables/rk1-oe2203sp3-rt62/20261128-0245/baseline/build-host.txt)

```bash
sudo apt-get update
sudo apt-get install flex bison bc libssl-dev device-tree-compiler dracut u-boot-tools rsync cpio kmod
```

## 变更记录

- 2026-11-28　按加载工具、编译、查找输出的顺序重写步骤，解释主机工具的用途，并指出正式 RK1 镜像的复建入口。
