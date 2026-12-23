// 事件 Topic 的发送方：每秒发三条事件，共 5 秒。先启动 event_reader，再启动本程序。
#include "device_state.h"

#include <chrono>
#include <cstdio>
#include <thread>

int main() {
    bus::EventWriter events("local://device1/event", 5);                    // 5：本程序的发送方编号
    if (!events.ok()) {
        std::fprintf(stderr, "cannot open the topic, see the log\n");
        return 1;
    }
    int sent = 0;
    for (int i = 0; i < 5; ++i) {
        sent += events.send(EVENT_FAULT, bus::Level::Error, FaultEvent{0x30, 0});   // 带参数
        sent += events.send(0x0101, bus::Level::Warning);                           // 不带参数
        sent += events.text(bus::Level::Info, "calibration done");                  // 一行文本
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    std::printf("sent %d events\n", sent);
    return 0;
}
