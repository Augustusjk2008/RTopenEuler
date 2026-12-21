# RK1 镜像 20261222-0355（根分区加入 tar 并固定长度，一条命令构建批次，驱动模块编译包）

**文档目的**　说明本批相对 `20261218-2036` 改了什么、为什么改、没有改什么、上板怎样确认，以及已经做过的检查。

**适用读者**　烧写和台架测试人员、在板上安装软件的应用开发人员、编写内核驱动的开发人员、维护内核与镜像的构建人员。

**主要内容**　本批改动、没有改的、上板检查、产物和校验、已完成的检查、构建步骤。

## 1. 本批改动

### 1.1 根分区加入 tar

以前各批的轻量镜像没有 `tar`，板上解开 `.tar.gz` 包（例如 MB_DDF 的板端包）要用 `python3 -m tarfile -e`。本批在轻量包清单 `configs/rk1/light.rpmlist` 中加入 `tar`，按冻结的 SP3 仓库索引重新求解锁定表：轻量版只多出 `tar-2:1.34-5.oe2203sp3.aarch64`（SP3 OS 仓库，openEuler 签名，安装后约 3.4 MB），其余六张锁定表不变（[锁定表变化](validation/locks-vs-20261218-2036.diff)）。镜像原有 gzip、bzip2 和 zstd，因此：

```bash
tar -xzf mb_ddf-1.1.0-rk1-aarch64.tar.gz     # .tar.gz
tar -xjf 文件.tar.bz2                         # .tar.bz2
tar --zstd -xf 文件.tar.zst                   # .tar.zst
```

构建时在根分区内运行 `tar --version`；QEMU 测试在两次启动后都用 `tar` 和 `gzip` 打包、解包一次并核对内容。

### 1.2 根分区长度固定为 509 MiB

**问题**　根分区镜像的大小以前按内容估算（文件总量加日志、运行和升级余量，取整到 MiB）。20261218-2036 的估算值为 508.85 MiB，取整后正好是各批一直使用的 509 MiB；加入 tar 后估算值为 510.2 MiB，会取整为 511 MiB。p2 一变长，Windows 升级包放在 p2 之后的 uboot 分区和首次开机紧跟 uboot 建立的 `/data` 都会后移：用新包重新升级的板子在新位置找不到原来的 `/data`，会在新位置重新格式化，原数据丢失。启动分区的长度早已固定为 44 MiB，根分区以前没有固定。

**修正**　根分区和启动分区一样固定长度：

- `configs/rk1/finalize.sh` 按 509 MiB（1,042,432 扇区，与 20261201-0222 以来各批相同）建立交付的根分区镜像。建立后若剩余空间低于日志、运行和升级余量之和（112 MiB），构建停止，不再自动加大。
- `rk1_pack.py` 新增 `ROOT_BYTES`，根分区镜像不是 509 MiB 时拒绝打包。
- Windows 包构建脚本 `tools/build_rk1_rkdevtool.py` 的分区检查加入根分区长度（以前只检查起点）。

本批根分区 509 MiB，已用 342 MiB，剩余 167 MiB。分区位置和长度与 20261218-2036 相同，重新升级后 `/data` 照常保留。

### 1.3 一条命令构建批次

新增 `tools/build_rk1_batch.sh`，取代每批手写的内核、根分区、打包和收尾脚本。本批就是用它构建的：

```bash
bash tools/build_rk1_batch.sh --from 20261218-2036 --id 20261222-0355
```

它从起始批次复制内核输入（补丁、`rt.fragment`、调优选项、`rebuild.sh`）、软件包锁定表、已签名的 RPM 和 can-utils 源码，再依次执行：

| 步骤 | 内容 |
|---|---|
| `prepare` | 新建交付目录和工作目录；构建号已存在时拒绝，已发布的产物不会被覆盖 |
| `locks` | 按 `configs/rk1/*.rpmlist` 和冻结的 SP3 仓库索引重新求解锁定表，下载新增的 RPM，记录与起始批次的差别 |
| `kernel` | 编译内核，核对设备树与接口表，与起始批次比对；内核变了而 `uname -v` 没变时停止；内核是新的时提示重编实时性测试台 |
| `rootfs` | can-utils，根分区的 verify、userspace、finalize 三个阶段 |
| `image`、`readback` | 整盘镜像和校验清单，回读检查 |
| `windows` | Windows 烧写包，并与起始批次的包逐项对照（`verification.json`）；`docs/rk1-rkdevtool-windows.txt` 须已写明本批 |
| `qemu` | 五个 QEMU 测试并行运行，结果存入 `validation/qemu/` |
| `compare` | 根分区和启动分区文件与起始批次比对 |
| `modkit` | 本批内核的驱动模块编译包（见 1.4）；已有同一内核的编译包时只记录其位置 |
| `finish` | `sbc-rk1.patch`、`kernel/SHA256SUMS`、`validation/build-summary.json` |

要改内核时先只运行 `prepare`，修改新批次的 `kernel/`（内核有变时还要给 `rebuild.sh` 新的构建时间），再不带步骤名运行一次。各步日志在 `tmp/rk1-<构建号>/logs/`，`--help` 列出全部选项。本批从 `prepare` 到 `finish` 共用约 13 分钟。

### 1.4 驱动模块编译包

新增 [20261222-0355-modkit1](../20261222-0355-modkit1/)：每个内核一个编译包，在 x86-64 Linux 电脑上用 RK1 SDK 编译外部驱动（`.ko`），不需要内核源码树，也不必重新编译内核。包含目前在用的三个内核：

| 编译包 | `uname -v` | 使用这个内核的系统批次 |
|---|---|---|
| `rk1-module-kit-5.10.0-rk1-rt62-20261218-0335.tar.xz` | `#1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC` | 20261218-1635、20261218-1928、20261218-2036、本批 |
| `rk1-module-kit-5.10.0-rk1-rt62-20261208-0802.tar.xz` | `#1 SMP PREEMPT_RT 2026-12-08 08:02:00 UTC` | 20261208-2102（irtos-1.1）、20261218-1147 |
| `rk1-module-kit-5.10.0-rk1-rt62-20261206-0954.tar.xz` | `#1 SMP PREEMPT_RT 2026-12-06 09:54:00 UTC` | 20261206-2344、20261207-0118、20261207-0250、20261207-1327（irtos-1.0） |

用法见该目录的 `README.md` 和 SDK 说明 `docs/rk1-cross-sdk.md` 的“如果要编译内核驱动”一节，该节以前指向 `tmp/rk1-20261128-0245` 中的内核构建目录。

## 2. 没有改的

| 项目 | 说明 |
|---|---|
| 内核程序与驱动模块 | `Image`、内核配置、`System.map`、`Module.symvers`、设备树和 22 个模块与 20261218-2036 逐字节相同（[比对表](kernel/compare.tsv)），`uname -v` 仍为 `#1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC`。实时性测试台 1.4.0 和 1.5.0 的测量模块都可以加载 |
| 内核参数与启动分区 | 与 20261218-2036 相同；启动分区中的 `Image`、DTB 和 `extlinux.conf` 逐字节相同 |
| 根分区的其他内容 | 13,274 个路径中，除 tar 的文件外，只有每次构建都会变的软件包数据库、dnf 历史、Java 证书库和 `/etc/shadow` 中 5 个系统账户的密码修改日期（构建日期）与 20261218-2036 不同（[比对记录](validation/compare-20261218-2036.json)） |
| 启动、CPU、DDR、分区 | 不用 initrd，根分区先只读挂载；CPU 为 RK3588J 普通模式，DDR 固定 2112 MHz，A76 核默认不进入深度睡眠；DDR loader、U-Boot、分区位置、长度和名称与 20261218-2036-win1 相同，重新升级后 `/data` 保留 |

## 3. 上板检查

```
tar --version | head -n 1                    # tar (GNU tar) 1.34
uname -v                                     # #1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC
lsblk -o NAME,SIZE,PARTLABEL /dev/mmcblk0    # p2 rootfs 509M，p4 data 仍在
df -h /data                                  # 重新升级后原有数据还在
systemctl --failed                           # 没有失败的服务
```

[20261218-2036 说明](../20261218-2036/README.md)第 4 节、[1635 说明](../20261218-1635/README.md)第 4、5 节和 [1928 说明](../20261218-1928/README.md)第 3 节的检查同样适用于本批。

## 4. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。72,762,576 字节，SHA-256 `a92225f6d25c33132f1d84611ce9bce433b956aed35876a550df78db39c3b0d1` |
| Windows 烧写包 | [20261222-0355-win1](../20261222-0355-win1/)。`update.img` 的 SHA-256 为 `a7033f0dc2020b5870787a4cebbbb866d5df5acfe1a52c46fad3c2c4f8e2304c`，ZIP 为 `33bc61f1965faa38d4a5ba1e4fe8bd2f082248fc3796216567d3f630fd0b8a49`。[核对记录](../20261222-0355-win1/verification.json) |
| 驱动模块编译包 | [20261222-0355-modkit1](../20261222-0355-modkit1/)，三个内核各一个，[校验清单](../20261222-0355-modkit1/SHA256SUMS) |
| `kernel/` | 补丁 0001–0011、`rt.fragment`、调优选项 `tuning/`、本批的选择 `TUNING`（空）、`rebuild.sh`、内核配置、DTB、[与 2036 的比对](kernel/compare.tsv)、编译日志和接口表核对日志 |
| `rootfs/` | 软件包锁定表（轻量版增加 tar）、各阶段记录和 can-utils |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动。与 2036 相比：`configs/rk1/light.rpmlist` 增加 tar；`configs/rk1/inside.sh` 构建时检查 tar，根分区镜像可按固定长度建立；`configs/rk1/finalize.sh` 交付的根分区固定为 509 MiB；`rk1_pack.py` 增加根分区长度检查；`configs/rk1/qemu-userspace.py` 两次启动都用 tar 打包、解包 |
| `validation/` | 锁定表变化、整盘回读、与 2036 的比对、五个 QEMU 测试、驱动模块编译包的位置和装载测试、构建汇总 `build-summary.json` |

## 5. 已完成的检查

| 检查 | 结果 |
|---|---|
| 软件包锁定表 | 按冻结的 SP3 索引重新求解，只有轻量版多出 `tar-2:1.34-5.oe2203sp3.aarch64`，其他六张表与 2036 相同；新 RPM 按锁定表的 SHA-256 下载，verify 阶段用 openEuler 公钥验签 |
| 内核 | 用 `rebuild.sh` 重新编译，`Image`、配置、`System.map`、`Module.symvers`、DTB 和 22 个模块与 2036 逐字节相同；接口表核对通过 |
| 根分区 | 172 个软件包；509 MiB，已用 342 MiB、剩余 167 MiB；构建时 `tar --version` 通过；与 2036 的比对见第 2 节 |
| 整盘回读 | 启动分区只有 `Image`、DTB、`extlinux.conf`，与 2036 逐字节相同；内核嵌入配置、22 个模块和 110 个原理图球位通过；分区位置和长度与 2036 相同（[回读记录](validation/readback.json)） |
| Windows 包 | DDR loader、U-Boot（含 ATF、OP-TEE 和 U-Boot 的设备树）、`package-file`、U-Boot 启动命令、分区位置和名称、`boot.img` 中的文件与 20261218-2036-win1 相同；只有 `boot.img`（FAT 时间戳随构建号）、`parameter.txt`（分区 GUID 随构建号）和 `rootfs.img`（本批根分区）不同 |
| 模拟启动（QEMU） | 五项全部通过：首次设置密码、两次启动无失败服务且 tar 打包解包正常；实时任务推送压力测试无内核错误；`/data` 的建立、保留、重新升级后恢复和拒绝覆盖他用数据；调试网口（两次启动）；根分区检查（[结果](validation/qemu/)） |
| 驱动模块编译包 | 三个包各自解开后设为只读，用它们编译的示例模块和实时性测试台测量模块与完整内核构建树的结果逐字节相同，测量模块与测试台 1.5.0 随附的模块逐字节相同；在 QEMU 中用本批镜像装载示例模块 `rk1_hello` 成功，内核日志显示所在内核为 `#1 SMP PREEMPT_RT 2026-12-18 03:35:00 UTC`，卸载正常，无内核错误（[记录](validation/modkit-insmod-qemu.json)） |

实板上尚需确认第 3 节的检查。

## 6. 构建步骤

```bash
RK1_MODKIT_EXTRA="tmp/rk1-20261208-2102/kernel-build/src tmp/rk1-20261208-2102/kernel-build/out tmp/rk1-20261207-1327/kernel-rebuild-rtb/src tmp/rk1-20261207-1327/kernel-rebuild-rtb/out" \
JOBS=12 bash tools/build_rk1_batch.sh --from 20261218-2036 --id 20261222-0355
```

`RK1_MODKIT_EXTRA` 只用于把另外两个内核的编译包放进同一目录，单独构建批次时不需要。内核时间戳仍为 `2026-12-18 03:35:00 UTC`，`Image` 与 1635、1928、2036 相同。
