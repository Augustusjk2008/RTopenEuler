# openEuler RK3588 RT 构建记录

- 官方 SBC 构建仓库：`https://atomgit.com/openeuler/SBC-sig.git`（构建脚本与板级配置）
- 官方 Rockchip 内核仓库：`https://atomgit.com/openeuler/rockchip-kernel.git`
- RK3588 分支：`openEuler-22.03-LTS-RK3588`
- 板卡配置：`firefly-itx-3588j`
- openEuler 软件源：`openEuler-22.03-LTS-SP3`
- RT 补丁：`src-openeuler/kernel` 的 `openEuler-22.03-LTS` 分支 `0001-add-preemptRT-patch.patch`（本地归档为 `rt-patches/openeuler-rt62.patch`）

内核最终配置已验证：`CONFIG_PREEMPT_RT=y`、`CONFIG_HZ=1000`、`CONFIG_MODULES=y`；为满足 ARM64 RT 配置依赖关闭了 KVM。`Image`、模块和 RK3588 设备树已经成功编译，随后通过官方 SBC-sig 流程生成了 boot、rootfs、U-Boot 和最终镜像。

最终产物：

- `openEuler-RK3588-rt62.img.xz`
- `openEuler-RK3588-rt62.img.xz.sha256sum`
- 原始构建目录：`openeuler-sbc-sig/scripts/build/2026-11-09/`

镜像为 Firefly ITX-3588J 的 openEuler 22.03 LTS SP3 AArch64 headless 镜像，已通过 `xz -t` 和 SHA256 校验。
