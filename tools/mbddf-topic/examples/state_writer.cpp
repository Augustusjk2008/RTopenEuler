// 状态 Topic 的写入者：每 10 ms 更新一次镜像，共 5 秒。与 state_reader 配合运行。
#include "device_state.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

int main() {
    bus::StateWriter<DeviceState> device("local://device1/state", 5);   // 5：本程序的发送方编号
    if (!device.ok()) {
        std::fprintf(stderr, "cannot open the topic, see the log\n");
        return 1;
    }
    device->head.status = bus::IMAGE_OK;
    device->slow.mode = 1;
    device->config.limit[0] = 100.0f;
    for (int i = 0; i < 500; ++i) {
        device->fast.value[0] = std::sin(i * 0.01);        // 每次都变
        device->fast.value[1] = i;
        if (i % 100 == 99) {                               // 偶尔变
            device->slow.mode = static_cast<uint8_t>(1 + (i / 100) % 3);
            ++device->slow.counter;
        }
        device.publish();                                  // 只发改变了的部分；该发整个镜像时库自己会发
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::printf("sent %llu whole images and %llu partial updates\n", static_cast<unsigned long long>(device.fulls()),
                static_cast<unsigned long long>(device.partials()));
    return 0;
}
