# mbddf-topic：MB_DDF 上层 Topic 框架的源码库

**文档目的**：说明怎样用 `mbddf_topic.h` 在 MB_DDF 上收发状态和事件，以及这个库替应用做了什么、应用自己还要做什么。

**适用读者**：基于 MB_DDF 开发应用的软件人员。

**主要内容**：库的位置和加入工程的方法；状态 Topic（包括主备）和事件 Topic 的用法；阻塞和非阻塞读取；接口一览；选项和限值；注意事项；出问题时怎样查；测试方法和结果。

本库的版本是 1.1.0，实现的是《MB_DDF 上层 Topic 框架设计》V4.1（`docs/mbddf-topic-framework.md`：发布包里在本目录下，仓库里在根目录下）。报文格式和规则以那份文档为准，本文只讲怎么用。程序里用 `bus::LIBRARY_VERSION` 可以得到本库的版本。

---

## 1 这个库是什么

```text
应用（任意多个进程）
    │  bus::StateWriter / StateReader / MultiStateReader / EventWriter / EventReader
mbddf_topic.h（本库，只有一个头文件）
    │  发布者、订阅者
MB_DDF（libMB_DDF.so，建议 1.2.2；1.1.0 以后都可以）
```

- 整个库是 `include/mbddf_topic.h` 一个文件，以源码形式随应用一起编译，需要 C++17。
- 应用只和五个类打交道，不需要知道业务头、全量、增量、计数这些细节。
- 库本身不创建线程，收发报文时不分配内存。

## 2 加入工程

三种方式任选一种，都要同时链接 MB_DDF。

| 工程 | 做法 |
|---|---|
| RK1 Windows 模板工程 | 把 `mbddf_topic.h` 复制到工程的 `src/` 或 `libs/include/`，并把 `config/user-libraries.cmake` 里的 `RK1_USE_MB_DDF` 设为 `ON` |
| 自己的 CMake 工程 | `add_subdirectory(<本目录> mbddf-topic)`，然后 `target_link_libraries(my_app PRIVATE mbddf_topic MB_DDF::MB_DDF)` |
| 手工编译 | `$CXX -std=c++17 app.cpp -I<本目录>/include -I<MB_DDF>/include -L<MB_DDF>/lib -lMB_DDF -pthread` |

源文件里只写一行：

```cpp
#include "mbddf_topic.h"
```

## 3 状态 Topic

状态是“某个对象现在是什么样”：一个写入者不断更新，任意多个读取者各自保存一份副本。同一个对象有主、备两个来源时见 3.4。

### 3.1 定义状态的结构体

写入者和读取者包含同一个头文件里的同一个结构体（例子见 `examples/device_state.h`）：

```cpp
struct DeviceSlow {
    uint8_t mode;              // 0 未知，1 待机，2 运行，3 故障
    uint8_t reserved0[3];
    uint32_t fault_bits;
    uint32_t counter;
    uint32_t reserved1;
};
struct DeviceState {
    bus::ImageHead head;       // 可选的标准镜像头：cycle 由库维护
    DeviceFast fast;
    DeviceSlow slow;
    DeviceConfig config;
};
```

对结构体的要求，不满足时编译报错并给出中文提示：

- 只含整数、浮点数和它们的定长数组（可按字节复制），不超过 4096 字节，对齐不超过 8 字节；
- 布局改得不兼容时，在结构体里写 `static constexpr uint8_t SCHEMA = 2;`（不写就是 1），新旧程序就不会互相误读。

建议（框架第 5 章）：不用 `#pragma pack`，编译器会补齐的地方显式写成 `reserved` 字段；需要“内容变了多少次”时，把 `bus::ImageHead head;` 放在第一个成员。

浮点字段可以是 NaN，表示“这个量此刻没有可用的值”。库按字节比较和传送，NaN 原样到达，一直是同一个 NaN 时不算改变。使用前先用 `std::isnan()` 判断：`x > 上限` 遇到 NaN 总是假，不会报警。程序不要用 `-ffast-math`、`-Ofast` 或 `-ffinite-math-only` 编译，否则 `std::isnan()` 不可靠。

### 3.2 写入者

```cpp
bus::StateWriter<DeviceState> device("local://device1/state", 5);   // 5：本程序的发送方编号（1–254）

device->head.status = bus::IMAGE_OK;
device->slow.mode = 2;          // 直接改
device->fast.value[0] = 1.5;
device.publish();               // 每个周期调用一次
```

`publish()` 把镜像和上次发出的内容比较，只发改变了的部分；首次、每 100 条、每 1 秒、或变化太多时自动改发整个镜像。一次 `publish()` 之前的全部改动在同一条报文里，读取者不会看到只改了一半的状态。没有改动时不发报文。

### 3.3 读取者

```cpp
bus::StateReader<DeviceState> device("local://device1/state");

if (const DeviceState* state = device.read()) {   // 每个周期调用一次
    use(state->slow.mode);                        // 有可用的数据
} else {
    hold_or_go_safe();                            // 没有：不要用旧数据做决定
}
```

`read()` 把已经到达的报文按顺序全部处理完。返回 `nullptr` 的两种情况：还没有收到完整的镜像；中间缺了报文，正在等写入者下一次发来整个镜像（最长约 1 秒）。读取者先启动还是后启动都可以：后启动的读取者从 Topic 里保留的报文中取得完整镜像，第一次 `read()` 就可用。`read()` 从不等待；要在没有新报文时睡眠，用 `wait()`（见第 5 节）。

写入者停止之后，副本仍然可用但不再更新。需要发现这种情况时看 `device.silent_ms()`：写入者每秒至少发一次，这个值超过两三秒说明它已经停了。

### 3.4 主备：几个写入者，由读取者选择

主和备各自运行一个写入者，用**不同的发送方编号**向同一个 Topic 发送自己的完整状态，代码与 3.2 相同：

```cpp
bus::WriterOptions options;
options.full_every_ms = 100;                                                // 状态不变时也每 100 ms 发一次，让读取者知道它还在
bus::StateWriter<DeviceState> device("local://device1/state", 5, options);  // 主用 5，备用 6
```

读取者用 `MultiStateReader`，列出要读的编号。每个写入者各有一份副本，用哪一份由读取者自己决定：

```cpp
bus::MultiStateReader<DeviceState> device("local://device1/state", {5, 6});

device.read();                                       // 每个周期调用一次，处理全部写入者的报文
const DeviceState* state = device.get(5, 300);       // 主：副本可用，而且 300 ms 之内发过报文
if (state == nullptr) state = device.get(6, 300);    // 否则用备
if (state == nullptr) hold_or_go_safe();             // 都没有：不要用旧数据做决定
```

- **静默限值**（`get()` 的第二个参数，毫秒）必须给出：写入者停止以后，它的副本仍然是完整的，不看时间就永远不会切换。限值要大于写入者的发送间隔加上 `read()` 的周期，建议不小于发送间隔的 3 倍。写入者每个周期都有改动时，发送间隔就是它的周期；没有改动时是 `full_every_ms`（默认 1000，对应的限值是 3000）。
- **时间从宽计算**：`get()` 返回副本，就说明那个写入者在限值之内确实发过报文。读取者刚启动时读到的旧报文、停顿期间积压的报文，都不会被当成刚发出的。所以读取者启动后，要等写入者再发一条，`get()` 才返回它的副本。
- **切换的规则**（谁优先，主恢复后是立即换回、稳定一段时间后换回还是不换回）写在读取者的代码里。写入者的 `head.status` 有意义时一并判断，完整的例子见 `examples/state_standby_reader.cpp`。
- 两个写入者的 `head.cycle` 和计数类字段各自独立，不能互相比较；换了来源，数值可能跳变。
- 名单之外的写入者被忽略，只计入 `others()`。
- 镜像很大时要核算环的容量（框架 3.6）：默认的 1 MiB 环、主备以相同的频率发送时，镜像不超过 2544 字节可以用默认选项，4096 字节时把 `full_every_messages` 改为 60。不核算也不会读错，只是新启动的读取者可能多等一个全量间隔。

几个模块各写一部分字段**不是**主备，不能这样用：后发的整个镜像会盖掉别人的字段。拆成几个 Topic。

## 4 事件 Topic

事件是“发生了一件事”：每条独立，可以有多个发送方。每个 `EventWriter` 对象各用一个发送方编号，同一个程序的两个线程各有一个对象时也一样：共用一个编号会使 `lost()` 误报。

```cpp
bus::EventWriter events("local://device1/event", 5);
events.send(0x0100, bus::Level::Error, FaultEvent{0x30, 0});   // 带参数：任意可按字节复制的结构体
events.send(0x0101, bus::Level::Warning);                       // 不带参数
events.text(bus::Level::Info, "calibration done");              // 一行文本

bus::EventReader events("local://device1/event");
bus::Event event;
while (events.next(event)) {                                    // 按顺序取，直到没有
    FaultEvent fault;
    if (event.number == 0x0100 && event.get(fault)) { ... }
    else if (event.is_text) { log(event.text()); }
}
```

- 事件号 256–65535，由项目分配；级别是 `Info`、`Warning`、`Error`、`Critical`。
- 文本是一行可打印的 ASCII，最长 240 字节；超长的部分被截掉，其他字符（包括汉字）换成 `?`。
- `EventReader` 默认只读创建之后的新事件，程序重启后不会把旧事件再处理一遍。只做记录的程序用 `bus::EventReader events(topic, bus::EventStart::History);` 把 Topic 里保留的旧事件也读出来。
- `next()` 从不等待；要在没有事件时睡眠，用 `wait()`（见第 5 节）。
- `event.lost_before` 和 `events.lost()` 给出从发送方的计数看出的丢失条数（读取者落后太多、事件被覆盖时出现）。

## 5 阻塞和非阻塞读取

读取时要不要等待，由调用哪个函数决定，没有另外的选项：

| | 状态 `StateReader`、`MultiStateReader` | 事件 `EventReader` | 没有新报文时 |
|---|---|---|---|
| 非阻塞 | `read()` | `next(event)` | 立即返回 |
| 阻塞 | `wait(timeout_ms)` | `wait(event, timeout_ms)` | 线程睡眠，报文一到就返回，最多等 `timeout_ms` 毫秒 |

```cpp
// 非阻塞：用在有自己周期的循环里（例如控制环），每个周期调用一次
const DeviceState* state = device.read();
while (events.next(event)) { ... }

// 阻塞：用在有消息才干活的线程里，不需要自己的周期
const DeviceState* state = device.wait(100);
if (events.wait(event, 100)) { ... }
```

两种读法都按顺序读取，不跳过报文，在同一个对象上可以混用。用 `wait()` 时注意：

- **状态的 `wait()` 超时后不一定返回 `nullptr`**：副本仍然可用时，返回的是上一次的副本。这次有没有收到新报文，看 `changed()`。事件的 `wait()` 返回 `false` 表示没有取到事件。
- **`MultiStateReader` 的 `read()`、`wait()` 没有返回值**：之后用 `get()` 取副本，用 `changed()` 看哪个写入者有新报文。
- **先检查 `ok()`**：Topic 没有打开时 `wait()` 不等待，立即返回，在循环里反复调用会占满一个核。
- **没有无限等待**：`timeout_ms` 为 0 时按 1 毫秒处理，最长约 71 分钟。要一直等就放在循环里，每次返回时顺便检查程序是否该退出。

例子 `state_reader.cpp` 和 `event_reader.cpp` 先后演示了这两种读法。

## 6 库做的和应用做的

| 框架的规定 | 谁负责 |
|---|---|
| 业务头、计数、全量与增量的选择、全量间隔、发布失败后重发全量（3.2、3.3） | 库 |
| 区段落在字段边界上（3.2）：按 8 字节一组比较和发送 | 库（结构体按自然对齐排布时成立） |
| 按顺序读、读取缓冲区长度、订阅方式（3.5、第 4 章、6.1） | 库 |
| 副本是否有效的判断，镜像在末尾增长后的兼容（3.4、3.7） | 库 |
| 多个写入者：副本按编号分开、坏报文的归属、写入者是否还在发送（3.8 的 R1、R2、R4） | 库（`MultiStateReader`） |
| 用哪一个写入者、静默限值、是否换回（3.8 的 R5、R6） | 应用 |
| 事件的检查、文本的字符和长度（第 4 章） | 库 |
| Topic 命名（1.4）：`域://路径`，小写字母、数字、下划线，最长 63 字节 | 库检查，名称由项目起 |
| 有多个写入者的状态 Topic 用 `MultiStateReader` 读（3.8） | 应用。误用 `StateReader` 时：含增量的不断得到 `nullptr`；只发全量的在几个写入者之间来回跳，`source_changes()` 持续增长并写日志。都不会得到几份的混合 |
| 同一个 Topic 上发送方编号不重复（2.2） | 项目的编号表 |
| 发送方编号表、Topic 定义表、字段表、事件表（第 8 章） | 项目 |
| `read()` 返回 `nullptr` 时怎么办 | 应用 |
| 运行网关时让 `local://` 留在本板（1.4） | 项目的 `dds.ini` |

## 7 接口一览

**`bus::StateWriter<Image>(topic, source, options = {})`**

| 成员 | 作用 |
|---|---|
| `ok()` | Topic 是否打开成功 |
| `image()`、`->`、`*` | 状态镜像，直接修改 |
| `publish()` | 发出改动；返回 `false` 表示 MB_DDF 发布失败（下一次自动发整个镜像） |
| `request_full()` | 让下一次 `publish()` 发整个镜像 |
| `fulls()`、`partials()`、`unchanged()`、`failures()` | 计数：发出的全量、增量，没有改动的调用，失败 |

**`bus::StateReader<Image>(topic)`**

| 成员 | 作用 |
|---|---|
| `ok()` | Topic 是否打开成功 |
| `read()` | 非阻塞：处理已到达的报文；可用时返回副本的指针，否则 `nullptr` |
| `wait(timeout_ms)` | 阻塞：同 `read()`，没有新报文时最多等这么久 |
| `valid()`、`changed()` | 副本是否可用；最近一次 `read()` 是否收到了新报文 |
| `silent_ms()` | 距上一次收到可采用的报文多少毫秒 |
| `last()` | 最近的副本，不论是否可用（只用于显示和记录） |
| `fulls()`、`partials()`、`rejected()`、`gaps()`、`without_full()` | 计数：采用的全量、增量，拒收的报文，发现缺报文的次数，等待全量时略过的增量 |
| `source_changes()` | 副本换成另一个发送方的次数。更换程序时会加 1；持续增长说明 Topic 有多个写入者 |

**`bus::MultiStateReader<Image>(topic, {编号, ...})`**

| 成员 | 作用 |
|---|---|
| `ok()` | Topic 是否打开成功、名单是否合规（1–254，不重复，不为空） |
| `read()` | 非阻塞：处理全部写入者已到达的报文，每个周期调用一次 |
| `wait(timeout_ms)` | 阻塞：同 `read()`，没有新报文时最多等这么久；任何一个写入者的报文到达都会返回 |
| `get(source, max_silent_ms)` | 该写入者的副本可用、而且在这么久之内发过报文时返回指针，否则 `nullptr`。`0xFFFFFFFF` 表示不限时间，只用于显示和记录 |
| `changed(source)` | 最近一次 `read()` 是否收到了它的新报文 |
| `silent_ms(source)` | 它最多已经静默了多少毫秒；本对象创建之后还没有收到过时为 `0xFFFFFFFF` |
| `gaps(source)`、`rejected()`、`others()` | 计数：发现它缺报文的次数；拒收的报文；名单之外的发送方的报文 |

**`bus::EventWriter(topic, source)`**：`ok()`、`send(number, level)`、`send(number, level, body, schema = 1)`、`text(level, line)`。

**`bus::EventReader(topic, start = bus::EventStart::New)`**：`ok()`、`next(event)`（非阻塞）、`wait(event, timeout_ms)`（阻塞）、`lost()`、`rejected()`。

**`bus::Event`**：`source`、`number`、`level`、`schema`、`seq`、`lost_before`、`is_text`、`size`、`body`，以及 `text()` 和 `get(结构体)`。

## 8 选项和限值

```cpp
bus::WriterOptions options;
options.partial = false;             // 每次 publish() 都发整个镜像（控制环每周期取最新值的 Topic）
options.full_every_messages = 100;   // 每多少条至少发一次整个镜像，0 = 不按条数
options.full_every_ms = 1000;        // 每多少毫秒至少发一次整个镜像，0 = 不按时间
bus::StateWriter<DeviceState> device("local://device1/state", 5, options);
```

| 项目 | 值 |
|---|---|
| 状态镜像、事件的消息体 | 最长 4096 字节 |
| 文本事件 | 最长 240 字节 |
| 发送方编号 | 1–254 |
| 事件号 | 256–65535 |
| Topic 名称 | 最长 63 字节 |

## 9 注意事项

- **线程**：一个对象只在一个线程里使用。不同的对象可以在不同的线程里。
- **实时线程**：`publish()`、`read()`、`send()`、`next()` 不分配内存、不创建线程，可以在实时线程里调用。库只在状态变化时写日志（同一类一秒最多一行）；使用 MB_DDF 1.2.0 及以后的版本时，实时线程里写日志是安全的。
- **每个周期都调用**：`publish()` 没有改动时什么也不发，开销只是一次比较；按时间重发整个镜像靠的也是这次调用。
- **`read()`、`get()` 返回的指针**指向读取者对象里的副本，内容在下一次 `read()` 或 `wait()` 时更新；需要长期保存时复制一份。
- **失败不抛异常**：名称不合规、发送方编号为 255、MB_DDF 打不开 Topic 时，`ok()` 为 `false`，原因在日志里；之后 `publish()`、`send()` 返回 `false`，`read()` 返回 `nullptr`，`next()` 返回 `false`。
- **结构体的初始值**：镜像在构造时先全部清零，再按结构体自己的默认值初始化。
- **结构体在末尾增加字段**：`SCHEMA` 不变，旧的读取者照常工作，只使用它认识的前一段；读取者比写入者新（结构体更长）时读不到数据，要先更新写入者。
- **实时线程不要与普通线程向同一个 Topic 发送**（主备、事件都一样）：MB_DDF 1.2.0 及以前的写锁没有优先级继承，实时线程的发送可能多等几毫秒；1.2.1 起最多等对方写完手上的一条报文，再加线程切换的时间。
- **不要再对同一个 Topic 直接使用 MB_DDF 的发布者**：读取者会把不合规的报文当作缺失，等到下一次整个镜像才恢复。

## 10 出问题时怎样查

| 现象 | 看什么 |
|---|---|
| `ok()` 为 `false` | 日志里以 `bus:` 开头的一行：名称不合规、编号保留、或 MB_DDF 打不开 Topic（常见原因是共享内存布局版本不一致，见 MB_DDF 的说明） |
| `read()` 一直是 `nullptr`，`rejected()` 在涨 | 写入者和读取者的结构体不一致：`SCHEMA` 不同，或读取者的结构体更长。日志里有双方的 `schema` 和长度 |
| `read()` 一直是 `nullptr`，`without_full()` 在涨 | 写入者没有按间隔重发整个镜像：两个间隔都设成了 0，或者写入者不再调用 `publish()` |
| `read()` 时有时无，`gaps()` 在涨 | 读取者读得太慢，报文被覆盖；或者同一个状态 Topic 有两个写入者（用 `MultiStateReader`） |
| `StateReader` 的数据来回跳，`source_changes()` 在涨 | 同一个状态 Topic 有两个只发全量的写入者：用 `MultiStateReader` |
| `get()` 是 `nullptr`，`silent_ms()` 很大 | 写入者停了；或者限值小于它的发送间隔：看写入者的 `full_every_ms` |
| `get()` 时有时无，`gaps(source)` 在涨 | 两个写入者用了同一个编号；或者读取者读得太慢 |
| `get()` 一直是 `nullptr`，`others()` 在涨 | 名单里没有这个写入者的编号 |
| 事件的 `lost()` 在涨而事件并没有少 | 两个 `EventWriter` 用了同一个编号 |
| 副本可用但不再变化 | 写入者停了：看 `silent_ms()` |
| `publish()` 返回 `false` | MB_DDF 发布失败，常见原因是 `dds.ini` 里的环比一条报文还小 |

## 11 测试

在本目录中运行：

```bash
tests/run_tests.sh OUT                  # PC：构建 MB_DDF、例子和自测程序并运行，OUT 在本目录之外
tests/run_tests.sh OUT2 --asan          # 同上，带地址和未定义行为检查
tests/faults.sh OUT                     # 在库里逐一制造 53 处错误，自测必须都能发现；配合 MB_DDF 1.2.2 时为 52 处
tests/build-rk1.sh SDK MBDDF包 OUT3     # 交叉编译；把 OUT3 拷到板上运行 ./run_on_board.sh
```

前三条在 PC 上运行，需要 `cmake`（3.16 以上）、`g++`、`python3` 和 MB_DDF 的源码：在仓库里自动使用 `tools/mb_ddf`，单独使用发布包时用环境变量 `MB_DDF_SOURCE` 指出 MB_DDF 的源码目录。第四条只需要 RK1 SDK（`rk1-sdk-20261128-0245`）和解开的 MB_DDF 板端包（`mb_ddf-1.2.2-rk1-aarch64`）。测试只使用名字以 `MB_DDF_SELFTEST_` 开头的共享内存段，不碰正在运行的应用，结束时删除。

测试脚本和测试程序都有限制，出错时不会拖垮机器：编译器同时最多运行 `JOBS` 个（默认 3）；测试程序一个接一个地运行，每个都有时间上限；自测程序自己不启动别的进程，同一时刻最多多开一个线程；脚本用 `ulimit -u` 限制运行期间可以新增的进程和线程总数（`TASK_CAP`，默认 2000）。

自测的内容：

| 部分 | 内容 |
|---|---|
| 编码和解码 | 三种状态报文的字节；1 到 4096 字节的各种镜像长度；与一份独立编写的实现互相收发 20 万条并随机丢失；读取者的各条规则；镜像增长；20 万条损坏和随机的报文 |
| 经 MB_DDF | 1000 次更新逐条核对；`publish()` 各种情况下发什么；按时间重发和 `silent_ms()`；晚启动和落后的读取者，被环覆盖 1000 次后仍能一次读到最新；结构体不一致、两个写入者、外来报文；最大和最小的镜像；事件的全部接口；`wait()`；名称和编号的检查；`MultiStateReader`：四个写入者和不时落后的读取者（与独立实现逐份核对）、主停止和恢复、旧报文和积压的报文不算“还在发送”、坏报文只影响该影响的副本、名单的检查；NaN |
| 发布失败 | 用装不下整个镜像的最小的环，核对失败之后不会发出增量 |
| 两个进程 | 一个全速写入、一个不时落后的读取进程，3 秒；读取者拿到的每个镜像都必须是完整的 |
| 主备三个进程 | 两个写入进程和一个读取进程，5 秒；中途用 `kill -9` 结束主，再启动它：读取者必须依次使用主、备、主，拿到的每个镜像都完整而且属于所选的写入者 |
| 不该通过编译的类型 | 8 种 |
| 与框架文档一致 | 文档里的三段定义与头文件、例子逐字相同 |

结果（版本 1.1.0，2026-12-28，在仓库的源码上运行）：

| 环境 | 结果 |
|---|---|
| PC（x86-64，g++ 13.3），MB_DDF 1.2.1 和 1.2.2 由 `tools/mb_ddf` 编译 | 60 项全部通过：自测 44，最小的环 2，两个进程 1，主备三个进程 1，编译检查 9，与文档一致 3 |
| 同上，带地址和未定义行为检查 | 60 项全部通过，检查工具没有报告 |
| 自测再重复 15 次（6 次普通构建，9 次带检查工具，其中 3 次开始时 PC 正忙） | 每次 44 项全部通过 |
| 逐一制造的 53 处错误 | 配合 MB_DDF 1.2.1，53 处都被自测发现；配合 1.2.2，52 处都被发现。另一处去掉的是“被覆盖之后再读一次”，只有 1.2.1 及以前的版本需要，`faults.sh` 在 1.2.2 上略过它 |
| PC，MB_DDF 1.2.0 和 1.1.0 的库 | 自测 44 + 2 项全部通过 |
| 板卡镜像 20261222-0355 的 QEMU 虚拟机（aarch64，内核 5.10.0-rk1-rt62），交付的 `libMB_DDF.so.1.2.0` | 自测 44 + 2 项、两个进程和主备三个进程的测试全部通过；主备的例子依次使用主、备、主 |
| Windows 开发包的工具链文件（Arm GNU 11.3 加板卡的头文件和库），MB_DDF 1.2.0 的 sysroot 包，模板工程的 Debug 和 Release 选项 | 例子和自测程序编译、链接通过，没有警告（只构建，没有运行） |
| RK1 实板 | 尚未运行 |

QEMU 虚拟机不是实际板卡；以上检查的是功能，不是时间。

## 12 文件

| 文件 | 内容 |
|---|---|
| `include/mbddf_topic.h` | 库 |
| `examples/device_state.h` | 例子用的状态结构体和事件结构体 |
| `examples/state_writer.cpp`、`state_reader.cpp` | 状态 Topic 的写入者和读取者，可以直接运行；读取者演示非阻塞和阻塞两种读法 |
| `examples/state_standby_reader.cpp` | 主备的读取者：先启动它，再启动 `state_writer 5` 和 `state_writer 6`，中途结束主，看它换到备 |
| `examples/event_writer.cpp`、`event_reader.cpp` | 事件 Topic 的发送方和读取者，同上；先启动读取者 |
| `CMakeLists.txt` | 供 CMake 工程使用；也用来构建例子和自测 |
| `tests/topic_selftest.cpp`、`wire_check.h` | 自测程序，和它用来核对的那份独立实现 |
| `tests/run_tests.sh`、`compile_fail.sh`、`check_doc.py` | PC 上的全部检查 |
| `tests/faults.sh`、`faults.py` | 逐一制造错误 |
| `tests/build-rk1.sh`、`run_on_board.sh` | 板上的自测 |
| `docs/mbddf-topic-framework.md` | 框架文档（发布包里；仓库里在根目录的 `docs/` 中） |
| `package.py` | 生成发布包 `mbddf-topic-<版本>.zip`（只在仓库里） |
