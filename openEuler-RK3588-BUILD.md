# Firefly ITX-3588J 历史实时镜像构建记录

**文档目的**　识别仓库根目录的旧镜像，方便复核历史构建或与后来交付的 RK1 系统作对照。

**适用读者**　查找历史镜像的维护人员、核对板型和构建来源的工程人员。

**所属部门（项目分工）**　启动与镜像组负责板型和整盘文件，内核与实时移植组负责内核配置。

**主要内容**　说明这份镜像为哪块板制作、用了哪些源码、已做过哪些检查，以及如何找到当前 RK1 的对应材料。

## 先按板型选资料

仓库根目录的 `openEuler-RK3588-rt62.img.xz` 为 **Firefly ITX-3588J** 制作。它使用 RK3588 处理器、64 位 ARM 架构（AArch64）和无图形桌面的 openEuler 22.03 LTS SP3。LTS SP3 指长期支持版本的第 3 个服务包。镜像名称只写了处理器型号，选用时还要核对板型。

**如果手上是 RK1**，请转到构建号 `20261128-0245` 的报告确定候选镜像，再按同板备份和引导说明准备现场操作。RK1 有自己的设备树、控制台、板载存储分区和恢复流程。[RK1 实施与验收报告](deliverables/rk1-oe2203sp3-rt62/20261128-0245/RK1-openEuler-RT实施与验收报告.md) · [RK1 安装与恢复说明](deliverables/rk1-oe2203sp3-rt62/20261128-0245/boot/README.md)

## Firefly 镜像如何生成

1. 使用 openEuler 单板计算机（SBC）构建脚本，选择板卡配置 `firefly-itx-3588j` 和软件源 `openEuler-22.03-LTS-SP3`。板卡配置决定打包时选用哪些启动文件。[官方 SBC 构建仓库](https://atomgit.com/openeuler/SBC-sig.git) · [本地 Firefly 板卡配置](openeuler-sbc-sig/scripts/boards/firefly-itx-3588j.conf)
2. 内核构建以 Rockchip 的 `openEuler-22.03-LTS-RK3588` 分支为基础。历史记录引用 `src-openeuler/kernel` 的 `openEuler-22.03-LTS` 分支中的 `0001-add-preemptRT-patch.patch`，本地保存为 `rt-patches/openeuler-rt62.patch`。RT 指实时抢占，目的是让高优先级任务更及时地得到处理器。[官方 Rockchip 内核仓库](https://atomgit.com/openeuler/rockchip-kernel.git) · [本地补丁](rt-patches/openeuler-rt62.patch)
3. 历史内核配置中，`CONFIG_PREEMPT_RT=y` 启用实时抢占，`CONFIG_HZ=1000` 设置每秒 1000 个内核时钟节拍，`CONFIG_MODULES=y` 允许加载驱动模块。为满足当时的 ARM64 实时配置依赖，关闭了内核虚拟机功能 KVM。时钟节拍属于配置值，实际任务延迟需单独测量。[历史内核配置](openEuler-RK3588-rt-kernel/.config)
4. 编译得到内核 `Image`、驱动模块和描述板级硬件连接的设备树，再用 SBC 脚本生成启动分区、根文件系统、U-Boot 引导程序和整盘镜像。原始输出目录保留了带完整 Firefly 板名的压缩件和校验清单。[2026-11-09 构建输出](openeuler-sbc-sig/scripts/build/2026-11-09/)

## 如何核对历史压缩件

在仓库根目录执行以下命令。第一条检查 XZ 压缩数据能否完整解开，第二条将文件的 SHA-256 摘要与归档清单比较。

```bash
xz -t openEuler-RK3588-rt62.img.xz
sha256sum -c openEuler-RK3588-rt62.img.xz.sha256sum
```

历史记录中两项均通过。归档摘要为 `26b91ad29f5a216fe2571adb86b47481d38e323281a8599073d85fd3daba6fcc`。这些检查能确认拿到的是当时的压缩件。RK1 的上电启动、引脚接线和实时延迟仍需在对应的真板上验收。[历史压缩件校验清单](openEuler-RK3588-rt62.img.xz.sha256sum)

## 变更记录

- 2026-11-28　明确历史镜像适用的 Firefly 板型，补充配置含义、压缩件核对方法和当前 RK1 交付入口。
