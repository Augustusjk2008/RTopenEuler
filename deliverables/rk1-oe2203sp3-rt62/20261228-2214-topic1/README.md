# MB_DDF Topic 框架源码库 1.1.0（20261228-2214-topic1）

**文档目的**　说明本交付包是什么、相对 1.0.1 改了什么、包含哪些文件、怎样开始使用，以及已经做过的检查。

**适用读者**　基于 MB_DDF 开发 RK1 应用的软件人员、验收人员、维护本库的人员。

**主要内容**　相对 1.0.1 的变化、交付文件、包内文件、快速使用、适用范围、已完成的检查、重新生成。

## 1. 相对 1.0.1 的变化

| 部分 | 变化 |
|---|---|
| 框架文档 | V4.1 代替 V4.0。报文格式不变，业务头版本仍为 1 |
| 状态 Topic 可以有主、备等几个写入者 | 每个写入者用自己的发送方编号发自己的完整状态。读取者用新的 `bus::MultiStateReader` 为每个写入者各留一份副本，用哪一份由读取者自己决定 |
| 浮点字段可以是 NaN | 只是文档的规定：NaN 表示这个量无效，用 `std::isnan()` 判断，不要用 `-ffast-math` 编译。库的代码不受影响 |
| 按顺序读取 | 读取者被写入者追上之后，库自己再读一次，因此在 MB_DDF 1.2.1 及以前的版本上也不会漏读还在的报文 |
| 例子 | 新增主备的读取者 `state_standby_reader.cpp`；`state_writer` 可以在命令行指定发送方编号 |

只有一个写入者的程序不必修改，与使用 1.0.x 的程序可以互通。状态 Topic 要增加第二个写入者时，先把它的读取者都换成 `MultiStateReader`。

## 2. 交付文件

| 文件 | 内容 |
|---|---|
| `mbddf-topic-1.1.0.zip` | 源码库 mbddf-topic 1.1.0：一个头文件 `mbddf_topic.h`，例子、自测、使用说明，并附框架设计文档。81,009 字节，SHA-256 `3777f53a661d0998c874c4eba1ff47be1e6751d31e3b39d9c8d2532c30089a2c` |
| `SHA256SUMS` | 压缩包的 SHA-256 |
| `validation/` | 检查记录，其中 `$REPO` 表示仓库根目录；`validation/src/` 是板卡镜像上所用的脚本 |

本库实现《MB_DDF 上层 Topic 框架设计》V4.1（仓库 `docs/mbddf-topic-framework.md`，包内 `docs/` 中是同一份）：应用在 MB_DDF 上收发状态和事件时，不必自己处理业务头、全量、增量和计数。

本库以源码形式随应用一起编译，没有放进 Windows 的 sysroot 包和 Linux SDK：使用时把头文件加入自己的工程。

## 3. 包内文件

解开后是目录 `mbddf-topic-1.1.0/`：

| 路径 | 内容 |
|---|---|
| `include/mbddf_topic.h` | 库，只有这一个文件 |
| `README.md` | 使用说明：加入工程的方法、状态 Topic（含主备）和事件 Topic 的用法、阻塞和非阻塞读取、接口一览、选项和限值、注意事项、出问题时怎样查 |
| `docs/mbddf-topic-framework.md` | 《MB_DDF 上层 Topic 框架设计》V4.1 |
| `examples/` | 五个可以直接运行的例子（`state_writer`、`state_reader`、`state_standby_reader`，`event_writer`、`event_reader`）和它们用的结构体 |
| `CMakeLists.txt` | 供 CMake 工程使用，也用来构建例子和自测 |
| `tests/` | 自测程序和脚本：PC 上的全部检查、逐一制造错误、交叉编译和板上运行 |

## 4. 快速使用

```cpp
#include "mbddf_topic.h"

bus::StateWriter<DeviceState> device("local://device1/state", 5);   // 5：本程序的发送方编号
device->slow.mode = 2;                  // 直接改状态
device.publish();                       // 每个周期调用一次，库自己决定发全量还是增量

bus::StateReader<DeviceState> device("local://device1/state");      // 只有一个写入者
const DeviceState* state = device.read();       // 非阻塞：立即返回；没有可用的数据时是 nullptr
const DeviceState* state = device.wait(100);    // 阻塞：没有新报文时睡眠，最多 100 ms

bus::MultiStateReader<DeviceState> device("local://device1/state", {5, 6});   // 主 5、备 6
device.read();                                  // 每个周期调用一次，处理全部写入者的报文
const DeviceState* state = device.get(5, 300);  // 主的副本；300 ms 没有它的报文就是 nullptr
if (state == nullptr) state = device.get(6, 300);
```

`get()` 的时限至少取发送间隔的 3 倍。状态不变时写入者默认每秒只发一次全量：时限更短时，把写入者的 `full_every_ms` 相应调小。

| 工程 | 做法 |
|---|---|
| RK1 Windows 模板工程 | 把 `include/mbddf_topic.h` 复制到工程的 `src/` 或 `libs/include/`，并把 `config/user-libraries.cmake` 中的 `RK1_USE_MB_DDF` 设为 `ON` |
| 自己的 CMake 工程 | `add_subdirectory(<解开的目录> mbddf-topic)`，然后 `target_link_libraries(my_app PRIVATE mbddf_topic MB_DDF::MB_DDF)` |
| 手工编译 | `$CXX -std=c++17 app.cpp -I<解开的目录>/include -I<MB_DDF>/include -L<MB_DDF>/lib -lMB_DDF -pthread` |

完整的用法见包内 `README.md`。

## 5. 适用范围

| 项目 | 要求 |
|---|---|
| MB_DDF | 建议 1.2.2；1.1.0 以后的版本都可以 |
| 语言 | C++17 |
| 已用过的编译器 | PC 上的 g++ 13.3；Windows 开发包使用的 Arm GNU Toolchain 11.3.rel1；Linux SDK 的 g++ 12.3.1 |
| 线程和内存 | 库不创建线程；收发报文时不分配内存，可以在实时线程里调用；一个对象只在一个线程里使用 |

## 6. 已完成的检查

| 检查 | 结果 | 记录 |
|---|---|---|
| 生成 | 同样的源码两次生成，压缩包逐字节相同；生成前核对头文件、`CMakeLists.txt`、`README.md` 中的版本一致，文档里的三段定义与头文件、例子逐字相同 | — |
| PC（x86-64，g++ 13.3），MB_DDF 1.2.2 由源码包编译 | 60 项全部通过：自测 44，最小的环 2，两个进程 1，主备三个进程 1，编译检查 9，与文档一致 3 | `01-pc.txt` |
| 同上，带地址和未定义行为检查 | 60 项全部通过，检查工具没有报告 | `02-pc-asan.txt` |
| 同上，MB_DDF 1.2.1 的源码 | 60 项全部通过 | `04-pc-mbddf-1.2.1.txt` |
| 在库里逐一制造 53 处错误 | 52 处配合 MB_DDF 1.2.2 被自测发现，其余一处（去掉“被覆盖之后再读一次”，只有 1.2.1 及以前的版本需要）配合 1.2.1 被发现 | `03-faults.txt` |
| 交叉编译 | 用 Linux SDK 和板端包 `mb_ddf-1.2.2-rk1-aarch64`，`-Wall -Wextra -Werror` 下编译通过 | `05-cross-build.txt` |
| Windows 开发包的工具链文件（Arm GNU 11.3 加板卡的头文件和库） | [20261228-2214-win2](../20261228-2214-win2/) 的 sysroot 包，模板工程的 Debug 和 Release 选项：编译、链接通过，没有警告（只构建，没有运行） | `06-windows-kit.txt` |
| 板卡镜像 `20261228-2214` 的 QEMU 虚拟机（4 个虚拟核），板端包中的 `libMB_DDF.so.1.2.2` | 自测 44 + 2 项、两个进程和主备三个进程的测试全部通过；结束后 `/dev/shm` 没有残留，内核日志没有错误 | `07-board-image.txt` |
| 同一虚拟机中的五个例子 | 状态、事件的读写正常。主备：主被强行结束后读取者换到备，主重新启动后换回主，两者都没有发现缺报文 | `07-board-image.txt` |

第 03、05、06 项和虚拟机中的程序由交付前一份压缩包编译，它的头文件、例子和自测程序与交付的逐字节相同，只有 `README.md` 和 `tests/faults.sh` 不同。

QEMU 虚拟机不是实际板卡：以上检查的是功能，不是时间。板上运行的方法见包内 `README.md`：在电脑上运行 `tests/build-rk1.sh`，把生成的目录传到板上，运行其中的 `run_on_board.sh`。

## 7. 重新生成

```bash
python3 tools/mbddf-topic/package.py 新目录
```

压缩包由仓库的 `tools/mbddf-topic/`（不含 `package.py`）加上 `docs/mbddf-topic-framework.md` 组成。库有改动时先改版本号（头文件中的 `LIBRARY_VERSION` 和 `@version`、`CMakeLists.txt`、`README.md`，并在 `package.py` 中登记日期），已交付的版本不重新生成。
