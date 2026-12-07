# RK1 调试网口预置版镜像 20261207-0250

**文档目的**　说明本批给调试网口预置的静态地址和 SSH 登录规则，以及怎样确认和修改。

**适用读者**　烧写和台架测试人员、现场维护人员、维护根文件系统的构建人员。

**所属部门（项目分工）**　根文件系统组维护网络和登录配置，系统集成与验收组负责实板确认。

**主要内容**　与 0118 的差别、为什么其他网口仍只接受公钥、上板检查、修改方法、实时性测试入口、产物与校验和构建步骤。

> **已知问题（2026-12-07 实板确认），本批已由 [20261207-1327](../20261207-1327/README.md) 取代。** eth1 能建立千兆连接，但发不出数据（电脑收到 0 字节，板上 ARP 无应答）。原因是设备树里 GMAC1 为 `rgmii-rxid` 却没有 `tx_delay`，RGMII 发送方向没有时钟延时；eth0（GMAC0，至 RK2）为 `rgmii` 且两向都没有延时。已烧本批的板子可在每次开机后执行 `echo "0x43 -1" > /sys/devices/platform/fe1c0000.ethernet/rgmii_delayline` 临时恢复 eth1。不要使用网口目录下的 `phy_lb_scan`、`phy_lb`、`mac_lb`：在 eth0 上运行 `phy_lb_scan` 时内核崩溃，原因见新批次说明第 4 节。

## 1. 与 20261207-0118 的差别

内核、设备树、initrd、U-Boot、DDR loader、分区和 /data 分区服务都与 0118 相同。只在根文件系统里加了两处配置：

| 项目 | 内容 |
|---|---|
| 调试网口 | `eth1`（GMAC1，面板 NET1）。NetworkManager 连接 `debug-eth1`（`/etc/NetworkManager/system-connections/debug-eth1.nmconnection`，root 所有、权限 600）：静态地址 `192.168.137.100/24`，网关 `192.168.137.1`，DNS `223.5.5.5`、`223.6.6.6`（阿里公共 DNS），不启用 IPv6。其他网口（eth0 至 RK2、eth2/eth3 即 NET2/NET3）仍为 DHCP 自动配置。 |
| SSH | `/etc/ssh/sshd_config` 末尾加 `Match LocalAddress 192.168.137.100`：连到这个地址的 SSH 接受密码登录，包括 root。连到其他地址的 SSH 不变，只接受公钥，root 只能用公钥。 |

`192.168.137.0/24` 也是 Windows“Internet 连接共享”的默认网段，电脑端为 `192.168.137.1`。开启共享后，板子可经电脑访问外网，域名用上面的 DNS 解析。

## 2. 为什么其他网口仍只接受公钥

镜像不带任何默认密码，root 在出厂时锁定，第一次开机由有实物的人在调试串口设置。SSH 关闭密码登录、root 只认公钥，是为了防止接在其他网络上时被人远程猜密码。本批只对调试网口的出厂地址放开密码登录，台架上的电脑直连就能用密码登录，其他网口仍保持原来的规则。连续输错 3 次密码会锁定 root 60 秒（串口和 SSH 共用计数）。root 密码请设得足够强。

## 3. 上板检查

电脑网口设为 `192.168.137.1/24`，网线接面板 NET1，然后：

```
ssh root@192.168.137.100                  # 电脑上执行，输入 root 密码
nmcli -t -f NAME,DEVICE connection show --active
ip -4 addr show eth1; ip route show default
cat /etc/resolv.conf
```

预期 `debug-eth1:eth1` 为活动连接，eth1 地址 `192.168.137.100/24`，默认路由经 `192.168.137.1`，`resolv.conf` 中为 `223.5.5.5`、`223.6.6.6`。网线未接时该连接不会激活，接上后自动生效。

## 4. 修改方法

改地址（例如改为 `192.168.10.100`）：

```
nmcli connection modify debug-eth1 ipv4.addresses 192.168.10.100/24 ipv4.gateway 192.168.10.1
nmcli connection up debug-eth1
sed -i 's/^Match LocalAddress 192.168.137.100$/Match LocalAddress 192.168.10.100/' /etc/ssh/sshd_config
sshd -t && systemctl reload sshd
```

SSH 的密码登录按地址放开，改了网口地址必须同时改 `Match` 行，否则新地址上只接受公钥。要关闭调试网口的密码登录，删除 `sshd_config` 末尾的 `Match` 段后执行 `sshd -t && systemctl reload sshd`。改 DNS：`nmcli connection modify debug-eth1 ipv4.dns "223.5.5.5 223.6.6.6"`。

## 5. 实时性测试

步骤与 [20261207-0118 说明第 4 节](../20261207-0118/README.md)相同，内核未变，定时器抖动套件继续用 [20261207-0118-jitter1](../20261207-0118-jitter1/)。只有 `rk1-rt-test.sh idle/loaded` 的第二个参数要换成本批 `update.img` 的 SHA-256：

```
IMG=456b1d02fd9e8f0d24acca57a83747dd2403b41ad3b11236cb69bce00cadaefd
```

工具可以直接从电脑复制到板上：`scp RK1-RT-Tools-20261128-0245.zip* root@192.168.137.100:/data/rt/`。

## 6. 产物和校验

| 文件 | 用途 |
|---|---|
| `rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz` | 整盘压缩件。82,996,276 字节，SHA-256 `97e0d2a29e0304c25a8dba3cdd2073b030d4f11576ca98383c189ff8ab132ccf`。 |
| Windows 烧写包 | [20261207-0250-win1](../20261207-0250-win1/)。`update.img` 的 SHA-256 为 `456b1d02fd9e8f0d24acca57a83747dd2403b41ad3b11236cb69bce00cadaefd`，ZIP 为 `45959928bc23b9a982e419fa3539d0ac89280728a5610fe5761fe28e2661d3b1`。 |
| `kernel/` | 与 2344、0118 相同的内核记录（补丁 0001–0006）。 |
| `rootfs/`、`boot/`、`validation/` | 根文件系统与构建日志、分区回读记录、各项测试结果。 |
| `sbc-rk1.patch` | SBC 构建脚本相对上游 `521f1ae` 的全部改动，含新的网口测试脚本。 |

## 7. 已完成的检查

| 检查 | 结果 |
|---|---|
| 构建时检查 | 连接文件属主 root、权限 600；`sshd -t` 配置有效；`sshd -T` 按连接条件求出的设置：连到 `192.168.137.100` 时 `passwordauthentication yes`、`permitrootlogin yes`，连到其他地址时 `passwordauthentication no`、`permitrootlogin without-password`。任一不符构建即失败。 |
| 调试网口（QEMU） | 新增 `qemu-debug-port.py`：虚拟机两块网卡，均在隔离的 QEMU 网络中（不通外网和主机网络，只转发 SSH 端口）。`192.168.137.0/24` 那块启动为 eth1，取得 `192.168.137.100/24`、默认网关 `192.168.137.1`、DNS `223.5.5.5`、`223.6.6.6`，`debug-eth1` 处于活动状态，另一块 eth0 仍走 DHCP。从主机测 SSH：经调试网口用 root 密码登录成功；经另一网口用密码登录被拒绝（服务端不提供密码方式）；经另一网口用公钥登录成功。无内核错误。 |
| 其他 | 包清单、启用的服务、initrd 与 0118 相同；/data 分区四次开机测试、模拟首次启动、整盘回读、Windows 固件包解包核对均通过。 |

实板上的网口和 SSH 需按第 3 节确认。

## 8. 构建步骤

与 [20261207-0118 说明第 7 节](../20261207-0118/README.md)相同，把 `id` 换成 `20261207-0250`、`prev` 换成 0118 的交付目录。网口测试：

```bash
python3 openeuler-sbc-sig/scripts/configs/rk1/qemu-debug-port.py $k $RK1_WORK/rootfs/initrd.img \
    $RK1_WORK/rootfs/rootfs.img $new/validation/qemu-debug-port.serial.log > $new/validation/qemu-debug-port.result.json
```

## 变更记录

- 2026-12-07　首版，取代 `20261207-0118`。调试网口 eth1 预置静态地址 192.168.137.100/24、网关 192.168.137.1、阿里 DNS；经该地址的 SSH 接受密码登录（含 root），其他网口仍只接受公钥。
