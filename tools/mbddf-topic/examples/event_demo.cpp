// 事件 Topic：event_demo read 先启动并等待事件；event_demo send 发三条事件。
#include "device_state.h"

#include <cstdio>
#include <cstring>

int main(int argc, char** argv) {
    const bool send = argc > 1 && std::strcmp(argv[1], "send") == 0;
    const bool read = argc > 1 && std::strcmp(argv[1], "read") == 0;
    if (send) {
        bus::EventWriter events("local://device1/event", 5);
        if (!events.ok()) {
            return 1;
        }
        events.send(EVENT_FAULT, bus::Level::Error, FaultEvent{0x30, 0});   // 带参数
        events.send(0x0101, bus::Level::Warning);                           // 不带参数
        events.text(bus::Level::Info, "calibration done");                  // 一行文本
        return 0;
    }
    if (read) {
        bus::EventReader events("local://device1/event");   // 只读创建之后的新事件
        if (!events.ok()) {
            return 1;
        }
        bus::Event event;
        for (int received = 0; received < 3 && events.wait(event, 10000); ++received) {
            FaultEvent fault;
            if (event.is_text) {
                std::printf("source %u level %u text \"%.*s\"\n", event.source, static_cast<unsigned>(event.level),
                            static_cast<int>(event.text().size()), event.text().data());
            } else if (event.number == EVENT_FAULT && event.get(fault)) {
                std::printf("source %u level %u fault 0x%x\n", event.source, static_cast<unsigned>(event.level),
                            fault.fault_bits);
            } else {
                std::printf("source %u level %u event 0x%04x, %zu bytes\n", event.source,
                            static_cast<unsigned>(event.level), event.number, event.size);
            }
        }
        return 0;
    }
    std::fprintf(stderr, "usage: event_demo send | read\n");
    return 2;
}
