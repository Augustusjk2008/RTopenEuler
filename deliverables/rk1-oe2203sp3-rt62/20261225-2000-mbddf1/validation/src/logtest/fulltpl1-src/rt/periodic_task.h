// 周期任务：一个线程按绝对时刻循环执行 step()，并统计这个循环的实时性。
//
//   rt::PeriodicTask task{cfg::kSensorThread, cfg::kPeriodNs};
//   task.start(first_ns, [] { ... });   // 从 first_ns 开始，每周期调用一次
//   ...
//   task.stop();
//
// 用 clock_nanosleep 睡到绝对时刻：误差不累积；实时线程这样睡，由硬中断直接唤醒，是本系统上最准的一种定时。
#pragma once

#include "rt/latency.h"
#include "rt/thread.h"

#include <atomic>
#include <cstdint>
#include <functional>

namespace rt {

struct LoopReport {
    ThreadPlan plan;
    std::uint64_t cycles;               // 执行过的周期数（不含开头的预热）
    std::uint64_t missed;               // 整个错过、被跳过的周期数
    LatencyHistogram::Summary wakeup;   // 醒来比计划晚多少
    LatencyHistogram::Summary body;     // step() 执行多久
    std::uint64_t heap_allocations;     // 循环中的堆分配次数，应为 0
    std::uint64_t page_faults;          // 循环中的缺页次数，应为 0（停止后才有值）
    std::uint64_t preemptions;          // 被更高优先级线程抢占的次数（停止后才有值）
};

class PeriodicTask {
public:
    PeriodicTask(const ThreadPlan& plan, std::int64_t period_ns) : plan_(plan), period_ns_(period_ns) {}
    ~PeriodicTask() { stop(); }

    bool start(std::int64_t first_ns, std::function<void()> step);  // 一个对象只启动一次
    void stop();                                                    // 当前周期结束后退出循环，等线程结束

    LoopReport report() const;  // 运行中也可以从其他线程调用
    std::uint64_t heartbeat() const { return heartbeat_.load(std::memory_order_relaxed); }  // 每周期加一

private:
    void loop();

    static constexpr std::uint64_t kWarmupCycles = 100;  // 开头的周期要填缓存，不计入统计

    const ThreadPlan plan_;
    const std::int64_t period_ns_;
    std::int64_t first_ns_{0};
    std::function<void()> step_;
    Thread thread_;
    std::atomic<bool> stop_{false};

    // 以下由循环线程写，其他线程读
    std::atomic<std::uint64_t> heartbeat_{0};
    std::atomic<std::uint64_t> missed_{0};
    std::atomic<std::uint64_t> heap_{0};
    std::atomic<std::uint64_t> page_faults_{0};
    std::atomic<std::uint64_t> preemptions_{0};
    LatencyHistogram wakeup_;
    LatencyHistogram body_;
};

}  // namespace rt
