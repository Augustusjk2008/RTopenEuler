// 事件 Topic 的读取者，先后演示两种读法，各 3 秒：非阻塞的 next()，阻塞的 wait()。
// 先启动本程序，再启动 event_writer：默认只读创建之后的新事件。
#include "device_state.h"

#include <chrono>
#include <cstdio>
#include <thread>

static void show(const char* call, const bus::Event& event) {
    std::printf("%s  source %u level %u ", call, event.source, static_cast<unsigned>(event.level));
    FaultEvent fault;
    if (event.is_text) {
        std::printf("text \"%.*s\"\n", static_cast<int>(event.text().size()), event.text().data());
    } else if (event.number == EVENT_FAULT && event.get(fault)) {
        std::printf("fault 0x%x\n", fault.fault_bits);
    } else {
        std::printf("event 0x%04x, %zu bytes\n", event.number, event.size);
    }
}

int main() {
    bus::EventReader events("local://device1/event");
    if (!events.ok()) {                        // 先检查：Topic 没有打开时 wait() 不等待，和 next() 一样立即返回 false
        std::fprintf(stderr, "cannot open the topic, see the log\n");
        return 1;
    }
    bus::Event event;
    int received = 0;

    // 非阻塞：有事件就取出一条，没有就立即返回 false。用在有自己周期的循环里（例如控制环），每个周期取到没有为止。
    for (int i = 0; i < 30; ++i) {
        while (events.next(event)) {
            show("next()", event);
            ++received;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));   // 循环自己的周期
    }

    // 阻塞：没有事件时线程睡眠，事件一到就返回 true，最多等 500 ms。用在只处理事件的线程里，不需要自己的周期。
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < end) {
        if (events.wait(event, 500)) {
            show("wait()", event);
            ++received;
        } else {
            std::printf("wait()  no event within 500 ms\n");           // 等待的线程可以在这里检查程序是否该退出
        }
    }
    std::printf("received %d events, lost %llu\n", received, static_cast<unsigned long long>(events.lost()));
    return 0;
}
