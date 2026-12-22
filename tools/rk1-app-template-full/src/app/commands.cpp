#include "app/commands.h"

#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Tools/SelfDescribingLogReader.h"
#include "app_config.h"
#include "messages.h"

#include <chrono>
#include <cstdio>
#include <thread>
#include <unistd.h>
#include <vector>

namespace app {
namespace {

void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

}  // namespace

int command_set(float angle_deg) {
    auto& dds = MB_DDF::DDS::DDSCore::instance();
    if (!dds.initialize()) return 1;
    const auto publisher = dds.create_publisher(cfg::kTopicSetpoint);
    const msg::Setpoint setpoint{angle_deg, getpid()};
    // publish_and_get_sequence 返回这条消息在 Topic 里的序列号，0 表示失败
    const std::uint64_t sequence = publisher ? publisher->publish_and_get_sequence(&setpoint, sizeof setpoint) : 0;
    if (sequence == 0) return 1;
    std::printf("%s #%llu: %.1f deg\n", cfg::kTopicSetpoint, static_cast<unsigned long long>(sequence), static_cast<double>(angle_deg));
    return 0;
}

int command_monitor(int seconds) {
    auto& dds = MB_DDF::DDS::DDSCore::instance();
    if (!dds.initialize()) return 1;
    std::printf("%-32s %12s %10s\n", "topic", "messages", "ring KiB");
    for (const auto& topic : dds.list_topics()) {
        std::printf("%-32s %12llu %10zu\n", topic.topic_name.c_str(), static_cast<unsigned long long>(topic.current_sequence),
                    topic.ring_buffer_size / 1024);
    }

    // 这个工具随时可能被 Ctrl+C 或关窗口结束，所以全部用 poll()，不用回调和阻塞读：
    // 等待中的进程被强行结束，会影响以后在同一 Topic 上发布的程序（见 startup.h）。
    const auto status_reader = dds.create_reader_after_current_sequence(cfg::kTopicStatus);
    const auto event_reader = dds.create_reader_after_current_sequence(cfg::kTopicEvents);
    if (!status_reader || !event_reader) return 1;
    for (int tick = 0; seconds == 0 || tick < seconds * 10; ++tick) {
        std::vector<char> text(4096);
        while (const std::size_t n = event_reader->poll(text.data(), text.size(), false)) {
            std::printf("event: %.*s\n", static_cast<int>(n), text.data());
        }
        msg::Status status{};
        if (tick % 5 == 0 && msg::poll(*status_reader, status, true)) {
            std::printf("angle %6.1f / %6.1f deg  output %5.2f  cycles %llu  missed %llu\n", static_cast<double>(status.angle_deg),
                        static_cast<double>(status.setpoint_deg), static_cast<double>(status.torque),
                        static_cast<unsigned long long>(status.cycles), static_cast<unsigned long long>(status.missed));
        }
        std::fflush(stdout);
        sleep_ms(100);
    }
    return 0;
}

int command_dump(const std::string& path, std::uint64_t first, std::uint64_t count) {
    MB_DDF::Tools::SelfDescribingLogReader reader;
    if (!reader.open(path)) {
        std::fprintf(stderr, "cannot read %s\n", path.c_str());
        return 1;
    }
    // 说明写到 stderr，stdout 上只有 JSON，可以直接重定向到文件
    std::fprintf(stderr, "%s: %llu records, fields:", path.c_str(), static_cast<unsigned long long>(reader.recordCount()));
    for (const auto& field : reader.fields()) std::fprintf(stderr, " %s", field.name.c_str());
    std::fprintf(stderr, "\n");
    std::printf("%s\n", reader.exportRangeToJson(first, count, true).c_str());
    return 0;
}

}  // namespace app
