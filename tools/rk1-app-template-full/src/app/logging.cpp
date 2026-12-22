#include "app/logging.h"

#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include "app/startup.h"
#include "app_config.h"

#include <cstdio>
#include <memory>
#include <string>

namespace app {

using MB_DDF::Debug::Logger;
using MB_DDF::Debug::LogLevel;

namespace {
constexpr LogLevel kLevel = LogLevel::INFO;  // 改成 DEBUG 可以看到库内部的细节
}

void setup_logging(bool to_file) {
    Logger::instance().set_level(kLevel);
    LOG_DISABLE_COLOR();          // 终端和文件写的是同一份文字，颜色码会混进文件里
    LOG_DISABLE_FUNCTION_LINE();  // 要在每行显示函数名和行号，改成 LOG_ENABLE_FUNCTION_LINE()
    if (to_file) {
        // Logger 总是接着文件末尾写。每次启动换新文件，只留上一次的，不会越积越多
        const std::string path = beside_program(cfg::kLogFile);
        std::rename(path.c_str(), (path + ".1").c_str());
        Logger::instance().set_file_output(path);
    }
}

QuietScope::QuietScope() {
    if (kLevel == LogLevel::INFO) LOG_SET_LEVEL_WARN();
}

QuietScope::~QuietScope() { Logger::instance().set_level(kLevel); }

void start_event_topic() {
    auto publisher = MB_DDF::DDS::DDSCore::instance().create_publisher(cfg::kTopicEvents);
    if (!publisher) return;
    // 回调总在普通线程里运行：实时线程的日志由 MB_DDF 的 mbddf-log 线程写出，也由它调用这里
    Logger::instance().add_callback([publisher](LogLevel level, const std::string& line) {
        // 发布失败时库自己也会写日志，又会进到这里：用标志挡住，免得没完没了地递归
        static thread_local bool busy = false;
        if (level < LogLevel::WARN || busy) return;
        busy = true;
        publisher->publish(line.data(), line.size());  // 消息不一定是结构体，文字也可以
        busy = false;
    });
}

void stop_event_topic() { Logger::instance().clear_callbacks(); }

}  // namespace app
