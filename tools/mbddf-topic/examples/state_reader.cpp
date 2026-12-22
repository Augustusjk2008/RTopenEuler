// 状态 Topic 的读取者：每 100 ms 读一次，共 6 秒。与 state_writer 配合运行，先启动哪一个都可以。
#include "device_state.h"

#include <chrono>
#include <cstdio>
#include <thread>

int main() {
    bus::StateReader<DeviceState> device("local://device1/state");
    if (!device.ok()) {
        std::fprintf(stderr, "cannot open the topic, see the log\n");
        return 1;
    }
    for (int i = 0; i < 60; ++i) {
        if (const DeviceState* state = device.read()) {    // 有可用的数据才返回指针
            std::printf("cycle %u  mode %u  counter %u  value %.3f %.0f%s\n", state->head.cycle, state->slow.mode,
                        state->slow.counter, state->fast.value[0], state->fast.value[1],
                        device.silent_ms() > 3000 ? "  (the writer has stopped)" : "");
        } else {
            std::printf("no usable data yet\n");           // 还没有收到整个镜像，或者缺了报文正在等全量
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    std::printf("took %llu whole images and %llu partial updates, found messages missing %llu times\n",
                static_cast<unsigned long long>(device.fulls()), static_cast<unsigned long long>(device.partials()),
                static_cast<unsigned long long>(device.gaps()));
    return 0;
}
