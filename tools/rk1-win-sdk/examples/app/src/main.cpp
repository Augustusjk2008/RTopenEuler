// Application skeleton: replace this file, or add more .c/.cpp files next to it.
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <span>
#include <thread>

// The board's C++ library (libstdc++ from GCC 10) has no std::bit_cast; the compiler's
// built-in does the same.
template <class To, class From>
constexpr To bit_cast(const From& from) noexcept { return __builtin_bit_cast(To, from); }

static int sum(std::span<const int> values) { return std::accumulate(values.begin(), values.end(), 0); }

int main() {
    const int numbers[] = {1, 2, 3, 4};
    int total = 0;
    std::jthread worker([&] { total = sum(numbers); });
    worker.join();
    std::printf("RK1 app: C++20 OK, sum %d, bits of 1.5f 0x%08x\n", total,
                static_cast<unsigned>(bit_cast<std::uint32_t>(1.5f)));
    return 0;
}
