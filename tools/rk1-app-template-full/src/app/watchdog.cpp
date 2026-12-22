#include "app/watchdog.h"

#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <thread>
#include <unistd.h>
#include <utility>

namespace app {
namespace {

constexpr auto kInterval = std::chrono::milliseconds(50);
constexpr int kStuckChecks = 40;      // 2 秒
constexpr int kShutdownChecks = 200;  // 10 秒

// 显示原因并结束进程。终端可能正堵着，别的线程停在那里，还拿着 stderr 的锁：所以不用 LOG_* 和 fprintf，
// 直接写文件描述符，写不进去也不等。
[[noreturn]] void end_program(int exit_code, const std::string& reason) {
    const std::string line = "[watchdog] " + reason + "\n";
    const int flags = fcntl(STDERR_FILENO, F_GETFL);
    fcntl(STDERR_FILENO, F_SETFL, flags | O_NONBLOCK);
    [[maybe_unused]] const ssize_t written = write(STDERR_FILENO, line.data(), line.size());
    fcntl(STDERR_FILENO, F_SETFL, flags);  // 终端是与 shell 共用的，要改回去
    std::_Exit(exit_code);
}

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
            end_program(4, "the program did not stop within 10 s, ending it");
        }
        std::string stuck;
        for (Item& item : items_) {
            const std::uint64_t now = item.counter();
            item.unchanged = now == item.last ? item.unchanged + 1 : 0;
            item.last = now;
            if (item.unchanged >= kStuckChecks) stuck += std::string(stuck.empty() ? "" : ", ") + item.name;
        }
        if (stuck.empty()) continue;
        // 有线程卡住，正常的停止步骤走不下去，只能直接结束进程
        end_program(3, "no progress for 2 s: " + stuck +
                           ". The thread hangs (device access, a lock, an endless loop), or another real-time thread "
                           "occupies its CPU. Ending the program.");
    }
}

}  // namespace app
