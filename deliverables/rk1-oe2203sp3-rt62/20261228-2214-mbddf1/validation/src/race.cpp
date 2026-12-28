// A reader that cannot keep up with a writer that never pauses. race INI stall|slow
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <thread>
using clk = std::chrono::steady_clock;
static void spin(double us) { const auto e = clk::now() + std::chrono::nanoseconds(long(us * 1000)); while (clk::now() < e) {} }
int main(int, char** v) {
    MB_DDF::Debug::Logger::instance().set_level(MB_DDF::Debug::LogLevel::ERROR);
    auto& core = MB_DDF::DDS::DDSCore::instance(); if (!core.initialize_from_file(v[1])) return 2;
    const bool stall = std::string(v[2]) == "stall"; unsigned char in[4112];
    auto pub = core.create_publisher("local://p0/c"); auto sub = core.create_subscriber("local://p0/c");
    std::atomic<bool> stop{false}; std::atomic<uint64_t> sent{0};
    std::thread w([&] { unsigned char o[1100] = {}; std::mt19937 q(2); uint64_t k = 0; while (!stop) { ++k; std::memcpy(o, &k, 8); pub->publish(o, q() % 100 == 0 ? 1040 : 16 + 8 * (q() % 8)); sent = k; } });
    unsigned long polls = 0, zero = 0, got = 0, laps = 0; unsigned order = 0, run = 0, worst = 0; uint64_t last = 0; double slow = 0;
    const auto end = clk::now() + std::chrono::seconds(3);
    while (clk::now() < end) {
        if (stall && polls % 3000 == 2999) spin(12000);
        const uint64_t before = sent; const auto a = clk::now(); const size_t s = sub->poll(in, sizeof in, false);
        slow = std::max(slow, std::chrono::duration<double, std::micro>(clk::now() - a).count()); ++polls;
        if (s) { uint64_t x; std::memcpy(&x, in, 8); order += x <= last; laps += x > last + 1; last = x; ++got; run = 0; if (!stall) spin(3); }
        else if (before > last) { ++zero; worst = std::max(worst, ++run); }
    }
    stop = true; w.join();
    std::printf("%-5s sent %8lu, read %7lu, times overrun %6lu, poll() 0 with messages unread %6lu (longest row %4u), slowest poll() %4.0f us, out of order %u\n", v[2], (unsigned long)sent.load(), got, laps, zero, worst, slow, order);
}
