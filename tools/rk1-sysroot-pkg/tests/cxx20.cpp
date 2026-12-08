// C++20 with the board's C++ library (libstdc++ 10): span, jthread, concepts, ranges.
#include <concepts>
#include <cstdio>
#include <numeric>
#include <ranges>
#include <span>
#include <thread>
#include <vector>

template <std::integral T>
static T sum(std::span<const T> values) { return std::accumulate(values.begin(), values.end(), T{}); }

int main() {
    std::vector<int> v{1, 2, 3, 4, 5, 6};
    int total = 0;
    std::jthread worker([&] { total = sum<int>(v); });
    worker.join();
    int even = 0;
    for (int x : v | std::views::filter([](int n) { return n % 2 == 0; })) even += x;
    std::printf("RK1 C++20: sum %d, even %d\n", total, even);
    return total == 21 && even == 12 ? 0 : 1;
}
