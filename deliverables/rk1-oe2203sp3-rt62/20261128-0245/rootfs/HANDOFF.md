# RK1 用户空间、模块和早期启动交接

构建号 20261128-0245，内核 ABI 为 `5.10.0-rk1-rt62`。集成输入就绪。

| 用途 | 仓库相对路径 | SHA-256 |
|---|---|---|
| GPT 第 2 分区 ext4 | `tmp/rk1-20261128-0245/rootfs/rootfs.img` | `8cf9d01654635d3e3f38bb365637266bf0c5ad58ab749687352caef5eec5caf9` |
| FAT boot 内的 initrd | `tmp/rk1-20261128-0245/rootfs/initrd.img` | `cb7d22ffb9054022e50ca64809c173ac7661361e1fcbf73d702f56af28a1c15b` |

交付目录的 `light.final.img.xz` 解压后对应表中 ext4，`initrd.img` 与表中 initrd 相同。对照版 `full.final.img.xz` 含同批 22 个模块。两版均通过 RPM 签名、包闭包、目标侧动态加载器、模块 vermagic 和 e2fsck 检查。早期启动程序和动态解释器已解包核对，共 113 个 AArch64 ELF，细目见 `initrd.arch.json`。

轻量版 ext4 实占 356,667,392 字节，对照版 610,435,072 字节，节省 253,767,680 字节，约 41.57%。本版 min eMMC、RK1 冷启动、串口实物登录、日志运行上限和实时延迟均待台架。首次引导需要可信物理 UART0，在 1500000 8N1 上设置管理员密码。随后可在串口安装 SSH 公钥。

## 离线执行结果

QEMU virt 使用同一 `Image`、initrd 和 ext4，在 2 核 AArch64、1 GiB 内存、virtio 临时写入层中成功挂载根分区、切换至真实 systemd、启动 sshd 并显示 `rk1 login:`。测试使用 `/dev/vda` 和 `ttyAMA0`，内核命令行关闭硬件限定的 fstab、UART0 注册服务；原始文件保持交接哈希。原始日志见 `qemu-rootfs.serial.log`。

独立空目录复建保留同一内核和锁定 RPM。initrd 的 SHA-256 完全相同；ext4 同为 532,676,608 字节，已用和剩余块数相同。对两个 ext4 的只读导出逐一比较 13,212 条路径的内容、所有者、组和模式，13,206 条相同。6 处差异分别为 RPMDB 两个文件、DNF 历史数据库三个文件及 Java 信任库；后者 145 个证书的别名、类型和 DER 校验值相同。复建 ext4 的 SHA-256 为 `9e1c0184d066e40e41f6eb99ab4f04009a06c8fd5b917fe516238c4cca5bc5d3`。本次比对未覆盖所有 xattr；原镜像 `/usr/bin/ping` 的 file capability 已从 ext4 回读。

| 根文件系统口径 | 轻量版 | 未裁剪对照 |
|---|---:|---:|
| RPM 数，排除 RPM 信任库虚拟记录 | 169 | 260 |
| ext4 逻辑字节 | 532,676,608 | 869,269,504 |
| ext4 已用字节，含元数据与 journal | 356,667,392 | 610,435,072 |
| ext4 可用字节，保留块比例为零 | 176,009,216 | 258,834,432 |
| rootfs 单分区 xz 字节 | 67,275,368 | 133,560,140 |
| 已安装同 ABI 模块 | 22 | 22 |

两版都启用串口维护、NetworkManager 有线网络和 SSH 公钥入口，使用相同 fstab 和 32 MiB 持久 journal 上限。全量版额外使用原通用清单的音频、无线、蓝牙、Vim 等依赖和完整语言文件，未添加历史板卡固件。轻量版保留许可证、RPM 数据库、DNF、证书、udev 规则及 AArch64 C/C++ 运行库。基础版的 libpng 是 slang 的传递依赖。 `*.largest-rpms.tsv` 和 `*.dirs.txt` 分别给出包内声明字节及目录实占；`*.metrics` 的 ext4 已用按块读取，不能直接与 RPM 声明大小相加。

容量按已安装树和模块、条目数、元数据、journal、运行余量计算，并在建档后回读。轻量版预留 32 MiB 持久系统日志、16 MiB 运行空间、64 MiB 升级空间；全量版升级预算取树大小的 15%。`journald.conf.d/20-rk1.conf` 将单个持久 journal 限为 4 MiB、运行期日志限为 8 MiB。该配置上限不涵盖任意应用自行写出的日志文件。实机实际日志增长、启动时间、服务运行集和空闲内存尚待测量。

## 扩展与维护

- `bench-offline.tar.xz` 含 6 个签名增量 RPM、`cyclictest`、`uart-loop.py` 和 rt-tests 许可证。目标侧已通过依赖检查、cyclictest 帮助输出、iperf3/i2c-tools/usbutils 版本、115200 波特率软件伪串口 256 字节收发，双方 CRC32 均为 29058c73。测得安装树增加 10,399,744 字节。原始记录见 `extensions.log`。物理 UART 和 RT 延迟仍需台架测量。
- `image-offline.tar.xz` 含 JPEG 编解码工具及其 3 个增量 RPM。目标侧对固定 8×8 灰色 PPM 图进行了 JPEG 编码和 RGB 解码，逐字节比较一致。安装树增加 1,273,856 字节。未预装 OpenCV、RKNN 或训练框架；本次没有采集相机帧。
- 将所需离线包复制到**临时测试目录**并解压，以板上管理员执行 `bash bench/install.sh` 或 `bash image/install.sh`。安装工具校验清单 SHA-256 与 RPM 签名，保留 DNF 事务记录。临时部署如需恢复，使用同一镜像的备份。RT 测试编译来源、符号和许可位于 `bench-src/`、`bench-tools/`。rt-tests 2.3 对应 openEuler oee_archive 提交 `66511b177169e3f300df95bf1cb4bcd8ac07d14a` 的 LFS 对象 `43eacd76945db265b681cb2b7f0835d84ce9bceeaa9443ff31bfce59030d9abf`；使用与发布系统相同的 SP3 glibc 2.34 头文件和库进行交叉链接。SP3 签名 glibc/systemd 的调试符号在 `debug.lock.tsv` 对应包中，留在离线缓存。
- 首次上板由可信操作者在 UART0 的 passwd 提示设置 root 密码。sshd 首次启动生成主机密钥。任何网络密码登录均关闭；获得串口后可将管理员公钥写入自己的 `authorized_keys`。

另在一次性根目录上通过目标侧 passwd 设置随机密码，随后以伪终端运行目标 PAM 的 `/bin/login`，实际进入 root shell 并执行校验命令。测试副本随容器清除，日志仅保存结果，见 `enrollment-test.log`。
