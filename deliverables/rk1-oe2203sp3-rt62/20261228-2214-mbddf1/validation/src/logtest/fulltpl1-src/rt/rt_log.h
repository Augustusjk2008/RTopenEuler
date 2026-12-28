// 实时线程写日志。
//
// LOG_INFO 等宏要抢一把全进程共用的锁、格式化字符串、写终端和文件，实时线程不能直接用。
// RtLog 只把一条定长记录放进无锁队列；主循环定期调用 drain()，由普通线程交给 MB_DDF 的 Logger 输出。
// 每个实时线程用自己的一个 RtLog（队列只允许一个线程放）。
//
// 每个 RtLog 每秒最多收 5 条，多出来的只计数，被略去的条数最多每秒报告一次：
// 故障每毫秒出现一次时，也不会把日志文件塞满。
#pragma once

#include "MB_DDF/Debug/Logger.h"
#include "rt/clock.h"
#include "rt/spsc_queue.h"

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace rt {

class RtLog {
public:
    explicit RtLog(const char* source) : source_(source) {}

    // 实时线程调用。text 必须是字符串常量，队列里只存它的地址；value 可省略。
    template <std::size_t N>
    void info(const char (&text)[N], double value = kNoValue) { put(MB_DDF::Debug::LogLevel::INFO, text, value); }
    template <std::size_t N>
    void warn(const char (&text)[N], double value = kNoValue) { put(MB_DDF::Debug::LogLevel::WARN, text, value); }
    template <std::size_t N>
    void error(const char (&text)[N], double value = kNoValue) { put(MB_DDF::Debug::LogLevel::ERROR, text, value); }

    // 普通线程调用：输出队列里的全部记录。final 为 true 表示实时线程已经停止，这是最后一次，
    // 还没报告的略去条数也一并报告。
    void drain(bool final = false) {
        Entry e;
        while (queue_.pop(e)) {
            if (std::isnan(e.value)) {
                MB_DDF_LOG_STREAM(e.level) << source_ << ": " << e.text;
            } else {
                MB_DDF_LOG_STREAM(e.level) << source_ << ": " << e.text << ' ' << e.value;
            }
        }
        const std::int64_t now = now_ns();
        if (!final && now < next_report_ns_) return;
        if (const auto lost = lost_.exchange(0, std::memory_order_relaxed)) {
            LOG_WARN << source_ << ": " << lost << " more log entries suppressed";
            next_report_ns_ = now + 1'000'000'000;
        }
    }

private:
    static constexpr double kNoValue = std::numeric_limits<double>::quiet_NaN();
    struct Entry {
        MB_DDF::Debug::LogLevel level;
        const char* text;
        double value;
    };

    static constexpr int kMaxPerSecond = 5;

    void put(MB_DDF::Debug::LogLevel level, const char* text, double value) {
        const std::int64_t now = now_ns();
        if (now >= window_end_ns_) {
            window_end_ns_ = now + 1'000'000'000;
            in_window_ = 0;
        }
        if (++in_window_ > kMaxPerSecond || !queue_.push(Entry{level, text, value})) lost_.fetch_add(1, std::memory_order_relaxed);
    }

    const char* source_;
    std::int64_t next_report_ns_{0};  // 只由调用 drain() 的线程使用
    std::int64_t window_end_ns_{0};   // 这两项只由放日志的实时线程使用
    int in_window_{0};
    SpscQueue<Entry, 64> queue_;
    std::atomic<std::uint32_t> lost_{0};
};

}  // namespace rt
