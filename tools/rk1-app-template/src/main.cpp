// RK1 application: replace this file, or add more .c/.cpp files under src/.
// The board's C++ library is libstdc++ 10 (GCC 10): C++20 language features work, but a few
// library parts added in GCC 11 are missing (std::bit_cast, <latch>, <barrier>, <semaphore>,
// <source_location>, <format>); the compiler reports them as errors, nothing fails on the board.
#include <cstdio>
#include <numeric>
#include <span>
#include <thread>
#include <vector>

// MB_DDF: switch it on in config/user-libraries.cmake with set(RK1_USE_MB_DDF ON). That adds MB_DDF's
// headers and library and defines RK1_MB_DDF_ENABLED for this code; a #define in the code is not enough.
#if defined(RK1_USE_MB_DDF) && !defined(RK1_MB_DDF_ENABLED)
#error "To use MB_DDF, write set(RK1_USE_MB_DDF ON) in config/user-libraries.cmake and remove the #define RK1_USE_MB_DDF"
#endif

#ifdef RK1_MB_DDF_ENABLED
#include "MB_DDF/DDS/DDSCore.h"

#include <atomic>
#include <chrono>
#include <string>
#include <unistd.h>

// MB_DDF self-check in one process: a subscriber first, then three messages. A topic keeps the
// messages of earlier runs in shared memory, so only messages carrying this process's id count.
static bool mb_ddf_selfcheck() {
    auto& dds = MB_DDF::DDS::DDSCore::instance();
    if (!dds.initialize()) {
        std::fprintf(stderr, "MB_DDF: DDSCore::initialize failed\n");
        return false;
    }
    std::atomic<int> received{0};
    const std::string tag = "pid " + std::to_string(::getpid()) + " message ";
    auto sub = dds.create_subscriber("app://selfcheck", true, [&received, &tag](const void* data, size_t size, uint64_t) {
        const std::string text(static_cast<const char*>(data), size);
        if (text.compare(0, tag.size(), tag) == 0) ++received;
    });
    auto pub = dds.create_publisher("app://selfcheck");
    for (int i = 0; pub && i < 3; ++i) {
        const std::string text = tag + std::to_string(i);
        pub->publish(text.data(), text.size());
    }
    for (int i = 0; i < 50 && received < 3; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    std::printf("MB_DDF: %d of 3 messages received\n", received.load());
    dds.shutdown();
    return received >= 3;
}
#endif

static int sum(std::span<const int> values) { return std::accumulate(values.begin(), values.end(), 0); }

int main(int argc, char** argv) {
    const std::vector<int> numbers{1, 2, 3, 4};
    int total = 0;
    std::jthread worker([&] { total = sum(numbers); });
    worker.join();
    std::printf("RK1 app: C++20 OK, sum %d, %d argument(s)\n", total, argc - 1);
    for (int i = 1; i < argc; ++i) std::printf("  argument %d: %s\n", i, argv[i]);
#ifdef RK1_MB_DDF_ENABLED
    if (!mb_ddf_selfcheck()) return 1;
#endif
    return 0;
}
