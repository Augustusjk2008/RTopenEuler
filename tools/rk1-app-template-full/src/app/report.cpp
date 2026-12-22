#include "app/report.h"

#include "MB_DDF/DDS/Crc32.h"
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include "MB_DDF/Debug/LoggerExtensions.h"
#include "MB_DDF/Timer/ChronoHelper.h"
#include "MB_DDF/Tools/Version.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace app {
namespace {

void print_loop(const rt::LoopReport& r) {
    char line[200];
    std::snprintf(line, sizeof line, "%-13s %3d  %4d %9llu %7llu | %6.0f %6.0f %7.0f | %6.0f %7.0f | %5llu %6llu %7llu", r.plan.name,
                  r.plan.cpu, r.plan.priority, static_cast<unsigned long long>(r.cycles), static_cast<unsigned long long>(r.missed),
                  r.wakeup.p50_us, r.wakeup.p999_us, r.wakeup.max_us, r.body.p999_us, r.body.max_us,
                  static_cast<unsigned long long>(r.heap_allocations), static_cast<unsigned long long>(r.page_faults),
                  static_cast<unsigned long long>(r.preemptions));
    LOG_INFO << line;
}

void print_latency(const char* name, const rt::LatencyHistogram::Summary& s) {
    char line[160];
    std::snprintf(line, sizeof line, "%-34s %9llu samples  p50 %.0f  p99.9 %.0f  max %.0f us", name,
                  static_cast<unsigned long long>(s.count), s.p50_us, s.p999_us, s.max_us);
    LOG_INFO << line;
}

void explain(const rt::LoopReport& r) {
    if (r.missed > 0) LOG_WARN << r.plan.name << " missed " << r.missed << " periods: its loop body or a thread above its priority takes too long";
    if (r.heap_allocations > 0) LOG_WARN << r.plan.name << " allocated heap memory in its loop: look for std::string, std::vector growth, new";
    if (r.page_faults > 0) LOG_WARN << r.plan.name << " had page faults in its loop: is memory locked (mlockall, run as root)?";
}

}  // namespace

void print_self_check() {
    using namespace MB_DDF;
    LOG_BOX("RK1 application template: DDS + real-time threads");
    char layout[16];
    std::snprintf(layout, sizeof layout, "0x%x", static_cast<unsigned>(DDS::DDSCore::VERSION));
    LOG_INFO << "MB_DDF " << std::string(get_version()) << ", shared memory layout " << layout << ", checksums by "
             << DDS::crc32_implementation_name(DDS::crc32_implementation());

    // ChronoHelper 量一段代码的平均耗时：重复执行若干次，返回毫秒
    const std::vector<std::uint8_t> block(1024, 0x5A);
    volatile std::uint32_t sink = 0;
    const auto measure = [&](DDS::Crc32Implementation implementation) {
        return 1000.0 * Timer::ChronoHelper::timingAverageReturn(
                            1000, [&] { sink = DDS::crc32_reflected_with(implementation, block.data(), block.size()); });
    };
    if (DDS::crc32_hardware_available()) {
        LOG_INFO << "CRC-32 of 1 KiB: " << measure(DDS::Crc32Implementation::Hardware) << " us with CPU instructions, "
                 << measure(DDS::Crc32Implementation::Table) << " us with the lookup table";
    }
}

void print_report(const MotorLoop::Report& report) {
    LOG_DISABLE_TIMESTAMP();  // 表格各行不带时间，对得齐
    LOG_SEPARATOR();
    LOG_INFO << "Real-time report. Times in us; heap allocations, page faults and missed periods should be 0.";
    LOG_INFO << "thread        CPU  prio    cycles  missed | wake-up latency       | loop body      |  heap  page   pre-";
    LOG_INFO << "                                          |   p50  p99.9     max  | p99.9     max  | alloc faults  empted";
    print_loop(report.sensor);
    print_loop(report.control);
    print_latency("publish -> actuator callback", report.callback);
    print_latency("sensor sample -> actuator write", report.end_to_end);
    explain(report.sensor);
    explain(report.control);
    if (report.callback_heap_allocations > 0) LOG_WARN << "the actuator callback allocated heap memory";
    if (report.bad_messages > 0) LOG_WARN << report.bad_messages << " actuator commands had an unexpected size";
    LOG_SEPARATOR();
    LOG_ENABLE_TIMESTAMP();
}

}  // namespace app
