// poll(latest=false) returns 0 while newer messages are unread: three situations. MB_DDF alone.
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <thread>
using clk = std::chrono::steady_clock;
static double us(clk::duration d) { return std::chrono::duration<double, std::micro>(d).count(); }
int main(int, char** v) {
    MB_DDF::Debug::Logger::instance().set_level(MB_DDF::Debug::LogLevel::ERROR);
    auto& core = MB_DDF::DDS::DDSCore::instance();
    if (!core.initialize_from_file(v[1])) return 2;
    unsigned char m[1100] = {}, in[4112]; std::mt19937 rnd(1);
    auto len = [&] { return size_t(rnd() % 100 == 0 ? 1040 : 16 + 8 * (rnd() % 8)); };
    {   // 1: overrun, writer pauses
        auto pub = core.create_publisher("local://p0/a"); auto sub = core.create_subscriber("local://p0/a");
        uint64_t n = 0, last = 0; unsigned early = 0, order = 0; const int R = 4000;
        for (int r = 0; r < R; ++r) {
            for (int i = 0, b = 600 + rnd() % 2500; i < b; ++i) { ++n; std::memcpy(m, &n, 8); pub->publish(m, len()); }
            while (sub->poll(in, sizeof in, false) > 0) { uint64_t x; std::memcpy(&x, in, 8); order += x <= last; last = x; }
            early += last != n; while (sub->poll(in, sizeof in, false) > 0) std::memcpy(&last, in, 8);
        }
        std::printf("1 overrun, writer paused:   0 too early after %u of %d overruns, out of order %u\n", early, R, order);
    }
    {   // 2: a new subscriber on a ring that has wrapped; it was never overrun
        auto pub = core.create_publisher("local://p0/b"); uint64_t n = 0; unsigned first0 = 0, early = 0; unsigned long skipped = 0; const int R = 4000;
        for (int r = 0; r < R; ++r) {
            for (int i = 0, b = 600 + rnd() % 2500; i < b; ++i) { ++n; std::memcpy(m, &n, 8); pub->publish(m, len()); }
            auto sub = core.create_subscriber("local://p0/b"); uint64_t last = 0;
            size_t s = sub->poll(in, sizeof in, false); first0 += s == 0;
            while (s > 0) { std::memcpy(&last, in, 8); s = sub->poll(in, sizeof in, false); }
            early += last != n; skipped += sub->skipped_messages();
        }
        std::printf("2 new subscriber:           very first poll() returned 0 for %u of %d, 0 too early for %u; skipped_messages() of a new subscriber on average %.1f\n", first0, R, early, double(skipped) / R);
    }
    {   // 3: writer that never pauses, slower reader
        auto pub = core.create_publisher("local://p0/c"); auto sub = core.create_subscriber("local://p0/c");
        std::atomic<bool> stop{false}; std::atomic<uint64_t> sent{0};
        std::thread w([&] { unsigned char o[1100] = {}; std::mt19937 q(2); uint64_t k = 0; while (!stop) { ++k; std::memcpy(o, &k, 8); pub->publish(o, q() % 100 == 0 ? 1040 : 16 + 8 * (q() % 8)); sent = k; } });
        unsigned long polls = 0, zero = 0, got = 0; unsigned order = 0, run = 0, worst = 0; uint64_t last = 0; const auto end = clk::now() + std::chrono::seconds(4); double slow = 0;
        while (clk::now() < end) {
            const uint64_t before = sent; const auto a = clk::now(); const size_t s = sub->poll(in, sizeof in, false); slow = std::max(slow, us(clk::now() - a)); ++polls;
            if (s) { uint64_t x; std::memcpy(&x, in, 8); order += x <= last; last = x; ++got; run = 0; } else if (before > last) { ++zero; worst = std::max(worst, ++run); }
        }
        stop = true; w.join();
        std::printf("3 writer never pauses:      sent %lu, read %lu, poll() 0 with messages unread %lu of %lu, longest row of them %u, slowest poll() %.0f us, out of order %u\n", (unsigned long)sent.load(), got, zero, polls, worst, slow, order);
    }
}
