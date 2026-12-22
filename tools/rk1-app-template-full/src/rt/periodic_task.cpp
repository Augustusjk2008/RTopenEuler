#include "rt/periodic_task.h"

#include "rt/clock.h"
#include "rt/heap_count.h"

#include <cerrno>
#include <ctime>
#include <sys/resource.h>
#include <utility>

namespace rt {
namespace {

void sleep_until(std::int64_t t_ns) {
    timespec t{};
    t.tv_sec = t_ns / 1'000'000'000;
    t.tv_nsec = t_ns % 1'000'000'000;
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, nullptr) == EINTR) {
    }
}

}  // namespace

bool PeriodicTask::start(std::int64_t first_ns, std::function<void()> step) {
    first_ns_ = first_ns;
    step_ = std::move(step);
    return thread_.start(plan_, [this] { loop(); });
}

void PeriodicTask::stop() {
    stop_.store(true, std::memory_order_relaxed);
    thread_.join();
}

void PeriodicTask::loop() {
    std::int64_t next = first_ns_;
    std::uint64_t heap_base = 0;
    rusage usage_base{};
    for (std::uint64_t cycle = 0; !stop_.load(std::memory_order_relaxed); ++cycle) {
        const bool counted = cycle >= kWarmupCycles;
        // 上一周期超时太多、或者在调试器里停过：已经整个过去的周期直接跳过并计数，不连续补跑。
        const std::int64_t behind = now_ns() - next;
        if (behind >= period_ns_) {
            const std::int64_t skipped = behind / period_ns_;
            next += skipped * period_ns_;
            if (counted) missed_.fetch_add(static_cast<std::uint64_t>(skipped), std::memory_order_relaxed);
        }
        if (cycle == kWarmupCycles) {
            getrusage(RUSAGE_THREAD, &usage_base);
            heap_base = heap_allocations();
        }

        sleep_until(next);
        const std::int64_t begin = now_ns();
        step_();
        const std::int64_t end = now_ns();

        if (counted) {
            wakeup_.add(begin - next);
            body_.add(end - begin);
            heap_.store(heap_allocations() - heap_base, std::memory_order_relaxed);
        }
        heartbeat_.fetch_add(1, std::memory_order_relaxed);
        next += period_ns_;
    }
    rusage usage{};
    getrusage(RUSAGE_THREAD, &usage);
    page_faults_.store(static_cast<std::uint64_t>(usage.ru_minflt - usage_base.ru_minflt + usage.ru_majflt - usage_base.ru_majflt),
                       std::memory_order_relaxed);
    preemptions_.store(static_cast<std::uint64_t>(usage.ru_nivcsw - usage_base.ru_nivcsw), std::memory_order_relaxed);
}

LoopReport PeriodicTask::report() const {
    LoopReport r{};
    r.plan = plan_;
    r.wakeup = wakeup_.summary();
    r.body = body_.summary();
    r.cycles = r.wakeup.count;
    r.missed = missed_.load(std::memory_order_relaxed);
    r.heap_allocations = heap_.load(std::memory_order_relaxed);
    r.page_faults = page_faults_.load(std::memory_order_relaxed);
    r.preemptions = preemptions_.load(std::memory_order_relaxed);
    return r;
}

}  // namespace rt
