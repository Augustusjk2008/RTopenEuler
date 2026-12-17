# RK1 V3 增量开发

先完成[初始化](BUILD.md)，从本板目录执行。输出留在外部 RK1_WORK，保留每次验证对应的 Git 提交和参数。

| 修改位置 | 验证命令 | 注意事项 |
| --- | --- | --- |
| [主版 DTS](../devicetree/working/rk3588-rk2603-rk1-linux.dts) | `./scripts/build.sh dtb` | 通过内核 deploy 生成 DTB，使用目标 5.10 内核的 SoC 与 RK806 头文件 |
| [内核片段](../kernel/config-fragments/) | `./scripts/build.sh kernel` | 检查最终配置中的 PREEMPT_RT、HZ、频率策略和板级驱动 |
| [引导配方](../yocto/meta-rk3588-fc/recipes-bsp/u-boot/u-boot-rockchip.bbappend) | `./scripts/build.sh uboot` | 保留 RKNS 头、DDR 与 SPL，核实实物后再用 |
| [SSH 与网络](../yocto/meta-rk3588-fc/recipes-connectivity/rk1-ssh/) | `./scripts/build.sh rootfs` | 检查 GMAC1 固定命名、GMAC0 不配网、PAM 和首次改密 |

V3 的配置顺序为 `rk1-bringup.inc`、`rk1-base-v2.inc`、`rk1-stage.inc`、`ssh-stage.inc`。保留 V2-B 的内核片段和跳过 ivshmem-net 的补丁。调优项见 [内核追加配方](../yocto/meta-rk3588-fc/recipes-kernel/linux/linux-openeuler-rt.bbappend)。板级 DTS 与配置片段通过相对路径引用，迁移时保留三个目录的相对位置。

执行单项命令后，要生成可用的整包还需执行 `./scripts/build.sh all` 和 `./scripts/pack.sh`，避免混用不同版本的内核、DTB、模块及根分区。
