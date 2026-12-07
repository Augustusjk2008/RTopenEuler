# RK1 /data 分区版镜像 20261207-0118

**文档目的**　说明本批新增的 /data 分区怎样建立、怎样保留，以及在本批上怎样做实时性测试。

**适用读者**　烧写和台架测试人员、编写实时应用的工程师、维护根文件系统的构建人员。

**所属部门（项目分工）**　根文件系统组维护分区服务，系统集成与验收组负责实板验证和实时性测试。

**主要内容**　与 2344 的差别、/data 的建立规则、上板检查、实时性测试步骤、产物与校验和构建步骤。

> **2026-12-07 已由 [20261207-0250](../20261207-0250/README.md) 取代。** 新批次只给调试网口 eth1 预置了静态地址和 SSH 密码登录，其余与本批相同；本节第 4 部分的实时性测试步骤仍然适用，`IMG` 换成新批次 `update.img` 的 SHA-256。

## 1. 与 20261206-2344 的差别

内核、设备树、initrd、U-Boot、DDR loader、分区表和 `extlinux.conf` 都与 2344 相同（2344 已在实板验证：无内核错误，RK3588J 普通模式调频 1296/1608/1608 MHz）。只改根文件系统：

| 项目 | 内容 |
|---|---|
| `rk1-data-partition.service` | 每次开机在挂载本地文件系统前运行；已有 /data 分区时立即返回 |
| `/usr/libexec/rk1-data-partition` | 建立、保留或拒绝 /data 分区的脚本，规则见第 2 节 |
| `/etc/fstab` | 新增 `LABEL=data /data ext4 defaults,noatime,nofail,x-systemd.device-timeout=30s 0 2`，`nofail` 保证缺少该分区时也能正常开机 |
| `/data` | 挂载点 |

## 2. /data 分区怎样建立

eMMC 上 p1 boot、p2 rootfs 之后紧接 p3 uboot（原厂早期引导程序按名字查找它），根分区无法原地扩大，剩余约 28.5 GB 原来没有使用。本批把这部分空间建成第 4 分区（分区名和卷标都是 `data`，ext4），挂载在 /data。

- **第一次开机。** 在最后一个分区之后的第一个 1 MiB 边界（本布局为第 1181696 扇区）建立 p4，格式化后挂载。格式化约 28 GB 在开机时完成，第一次开机会多用十几秒到几十秒，取决于 eMMC 写入速度。
- **以后开机。** 发现已有名为 data 的分区就直接返回，不改动任何东西。
- **重新升级后。** RKDevTool 升级会改写分区表，p4 的表项消失，但数据还在磁盘上。开机时在同一位置重新加入 p4，发现原有的 ext4（卷标 data）就保留，不重新格式化。
- **该位置有其他数据时。** 发现其他文件系统或签名，脚本报错退出，不建分区、不格式化，系统照常开机，`systemctl --failed` 可看到该服务失败，日志给出清除命令（`wipefs -a -O 偏移 /dev/mmcblk0`）。确认那些数据不需要后执行清除命令并重启即可。
- **其他情况。** 根分区不在分区盘上、不是 GPT 或剩余空间不足 1 GiB 时不做任何事。p1–p3 在任何情况下都不会被修改。

/data 的作用是存放业务数据、日志和测试结果。根分区仍只有约 150 MB 空闲，不要把大文件放在根分区。若需要清空 /data，在系统中手动格式化（`umount /data && mkfs.ext4 -L data /dev/mmcblk0p4 && mount /data`）。

## 3. 上板检查

```
lsblk -o NAME,START,SIZE,PARTLABEL,LABEL,MOUNTPOINT /dev/mmcblk0
df -h /data
systemctl status rk1-data-partition
journalctl -b -u rk1-data-partition -o cat
```

预期第一次开机后 `mmcblk0p4` 约 28.5 GB，卷标 data，挂载在 /data；服务状态为 active (exited)；日志依次为 adding partition、creating ext4 file system、done。重启一次后日志只有一行 `partition /dev/mmcblk0p4 is present`。其余检查同 2344（无内核错误、频率 1296000/1608000/1608000、各热区有温度）。

## 4. 实时性测试

两套工具都是本项目已有的：`rk1-rt-test.sh`（cyclictest 测调度延迟）和定时器抖动台架（硬中断、软中断和用户态三个观测点）。结果都写到 /data。

### 4.1 把工具放到板上

需要的文件：

| 文件 | 位置 |
|---|---|
| `RK1-RT-Tools-20261128-0245.zip` 及 `.sha256` | [20261128-0245-rt-tools1](../20261128-0245-rt-tools1/)，用户态程序，适用于本批 |
| `rk1-timer-jitter-20261207-0118-aarch64.tar.gz` 及 `SHA256SUMS` | [20261207-0118-jitter1](../20261207-0118-jitter1/)，按本批内核重编的探针。0245 版的探针不要用于本批，新版工具会拒绝加载不匹配的内核模块 |

用 U 盘或 SSH 复制到板上的 `/data/rt/`。SSH 只接受公钥，先在串口把公钥加入：

```
mkdir -p -m 700 /root/.ssh
echo 'ssh-ed25519 AAAA...（电脑上的公钥一整行）' >> /root/.ssh/authorized_keys
chmod 600 /root/.ssh/authorized_keys
ip -4 addr show eth0
```

### 4.2 cyclictest（调度延迟）

```
cd /data/rt
sha256sum -c RK1-RT-Tools-20261128-0245.zip.sha256
python3 -m zipfile -e RK1-RT-Tools-20261128-0245.zip .
cd rk1-rt-tools
bash rk1-rt-test.sh install
export RK1_RT_RESULTS=/data/rk1-rt-results
bash rk1-rt-test.sh quick
IMG=b19dbc113ae34ae5de294408bb49486fa9056b945fe85bacf43508570fff1376
bash rk1-rt-test.sh idle $IMG
bash rk1-rt-test.sh loaded $IMG
```

- `quick` 试跑 30 秒，确认安装和采样正常。每个在线 CPU 一个测量线程，FIFO 优先级 80，周期 1000 µs，锁定内存。
- `idle` 空载 30 分钟，`loaded` 带载 2 小时。第二个参数填所烧 `update.img` 的 SHA-256（上面是本批的值）。不要用 `win1` 或 `linux`，它们按 0245 的启动文件核对，在本批上会失败。
- `loaded` 开始前，在另外的终端先启动负载并确认在跑。没有业务程序时可以用下面三项（eMMC 循环写会持续磨损闪存，只在测试时运行），结束后 `kill` 掉并删除 `/data/load.bin`：

  ```
  for c in 0 1 2 3 4 5 6 7; do taskset -c $c nice -n 19 sh -c 'while :; do :; done' & done
  while :; do dd if=/dev/zero of=/data/load.bin bs=1M count=256 oflag=direct status=none; sync; sleep 1; done &
  iperf3 -c <电脑IP> -t 7500        # 电脑上先运行 iperf3 -s
  ```

- 结果目录由终端打印，在 `/data/rk1-rt-results/` 下。`summary.json` 给出每个 CPU 和全部样本的 P99、P99.9、Max（微秒），`data/histogram.txt` 是直方图。CPU 0–3 是 Cortex-A55，4–7 是 Cortex-A76，两组要分开看；实时任务通常放在 A76 上。

### 4.3 定时器抖动台架（硬中断、软中断、用户态）

```
cd /data/rt
sha256sum -c SHA256SUMS
python3 -m tarfile -e rk1-timer-jitter-20261207-0118-aarch64.tar.gz .
cd rk1-timer-jitter
sha256sum -c CONTENTS.sha256
python3 jitter.py list
python3 jitter.py run --scenarios idle,mixed --backends hard,soft,user --seconds 5 \
  --label "RK1 首次试跑" --output /data/jitter-first
mkdir -p /data/jitter-io        # disk、mixed、burst 工况的临时文件目录，必须先建好
python3 jitter.py run --scenarios idle,cpu,memory,sched,udp,disk,mixed,burst \
  --backends hard,soft,user --periods-us 500,1000 --seconds 60 --warmup 5 --repeats 2 \
  --io-dir /data/jitter-io --label "RK1 板号、接线" --output /data/jitter-matrix
```

第一条约 1–2 分钟，确认三种观测点都能采集。第二条是完整矩阵，约 2 小时，负载由工具自动施加（`disk` 工况写在 `--io-dir` 指定的 /data 目录）。退出码 0 为采集完整，2 为采集或负载证据不全，3 为采集完整但有超门限样本或错过周期。把整个输出目录复制回电脑，打开 `report.html` 看图，`summary.csv` 可用表格软件打开。用法和参数见套件内的 `README.md`。

### 4.4 记录与回传

每次测试记录板号、本批镜像校验值、散热条件、负载和起止时间，把 `/data/rk1-rt-results/` 下的运行目录和 `/data/jitter-*` 目录整体取回。两套结果同时提供时，可以比较调度延迟（cyclictest）与中断到达、软中断、用户态唤醒各段的差别。

## 5. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。82,996,512 字节，SHA-256 `c271c3a4e61356daea5b15d7f185743fd8e0fba3b29be74435b6fbba42731e9d`。 |
| Windows 烧写包 | [20261207-0118-win1](../20261207-0118-win1/)。`update.img` 的 SHA-256 为 `b19dbc113ae34ae5de294408bb49486fa9056b945fe85bacf43508570fff1376`，ZIP 为 `8e99f218e51a4efbd9cddf0dd31a327d430adcdf7e3e4968fae939207aa21a0e`。 |
| 定时器抖动套件 | [20261207-0118-jitter1](../20261207-0118-jitter1/)，按本批内核编译。 |
| `kernel/` | 与 2344 相同的内核记录（补丁 0001–0006）。 |
| `rootfs/`、`boot/`、`validation/` | 根文件系统与构建日志、分区回读记录、各项测试结果。 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动，含分区脚本和测试脚本。 |

## 6. 已完成的检查

| 检查 | 结果 |
|---|---|
| 根分区 | 包清单、initrd 与 2344 相同；启用的服务多 `rk1-data-partition.service`。 |
| 分区服务（QEMU） | 新增 `qemu-data-partition.py`：磁盘按实板布局（p1、p2、p3 扇区位置相同）加剩余空间，连续四次开机。第 1 次建立 p4（第 1181696 扇区）、格式化、挂载，服务 active；第 2 次不改动，先前写入的文件仍在；第 3 次先在主机上删掉 p4 表项模拟重新升级，开机后在原位置恢复 p4，未重新格式化，文件仍在；第 4 次在该位置放入其他 ext4，服务拒绝并报错，不建分区，系统照常开机。四次中 p1–p3 均未变化，无内核错误。 |
| 实时推送压力（QEMU） | 15 轮通过，无内核错误。 |
| 模拟首次启动（QEMU） | 两次启动通过，系统 running，无失败服务，无内核错误（该测试中根文件系统直接在整块虚拟盘上，分区服务按规则不做任何事）。 |
| 整盘回读 | GPT、FAT、ext4、启动文件、内核嵌入配置、模块版本和 110 个原理图球位全部通过。 |
| Windows 固件包 | 重新解包核对通过；DDR loader、U-Boot、分区、开机命令和启动文件与 2344-win1 相同。 |
| 抖动套件（QEMU） | 用本批内核跑 `idle` 工况的三种观测点，采集完整，模块正常加载卸载；版本串不符的套件被拒绝加载。 |

实板上的 28 GB 格式化时间、重新升级后的数据保留，以及真实延迟数值，需要按第 3、4 节在板上确认。

## 7. 构建步骤

内核沿用 2344（编译于 `tmp/rk1-20261206-2254/kernel-build`）。

```bash
id=20261207-0118
new=deliverables/rk1-oe2203sp3-rt62/$id
prev=deliverables/rk1-oe2203sp3-rt62/20261206-2344
export RK1_WORK=$PWD/tmp/rk1-$id RK1_DELIVERY=$PWD/$new TZ=UTC
mkdir -p $RK1_WORK/rootfs $RK1_WORK/pack $RK1_DELIVERY/{rootfs,validation}
cp -a $prev/kernel $RK1_DELIVERY/kernel
for k in src out modules; do ln -s $PWD/tmp/rk1-20261206-2254/kernel-build/$k $RK1_WORK/kernel-$k; done
cp -a tmp/rk1-20261206-2344/pack/tools $RK1_WORK/pack/
cp -al $prev/rootfs/rpms $RK1_DELIVERY/rootfs/
cp -a $prev/rootfs/{*.lock.tsv,base-tools,base-src} $RK1_DELIVERY/rootfs/
for phase in verify userspace finalize initrd; do
    RK1_PHASE=$phase bash openeuler-sbc-sig/scripts/build_rootfs.sh --spec rk1-light
done
RK1_BUILD_ID=$id bash openeuler-sbc-sig/scripts/build.sh --board evb7-openEuler
cp $new/boot/image.sha256 $new/SHA256SUMS
k=$RK1_WORK/kernel-out/arch/arm64/boot/Image
python3 openeuler-sbc-sig/scripts/configs/rk1/qemu-data-partition.py $k $RK1_WORK/rootfs/initrd.img \
    $RK1_WORK/rootfs/rootfs.img $new/validation/qemu-data-partition.serial.log > $new/validation/qemu-data-partition.result.json
# 抖动套件：SDK 为解压后的 20261128-0245-sdk2
RK1_BUILD_ID=$id bash tools/rk1-timer-jitter/build.sh /path/to/rk1-sdk-20261128-0245-linux-x86_64 \
    tmp/rk1-20261206-2254/kernel-build/src tmp/rk1-20261206-2254/kernel-build/out deliverables/rk1-oe2203sp3-rt62/$id-jitter1
```

发布回读、模拟首次启动、实时推送压力和 Windows 固件包的命令见 [20261206-2344 说明第 9 节](../20261206-2344/README.md)。

## 变更记录

- 2026-12-07　首版，取代 `20261206-2344`。第一次开机时用 eMMC 剩余空间建立 /data 分区，重新升级时保留其中数据；定时器抖动套件按本批内核重编，并增加内核版本核对。
- 2026-12-07　4.3 节补上 `mkdir -p /data/jitter-io`。原命令缺这一步，实板上 disk、mixed、burst 三类工况因目录不存在全部未采集。
