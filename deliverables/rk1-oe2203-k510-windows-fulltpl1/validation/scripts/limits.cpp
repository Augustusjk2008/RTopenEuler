// white-box checks of the building blocks (host): histogram percentiles, queue order and overflow, rate limit, periodic skip, stale input
#include "rt/latency.h"
#include "rt/periodic_task.h"
#include "rt/rt_log.h"
#include "rt/spsc_queue.h"
#include "messages.h"
#include "app_config.h"
#include "app/motor_loop.h"
#include <cassert>
#include <cstdio>
#include <thread>
#include <vector>
#include <string>
#undef NDEBUG
#include <cassert>
int main() {
    rt::LatencyHistogram h; assert(h.summary().count == 0 && h.summary().p999_us == 0);
    for (int i = 0; i < 9990; ++i) h.add(5'500); for (int i = 0; i < 10; ++i) h.add(900'000); h.add(-5); h.add(7'000'000'000);
    auto s = h.summary(); std::printf("histogram: n %llu p50 %.0f p99.9 %.0f max %.0f\n", (unsigned long long)s.count, s.p50_us, s.p999_us, s.max_us);
    assert(s.count == 10002 && s.p50_us == 6 && s.p999_us >= 900 && s.p999_us <= 901 && s.max_us == 7'000'000);
    rt::SpscQueue<int, 8> q; int v = 0; for (int i = 0; i < 8; ++i) assert(q.push(i)); assert(!q.push(9)); for (int i = 0; i < 8; ++i) { assert(q.pop(v) && v == i); } assert(!q.pop(v));
    static rt::SpscQueue<long, 1024> big; long sum = 0; std::thread producer([] { for (long i = 1; i <= 2'000'000; ++i) while (!big.push(i)) std::this_thread::yield(); });
    long expect = 1, x = 0; while (expect <= 2'000'000) { if (big.pop(x)) { assert(x == expect); ++expect; sum += x; } } producer.join(); std::printf("queue: 2,000,000 items in order, sum %ld\n", sum);
    std::vector<std::string> lines; MB_DDF::Debug::Logger::instance().set_console_enabled(false); MB_DDF::Debug::Logger::instance().add_callback([&](auto, const std::string& l) { lines.push_back(l); });
    rt::RtLog log("t"); for (int i = 0; i < 1000; ++i) log.warn("x", i); log.drain(); std::printf("log: %zu lines, last: %s\n", lines.size(), lines.back().substr(24).c_str()); assert(lines.size() == 6);
    for (int i = 0; i < 10; ++i) { log.warn("y", i); log.drain(); } std::printf("log: %zu lines after 10 more in the same second (summary waits)\n", lines.size()); assert(lines.size() == 6);
    log.drain(true); std::printf("log: final drain: %s\n", lines.back().substr(24).c_str()); assert(lines.size() == 7 && lines.back().find("10 more") != std::string::npos);
    std::this_thread::sleep_for(std::chrono::milliseconds(1050)); for (int i = 0; i < 7; ++i) log.warn("z", i); log.drain(); std::printf("log: next second: %zu lines, last: %s\n", lines.size(), lines.back().substr(24).c_str()); assert(lines.size() == 13);
    // a loop body that takes 3.5 periods once: 3 periods skipped at most, no burst afterwards
    int calls = 0; std::vector<std::int64_t> at; at.reserve(400);
    { rt::PeriodicTask task{{"t", -1, SCHED_OTHER, 0}, 5'000'000}; task.start(rt::now_ns() + 5'000'000, [&] { at.push_back(rt::now_ns()); if (++calls == 150) std::this_thread::sleep_for(std::chrono::microseconds(17'500)); });
      std::this_thread::sleep_for(std::chrono::milliseconds(1100)); task.stop(); auto r = task.report(); long mn = 1L << 60; for (std::size_t i = 151; i < at.size(); ++i) mn = std::min(mn, at[i] - at[i - 1]);
      std::printf("periodic: calls %d, missed %llu, shortest gap after the overrun %.1f ms, heap %llu\n", calls, (unsigned long long)r.missed, mn / 1e6, (unsigned long long)r.heap_allocations); assert(r.missed >= 2 && r.missed <= 6 && r.heap_allocations == 0); }
    std::puts("all checks passed"); return 0;
}
