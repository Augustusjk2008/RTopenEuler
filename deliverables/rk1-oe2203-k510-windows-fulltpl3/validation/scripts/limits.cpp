// white-box checks of the building blocks (host): histogram percentiles, periodic skip, and what rt-control writes when its input goes stale
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include "app/hardware.h"
#include "app_config.h"
#include "messages.h"
#include "rt/clock.h"
#include "rt/latency.h"
#include "rt/periodic_task.h"
#define private public  // only for MotorLoop: its publishers, stale_count_, control()
#include "app/motor_loop.h"
#undef private
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#undef NDEBUG
#include <cassert>
static void ms(int n) { std::this_thread::sleep_for(std::chrono::milliseconds(n)); }
int main() {
    rt::LatencyHistogram h; assert(h.summary().count == 0 && h.summary().p999_us == 0);
    for (int i = 0; i < 9990; ++i) h.add(5'500);
    for (int i = 0; i < 10; ++i) h.add(900'000);
    h.add(-5); h.add(7'000'000'000);
    const auto s = h.summary(); std::printf("histogram: n %llu p50 %.0f p99.9 %.0f max %.0f\n", (unsigned long long)s.count, s.p50_us, s.p999_us, s.max_us);
    assert(s.count == 10002 && s.p50_us == 6 && s.p999_us >= 900 && s.p999_us <= 901 && s.max_us == 7'000'000);

    // a loop body that takes 3.5 periods once: the missed periods are skipped, no burst afterwards
    int calls = 0; std::vector<std::int64_t> at; at.reserve(400);
    { rt::PeriodicTask task{{"t", -1, SCHED_OTHER, 0}, 5'000'000};
      task.start(rt::now_ns() + 5'000'000, [&] { at.push_back(rt::now_ns()); if (++calls == 150) std::this_thread::sleep_for(std::chrono::microseconds(17'500)); });
      ms(1100); task.stop(); const auto r = task.report();
      std::int64_t gap = INT64_MAX; for (std::size_t i = 151; i < at.size(); ++i) gap = std::min(gap, at[i] - at[i - 1]);
      std::printf("periodic: calls %d, missed %llu, shortest gap after the overrun %.1f ms, heap %llu\n", calls, (unsigned long long)r.missed, gap / 1e6, (unsigned long long)r.heap_allocations);
      assert(r.missed >= 2 && r.missed <= 6 && r.heap_allocations == 0); }

    // MotorLoop::control(), called here 1000 times a second; the samples come from here too, in bursts of 20 ms with pauses of 20 ms
    setenv("MB_DDF_SHM_NAME", "/APPTPL_LIMITS", 1);
    auto& log = MB_DDF::Debug::Logger::instance(); log.set_console_enabled(false);
    auto& dds = MB_DDF::DDS::DDSCore::instance(); assert(dds.initialize());
    std::vector<std::string> lines; std::mutex m;
    log.add_callback([&](auto level, const std::string& l) { if (level >= MB_DDF::Debug::LogLevel::WARN) { std::lock_guard<std::mutex> g(m); lines.push_back(l); } });
    {
        app::MotorLoop loop;
        loop.sensor_sub_ = dds.create_reader_after_current_sequence(cfg::kTopicSensor);
        loop.setpoint_sub_ = dds.create_reader_after_current_sequence(cfg::kTopicSetpoint);
        loop.sensor_pub_ = dds.create_publisher(cfg::kTopicSensor);
        loop.actuator_pub_ = dds.create_publisher(cfg::kTopicActuator);
        for (int i = 0; i < 100; ++i) { loop.control(); }
        assert(lines.empty() && loop.stale_count_ == 0);  // no sample yet: no output, no line
        const std::int64_t t0 = rt::now_ns();
        for (int i = 0; rt::now_ns() - t0 < 3'500'000'000; ++i) { if (i / 20 % 2 == 0) loop.sample(); loop.control(); ms(1); }
        const auto many = lines.size(); std::printf("stale input: %u times in 3.5 s, %zu lines, last: %s\n", loop.stale_count_, many, lines.back().substr(24).c_str());
        assert(loop.stale_count_ > 40 && many == 4);
        for (int i = 0; i < 1500; ++i) { loop.control(); ms(1); }  // stays stale: no further line, output 0
        assert(lines.size() <= many + 1); const auto held = lines.size(); std::printf("stale for 1.5 s without a break: %zu more line(s)\n", held - many);
        loop.sample(); loop.control(); ms(1050); loop.control();
        std::printf("recovered, stale again after more than a second: %zu more line(s): %s\n", lines.size() - held, lines.back().substr(24).c_str());
        assert(lines.size() == held + 1);
    }
    log.clear_callbacks(); dds.shutdown(); std::puts("all checks passed"); return 0;
}
