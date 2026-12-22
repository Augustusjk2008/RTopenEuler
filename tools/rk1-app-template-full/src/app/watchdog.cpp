#include "app/watchdog.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <utility>

namespace app {
namespace {

constexpr auto kInterval = std::chrono::milliseconds(50);
constexpr int kStuckChecks = 40;      // 2 秒
constexpr int kShutdownChecks = 200;  // 10 秒

}  // namespace

Watchdog::~Watchdog() {
    stop_.store(true, std::memory_order_relaxed);
    thread_.join();
}

void Watchdog::watch(const char* name, std::function<std::uint64_t()> counter) {
    items_.push_back({name, std::move(counter), 0, 0});
}

bool Watchdog::start(const rt::ThreadPlan& plan) {
    return thread_.start(plan, [this] { run(); });
}

void Watchdog::begin_shutdown() { shutting_down_.store(true, std::memory_order_relaxed); }

void Watchdog::run() {
    int shutdown_checks = 0;
    while (!stop_.load(std::memory_order_relaxed)) {
        std::this_thread::sleep_for(kInterval);
        if (shutting_down_.load(std::memory_order_relaxed)) {
            if (++shutdown_checks < kShutdownChecks) continue;
            std::fprintf(stderr, "[watchdog] the program did not stop within 10 s, ending it\n");
            std::_Exit(4);
        }
        std::string stuck;
        for (Item& item : items_) {
            const std::uint64_t now = item.counter();
            item.unchanged = now == item.last ? item.unchanged + 1 : 0;
            item.last = now;
            if (item.unchanged >= kStuckChecks) stuck += std::string(stuck.empty() ? "" : ", ") + item.name;
        }
        if (stuck.empty()) continue;
        // 线程卡在库里，正常的停止步骤走不下去，只能直接结束进程
        std::fprintf(stderr,
                     "[watchdog] no progress for 2 s: %s. Probably blocked in publish() on a topic damaged by a killed program "
                     "(see app/startup.h). Stop every program on this board that uses MB_DDF, then start again.\n",
                     stuck.c_str());
        std::_Exit(3);
    }
}

}  // namespace app
