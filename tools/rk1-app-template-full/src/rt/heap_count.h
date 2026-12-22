// 统计本线程做过多少次 C++ 堆分配（new、std::string、std::vector 增长、std::make_shared 等）。
// 实时循环里应该是 0：分配要抢锁，还可能向内核要内存，耗时没有上限。PeriodicTask 会自动检查并在报告中列出。
#pragma once

#include <cstdint>

namespace rt {

std::uint64_t heap_allocations();

}  // namespace rt
