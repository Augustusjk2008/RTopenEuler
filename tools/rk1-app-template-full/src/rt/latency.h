// 延迟统计：1 us 一格的直方图。大小固定、不分配内存、不加锁：一个线程写，其他线程随时可以读。
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace rt {

class LatencyHistogram {
public:
    struct Summary {
        std::uint64_t count{0};
        double p50_us{0};
        double p999_us{0};  // 99.9% 的样本不超过它
        double max_us{0};
    };

    void add(std::int64_t ns) {
        ns = std::max<std::int64_t>(ns, 0);
        auto& bin = bins_[std::min<std::size_t>(static_cast<std::size_t>(ns / 1000), kBins - 1)];
        // 只有一个线程写，读出加一再写回就够了，不需要更慢的原子加法。
        bin.store(bin.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        if (ns > max_ns_.load(std::memory_order_relaxed)) max_ns_.store(ns, std::memory_order_relaxed);
    }

    Summary summary() const {
        Summary s;
        for (const auto& bin : bins_) s.count += bin.load(std::memory_order_relaxed);
        s.max_us = static_cast<double>(max_ns_.load(std::memory_order_relaxed)) / 1000.0;
        s.p50_us = percentile(s.count, 0.5, s.max_us);
        s.p999_us = percentile(s.count, 0.999, s.max_us);
        return s;
    }

private:
    static constexpr std::size_t kBins = 2048;  // 0–2047 us；更长的都进最后一格，最大值另记

    double percentile(std::uint64_t count, double fraction, double max_us) const {
        const auto wanted = static_cast<std::uint64_t>(static_cast<double>(count) * fraction);
        std::uint64_t seen = 0;
        for (std::size_t i = 0; i < kBins - 1; ++i) {
            seen += bins_[i].load(std::memory_order_relaxed);
            if (seen > wanted) return std::min(static_cast<double>(i + 1), max_us);
        }
        return max_us;
    }

    std::array<std::atomic<std::uint64_t>, kBins> bins_{};
    std::atomic<std::int64_t> max_ns_{0};
};

}  // namespace rt
