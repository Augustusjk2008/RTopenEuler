# RK1 定时器抖动台架

适用于 RK1 openEuler 22.03 LTS SP3 AArch64 镜像。每个套件对应一个系统批次，文件名中的批次号即镜像批次。硬中断和软中断探针 `rk1_hrjitter.ko` 只能用于编译它的那个内核：本项目内核未启用模块版本校验，别的内核构建也能加载它，所以 `build.json` 记下了该内核的版本串（`kernel_uts_version`，即板上 `uname -v` 的输出），`jitter.py` 加载前逐字核对，不一致就拒绝加载并提示改用对应批次的套件或只用 `--backends user`。板上使用镜像自带的 Python 3.9、glibc 和 kmod。压测、汇总和图表均可离线运行。

## 在板上运行

将与板上系统同批次的 `rk1-timer-jitter-<批次>-aarch64.tar.gz` 和 `SHA256SUMS` 放到板上同一目录。以 root 执行下面命令。使用镜像已有的 Python 解包并保留探针执行权限。

```bash
sha256sum -c SHA256SUMS
python3 -m tarfile -e rk1-timer-jitter-<批次>-aarch64.tar.gz .
cd rk1-timer-jitter
sha256sum -c CONTENTS.sha256
python3 jitter.py list
python3 jitter.py run --scenarios idle,mixed --backends hard,soft,user \
  --seconds 5 --label "RK1 首次试跑" --output /var/tmp/jitter-first
```

每次使用一个新的输出目录。省略 `--output` 会在 `/var/tmp` 创建唯一目录。运行完成后复制整个目录到电脑，双击 `report.html`。图中可选择工况、测量核和压力计数器，悬停查看峰值。浏览器打印功能可以导出当前视图的 PDF。`summary.csv` 可用电子表格打开。重绘使用 `python3 jitter.py report /path/to/result`，在装有 Python 3.9+ 的电脑上也可执行。

`hard` 和 `soft` 首次使用时自动加载随包模块，整轮结束后卸载本轮加载的模块。每次打开设备创建独立定时器，进程退出会取消定时器。模块已由操作者加载时由操作者管理。用户态单独运行可用 `--backends user --priority 0 --no-mlock`。正式对照记录实际设置。申请绑核、FIFO 或内存锁定失败会写入结果。独立观测内核探针的读线程每隔约 5 ms 排空队列，时间戳在回调入口采集。

## 三种测量位置

| 名称 | 观测点 |
|---|---|
| `hard` | 固定 CPU 的 `HRTIMER_MODE_ABS_PINNED_HARD` 回调入口读取 `ktime_get_ns()`。包括定时器中断得到处理及内核分发到此回调的等待。 |
| `soft` | 固定 CPU 的 `HRTIMER_MODE_ABS_PINNED_SOFT` 回调入口，包含软中断处理的影响。 |
| `user` | 固定 CPU 的进程读取周期性 `timerfd` 后立刻读单调时钟，包括定时器通知和线程得到 CPU 的时间。 |

每个工况在选定的核上同时按同一个 `CLOCK_MONOTONIC` 绝对时间表运行。不同测量位置分别重复工况。三组数据是独立实验，直接相减不能推算某一次中断的调度耗时。若需知道定时器硬件比较器翻转的物理时刻或外设端到端响应，要另有同源时钟或引脚观测。

设第 i 个观测时刻为 Aᵢ，对应最早待处理的计划到期时刻为 Dᵢ。

- 到期延迟 = Aᵢ − Dᵢ。阈值应用于此值。
- 有符号间隔偏差 = (Aᵢ − Aᵢ₋₁) − (Dᵢ − Dᵢ₋₁)。正值表示这段实际间隔更长，负值表示更短。第一条样本没有相邻间隔。
- 一次回调或一次读取跨过 k 个计划周期，记一条样本及 k−1 个错过周期。最后一条只计算测量窗口内的计划周期。两条样本之间丢失采集记录时跳过该对的间隔统计。
- 完整计数满足“计划周期 = 留存样本 + 错过周期 + 探针缓存丢样”。内核每个探针有 4096 条环形缓存，溢出独立计数并标记采集不完整。
- 原始时刻和极值以纳秒保存。CSV、图表换算为微秒。分位数基于直方图，上界向上取整，在 4096 µs 以下以 1 µs 分桶，以上每翻倍分 16 桶。有符号间隔最小、最大值与绝对间隔偏差的 P99.9 分开输出。

## 工况与设置

默认运行 idle、cpu、memory、sched、udp、disk、mixed 和 burst，分别测 hard 和 user，每个组合 10 秒。默认测量线上本进程可用的全部核心，周期 1000 µs，FIFO 80，锁定探针内存。电源策略、系统 IRQ 亲和性和 CPU 上下线配置由当前系统决定。

| 工况 | 自动施加的压力与计数 |
|---|---|
| idle | 空载对照，采集系统背景状态。 |
| cpu | 默认每个负载核一个普通调度进程，在缓存内循环计算 SHA-256，计完成 MiB。 |
| memory | 连续复制交替使用的两个内存缓冲区，计复制 MiB。 |
| sched | 同核线程通过本机套接字往返交接，计完整往返次数。 |
| udp | 127.0.0.1 上发送和回读 UDP 数据报，计成功包数。物理网口用外部计数器另测。 |
| disk | 私有临时普通文件上循环写入、fdatasync、读回比对，计完整事务。回读可命中页缓存，要确认物理写入可同时观察块设备扇区。文件大小有界，正常结束或中断后清理。 |
| mixed | 上述五类并发。 |
| uart（选用） | 指定业务串口与 TX/RX 回环夹具后，持续收发带递增序号的数据，逐字节验证，记录已验证字节数。超时或数据不符会报告工况不完整。 |
| burst | 五类负载按共同的开启和休眠时段交替，观察从空闲进入峰值时的变化。 |

```bash
python3 jitter.py run --scenarios idle,cpu,memory,sched,udp,disk,mixed,burst \
  --backends hard,soft,user --periods-us 500,1000 --seconds 60 --warmup 5 \
  --repeats 2 --raw-limit 1000 --label "RK1 板号及接线" --output /var/tmp/jitter-matrix
```

| 参数 | 用法 |
|---|---|
| `--cpus`、`--load-cpus` | 分别指定测量核、压力核，例如 `0-3,6`。可对照同核争用、大小核分组和分离绑核。先用 `list` 查看实际可用核。 |
| `--periods-us`、`--seconds`、`--repeats` | 扫描一个或多个周期，每个组合采集的秒数和重复轮数。每轮 1 秒至 24 小时，周期支持 50 µs 至 1 秒。 |
| `--priority`、`--no-mlock` | 优先级 1–99 指定 FIFO，0 指定普通调度。内核模式下该优先级作用于读取数据的线程，回调仍在对应内核上下文执行。 |
| `--workers`、`--cpu-pct`、`--memory-mib` | CPU 压力工作进程数、每 50 ms 切片的目标活动占比、单个内存缓冲区大小。一个内存工作进程使用两块缓冲区。 |
| `--io-dir`、`--io-mib`、`--io-kib`、`--udp-bytes` | 磁盘测试目录、最大临时文件大小、单次文件写入大小、UDP 包大小。选择 eMMC 或其他实际挂载目录。长测会持续产生写入。 |
| `--warmup`、`--on-ms`、`--off-ms` | 压力预热秒数和 burst 工况的开启、休眠时长。稳态长测与冷热切换可分别配置。 |
| `--uart-device`、`--baud`、`--uart-bytes` | 已接回环且由本轮独占的串口设备、波特率和每帧字节数。 |
| `--monitor-ms` | 压力与温度频率采样间隔，默认 250 ms，可选 100–5000 ms。 |
| `--budget-us`、`--jitter-budget-us`、`--raw-limit` | 分别指定到期延迟和绝对间隔偏差的上限。0 表示该项未设门限。每核每工况可保留前 N 条逐事件原始 CSV，默认 0。全部样本均参与统计。 |

用 `--config FILE` 加载 JSON，命令行设置优先。配置可用 `settings` 覆盖默认值，可用 `scenarios` 自定义压力组合及外部证据。新增工况用 `--scenarios 名称` 选中。

## 真板网络、串口与业务负载

`board-example.json` 示例将 CPU、内存、eMMC 压力与实际网口、UART 接收量同步观测。先按本板改接口名、挂载点、串口以及业务目标速率。接好业务 UART 回环夹具，在对端启动网口流量，再运行下列命令。示例速率是配置演示值，现场按业务负载填写。UART0 是本项目的控制台。

```bash
python3 jitter.py run --config board-example.json --scenarios board-io \
  --output /var/tmp/jitter-board-io --label "RK1 实板并发接口"
```

也可以单测串口，例如 `python3 jitter.py run --scenarios uart --uart-device /dev/ttyS1 --baud 115200`。同一配置的 `board-iperf` 示例会启动板端双向 iperf3 并逐窗校验物理网口收发。使用本项目台架包的 iperf3，在对端启动服务，把示例中的文档地址 192.0.2.1/192.0.2.2 和接口 eth0 替换为实际值。

每个工况可用 `commands` 数组启动多个已有的前台业务程序，每项是参数列表，例 `[["/opt/app/frame-reader","--bench"]]`。也可由台架在外部启动，再用 `watch` 读取计数。带命令的工况需给出至少一个可验证活动量的计数器。命令提前退出、计数回退、累计一个活动秒无进展或低于 `min_per_s` 都记作采集异常。运行结束清理本轮启动的命令进程组。计数器支持数值文件的绝对路径、`disk:mmcblk0:write_sectors`、`disk:mmcblk0:read_sectors` 和 `uart:ttyS1:rx` / `tx`。SPI、I²C、图像处理或自有业务可提供单调递增的完成事务计数文件。按 monitor-ms 记录完成量、可读取的温度和调频策略当前频率，适合关联工况变化。小于采样间隔的事件应结合原始时间戳解读。

## 读报表与复建

`run.json` 记录板型、内核、时钟源、调频策略、解析后的设置和构建身份。每个工况目录含 `case.json`、内核或用户探针结果 `cpu-N.json`、压力证据 `activity.jsonl`、可选逐样本 CSV 和异常日志。每核 JSON 的 `windows` 行依次为秒序号、样本数、峰值延迟 ns、最大绝对间隔偏差 ns、可见跳过周期数、超门限次数、该窗峰值相对测量开始的 ns、有效相邻间隔数、该窗间隔偏差超限次数。报表长时间线按窗合并保留抖动峰值。原文件始终保留逐秒记录。

run.json 和各 case.json 保存内核 taint 标志。跨核样本、采集时段出现过 Oops 或 soft lockup 的运行会标为不完整。采集器按配置间隔写压力记录，若需减少输出对 eMMC 的干扰，可选择有足够空间的其他结果目录。

退出码 0 表示采集完整（设置门限时也须全部通过），2 表示采集或压力证据不全，3 表示采集完整但存在超门限样本或错过周期。用 Ctrl-C 中断会清理压力进程，保存已经完成的工况并生成部分报表。跨版本比较时保持板号、测量位置、周期、压力、频率策略及预算一致。

在 x86-64 Linux 开发机的仓库根目录执行，四个参数依次为已解压的 SDK、配套内核源码、编译该内核的输出目录和新发布目录，`RK1_BUILD_ID` 为镜像批次号（决定压缩包名称）。

```bash
RK1_BUILD_ID=20261128-0245 bash tools/rk1-timer-jitter/build.sh /path/to/rk1-sdk-20261128-0245-linux-x86_64 \
  tmp/rk1-20261128-0245/kernel-src tmp/rk1-20261128-0245/kernel-out /tmp/rk1-jitter-dist
```

构建入口核对编译器目标、sysroot、内核版本、模块 vermagic 和 ELF 解释器。报表内嵌 Chart.js 4.4.9，许可证见 vendor/Chart.js-LICENSE.md。测量方法参考 [Linux hrtimer 接口](https://www.kernel.org/doc/html/latest/driver-api/basics.html) 和 [timerfd 手册](https://man7.org/linux/man-pages/man2/timerfd_create.2.html)。
