RK1 openEuler 实时系统 · Windows 瑞芯微工具烧写说明
系统批次 20261227-0355，Windows 统一固件版 win1

文档目的　把本包的 update.img 通过 Windows 上的瑞芯微开发工具写入 RK1 的板载 eMMC，并确认第一次启动。
适用读者　持有对应 RK1 板卡、USB 数据线和 Windows 电脑的现场人员。
主要内容　确认板型和备份、在 Windows 验文件、在“升级固件”页选包，以及写完后怎样确认系统。

一　烧写前

本包适用于本项目原厂 rk3588-sylixos-update.img 对应的 RK3588J 主处理器 RK1、LPDDR4X 内存、单 RK806 电源芯片和板载 eMMC。与板卡人员核对实物版次和原厂固件。若设备要求厂商密钥签名，请取得板厂签发的相应固件。这个包包含匹配的 DDR loader、U-Boot、分区表、Linux 内核和根文件系统。

升级会重建 eMMC 分区表并覆盖系统和原有数据。先把需要保留的业务数据、同板原厂备份和恢复所需材料放到其他介质，确认 USB0 能进入该板的救援模式。原厂升级包可用来恢复原厂软件，设备私有数据用本板的备份恢复。

二　在 Windows 上验包

1. 将 ZIP 完整解压到较短的英文目录，例如 C:\RK1。该目录应包含 update.img、README-Windows.txt、SHA256SUMS.txt 和 components.json。update.img 就是要选的完整瑞芯微固件。
2. 在这个目录打开 PowerShell，执行下面两行。第一行算出 update.img 的 SHA-256，第二行显示交付时保存的值。两串字符逐位相同即可继续，大小写均可。

   (Get-FileHash .\update.img -Algorithm SHA256).Hash
   Get-Content .\SHA256SUMS.txt

三　在瑞芯微开发工具中烧写

1. 使用支持 RK3588 的 Windows 版 RKDevTool。上一版固件包在隔离的 Wine 环境中用 Windows 版 v2.96 验证过导入，也已在实板上烧写成功，本包格式与之相同。电脑首次连接 Rockusb 设备时，可用板厂提供的 DriverAssistant 安装 USB 驱动。
2. 先打开 RKDevTool，切到“升级固件 / Upgrade Firmware”页。点“固件 / Firmware”，选择刚解压的 update.img。这一步可在接板前进行。v2.96 参考显示为芯片 RK3588、固件版本 1.0.00、Loader 版本 1.0b。如果打不开，先核对第二节的文件校验值。
3. 按这块板的操作说明进入 Loader 或 Maskrom 模式，用支持数据传输的线连接 RK1 的 USB0 升级口，保持稳定供电。确认工具识别到一个目标设备，并确认目标存储是 eMMC。具体按钮、跳线和上电顺序以实装板版次为准。
4. 在“升级固件”页点“升级 / Upgrade”。这一流程会从 update.img 自动取出各部分，只需要选一个文件。等待工具报告下载、校验完成及复位，再断开升级连接。失败时保留工具日志和设备识别状态，先确认板型、备份与救援通路。

四　首次上电怎么检查

Linux 控制台在调试座 J56 的 UART2（ttyS2），设为 1500000 波特、8 位数据、无校验、1 位停止位。UART0 不再是控制台。

第一次启动时串口出现“==== RK1 first boot: set the root password ====”和“New root password:”，这时设置管理员 root 的密码：输入密码后按回车，看到“Type the same password again:”再输入一遍并回车。输入时屏幕不显示字符。直接按回车、两次不一致或误按键，都会提示重来，不会锁住串口。看到“Root password set”后会出现 rk1 login:，用 root 和刚设的密码登录。以后启动不再提示设置密码。

提示期间内核消息暂停显示。登录提示出现后，后面的开机消息可能把它顶上去，按一次回车即可重新显示 rk1 login:。调试网口为 eth1（面板 NET1），出厂地址 192.168.137.100/24，网关 192.168.137.1，DNS 为 223.5.5.5 和 223.6.6.6。电脑网口设为 192.168.137.1/24（Windows 开启“Internet 连接共享”时默认就是这个地址），即可用 ssh root@192.168.137.100 加 root 密码登录。只有连到这个地址的 SSH 接受密码，其他网口只接受公钥：需要时先登录，再把公钥写入 /root/.ssh/authorized_keys。这个地址跟随 GMAC1 控制器（fe1c0000.ethernet），不跟随网口名：即使 GMAC0 缺失、GMAC1 被命名为 eth0，地址仍在面板 NET1 上，不会落到 USB 网口。地址可用 nmcli 修改（连接名 debug-eth1），改了地址后密码登录随之失效，需同时修改 /etc/ssh/sshd_config 末尾 Match 行中的地址。接上网线后在电脑上 ping 192.168.137.100 应有回应：20261207-0250 及以前各批的 eth1 能建立千兆连接但发不出数据，本批已在设备树中补上发送时序。不要使用网口目录（/sys/devices/platform/fe1b0000.ethernet、fe1c0000.ethernet）下的 phy_lb_scan、phy_lb、mac_lb 环回测试，它们在本系统上会使内核崩溃，原因见系统批次 20261207-1327 说明第 4 节。

登录后运行下列命令。预期内核为 5.10.0-rk1-rt62，版本串为 #1+o2+jump-label SMP PREEMPT_RT 2026-12-25 07:00:00 UTC，实时标志为 1，根目录挂载自 eMMC 第 2 分区，/boot 挂载自第 1 分区。

   uname -r
   uname -v
   cat /sys/kernel/realtime
   findmnt /
   findmnt /boot
   lsblk -o NAME,SIZE,FSTYPE,PARTLABEL

再确认 CPU 频率和温度。RK1 的处理器是 RK3588J，本包按其普通模式运行：policy0（Cortex-A55）为 1296000，policy4 和 policy6（Cortex-A76）为 1608000，调速策略为 performance。设备树不含更高的超频档，/etc/rk1/cpufreq.conf 只能把上限调低。thermal_zone*/temp 应显示温度（单位 0.001 °C）。

   systemctl status rk1-cpufreq
   cat /sys/devices/system/cpu/cpufreq/policy*/scaling_cur_freq
   cat /sys/class/thermal/thermal_zone*/temp

Cortex-A76 核（CPU 4–7）默认不进入深度睡眠 cpu-sleep，以免实时任务被唤醒时多等一百多微秒。下面第一行应显示 rk1-cpuidle 已运行，第二行 CPU 0–3 为 0、CPU 4–7 为 1。要改为其他核或全部打开，编辑 /etc/rk1/cpuidle.conf 后执行 systemctl restart rk1-cpuidle。

   systemctl status rk1-cpuidle
   grep . /sys/devices/system/cpu/cpu*/cpuidle/state1/disable

内核对实时线程的运行时间不设上限，每个核的时钟节拍依次错开。下面第一行应显示 -1，第二行应包含 skew_tick=1 和 rodata=on。实时线程的每个循环都要有睡眠或等待：一直运行的实时线程会独占所在的核。

   cat /proc/sys/kernel/sched_rt_runtime_us
   cat /proc/cmdline

eMMC 上系统分区之后的剩余空间在第一次开机时自动建成第 4 分区（名称和卷标均为 data，ext4），挂载在 /data，32 GB eMMC 约 28 GB。格式化约 28 GB 在第一次开机时进行，开机会多用十几秒到几十秒。业务数据、日志和测试结果请放在 /data。用 df -h /data 和 lsblk -o NAME,SIZE,PARTLABEL,MOUNTPOINT 确认。以后用本包重新升级时，分区表会被改写，但 /data 里的数据还在磁盘上，开机时会在原位置恢复第 4 分区并保留其中的文件，不会重新格式化。若想清空 /data，需在系统中手动格式化。

系统带 tar，可在板上直接解开 .tar.gz、.tar.bz2 和 .tar.zst 包，例如 tar -xzf mb_ddf-1.2.0-rk1-aarch64.tar.gz。

系统带健康服务。以 root 或普通用户执行 rk1-healthctl，可以看到芯片温度、/data 的剩余空间和已登记的应用，正常时第一行是 RK1 health: HEALTHY。

五　这个 Windows 包里放了什么

Windows 包保留已验收的 Linux 启动分区和根分区的原始字节。p1 boot 为 FAT32，起始扇区 40960，长度 90112 扇区。p2 rootfs 为 ext4，起始扇区 131072，长度 1042432 扇区。p3 uboot 起始扇区 1173504，长度 8192 扇区。每扇区为 512 字节，目标 eMMC 用户区按整 MiB 至少需要 578 MiB 才能容纳这些分区和备用分区表。

Windows 升级包按物理位置递增列出分区。原厂早期引导程序按名字查找 uboot，所以本包将它放在 p3。U-Boot 自己的硬件配置增加了开机命令，让它从 p1 的 /extlinux/extlinux.conf 载入 openEuler。原厂 U-Boot 程序、DDR loader、可信固件及 Linux 使用的设备树均保留本项目对应版本。components.json 列有各文件的校验值和分区位置，可交给工程人员复核。

20261201-0237-win1 已在一块 RK1 上用 RKDevTool 烧写并冷启动：DDR 初始化、早期引导程序选中 p3 的 uboot、U-Boot 从 p1 载入 openEuler、内核挂载 p2 根分区、eth0 千兆连接均正常。20261205-0343-win1 在实板上验证了首次设置密码和串口登录，20261207-0250 在实板上确认了调试网口地址和 /data 分区，20261222-0355 在实板上完成了实时性测试。本包的 DDR loader、U-Boot、分区位置和名称与这些批次相同。p1 不含 initrd：U-Boot 只载入内核和设备树，内核以只读方式挂载 p2，systemd 检查根文件系统后再改为读写。内核和全部驱动模块与 20261225-2000 相同，用 -O2 编译。本批在模拟环境中验证了固件解包、引导配置、首次设置密码、串口登录、/data 分区，以及断电、文件系统错误标记和时钟落后于文件系统时间时的开机。外设测试仍需在实板上完成。

工具和操作资料

RKDevTool 与 DriverAssistant 获取入口（Radxa 文档）
https://docs.radxa.com/en/template/module/radxa-os/low-level-dev/rkdevtool
统一 update.img 的“升级固件”按钮操作（参考其中 Windows 工具界面）
https://docs.radxa.com/en/rockpi/rockpis0/other-os/buildroot#flash-the-image

变更记录

2026-11-28　首次提供 RK1 的 Windows 统一固件包，说明选包、烧写、回退准备和实板验收范围。
2026-12-03　改为系统批次 20261201-0237（接口需求版），控制台改到 UART2，更新分区长度。不要把 Linux 整盘镜像（.img.xz 解压后的 .img）直接选进“升级固件”页，那不是瑞芯微固件格式，工具会报“固件识别错误”。
2026-12-05　改为系统批次 20261205-0343。20261201-0237 在实板上设置密码后串口不出现登录提示，原因是串口登录服务配置错误，本批已修正。首次设置密码改为出错后重新提示。用 20261201-0237-win1 烧过的板子可直接用本包重新升级（会清空 eMMC），也可按系统批次说明 20261205-0343/README.md 第 3 节就地修正。
2026-12-05　改为系统批次 20261205-1855。CPU 调频改为可用：0343 及以前各批所有核心都停在 816 MHz，本批按板厂固件的工作点运行，Cortex-A55 为 1608 MHz，Cortex-A76 为 2016 MHz。去掉每次开机都运行的 RAID6 算法测速和 WireGuard 自检，开机约快 0.6 秒。
2026-12-06　改为系统批次 20261206-2053。实板确认处理器为 RK3588J，20261205-1855 的调频因温度传感器未启用而没有生效，且其频率表按标准 RK3588 电压编写，不适合 RK3588J。本批启用温度传感器，CPU 和 DDR 改用板厂提供的 RK3588J 工作点，按普通模式运行：Cortex-A55 最高 1296 MHz，Cortex-A76 最高 1608 MHz，不含超频档。
2026-12-06　改为系统批次 20261206-2344。20261206-2053 在实板上调频生效后开机即崩溃：内核里一项 Android 的按任务调频时间统计在时钟中断中取了实时内核下会睡眠的锁。本批关闭该统计；另修正实时任务跨核推送在实时内核中的错误，此错误自最初版本起就存在，在模拟机中会出现 kernel BUG 或开机卡死。不要使用 20261206-2053。
2026-12-07　改为系统批次 20261207-0118。第一次开机时用 eMMC 的剩余空间自动建立 /data 分区（约 28 GB），重新升级时保留其中数据。内核与 20261206-2344 相同。
2026-12-07　改为系统批次 20261207-0250。调试网口 eth1 预置静态地址 192.168.137.100/24、网关 192.168.137.1、阿里 DNS，经该地址的 SSH 可用密码登录（含 root），其他网口仍只接受公钥。
2026-12-07　改为系统批次 20261207-1327。20261207-0250 的 eth1 在实板上能建立千兆连接但发不出数据，原因是设备树缺少 RGMII 发送方向的时钟延时；eth0（至 RK2）同样缺少。本批两个网口的发送延时都设为 0x43，eth1 已在实板上确认该值可用。内核程序和根文件系统与 0250 相同。不要使用网口的 phy_lb_scan、phy_lb、mac_lb 环回测试。
2026-12-08　改为系统批次 20261208-2102。DDR 固定在 2112 MHz，不再动态调频；关闭内核调试选项。CPU 工作点和内核参数不变。启动分区固定为 44 MiB，以后的批次重新升级时 /data 的位置不变。
2026-12-18　改为系统批次 20261218-1147。启动分区不再含 initrd，省去开机时的 initrd 阶段（20261205-0343 在实板上约 3 秒）。内核以只读方式挂载根分区，systemd 检查文件系统后改为读写。CPU 调速策略从调频驱动启动起即为 performance，频率仍为 RK3588J 普通模式。内核程序、驱动模块和根分区与 20261208-2102 逐字节相同。
2026-12-18　改为系统批次 20261218-1635。内核用独立的 ktimers 线程处理定时器软中断，内核软定时器、timerfd、POSIX 定时器在压力下不再等待被抢占的普通任务。Cortex-A76 核（CPU 4–7）默认不进入深度睡眠 cpu-sleep，减少事件触发和长周期实时任务的唤醒延迟，代价是这些核空闲时功耗和温度略高；可在 /etc/rk1/cpuidle.conf 中修改。启动方式与 20261218-1147 相同（不用 initrd）。
2026-12-18　改为系统批次 20261218-1928。内核参数增加 cgroup.memory=nokmem，关闭控制组对内核对象内存的记账，避免该记账代码中两个锁取用顺序相反可能造成的死锁（多在停止服务、关机时）。内核程序、驱动模块和根分区与 20261218-1635 相同。
2026-12-18　改为系统批次 20261218-2036。调试网口的出厂地址改为按 GMAC1 控制器识别，不再依赖网口名 eth1。内核程序、驱动模块、启动分区文件与 20261218-1928 相同，根分区只有调试网口的网络配置文件不同。
2026-12-22　改为系统批次 20261222-0355。根分区增加 tar，可直接解开 .tar.gz、.tar.bz2 和 .tar.zst 包。内核程序、驱动模块、启动分区文件与 20261218-2036 相同，分区位置和长度不变，重新升级后 /data 照常保留。
2026-12-25　改为系统批次 20261225-2000。内核和驱动模块改用 -O2 编译，并启用跳转标签；内核参数增加 skew_tick=1（各核的时钟节拍错开）和 rodata=on（内核内存用大块映射）；关闭对实时线程运行时间的限制（kernel.sched_rt_runtime_us=-1）。为以前各批编译的外部驱动必须重新编译后才能装载。分区位置和长度不变，重新升级后 /data 照常保留。
2026-12-27　改为系统批次 20261227-0355。根分区增加健康服务 rk1-uav-health 和它的客户端库：应用登记后，服务发现其心跳停止、异常退出等情况并记入日志，同时检查芯片温度和 /data，用 rk1-healthctl 查看。服务是普通优先级，只在 CPU 1–3 上运行；没有登记的应用不受影响。内核程序、驱动模块、启动分区文件与 20261225-2000 相同，分区位置和长度不变，重新升级后 /data 照常保留。
