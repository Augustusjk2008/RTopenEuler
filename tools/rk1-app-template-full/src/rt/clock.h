// 单调时钟，单位 ns。MB_DDF 的消息时间戳和 clock_nanosleep 用的是同一个时钟，可以直接相减。
#pragma once

#include <cstdint>
#include <ctime>

namespace rt {

inline std::int64_t now_ns() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return std::int64_t{t.tv_sec} * 1'000'000'000 + t.tv_nsec;
}

}  // namespace rt
