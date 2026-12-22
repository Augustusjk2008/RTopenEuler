#include "rt/heap_count.h"

#include <cstdlib>
#include <new>

namespace {
thread_local std::uint64_t t_allocations = 0;
}

namespace rt {
std::uint64_t heap_allocations() { return t_allocations; }
}  // namespace rt

// 替换全局 operator new，只多做一次计数。库（包括 libMB_DDF）里的 new 也会走到这里。
void* operator new(std::size_t size) {
    ++t_allocations;
    if (void* p = std::malloc(size != 0 ? size : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
