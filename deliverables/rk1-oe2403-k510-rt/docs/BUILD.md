# RK1 V3 构建与检查

从 `deliverables/rk1-oe2403-k510-rt` 运行下列命令。原工作区使用 WSL2 Ubuntu 26.04 x86_64、Docker、BitBake 2.0.0 和 GCC 12.3.1。原版沿用早期引导固件与内核。此处改为在一个工作区生成，**独立取源、完整编译和封装仍待验证**。

### 1. 准备

使用有写权限的 Linux ext4 目录。不要使用 Windows 挂载盘作为工作目录。主机准备 Bash、Git、Git LFS、Docker、OpenSSL、Python 3.11+、util-linux、gdisk、e2fsprogs、device-tree-compiler 和 Wic 的宿主依赖。容器用户须有工作目录写权限，并能读取属主专用的口令散列。用与该用户相同的数字 UID 构建。

[版本锁](../yocto/sources.lock) 指定 Docker 镜像、4 个 layer 和关键软件源。其他软件源以锁定的 `yocto-meta-openeuler/.oebuild/manifest.yaml` 为准。选以下任一模式，之后保持相同的环境变量。

**在线初始化**使用新的工作目录，自动准备 layer，包源码由 BitBake 按清单获取。上游服务需要支持按指定提交取源。

```bash
export RK1_WORK="$HOME/RTopenEuler-work/v3-online"
unset RK1_SRC
./scripts/setup.sh online
./scripts/build.sh fetch
```

**离线初始化**复用已有源码。预先装入固定 Docker 镜像并准备完整的源码集合。将 BitBake 外部下载缓存预置到 `$RK1_WORK/build/rk1-v3/downloads/`，可选同级 `sstate-cache/`。容器禁网并以只读方式挂载源码。缺包时核对来源和版本，勿直接更换为最新分支。

```bash
export RK1_WORK="$HOME/RTopenEuler-work/v3-offline"
export RK1_SRC="$HOME/oee-24.03-lts/src"  # 按实际源码位置调整
./scripts/setup.sh offline
```

### 2. 构建和打包

```bash
./scripts/build.sh all
./scripts/pack.sh
```

首次执行 build.sh 时交互输入独立的初始 root 口令。散列只保存在工作目录 `build/rk1-v3/conf/rk1-initial.hash`，权限 0600，不随源码分发。设备首启生成自己的主机密钥，不预置登录公钥。请勿共享工作目录或将本地镜像公开分发。

中断后复用同一工作区重跑 build.sh。默认容器 6 CPU，BitBake 4 个并发任务，make 使用 -j6。setup.sh 不覆盖已有配置。修改模板后另选新工作目录，或手动核对当前 conf 与模板差异。

打包脚本在 `$RK1_WORK/output/` 下新建目录，输出 `images/rk1-base.wic` 和 `images/update.img` 并调用 verify.sh。打包需要同次构建的内核工作树、原始 boot、resource、U-Boot、Rockchip 原生工具和根文件系统。若缓存只恢复了 deploy 内容，须在新工作区保留完整编译中间文件。工具路径锁定在 V3 的 recipe 版本。

### 3. 验证边界

- 运行 `./scripts/verify.sh "$BUNDLE"`，其中 BUNDLE 为本次打包打印的完整目录。检查 GPT、512 MiB 根分区、PARTUUID、无 ramdisk 的 boot、DTB、两份 FIT、RKFW 解包和 SSH 策略。每次构建可因时间戳、UUID 和密码盐产生字节差异。
- `./scripts/test-network.sh` 需要 Linux 用户与网络命名空间和 iproute2。测试使用模拟地址与虚拟网卡。
- 如需用户态验证，另备支持 virtio 的 ARM64 QEMU 内核、pexpect、OpenSSH 客户端、QEMU 和可写的临时目录。执行 `unshare -Urn -- python3 scripts/test-ssh.py "$QEMU_KERNEL" "$BUNDLE/rockdev/rootfs.img" "$SCRATCH"`。仅修改临时副本，检查双枚举顺序及首次改密。模拟器不覆盖真实 PHY、启动链或时延。
- 这些命令均不烧写块设备。旧版 22.03 的 FAT/extlinux 检查流程不适用于本批。
