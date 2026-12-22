// 状态上报：演示 SystemTimer、零拷贝发布、普通优先级的回调、序列号观察者和 ChronoHelper。
#pragma once

#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Timer/SystemTimer.h"
#include "app/motor_loop.h"
#include "app/recorder.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

namespace app {

class StatusReporter {
public:
    StatusReporter(const MotorLoop& loop, const Recorder& recorder) : loop_(loop), recorder_(recorder) {}
    ~StatusReporter() { stop(); }

    bool start();
    void stop();

    // 有其他进程发来过目标值：本程序的演示目标随即停止
    bool external_setpoint_seen() const { return external_setpoint_.load(std::memory_order_relaxed); }

    std::uint64_t published() const { return published_.load(std::memory_order_relaxed); }  // 已发布的状态条数

private:
    void publish_status();                                              // SystemTimer 回调，10 Hz
    void on_status(const void* data, std::size_t size);                 // telemetry://motor/status 的回调
    void on_setpoint(const MB_DDF::DDS::LocalMessageView& message);     // cmd://motor/setpoint 的观察者

    const MotorLoop& loop_;
    const Recorder& recorder_;
    std::shared_ptr<MB_DDF::DDS::Publisher> publisher_;
    std::shared_ptr<MB_DDF::DDS::Subscriber> console_;
    std::shared_ptr<MB_DDF::DDS::Subscriber> observer_;
    std::unique_ptr<MB_DDF::Timer::SystemTimer> timer_;
    std::uint64_t received_{0};      // 以下三项只由 on_status 的回调线程使用
    int period_reports_{0};
    std::string period_header_;
    std::atomic<bool> external_setpoint_{false};
    std::atomic<std::uint64_t> published_{0};
};

}  // namespace app
