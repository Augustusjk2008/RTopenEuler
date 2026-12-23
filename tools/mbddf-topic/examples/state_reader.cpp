// 状态 Topic 的读取者，先后演示两种读法，各 3 秒：非阻塞的 read()，阻塞的 wait()。
// 与 state_writer 配合运行，先启动哪一个都可以。
#include "device_state.h"

#include <chrono>
#include <cstdio>
#include <thread>

static void show(const char* call, const DeviceState& state) {
    std::printf("%s  cycle %u  mode %u  counter %u  value %.3f %.0f\n", call, state.head.cycle, state.slow.mode,
                state.slow.counter, state.fast.value[0], state.fast.value[1]);
}

int main() {
    bus::StateReader<DeviceState> device("local://device1/state");
    if (!device.ok()) {                        // 先检查：Topic 没有打开时 wait() 不等待，和 read() 一样立即返回 nullptr
        std::fprintf(stderr, "cannot open the topic, see the log\n");
        return 1;
    }

    // 非阻塞：处理完已经到达的报文就返回。用在有自己周期的循环里（例如控制环），每个周期调用一次。
    for (int i = 0; i < 30; ++i) {
        if (const DeviceState* state = device.read()) {                // 有可用的数据才返回指针
            show("read()", *state);
        } else {
            std::printf("read()  no usable data yet\n");               // 还没有收到整个镜像，或者缺了报文正在等全量
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));   // 循环自己的周期
    }

    // 阻塞：没有新报文时线程睡眠，报文一到就返回，最多等 500 ms。用在有新数据才干活的线程里，不需要自己的周期。
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    unsigned fresh = 0;
    while (std::chrono::steady_clock::now() < end) {
        const DeviceState* state = device.wait(500);
        if (state == nullptr) {
            std::printf("wait()  no usable data yet\n");
        } else if (!device.changed()) {                                // 超时：返回的是上一次的副本，不是 nullptr
            std::printf("wait()  nothing new within 500 ms, still cycle %u\n", state->head.cycle);
        } else if (++fresh % 50 == 1) {                                // 写入者每 10 ms 发一条，这里每 50 条打印一条
            show("wait()", *state);
        }
    }
    std::printf("wait() returned new data %u times\n", fresh);
    std::printf("took %llu whole images and %llu partial updates, found messages missing %llu times\n",
                static_cast<unsigned long long>(device.fulls()), static_cast<unsigned long long>(device.partials()),
                static_cast<unsigned long long>(device.gaps()));
    return 0;
}
