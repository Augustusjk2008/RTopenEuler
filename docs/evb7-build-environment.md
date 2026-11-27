# EVB7 构建环境

当前 Ubuntu 24.04 账号没有免密码 sudo，因此没有修改系统包目录。已将以下 Ubuntu 包解压到用户目录 `/home/jiangkai/.local/evb7-tools`：

- `flex 2.6.4`
- `bison 3.8.2`
- `device-tree` 工具已由系统提供
- `u-boot-tools 2025.10`（含 `mkimage`）
- `dracut 060`、`dracut-core`、`dracut-install`
- `cpio`、`gzip`、`kmod`、`udev`

加载用户级环境：

```bash
source /home/jiangkai/.local/evb7-tools/env.sh
```

随后可以执行：

```bash
cd /home/jiangkai/apps/agents/general-guotaihaitong/openEuler-RK3588-kernel
make ARCH=arm64 olddefconfig
make ARCH=arm64 rockchip/rk3588-evb7-openEuler.dtb
make ARCH=arm64 dtbs
```

如果需要系统级安装，请由有 sudo 权限的账号执行：

```bash
sudo apt-get update
sudo apt-get install flex bison bc libssl-dev device-tree-compiler dracut u-boot-tools rsync cpio kmod
```

本轮已用用户级工具完成 `make ARCH=arm64 dtbs`，EVB7 DTB 目标通过。
