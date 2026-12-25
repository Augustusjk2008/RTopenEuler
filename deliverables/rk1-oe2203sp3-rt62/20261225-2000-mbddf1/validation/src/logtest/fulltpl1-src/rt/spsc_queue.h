// 无锁队列：一个线程放，另一个线程取。放和取都不等待、不分配内存，满了就返回 false。
// 实时线程要把数据交给普通线程处理（写文件、打印、上网）时用它。
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>

namespace rt {

template <class T, std::size_t N>
class SpscQueue {
    static_assert(std::is_trivially_copyable_v<T>, "T must be a plain struct");
    static_assert(N >= 2 && (N & (N - 1)) == 0, "N must be a power of two");

public:
    bool push(const T& item) {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        if (tail - head_.load(std::memory_order_acquire) == N) return false;
        items_[tail & (N - 1)] = item;
        tail_.store(tail + 1, std::memory_order_release);
        return true;
    }

    bool pop(T& item) {
        const std::size_t head = head_.load(std::memory_order_relaxed);
        if (head == tail_.load(std::memory_order_acquire)) return false;
        item = items_[head & (N - 1)];
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

private:
    std::array<T, N> items_{};
    alignas(64) std::atomic<std::size_t> head_{0};  // 两个下标各占一条缓存行，避免两个核互相拖慢
    alignas(64) std::atomic<std::size_t> tail_{0};
};

}  // namespace rt
