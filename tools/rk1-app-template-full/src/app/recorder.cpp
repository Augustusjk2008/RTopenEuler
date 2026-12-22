#include "app/recorder.h"

#include "MB_DDF/Debug/Logger.h"
#include "MB_DDF/Tools/SelfDescribingLogReader.h"
#include "MB_DDF/Tools/md5.h"
#include "app/logging.h"
#include "app_config.h"
#include "messages.h"

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <thread>
#include <vector>

namespace app {
namespace {

MB_DDF::Tools::LogSchema command_schema() {
    using Type = MB_DDF::Tools::LogFieldType;
    using Command = msg::ActuatorCommand;
    MB_DDF::Tools::LogSchema schema;
    schema.addFieldAt("t_sample_ns", Type::Int64, 1, offsetof(Command, t_sample_ns));
    schema.addFieldAt("sequence", Type::UInt32, 1, offsetof(Command, sequence));
    schema.addFieldAt("setpoint_deg", Type::Float32, 1, offsetof(Command, setpoint_deg));
    schema.addFieldAt("angle_deg", Type::Float32, 1, offsetof(Command, angle_deg));
    schema.addFieldAt("rate_dps", Type::Float32, 1, offsetof(Command, rate_dps));
    schema.addFieldAt("torque", Type::Float32, 1, offsetof(Command, torque));
    // 从 flags 里按位取出，各成一列
    schema.addBitFieldAt("input_stale", Type::UInt32, 0, 1, offsetof(Command, flags));
    schema.addBitFieldAt("saturated", Type::UInt32, 1, 1, offsetof(Command, flags));
    return schema;
}

std::string file_md5(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    MB_DDF::Tools::MD5 md5;
    std::vector<char> block(1 << 20);
    while (file.read(block.data(), static_cast<std::streamsize>(block.size())) || file.gcount() > 0) {
        md5.update(reinterpret_cast<const unsigned char*>(block.data()), static_cast<int>(file.gcount()));
    }
    unsigned char digest[16];
    md5.finalize(digest);
    std::string text;
    for (const unsigned char byte : digest) {
        char hex[3];
        std::snprintf(hex, sizeof hex, "%02x", byte);
        text += hex;
    }
    return text;
}

}  // namespace

bool Recorder::start(const std::string& path) {
    path_ = path;
    std::remove(path.c_str());  // 不删就会接着上次的文件往后写
    if (!writer_.open(path, command_schema())) {
        LOG_ERROR << "cannot create " << path;
        return false;
    }
    subscriber_ = MB_DDF::DDS::DDSCore::instance().create_reader_after_current_sequence(cfg::kTopicActuator);
    return subscriber_ != nullptr && thread_.start(cfg::kRecorderThread, [this] { run(); });
}

void Recorder::run() {
    for (int i = 1; !stop_.load(std::memory_order_relaxed); ++i) {
        drain();
        if (i % 100 == 0) writer_.flush();  // 约每秒写一次盘
        // 每 10 ms 取一批，而不是阻塞等每一条：rt:// 上不能有普通线程在等待。
        // Topic 的环形缓冲区默认 1 MiB，能存下十秒以上的数据，偶尔晚一点也不会丢。
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    drain();
}

void Recorder::drain() {
    msg::ActuatorCommand command{};
    while (msg::poll(*subscriber_, command, false)) {  // false：按顺序一条不漏地读
        const std::uint64_t n = count_.load(std::memory_order_relaxed);
        if (n == cfg::kRecordLimit) continue;           // 到上限后只取走，不再写
        if (!writer_.appendRecord(&command, sizeof command)) {
            LOG_ERROR << "cannot write " << path_;
            return;
        }
        count_.store(n + 1, std::memory_order_relaxed);
        if (n + 1 == cfg::kRecordLimit) LOG_WARN << path_ << " has reached its limit of " << n + 1 << " records, recording stops";
    }
}

void Recorder::stop() {
    if (!writer_.isOpen()) return;
    stop_.store(true, std::memory_order_relaxed);
    thread_.join();
    writer_.close();

    MB_DDF::Tools::SelfDescribingLogReader reader;
    const bool readable = reader.open(path_) && reader.recordCount() == count();
    LOG_INFO << "recorded " << count() << " control cycles to " << path_ << ", lost " << subscriber_->skipped_messages()
             << (readable ? "" : " (READ-BACK FAILED)");
    // 把文件拷到 Windows 后核对：certutil -hashfile rk1_app.sdl MD5
    LOG_INFO << "MD5 " << file_md5(path_) << "  " << path_;
    const QuietScope quiet;
    subscriber_.reset();
}

}  // namespace app
