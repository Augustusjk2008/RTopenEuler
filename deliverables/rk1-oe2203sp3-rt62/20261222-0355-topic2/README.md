# MB_DDF Topic 框架源码库 1.0.1（20261222-0355-topic2）

**文档目的**　说明本交付包是什么、相对 1.0.0 改了什么、包含哪些文件、怎样开始使用，以及已经做过的检查。

**适用读者**　基于 MB_DDF 开发 RK1 应用的软件人员、验收人员、维护本库的人员。

**主要内容**　相对 1.0.0 的变化、交付文件、包内文件、快速使用、适用范围、已完成的检查、重新生成。

> 本包取代 [20261222-0355-topic1](../20261222-0355-topic1/)（1.0.0）。库的代码没有变化：已经使用 1.0.0 的程序不必更换头文件，也不必重新编译。

## 1. 相对 1.0.0 的变化

| 部分 | 变化 |
|---|---|
| `include/mbddf_topic.h` | 只有写着版本号的两行不同，其余逐字相同 |
| 例子 | `event_demo.cpp` 拆成 `event_writer.cpp`（发送方）和 `event_reader.cpp`（读取者）；`state_reader.cpp` 和 `event_reader.cpp` 都先后演示非阻塞和阻塞两种读法 |
| `README.md` | 新增第 5 节“阻塞和非阻塞读取”，原来的第 5–11 节顺延为第 6–12 节 |
| `CMakeLists.txt`、`tests/build-rk1.sh`、`tests/run_tests.sh` | 版本号和例子的名单 |

逐个文件比较的结果见 `validation/changes.txt`。

## 2. 交付文件

| 文件 | 内容 |
|---|---|
| `mbddf-topic-1.0.1.zip` | 源码库 mbddf-topic 1.0.1：一个头文件 `mbddf_topic.h`，例子、自测、使用说明，并附框架设计文档。64,566 字节，SHA-256 `e606afb75aa4063967529ffc79ff924a4be1378364a1d897ef3723944ce69c9b` |
| `SHA256SUMS` | 压缩包的 SHA-256 |
| `validation/` | 检查记录；`validation/src/` 是检查所用的脚本，其中 `$REPO` 表示仓库根目录 |

本库实现《MB_DDF 上层 Topic 框架设计》V4.0（仓库 `docs/mbddf-topic-framework.md`，包内 `docs/` 中是同一份）：应用在 MB_DDF 上收发状态和事件时，不必自己处理业务头、全量、增量和计数。

本库以源码形式随应用一起编译，没有放进 Windows 的 sysroot 包和 Linux SDK：使用时把头文件加入自己的工程。

## 3. 包内文件

解开后是目录 `mbddf-topic-1.0.1/`：

| 路径 | 内容 |
|---|---|
| `include/mbddf_topic.h` | 库，只有这一个文件 |
| `README.md` | 使用说明：加入工程的方法、状态 Topic 和事件 Topic 的用法、阻塞和非阻塞读取、接口一览、选项和限值、注意事项、出问题时怎样查 |
| `docs/mbddf-topic-framework.md` | 《MB_DDF 上层 Topic 框架设计》V4.0 |
| `examples/` | 四个可以直接运行的例子（`state_writer` 与 `state_reader`、`event_writer` 与 `event_reader`）和它们用的结构体 |
| `CMakeLists.txt` | 供 CMake 工程使用，也用来构建例子和自测 |
| `tests/` | 自测程序和脚本：PC 上的全部检查、逐一制造错误、交叉编译和板上运行 |

## 4. 快速使用

```cpp
#include "mbddf_topic.h"

bus::StateWriter<DeviceState> device("local://device1/state", 5);   // 5：本程序的发送方编号
device->slow.mode = 2;                  // 直接改状态
device.publish();                       // 每个周期调用一次，库自己决定发全量还是增量

bus::StateReader<DeviceState> device("local://device1/state");
const DeviceState* state = device.read();       // 非阻塞：立即返回；没有可用的数据时是 nullptr
const DeviceState* state = device.wait(100);    // 阻塞：没有新报文时睡眠，最多 100 ms
```

| 工程 | 做法 |
|---|---|
| RK1 Windows 模板工程 | 把 `include/mbddf_topic.h` 复制到工程的 `src/` 或 `libs/include/`，并把 `config/user-libraries.cmake` 中的 `RK1_USE_MB_DDF` 设为 `ON` |
| 自己的 CMake 工程 | `add_subdirectory(<解开的目录> mbddf-topic)`，然后 `target_link_libraries(my_app PRIVATE mbddf_topic MB_DDF::MB_DDF)` |
| 手工编译 | `$CXX -std=c++17 app.cpp -I<解开的目录>/include -I<MB_DDF>/include -L<MB_DDF>/lib -lMB_DDF -pthread` |

完整的用法见包内 `README.md`。

## 5. 适用范围

| 项目 | 要求 |
|---|---|
| MB_DDF | 1.2.0（共享内存布局 `0x5004`）；1.1.0 也可以 |
| 语言 | C++17 |
| 已用过的编译器 | PC 上的 g++ 13.3；Windows 开发包使用的 Arm GNU Toolchain 11.3.rel1；Linux SDK `rk1-sdk-20261128-0245` 的 g++ 12.3.1 |
| 线程和内存 | 库不创建线程；收发报文时不分配内存，可以在实时线程里调用；一个对象只在一个线程里使用 |

## 6. 已完成的检查

全部检查在解开的 `mbddf-topic-1.0.1.zip` 上进行，配合的文件都取自已交付的包（`validation/00-inputs.txt` 列出它们和包内每个文件的 SHA-256）。

| 检查 | 结果 | 记录 |
|---|---|---|
| 生成 | 同样的源码两次生成，压缩包逐字节相同；生成前核对头文件、`CMakeLists.txt`、`README.md` 中的版本一致，文档里的三段定义与头文件、例子逐字相同 | — |
| 与 1.0.0 逐个文件比较 | 头文件只有写着版本号的两行不同；其余变化见第 1 节 | `changes.txt` |
| PC（x86-64，g++ 13.3），MB_DDF 1.2.0 由源码包 `MB_DDF-1.2.0-src.tar.gz` 编译 | 48 项全部通过：自测 34，最小的环 2，两个进程 1，不该通过编译的类型 8，与文档一致 3 | `01-pc.txt` |
| 同上，带地址和未定义行为检查 | 48 项全部通过，检查工具没有报告 | `02-pc-asan.txt` |
| 在库里逐一制造 36 处错误 | 36 处都被自测发现 | `03-faults.txt` |
| PC，MB_DDF 1.1.0 的头文件和库 | 自测 34 + 2 项和两个进程的测试全部通过 | `04-mbddf-1.1.0.txt` |
| 交叉编译 | 用 Linux SDK 和板端包 `mb_ddf-1.2.0-rk1-aarch64`，`-Wall -Wextra -Werror` 下编译通过 | `05-cross-build.txt` |
| Windows 开发包的工具链文件（Arm GNU 11.3 加板卡的头文件和库） | `rk1-oe2203-k510-windows-v2`（MB_DDF 1.2.0）和 `rk1-oe2203-k510-windows`（MB_DDF 1.1.0）两个 sysroot 包，模板工程的 Debug 和 Release 选项：4 次构建都通过，没有警告（只构建，没有运行） | `06-windows-kit.txt` |
| 板卡镜像 `20261222-0355` 的 QEMU 虚拟机（aarch64，内核 `5.10.0-rk1-rt62`，2 个虚拟核），板端包中的 `libMB_DDF.so.1.2.0` | 自测 34 + 2 项和两个进程的测试全部通过，读取进程拿到的镜像没有一个是不完整的 | `07-board-image-selftest.txt` |
| 同一虚拟机中的四个例子 | 状态：写入者发出 6 条全量、494 条增量，读取者取得同样的条数，没有发现缺报文；阻塞读取期间 `wait()` 有 215 次带着新数据返回，写入者停止后按时超时并返回上一次的副本。事件：发出 15 条，非阻塞读到 6 条，阻塞读到 9 条，没有丢失。结束后 `/dev/shm` 没有残留，内核日志没有错误 | `08-board-image-examples.txt` |
| PC 上的四个例子 | 同样的检查：状态 6 条全量、494 条增量，没有缺报文，`wait()` 有 239 次带着新数据返回；事件 15 条，没有丢失 | `09-pc-examples.txt` |
| Topic 没有打开时的 `wait()` | 两种读取者各调用 100 次 `wait(1000)`，合计不到 1 毫秒：不等待，立即返回 | `09-pc-examples.txt` |

QEMU 虚拟机不是实际板卡：以上检查的是功能，不是时间。尚未在 RK1 实板上运行。

测试程序自己不启动别的进程，同一时刻最多多开一个线程；脚本让测试程序一个接一个地运行，编译器同时最多 5 个。

## 7. 重新生成

```bash
python3 tools/mbddf-topic/package.py 新目录
```

压缩包由仓库的 `tools/mbddf-topic/`（不含 `package.py`）加上 `docs/mbddf-topic-framework.md` 组成。库有改动时先改版本号（头文件中的 `LIBRARY_VERSION` 和 `@version`、`CMakeLists.txt`、`README.md`，并在 `package.py` 中登记日期），已交付的版本不重新生成。
