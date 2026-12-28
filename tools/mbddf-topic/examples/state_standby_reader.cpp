// 主备状态 Topic 的读取者：两个写入者各发自己的完整状态，用哪一个由读取者决定。共 10 秒。
// 运行方法：先启动本程序，再启动 state_writer 5（主）和 state_writer 6（备）；中途结束主，看它换到备。
#include "device_state.h"

#include <chrono>
#include <cstdio>
#include <thread>

constexpr int MAIN = 5;                        // 主的发送方编号
constexpr int STANDBY = 6;                     // 备的发送方编号
constexpr uint32_t MAX_SILENT_MS = 100;        // 超过这么久没有报文就当作停止。这两个写入者每 10 ms 发一条

/// 写入者 source 此刻能不能用：副本可用、最近发过报文，而且它自己声明内容可用。
static const DeviceState* usable(bus::MultiStateReader<DeviceState>& device, int source) {
    const DeviceState* state = device.get(source, MAX_SILENT_MS);
    return state != nullptr && (state->head.status & bus::IMAGE_OK) != 0 ? state : nullptr;
}

int main() {
    bus::MultiStateReader<DeviceState> device("local://device1/state", {MAIN, STANDBY});
    if (!device.ok()) {
        std::fprintf(stderr, "cannot open the topic, see the log\n");
        return 1;
    }
    int used = 0;                              // 此刻用的是哪一个写入者，0 表示都不可用
    for (int i = 0; i < 1000; ++i) {
        device.read();                         // 每个周期调用一次，处理全部写入者的报文

        // 选择的规则由读取者自己定。这里是：主可用就用主，否则用备；主恢复后立即换回。
        int choice = MAIN;
        const DeviceState* state = usable(device, MAIN);
        if (state == nullptr) {
            choice = STANDBY;
            state = usable(device, STANDBY);
        }
        if (state == nullptr) {
            choice = 0;                        // 两个都不可用：不要用旧数据做决定，按项目的规定处理
        }

        if (choice != used) {                  // 只在换了来源时打印。两个写入者的 cycle 各自计数，不能互相比较
            std::printf("%5d ms  source %d -> %d", i * 10, used, choice);
            if (state != nullptr) {
                std::printf("  cycle %u  value %.3f", state->head.cycle, state->fast.value[0]);
            }
            std::printf("\n");
            std::fflush(stdout);
            used = choice;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));   // 循环自己的周期
    }
    std::printf("messages missing: main %llu times, standby %llu times; messages of other senders: %llu\n",
                static_cast<unsigned long long>(device.gaps(MAIN)), static_cast<unsigned long long>(device.gaps(STANDBY)),
                static_cast<unsigned long long>(device.others()));
    return 0;
}
