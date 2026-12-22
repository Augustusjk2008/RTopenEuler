# RK1 实时应用编写规则

**文档目的**　说明模板中线程、优先级、实时循环和 MB_DDF 的用法规则以及这些规则的原因，供修改模板和编写新代码时对照。

**适用读者**　在本模板基础上开发 RK1 实时应用的人员。

**主要内容**　线程、CPU 与优先级；实时循环的写法；普通线程为什么不能在 `rt://` Topic 上等待；发布与接收；MB_DDF 的工具；周期任务与 SystemTimer；怎样检查。

## 1. 线程、CPU 与优先级

### 1.1 CPU 的分工

RK3588J 有 8 个核：CPU 0–3 是 Cortex-A55，4–7 是更快的 Cortex-A76。模板这样分工：

- 每个硬实时线程独占一个 A76 核。核上没有别的应用线程和它争，它醒来就能运行；
- 普通线程（打印、写文件、网络）都在 A55 核上。`rt::confine_to_cpus()` 在创建任何线程之前把主线程限定在 CPU 0–3，此后创建的线程，包括库在内部创建的线程，都继承这一设置；线程表中写了 CPU 的线程除外；
- 设备中断默认都在 CPU 0 上处理。

系统镜像没有隔离 CPU（不用 `isolcpus=`），A76 核上仍有少量内核线程，例如每个核各自的 `ktimers`、`rcuc` 和 `migration`。其中优先级高于模板实时线程的只有 `migration`（99）；其余的优先级是 1，只在实时线程睡眠时运行。

### 1.2 优先级

| 优先级（SCHED_FIFO） | 线程 |
|---|---|
| 99 | 内核的 `migration` 线程。应用不要用 99 |
| 85、80、75 | 模板的实时线程 `rt-sensor`、`rt-control`、`dds-actuator` |
| 50 | 内核的中断线程（`irq/...`）、`watchdogd` |
| 30 | `tmr-status`（MB_DDF 的 SystemTimer） |
| 1 | 内核的 `ktimers`（处理定时器，SystemTimer 的定时信号也由它发出）、`rcuc` |
| 普通（SCHED_OTHER） | 其余线程 |

规则：

- 实时线程用 SCHED_FIFO 70–89：高于中断线程，低于内核的 99。
- 实时线程每个周期都要睡眠或等待。一直运行的 SCHED_FIFO 线程会让同一核上优先级更低的内核线程（`ktimers`、`rcuc`）得不到运行，内核还会对它限流（`/proc/sys/kernel/sched_rt_runtime_us`：每秒最多运行 0.95 秒）。
- 普通线程不能持有实时线程要用的锁，见第 3 节。
- 没有 root 权限时，`rt::Thread` 和 `app::apply_plan()` 退回普通优先级并告警，程序照常运行，只用于调试功能。

### 1.3 库在内部创建的线程

| 线程 | 怎样设定 |
|---|---|
| 带回调的订阅者、观察者（每个一个线程） | 创建时继承创建者的调度方式和 CPU 设置。创建后马上调用 `app::apply_plan()`：起名，再用 `bind_to_cpu(cpu, 优先级, 策略)` 设定。`bind_to_cpu()` 一定要写明优先级，省略时为 SCHED_FIFO 99 |
| SystemTimer | `SystemTimerOptions` 的 `cpu`、`sched_policy`、`priority`；用 `workerHandle()` 取得线程来起名 |
| DomainGateway 的线程 | 继承主线程：普通优先级，CPU 0–3 |

线程名最多 15 个字符，在 `top -H`、`ps -L`、gdb 和启动时的线程表中显示。

## 2. 实时循环的写法

### 2.1 周期任务

`rt::PeriodicTask` 用 `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, ...)` 睡到下一个周期的绝对时刻：

- 按绝对时刻睡，误差不累积。每周期 `sleep_for` 一个周期长度，周期会被执行时间和唤醒延迟拉长；
- 实时线程的这种睡眠由硬件定时器中断直接唤醒，不经过内核的 `ktimers` 线程，是本系统上最准的定时方式；
- 一个周期超时太多，或在调试器里停过，已经整个过去的周期直接跳过并计入 `missed`，不连续补跑；
- 开头 100 个周期用来填缓存，不计入统计；
- 两个任务从同一时刻起算，固定相差一个相位：模板中控制比采样晚 250 µs，每次用的都是本周期刚到的采样。

### 2.2 循环里不能做的事

| 不要做 | 原因 | 怎样做 |
|---|---|---|
| 分配内存：`new`、`std::string`、`std::vector` 增长、`std::make_shared`、给 `std::function` 赋值 | 要抢 malloc 的锁，还可能向内核要内存，耗时没有上限 | 启动时分配好。报告中的 `heap alloc` 应为 0（`rt/heap_count.cpp` 统计全部 C++ 堆分配，包括库里的） |
| `LOG_INFO` 等日志宏、`printf`、`std::cout` | Logger 要抢全进程共用的锁、格式化、写终端和文件 | `rt::RtLog`：只放进无锁队列，由主线程输出；每秒最多 5 条，多的只计数，略去的条数每秒报告一次 |
| 读写文件、网络 | 阻塞时间没有上限 | 交给普通线程：用 `rt::SpscQueue`，或发布到 Topic 由普通线程 `poll` |
| 等普通线程也会用的锁：`std::mutex`、普通线程正在等待的 Topic | 优先级反转，见第 3 节 | 无锁结构；`poll()` |
| 创建或销毁发布者、订阅者 | 要分配内存、加锁、打印日志 | 在实时线程启动之前建好，停止之后再销毁 |
| `read_blocking()` 等带超时的阻塞读 | 超时按毫秒向上取整 | `poll()` |
| 抛出异常 | 第一次抛出要分配内存、读取展开信息 | 用返回值 |
| 每次访问设备都重新打开 | 打开设备要分配、加锁 | 在 `Hardware::open()` 中打开一次 |

### 2.3 内存

`rt::lock_memory()` 在创建线程之前调用：

- `mlockall(MCL_CURRENT | MCL_FUTURE)`：现有和以后映射的内存都锁在物理内存中，运行中不会因为缺页多等几十微秒到几毫秒；
- malloc 只用一个内存池、不把空闲内存还给内核、大块也从堆中分配。否则某个线程第一次分配时会新建内存池，在锁定内存的进程中一次要几毫秒；
- 先把堆撑大 8 MiB 再释放，以后的小块分配不必再向内核要内存；
- 库内部线程的默认栈改为 1 MiB：锁定内存后，默认的 8 MiB 栈会整个占用物理内存。`rt::Thread` 的栈默认 512 KiB。

普通用户能锁定的内存有限，超出后连共享内存都映射不了，所以不是 root 时不锁定，只告警。报告中的 `page faults` 应为 0。

### 2.4 深度睡眠

空闲的核进入深度睡眠后，醒来要多等几十到上百微秒。系统镜像（20261218-1635 起）默认已让 A76 核不进入深度睡眠（`/etc/rk1/cpuidle.conf`）。模板的 `rt::DeepSleepBlocker` 在运行期间向 `/dev/cpu_dma_latency` 写 0，所有核都不进入深度睡眠，包括处理中断、运行普通线程的 A55 核；程序结束后自动恢复。代价是空闲功耗和温度略高。不需要时把 `app_config.h` 中的 `kBlockDeepSleep` 改为 `false`。

### 2.5 输入的新旧

控制任务用 `poll(..., true)` 只取最新的一条，再用消息中的采样时刻判断它是否过期（`kSensorTimeoutNs`，5 ms）：过期时输出归零并标记 `kInputStale`，只在刚过期时记一条日志。共享内存中会留着上次运行的消息，所以控制的输入用 `create_reader_after_current_sequence()` 订阅，只收启动之后的新消息。

## 3. 普通线程为什么不能在 `rt://` Topic 上等待

### 3.1 MB_DDF 1.1.0 怎样通知等待者

- `poll()` 不加锁、不等待；
- `publish()` 取这个 Topic 的写锁，把消息写入环形缓冲区。有订阅者在等待时（带回调的订阅者、观察者、`read_blocking()`），再取通知锁，经进程间共享的条件变量唤醒它们；
- 等待的一方开始等待和醒来时，也要短暂持有通知锁。

这些锁都没有优先级继承。

### 3.2 后果一：优先级反转

普通线程持有通知锁时（正要等待或刚被唤醒），可能被别的普通线程抢走 CPU。这时实时线程调用 `publish()`，要等那个普通线程重新得到 CPU、放开锁，可能是几毫秒甚至更长。有优先级继承的锁会把持锁的线程临时提到等待者的优先级，这些锁没有。

所以在 `rt://` Topic 上：

- 只有实时线程发布和等待。它们各占一个核，持锁期间不会被别的应用线程抢走 CPU；
- 普通线程只用 `poll()`，例如 `recorder` 每 10 ms 取一批。Topic 的环形缓冲区默认 1 MiB，1 kHz 的指令能存十秒以上，偶尔晚一点也不会丢。

`cmd://`、`telemetry://` 这类普通 Topic 上，普通线程可以等待；但发布它们的线程（例如优先级 30 的 `tmr-status`）也可能因此被推迟，所以只用于不要求准时的事务。

### 3.3 后果二：被强行结束的等待者

一个进程正在等待消息时被强行结束（`kill -9`、停止调试、崩溃、没有处理的 SIGTERM），glibc 的条件变量中会留下它的等待记录。以后有程序在这个 Topic 上发布、又有别的订阅者在等待时，`publish()` 会永远停住。在 RK1 镜像（glibc 2.34）上复现过：等待者被 `kill -9` 后，另一个程序再发布一两条消息就停住，不再返回；删除共享内存（`/dev/shm/MB_DDF_V2_SHM` 和 `/dev/shm/sem.MB_DDF_V2_SHM_sem`）之后才恢复正常。删除之前必须结束所有使用它的程序，否则还在用旧共享内存的程序与新启动的程序互相收不到消息。

只是暂停（停在断点上、`kill -STOP`）不会造成这个问题：试验中主程序暂停期间，另一个程序照常发布，主程序继续运行后照常收到。

模板的对策：

| 对策 | 在哪里 |
|---|---|
| 主程序处理 SIGINT（Ctrl+C）、SIGTERM（`debug.bat` 重新部署时发出）和 SIGHUP（SSH 断开），正常退出 | `main.cpp` 的 `run()` |
| 启动时，如果没有其他进程在用共享内存，就删掉重建；有其他进程在用时保留，并列出这些进程 | `app/startup.cpp` 的 `remove_unused_segment()` |
| 随时可能被结束的小工具（`set`、`monitor`）只发布和 `poll()`，从不等待 | `app/commands.cpp` |
| 看门狗：某个实时任务 2 秒没有进展，就报出它的名字并结束进程（退出码 3），不会一直停着 | `app/watchdog.*` |

停止调试也是强行结束，下次启动时由 `remove_unused_segment()` 清理。清理只能在没有其他进程使用共享内存时进行，所以调试期间不要让别的 MB_DDF 程序一直开着；看门狗报告实时任务停住时，结束板上所有使用 MB_DDF 的程序后再启动。

## 4. 发布与接收

### 4.1 Topic 与消息

- Topic 名写成 `域://地址`，最长 63 字节。一段共享内存中最多 128 个 Topic，每个 Topic 最多 64 个订阅者；每个 Topic 有自己的环形缓冲区，默认 1 MiB（`/etc/mb_ddf/dds.ini`）。
- MB_DDF 传的是原始字节，收发两端用同一份结构体解释：只放定长的整数、浮点数和数组，不放指针、`std::string`、`std::vector`；用 `static_assert` 固定大小；收到后用 `msg::cast<T>()` 或 `msg::poll<T>()` 先核对长度。改了结构体，所有用到它的程序都要重新编译。
- 新建的订阅者默认从环形缓冲区中还留着的消息读起，其中可能有上次运行留下的。只要新消息时用 `create_reader_after_current_sequence()`。
- 创建和销毁发布者、订阅者要分配内存、加锁、打印日志：在实时线程启动之前全部建好，停止之后再销毁。
- 启动时先建好接收数据的一方，再启动产生数据的一方；停止时反过来（`MotorLoop::start()` 和 `stop()`，`main.cpp` 的 `run()`）。

### 4.2 发布

| 方式 | 特点 | 模板中用在 |
|---|---|---|
| `publish(data, size)` | 把消息复制进共享内存；不分配内存；复制期间持有这个 Topic 的写锁 | 实时循环 |
| `publish_and_get_sequence(data, size)` | 同上，并返回这条消息的序列号，0 表示失败 | `rk1_app set` |
| `publish_fill(size, 填写函数)` | 零拷贝：直接在共享内存中填写，返回写了多少字节，返回 0 表示放弃。每次分配一小块内存，填写期间持有写锁 | `tmr-status` 发布状态；适合普通线程发几 KB 以上的大消息 |

同一 Topic 的发布者之间要争用写锁，一个 Topic 最好只有一个发布者。

### 4.3 接收

| 方式 | 特点 | 模板中用在 |
|---|---|---|
| `poll(buffer, size, true)` | 取最新一条，跳过中间的；不加锁、不等待 | `rt-control` 取采样和目标 |
| `poll(buffer, size, false)` | 按顺序取下一条；落后超过一圈环形缓冲区时丢失，由 `skipped_messages()` 计数 | `recorder`、`rk1_app monitor` |
| 带回调的订阅者 | 自带一个线程，消息到了就调用回调；落后一整圈时跳到最新一条 | `dds-actuator`、`dds-status` |
| 观察者 `create_observer()` | 同上，回调还拿到 Topic 名和序列号（`LocalMessageView`），适合记录、转发、查丢包 | `dds-setpoint`；网关 |
| `read_blocking()` | 阻塞读，超时按毫秒向上取整 | 不用 |

回调的规则：

- 创建后马上调用 `app::apply_plan()` 设定线程名、CPU 和优先级，然后才开始发布数据；
- 实时线程中的回调同样遵守第 2.2 节；
- 不要在回调中注销自己的订阅者：`reset()` 要等回调线程结束，而它正在执行回调。同样，不要在 SystemTimer 的回调中停止这个定时器；
- 回调要快：处理期间新来的消息排队，落后一整圈就会跳过。

## 5. MB_DDF 的工具

| 工具 | 模板中的用法 | 注意 |
|---|---|---|
| `Logger` | 同时写终端和 `rk1_app.log`；WARN 及以上经回调发布到 `log://events` | 每行都加锁、写出并刷新，实时线程改用 `rt::RtLog`。`set_file_output()` 接着已有的文件往后写，模板启动时把上一次的改名为 `.1`。`LOG_TITLE` 总是带颜色码，模板改用 `LOG_BOX`。回调中发布失败时库又会写日志，要防止递归（`app/logging.cpp`） |
| `ChronoHelper` | `record_string()` 检查状态消息的间隔；`timingAverageReturn()` 测校验和的耗时 | `record` 系列内部不加锁、会分配内存，只能在一个普通线程中使用。`timingAverageReturn()` 返回的是毫秒 |
| `SystemTimer` | 10 Hz 的状态汇总 | 见第 6 节 |
| `SelfDescribingLogWriter`、`SelfDescribingLogReader` | 数据记录：字段、位字段；读回核对条数；导出 JSON | `open()` 遇到同名、同结构的文件会接着往后写，要新文件就先删除。定期 `flush()` |
| `MD5` | 数据文件的校验值 | 在 Windows 上核对：`certutil -hashfile 文件 MD5` |
| CRC32 | 启动时显示消息校验和用 CPU 指令还是查表 | 环境变量 `MB_DDF_CRC32=table` 改用查表；两种方式结果相同，可以混用 |
| `DomainGateway` | 经 UDP 与另一块板子互通 | 两端的域号必须不同；`internal_topic_prefix` 指定只留在本机的 Topic（模板中为 `rt://`）；网关在其余每个 Topic 上都建一个观察者，也就是在这些 Topic 上等待 |

## 6. 周期任务与 SystemTimer

| | `rt::PeriodicTask` | MB_DDF `SystemTimer` |
|---|---|---|
| 原理 | 实时线程用 `clock_nanosleep` 睡到绝对时刻，由硬件定时器中断直接唤醒 | POSIX 定时器：到时后由内核的 `ktimers` 线程（优先级 1）发出信号，再唤醒定时器线程 |
| 准时程度 | 微秒级 | 处理它的核上任何优先级高于 1 的线程都会推迟它 |
| 统计 | 自带唤醒延迟、执行时间、错过的周期等 | 没有，可以用 `ChronoHelper` 检查 |
| 适合 | 采样、控制等硬实时循环 | 状态上报、心跳等不要求准时的周期事务 |

20261218-1635 之前的镜像没有 `ktimers` 线程，这一步由普通优先级的 `ksoftirqd` 完成，SystemTimer 更容易被推迟。

## 7. 怎样检查

- 程序自己的状态行和结束时的报告（README 第 6 节）；
- 启动时的线程表；运行中在板上查看：

  ```bash
  ps -L -o tid,cls,rtprio,psr,comm -p $(pgrep -o -x rk1_app)   # 各线程的策略、优先级和当前所在的 CPU
  chrt -p 线程号                                              # 调度策略和优先级
  taskset -cp 线程号                                          # 允许运行的 CPU
  ```

- 系统整体的实时性用 RTBench 测试；
- 在虚拟机或普通 Linux 上，模板的功能都能运行，但延迟数字没有参考意义。
