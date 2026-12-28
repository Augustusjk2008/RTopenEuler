# RK1 健康服务与客户端库

## 文档目的

说明 RK1 健康服务的用途、应用接入方法、故障的含义、配置、运维和测试方法。

## 适用读者

在 RK1 上开发导航、检测、控制和通信应用的工程师，以及负责镜像集成和现场维护的工程师。

## 主要内容

1. 组成与工作方式
2. 应用接入
3. 查看健康状态
4. 故障一览
5. 配置
6. 启停与日志
7. 安装、升级与卸载
8. 对实时性的影响
9. 使用边界
10. 构建与测试

版本 0.2.2，协议版本 2。

## 1. 组成与工作方式

| 文件 | 作用 |
|---|---|
| `/usr/libexec/rk1-uav-healthd` | 健康服务：看护已登记的应用，检查温度、数据分区和网口 |
| `/usr/bin/rk1-healthctl` | 查看健康报告；也能模拟一个应用，用于测试 |
| `/usr/local/lib64/libRK1_UAV_Health.so.0.2` | 客户端库，C 接口，只依赖 libc |
| `/usr/local/include/rk1/uav_health.h` | 应用要包含的头文件 |
| `/etc/rk1/uav-health.conf` | 服务的配置 |
| `rk1-uav-health.socket`、`rk1-uav-health.service` | systemd 单元 |

应用启动时登记一次：客户端库建立一块 256 字节的共享内存（状态块），把它交给服务。此后实时线程只写自己的状态块，服务默认每 125 ms 读一次。两者之间没有锁，没有应答，服务的快慢、停止和重启都影响不到实时线程。

应用结束时连接随之断开，服务立即知道。正常注销与异常退出由状态块里的一个标志区分。

## 2. 应用接入

### 2.1 最小例子

```c
#include <rk1/uav_health.h>
#include <stdio.h>

int main(void)
{
    /* 普通线程里登记一次 */
    rk1_health_client_options_t options;
    rk1_health_client_options_init(&options);
    snprintf(options.app_name, sizeof options.app_name, "navigation");
    options.heartbeat_period_ms = 100;          /* 承诺至少每 100 ms 一次心跳 */
    rk1_health_client_t *health = rk1_health_client_open(&options);

    for (unsigned long long cycle = 0; keep_running(); ++cycle) {   /* 实时循环 */
        wait_for_next_period();
        do_control_work();
        rk1_health_heartbeat(health);
        rk1_health_set_progress(health, cycle);
    }

    rk1_health_client_close(health);            /* 正常退出前注销 */
    return 0;
}
```

CMake 工程（Linux SDK）：

```cmake
find_package(RK1UAVHealth 0.2 REQUIRED)
target_link_libraries(app PRIVATE RK1::UAVHealth)
```

不用 CMake 时（先加载 SDK 的 `environment-setup.sh`）：

```bash
"$CC" -O2 app.c -I"$RK1_SYSROOT/usr/local/include" -lRK1_UAV_Health -o app
```

### 2.2 登记内容怎么选

| 选项 | 默认 | 说明 |
|---|---|---|
| `heartbeat_period_ms` | 250 | 应用承诺的心跳周期。控制周期很短时不必照抄，例如 1 ms 的循环填 100 即可，心跳仍可每个周期调用一次 |
| `allowed_missed_heartbeats` | 2 | 超过“周期 ×（次数 + 1）”没有心跳即报告“心跳停止”。默认值下是 750 ms |
| `startup_timeout_ms` | 30000 | 登记后最迟多久要有第一次心跳。初始化时间长的应用应当加大 |
| `progress_timeout_ms` | 0（不检查） | 进度值最多多久不变。用于发现“循环在转，但不干活” |
| `open_timeout_ms` | 500 | `open` 最多等服务多久 |
| `app_name` | 程序文件名 | 故障按名称归类，同一设备上各应用应当用不同的名称 |

服务每个采样间隔查看两次，分别给最后一次心跳和超时判断留出半个间隔。在服务按时运行的情况下，持续停止心跳的应用最迟在登记时限加一个采样间隔后被发现。例如上面的 100 ms 周期允许缺两次，时限为 300 ms，默认配置下最迟 550 ms 发现。

服务同时核对计数增量和经过的时间。即使每次查看都有新心跳，只要根据次数能确定至少有一段间隔超过时限，也会报警。状态块不记录每次心跳的时间，采样之间短暂停顿后又补足次数的情况可能无法分辨。

挂起的应用恢复心跳后，一般再过一个时限故障就结束，之前停了多久没有影响。实际间隔很接近时限时，服务要多看几次心跳才能确认它们不再迟到。一直略微超过时限的应用始终保持故障状态。

### 2.3 约定

- **登记在普通线程里做**：`rk1_health_client_open()` 和 `rk1_health_client_close()` 会分配内存、建立线程。实时循环里只用 `rk1_health_heartbeat()`、`rk1_health_set_progress()`、`rk1_health_set_state()` 和 `rk1_health_set_fault_bits()`。
- **不必检查服务是否存在**：服务没有安装、没有启动或正在重启时，`open` 照样返回可用的句柄，所有接口照常工作。后台线程会继续登记，两次尝试之间最多等待 5 s，心跳计数不丢。`rk1_health_client_status()` 可以查询是否已登记。
- **检查线程资源**：后台线程创建失败时，库会撤回已发出的登记，状态接口返回对应的负错误码（如 `-EAGAIN`）。实时接口仍可用。资源恢复后，在普通线程里关闭句柄再打开。
- **正常退出要注销**：没有调用 `rk1_health_client_close()` 就结束的应用一律报告为异常退出，包括直接从 `main()` 返回。应用应当处理 SIGTERM，否则 `systemctl stop` 也会被报告。
- **先变成守护进程，再登记**：`fork()` 之后库的后台线程只留在父进程里。子进程不要使用父进程的句柄；`fork()` 后不 `exec` 的子进程还会占住父进程的连接，父进程崩溃时要等子进程也结束才会报告。
- **状态和故障位要保持**：服务定期查看，短于一个查看间隔的值可能看不到。故障位的含义由应用自定。
- **多个关键线程**：每个线程打开一个句柄，各用自己的名称，例如 `navigation/fusion`、`navigation/output`。

## 3. 查看健康状态

```bash
rk1-healthctl                # 文字
rk1-healthctl status --json  # JSON
```

```text
RK1 health: FAULT, 1 active fault (service 0.2.2, running for 19.5 s)
  cpu 0.0 %  memory 7.0 %  temperature no sensor  data partition ok, 3.0 of 3.0 GiB free  links not-watched

  APPLICATION     PID  STATE     LAST BEAT        PERIOD  MISSED  LONGEST  FAULT BITS PROGRESS
  navigation      382  ok        0.0 s ago        100 ms       0    0.0 s  0x00000000 121
  camera          383  stopped   4.0 s ago         50 ms      78    4.0 s  0x00000000 160

  FAULT              SOURCE          PID  COUNT  LAST BEGAN     ENDED
  heartbeat-stopped  camera          383      1  3.7 s ago      ACTIVE
```

这是虚拟机里的输出，没有温度传感器。在板上 `temperature` 显示芯片最高温度，例如 `46.2 C`。

退出状态：0 正常，1 只有警告，2 有错误，3 服务没有应答，64 参数错误。脚本可以直接使用：

```bash
rk1-healthctl > /dev/null || echo "健康检查未通过：$?"
```

程序可以用 `rk1_health_query()` 取同一份报告，格式见 `rk1/uav_health_protocol.h`。

`rk1-healthctl simulate` 按计划扮演一个应用，用来检查服务和告警链路：

```bash
rk1-healthctl simulate --app demo --plan run:5,hang:3,run:5,close   # 运行 5 s，停 3 s，恢复，注销
rk1-healthctl simulate --app demo --plan run:5,kill                 # 运行 5 s 后崩溃
```

## 4. 故障一览

| 名称 | 级别 | 出现 | 结束 |
|---|---|---|---|
| `heartbeat-stopped` | 错误 | 超过登记的时限没有心跳 | 心跳恢复，并按时保持一个时限以上 |
| `app-exited` | 错误 | 应用没有注销就结束 | 同名应用再次登记 |
| `startup-timeout` | 错误 | 登记后迟迟没有第一次心跳 | 出现心跳 |
| `progress-stalled` | 错误 | 有心跳，但进度值超过时限不变 | 进度值变化 |
| `app-failed` | 错误 | 应用报告 FAILED | 其他状态保持 1 s |
| `app-degraded` | 警告 | 应用报告 DEGRADED | 其他状态保持 1 s |
| `app-fault-bits` | 警告 | 应用报告的故障位不为 0 | 为 0 保持 1 s |
| `data-unavailable` | 错误 | 首次挂载等待 30 s，挂载后丢失或变成只读持续 2 s | 恢复可写 |
| `data-low-space` | 警告 | `/data` 剩余空间低于下限 | 高于下限的 110 % |
| `temperature-high` | 警告 | 芯片最高温度达到上限并保持 2 s | 低于上限 5 ℃ |
| `link-down` | 错误 | 指定的网口或 CAN 口断开，瞬断也算 | 连接保持 2 s |

任一错误存在时总体状态是 `fault`，只有警告时是 `degraded`，否则是 `healthy`。应用离开后，它的其他故障随之结束。报告最多列出 256 条故障，优先列出正在发生的应用和板端故障。有空位时还会列出已经结束的故障。`active_faults` 和总体状态包括表里没列出的活动故障，完整经过可查日志。

未恢复的异常退出按应用名分别保留 256 项。超过这个上限时，额外的退出合并到 `[additional exits]`。服务无法逐一确认这组应用已恢复，会一直保持错误状态。根据日志核查并恢复这些应用后，重启服务可以清除这项记录。

## 5. 配置

`/etc/rk1/uav-health.conf`，每项的含义写在文件里：

| 项 | 默认 | 范围 |
|---|---|---|
| `sample_interval_ms` | 250 | 50–1000，每个间隔查看应用两次 |
| `temperature_limit_c` | 85 | 0–120，0 = 不检查 |
| `data_path` | `/data` | 空 = 不检查 |
| `data_min_free_mib` | 1024 | 0 = 不检查剩余空间 |
| `links` | 空 | 必须保持连接的接口，例如 `eth0,can0`，最多 16 个 |

```bash
/usr/libexec/rk1-uav-healthd --check-config /etc/rk1/uav-health.conf   # 检查，不影响服务
systemctl restart rk1-uav-health                                        # 生效；应用自动重新登记
```

写错的行只记入日志，其余照常生效。

## 6. 启停与日志

```bash
systemctl status rk1-uav-health
journalctl -u rk1-uav-health            # 应用的登记和离开，故障的出现和结束各一行
systemctl restart rk1-uav-health        # 同时清除故障记录
```

套接字由 systemd 持有，应用随时可以登记，连接也会启动服务。因此停用时两个单元要一起停：

```bash
systemctl disable --now rk1-uav-health.socket rk1-uav-health.service
systemctl enable  --now rk1-uav-health.socket rk1-uav-health.service   # 恢复
```

停用后应用照常运行，只是无人看护。

## 7. 安装、升级与卸载

预装本服务的系统镜像不需要安装。其他情况把安装包传到设备上，以 root 执行：

```bash
tar -xzf rk1-uav-health-0.2.2-rk1-aarch64.tar.gz
cd rk1-uav-health-0.2.2-rk1-aarch64
./install.sh              # 安装或升级，并启动服务；已有的配置保留，新的默认配置放在 .new 文件
./uninstall.sh            # 停止并删除；--purge 连同配置
```

卸载后，链接了客户端库的应用无法启动。只想停用服务时用第 6 节的命令。

安装包的 `tests/` 里是可以在板上运行的测试，用法见第 10.2 节。

## 8. 对实时性的影响

- 四个实时接口各是一次原子写，不分配内存，不加锁，没有系统调用。库在 `open` 时预先访问状态块，但不锁定内存。对缺页有严格要求的应用需自行锁定并预热内存。
- 库的后台线程 `rk1-health` 是普通优先级，屏蔽所有信号，平时一直睡眠。它不继承调用线程的实时优先级和 CPU 绑定。
- 服务是普通优先级（nice 10）的单线程进程，只在 A55 核 CPU1–3 上运行，不使用 A76 核。
- 服务不使用 MB_DDF，不建立共享内存段，对应用之间的通信没有影响。

## 9. 使用边界

- 服务只发现和报告，不重启应用，不操作执行机构。需要自动重启时用 systemd 的 `Restart=`，需要保证停机安全时用应用自己的看门狗。
- 服务是普通优先级。CPU1–3 全部被不休眠的实时线程占满时，它得不到运行，故障会推迟到恢复运行后报告。期间崩溃、重启或正常结束的应用仍按实际情况记录，不会误报。
- 服务停止期间崩溃的应用不会出现在报告里。
- 服务重启后故障记录和计数从零开始，完整的经过在日志里。
- 缺少的心跳次数按登记周期估算，不是逐次统计。
- 最多同时登记 64 个。

## 10. 构建与测试

### 10.1 在电脑上

测试需要 g++、Python 3.9 或更新版本和 CMake 3.13 或更新版本。`OUT` 是源码目录以外的文件夹。

```bash
tests/run_tests.sh OUT            # 全部测试，约 30 s
tests/run_tests.sh OUT --asan     # AddressSanitizer 和 UndefinedBehaviorSanitizer
tests/run_tests.sh OUT --tsan     # ThreadSanitizer
tests/faults.py OUT               # 逐个植入 136 处错误，确认测试都能发现，约 4 分钟
build-rk1.sh SDK OUT              # 交叉编译并打包；同样的源码和 SDK 得到相同的文件
```

| 测试 | 内容 |
|---|---|
| `logic_test.cpp` | 判断逻辑、配置和系统读数，使用模拟时钟 |
| `client_test.cpp` | 客户端库，测试程序自己扮演服务，包括不应答、拒绝、反复失败的服务 |
| `service_test.py` | 真实的服务和进程：崩溃、挂起、服务停顿和重启、异常的连接和报文 |
| 仓库源码中的 `test_workflows.py` | 板端测试的重启、信号和清理流程，以及 SDK 说明和安装包校验 |
| `check_library.sh` | 导出的符号、依赖，以及实时接口的机器码里没有调用 |
| `wrapper_test.sh` | Windows 上的查询脚本 `rk1-healthctl.ps1`。需要 PowerShell 7，单独运行 |

系统镜像用 `tools/build_rk1_batch.sh --uav-health 安装包` 集成。

### 10.2 在板上

安装包的 `tests/` 里有 `board_test.py` 和两个自检程序。以 root 执行，结果同时写到 `/data/rk1-health-test`：

```bash
python3 tests/board_test.py check --link eth2     # 约 1 分钟；最后按提示拔插 eth2（面板 NET2）的网线
python3 tests/board_test.py latency               # 约 1 小时，无人值守
```

- `check` 检查已安装的服务：优先级、所在的核和占用；温度、`/data` 和内存的读数是否与板上一致；模拟的应用崩溃、挂起、停滞时是否报告；服务重启、被杀和停用时应用是否照常运行。随后运行两个自检程序。期间会临时改动配置并多次重启服务。正常结束或收到可处理的中断信号时，会恢复配置、启动服务并确认应答。`--link` 要选插着网线的网口，不能是当前登录所用的网口；不写就不做拔线检查。
- `latency` 用实时性测试台的板端程序，比较服务关闭和打开时实时线程的唤醒延迟：没有应用、有 8 个应用，以及测量期间反复重启服务。先在电脑上用实时性测试台对这块板子做一次任意测试，板端程序就留在 `/data/rk1-rtbench` 里。某一行里服务打开时的每一轮都比关闭时的每一轮差，行尾才有 `<--` 标记；没有标记，说明没有可重复的差别。有 8 个应用的几种场景在测量期间运行同样的检查命令，服务关闭时也一样，差别只来自服务本身和它的重启。重启场景通过 systemd 的单调时钟时间核对每个测量窗口；重启失败、模拟应用丢失或窗口内没有重启，测试均以错误退出。
- 自检程序 `health_logic_test` 和 `health_client_test` 可以单独运行，不需要服务，也不影响正在运行的服务。
