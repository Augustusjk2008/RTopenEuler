# RK1 网口时序修正版镜像 20261207-1327

**文档目的**　说明本批对两个千兆网口 RGMII 发送时序的修正、上板怎样确认，以及瑞芯微环回测试接口在本系统上为什么不能用。

**适用读者**　烧写和台架测试人员、现场维护人员、维护内核与设备树的构建人员。

**所属部门（项目分工）**　内核与 BSP 组维护设备树，系统集成与验收组负责实板确认。

**主要内容**　0250 的实板问题、本批改动、上板检查、环回测试接口的风险、eth0 不通时怎样找延时值、实时性测试入口、产物与校验和构建步骤。

## 1. 0250 的实板问题

| 网口 | 现象与原因 |
|---|---|
| eth1（GMAC1，面板 NET1，调试口） | 千兆连接能建立，但发不出数据：电脑收到 0 字节，板上 ARP 无应答，板子却收到电脑发来的 14 个包且无错误。RGMII 每个方向都要让时钟比数据晚约 2 ns，接收方才能在数据中间采样。设备树写的是 `rgmii-rxid`，即 PHY 负责接收方向的延时；发送方向应由 RK3588 的延时线负责，但节点里没有 `tx_delay`，启动日志 `fe1c0000.ethernet: Can not read property: tx_delay` 就是这个缺口。运行中执行 `echo "0x43 -1" > /sys/devices/platform/fe1c0000.ethernet/rgmii_delayline` 后 ARP 立即解析，ping 通（[0250-win1/start_log_1.txt](../20261207-0250-win1/start_log_1.txt)）。0x43 是板厂 EVB7 设备树和随板 SylixOS 镜像给 GMAC1 设的值。 |
| eth0（GMAC0，至 RK2） | 同类问题，且两个方向都缺：设备树为 `rgmii`，Realtek 驱动在此模式下关掉 PHY 的收发延时，MAC 也没有设延时。日志里的“Link is Up - 1Gbps”只说明两端 PHY 经网线协商成功，不经过 RGMII 数据线，不能证明能收发数据。板厂文件都没有启用 GMAC0，没有参考值。 |
| eth2、eth3（NET2、NET3） | 不受影响。它们是 USB 网卡 CH397A（USB ID 1a86:5397，驱动 cdc_ether），MAC 和 PHY 都在芯片内，板上没有 RGMII。百兆。 |

这个缺口来自本项目的板级补丁 0001：它没有带上板厂 GMAC1 的 `tx_delay`，GMAC0 写成了 `rgmii`。QEMU 模拟机没有 GMAC，以前的测试覆盖不到。

## 2. 本批改动

只改设备树，内核补丁 [0007-rk1-gmac-rgmii-tx-delay.patch](kernel/patches/0007-rk1-gmac-rgmii-tx-delay.patch)：

| 网口 | 0250 | 本批 |
|---|---|---|
| eth0（GMAC0） | `rgmii`，无延时 | `rgmii-rxid`，`tx_delay = <0x43>` |
| eth1（GMAC1） | `rgmii-rxid`，无 `tx_delay` | `rgmii-rxid`，`tx_delay = <0x43>` |

两个网口用同一种做法：接收延时由 PHY 内部固定的 2 ns 提供，发送延时由 RK3588 延时线提供，每个口只需定一个值。eth0 与 eth1 是同一种处理器和 PHY，先用 0x43，实板确认（第 3 节）。`clock_in_out` 仍为 `input`（MAC 的时钟取自 PHY 的 CLKOUT），eth1 在此设置下用 0x43 已经能通。不设 `rx_delay`：`rgmii-rxid` 模式下驱动不使用它。

内核 `Image`、配置、符号表和驱动模块与 0250 逐字节相同，根文件系统、initrd、U-Boot、DDR loader 和分区也相同，[逐项比对](kernel/compare.tsv) · [设备树差异](kernel/dtb-diff-20261207-0250.txt)。发布校验（`tools/validate_evb7_stage1.py`）新增一项：两个 GMAC 节点必须是 `rgmii-rxid` 且 `tx_delay` 为 0x43，否则发布失败；用 0250 的设备树验证，这一项确实报错。

## 3. 上板检查

启动日志中应出现下面两行，不再有 `Can not read property: tx_delay`：

```
rk_gmac-dwmac fe1b0000.ethernet: TX delay(0x43).
rk_gmac-dwmac fe1c0000.ethernet: TX delay(0x43).
```

`Can not read property: rx_delay` 仍会出现，属正常。

**eth1（调试口，电脑 192.168.137.2）**

```
cat /sys/devices/platform/fe1c0000.ethernet/rgmii_delayline   # tx delayline: 0x43, rx delayline: 0xffffffff
ping -c 3 192.168.137.2
ping -f -c 10000 -s 1472 192.168.137.2 | tail -2              # 应为 0% packet loss
ethtool -S eth1 | grep -E 'crc|align'                         # 应全为 0
```

Windows 默认防火墙可能不回 ping，若板上 ping 不通，先在电脑上 `ping 192.168.137.100` 并 `ssh root@192.168.137.100`。电脑上 `netstat -e` 的接收“错误”数在压测前后不应增加。

**eth0（至 RK2）**　需要对端有地址。eth0 默认用 DHCP，链路上没有 DHCP 服务器时只有 IPv6 链路本地地址。若 RK2 运行 Linux，在 RK2 上用 `ip -6 addr` 查它网口的 `fe80::` 地址，然后在 RK1 上：

```
ping -c 3 fe80::<RK2 的地址>%eth0
ping -f -c 10000 -s 1452 fe80::<RK2 的地址>%eth0 | tail -2
ethtool -S eth0 | grep -E 'crc|align'
```

也可以给两端临时配 IPv4 地址，例如 RK1 上 `nmcli connection add type ethernet ifname eth0 con-name rk2-test ipv4.method manual ipv4.addresses 192.168.200.1/24` 再 `nmcli connection up rk2-test`，用完 `nmcli connection delete rk2-test`。若 RK2 也运行本项目镜像，它的 eth0 有同样的设置，两端都要用本批。eth0 不通时按第 5 节找延时值。

## 4. 不要使用环回测试接口

网口目录 `/sys/devices/platform/fe1b0000.ethernet/` 和 `fe1c0000.ethernet/` 下的 `phy_lb_scan`、`phy_lb`、`mac_lb` 是瑞芯微驱动附带的调试接口，在本系统上不能用。2026-12-07 在 0250 实板上运行 `phy_lb_scan`：eth1 的扫描没有执行，eth0 的扫描使内核崩溃，只能断电重启（[日志摘录](validation/board-0250-phy-lb-scan-oops.txt)）。原因有两个：

- **测试期间仍有程序发包时内核崩溃。** 这些接口直接调用驱动的停止和打开函数，不经过网络协议栈，测试期间协议栈仍把网口当作在用。eth0 上 NetworkManager 一直在重发 DHCP 请求，驱动把这个包写进已经释放的发送描述符，内核访问失效地址后 Oops，因发生在网络发送路径中而 panic。
- **测试本身无法开始。** 本板的 PHY 复位脚写在 PHY 节点上，网口一停，内核就把 PHY 拉入复位；MAC 的时钟又取自 PHY（`clock_in_out = "input"`），没有时钟，MAC 的 DMA 复位失败（`Failed to reset the dma`），测试中止。

`rgmii_delayline` 只改延时寄存器，不停网口，可以安全使用。

## 5. eth0 不通时找延时值

在 RK1 上逐个设置发送延时，每个值用 50 个大包测一次，网口和到 RK2 的连接一直保持。需要对端地址（见第 3 节），约 1 分钟：

```
dev=/sys/devices/platform/fe1b0000.ethernet/rgmii_delayline
peer=<RK2 的地址>
for d in $(seq 5 5 195); do
    printf '0x%02x -1\n' $d > $dev
    n=$(ping -q -c 50 -i 0.01 -W 1 -s 1400 $peer | sed -n 's/.*, \([0-9]*\) received.*/\1/p')
    printf '0x%02x %s\n' $d "${n:-0}"
done
echo "0x43 -1" > $dev
```

收到 50 个的值都可用，取连续可用区间的中间值写进设备树，温度变化时余量最大。把输出发给构建人员。eth1 的余量可以用同样方法检查：`dev` 改为 `fe1c0000.ethernet/rgmii_delayline`，`peer` 改为 `192.168.137.2`（电脑须允许 ping）。

## 6. 实时性测试

步骤与 [20261207-0118 说明第 4 节](../20261207-0118/README.md)相同。内核程序未变，定时器抖动套件继续用 [20261207-0118-jitter1](../20261207-0118-jitter1/)。`rk1-rt-test.sh idle/loaded` 的第二个参数换成本批 `update.img` 的 SHA-256：

```
IMG=422c839406ae0f8dd813d98965f1907a264850833155de0e75269faf09bd344f
```

## 7. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。82,996,276 字节，SHA-256 `a8e4c0d6d6807a029a7dff41b918f786e7d6c6a20e14c48a497045eae92979cb`。 |
| Windows 烧写包 | [20261207-1327-win1](../20261207-1327-win1/)。`update.img` 的 SHA-256 为 `422c839406ae0f8dd813d98965f1907a264850833155de0e75269faf09bd344f`，ZIP 为 `14ba00a0cd06fec5594a9862425a717cca8ec01fd89774c7fa88f5f922ce59d2`。 |
| `kernel/` | 内核记录：补丁 0001–0007、新 DTB、比对表、设备树差异。 |
| `rootfs/`、`validation/` | 沿用 0250 的根文件系统记录；本批的回读结果和 0250 实板崩溃日志摘录。 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动，与 0250 相同。 |

## 8. 已完成的检查

| 检查 | 结果 |
|---|---|
| 内核产物比对 | 本批重新编译内核。`Image`、配置、`System.map`、`Module.symvers` 和 22 个模块与 0250 所用内核（2344 的内核）逐字节相同，只有 DTB 不同。[比对表](kernel/compare.tsv) |
| 设备树 | 与 0250 只差两个 GMAC 节点：GMAC0 的 `phy-mode` 改为 `rgmii-rxid`，两节点各增加 `tx_delay = <0x43>`。 |
| 整盘回读 | GPT、FAT、ext4、启动文件、内核嵌入配置、模块版本和 110 个原理图球位全部通过，包括新增的 GMAC 时序检查。启动分区内只有 DTB 与 0250 不同，根分区逐字节相同；分区位置和名称不变，只有由批次号生成的分区 GUID 不同。Windows 包解开后与 0250-win1 比较，也只有 DTB 和 `parameter.txt` 中的分区 GUID 不同。[回读记录](validation/readback.json) · [Windows 包核对](../20261207-1327-win1/verification.json) |
| 模拟启动 | 未重跑。QEMU 模拟机不加载 RK1 设备树，本批内核程序、initrd 和根分区与 0250 相同，0250 的模拟结果适用。 |

网口的收发需按第 3 节在实板上确认。

## 9. 构建步骤

在项目根目录执行。内核用本目录 `kernel/rebuild.sh` 重新编译（应用 0001–0007），根分区和 initrd 沿用 0250。

```bash
id=20261207-1327
new=deliverables/rk1-oe2203sp3-rt62/$id
prev=deliverables/rk1-oe2203sp3-rt62/20261207-0250
work=$PWD/tmp/rk1-$id
JOBS=12 bash $new/kernel/rebuild.sh $work/kernel-build
for k in src out modules; do ln -s $work/kernel-build/$k $work/kernel-$k; done
mkdir -p $work/rootfs $work/pack
cp tmp/rk1-20261207-0250/rootfs/{rootfs.img,initrd.img} $work/rootfs/
cp -a tmp/rk1-20261207-0250/pack/tools $work/pack/
cp -al $prev/rootfs $new/rootfs || true      # 构建容器以 root 生成的记录文件不能硬链接
cp -an $prev/rootfs/. $new/rootfs/            # 补齐未链接的文件
cp $prev/sbc-rk1.patch $new/
RK1_BUILD_ID=$id bash openeuler-sbc-sig/scripts/build.sh --board evb7-openEuler
cp $new/boot/image.sha256 $new/SHA256SUMS
export PATH=$work/pack/tools/usr/bin:$PATH
k=$work/kernel-out
python3 tools/validate_rk1_release.py --kernel-tree $work/kernel-src --kernel-out $k \
    --modules-root $work/kernel-modules --dtb $k/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dtb \
    --image $k/arch/arm64/boot/Image --initrd $work/rootfs/initrd.img \
    --schematics "deliverables/rk1-oe2203sp3-rt62/20261128-0245/baseline/offline/3588资料（公开）.zip" \
    --disk $new/rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz --sha256sums $new/SHA256SUMS \
    --scratch-dir $work --json $new/validation/readback.json
PYTHONPATH=tools python3 tools/build_rk1_rkdevtool.py $new-win1 --release $new
```

`kernel/compare.tsv` 和 `kernel/dtb-diff-20261207-0250.txt` 按 0250 所用内核（`tmp/rk1-20261206-2254/kernel-build`）逐项计算 SHA-256、用 `dtc` 反编译两份 DTB 后比较得到。

## 变更记录

- 2026-12-07　首版，取代 `20261207-0250`。两个千兆网口补上 RGMII 发送延时（0x43），eth0 改为 `rgmii-rxid`；说明环回测试接口在本系统上的风险。
