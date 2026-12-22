// 数据记录：把每个控制周期的指令写进自描述的二进制文件（MB_DDF 的 SelfDescribingLog）。
// 文件头里带有每个字段的名字和类型，读的时候不需要这份源码；用 "rk1_app dump 文件" 可导出为 JSON。
#pragma once

#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Tools/SelfDescribingLog.h"
#include "rt/thread.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

namespace app {

class Recorder {
public:
    ~Recorder() { stop(); }

    bool start(const std::string& path);
    void stop();         // 写完剩余数据，关闭文件，打印条数和 MD5
    std::uint64_t count() const { return count_.load(std::memory_order_relaxed); }

private:
    void run();
    void drain();

    std::string path_;
    MB_DDF::Tools::SelfDescribingLogWriter writer_;
    std::shared_ptr<MB_DDF::DDS::Subscriber> subscriber_;
    rt::Thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<std::uint64_t> count_{0};
};

}  // namespace app
