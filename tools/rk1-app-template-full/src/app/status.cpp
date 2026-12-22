#include "app/status.h"

#include "MB_DDF/Debug/Logger.h"
#include "MB_DDF/Timer/ChronoHelper.h"
#include "app/dds_thread.h"
#include "app_config.h"
#include "messages.h"
#include "rt/clock.h"

#include <cstdio>
#include <new>
#include <string>
#include <unistd.h>

namespace app {

bool StatusReporter::start() {
    auto& dds = MB_DDF::DDS::DDSCore::instance();
    publisher_ = dds.create_publisher(cfg::kTopicStatus);
    console_ = dds.create_reader_after_current_sequence(
        cfg::kTopicStatus, true, [this](const void* data, std::size_t size, std::uint64_t) { on_status(data, size); });
    // 观察者的回调还能拿到 Topic 名和序列号，适合做记录、转发、查丢包
    observer_ = dds.create_observer(cfg::kTopicSetpoint,
                                    [this](const MB_DDF::DDS::LocalMessageView& message) { on_setpoint(message); });
    if (!publisher_ || !console_ || !observer_) return false;
    apply_plan(*console_, cfg::kStatusCallback);
    apply_plan(*observer_, cfg::kCommandObserver);

    // SystemTimer 自带一个线程，按周期执行回调。它的定时信号由内核的 ktimers 线程（优先级 1）发出，
    // 适合这种 10 Hz 的事务；要求微秒级准时的控制循环请用 rt::PeriodicTask。
    MB_DDF::Timer::SystemTimerOptions options;
    options.cpu = cfg::kStatusTimer.cpu;
    options.sched_policy = cfg::kStatusTimer.policy;
    options.priority = cfg::kStatusTimer.priority;
    options.user_data = this;  // 原样传给回调
    timer_ = MB_DDF::Timer::SystemTimer::start(
        cfg::kStatusPeriod, [](void* self) { static_cast<StatusReporter*>(self)->publish_status(); }, options);
    if (!timer_) return false;
    if (const auto thread = timer_->workerHandle()) rt::set_thread_name(*thread, cfg::kStatusTimer.name);
    return true;
}

void StatusReporter::stop() {
    timer_.reset();     // 先停定时器，再注销订阅者；都不能在它们自己的回调里做（会等自己结束）
    console_.reset();
    observer_.reset();
}

void StatusReporter::publish_status() {
    const MotorLoop::Report report = loop_.report();
    const msg::ActuatorCommand command = loop_.last_command();
    // 零拷贝发布：直接在共享内存里填写消息，返回写了多少字节，返回 0 表示放弃。填写期间占着这个 Topic 的写锁，
    // 所以要快，需要计算的先算好。适合几 KB 以上的大消息；每条会分配一小块内存，硬实时循环里用 publish()。
    publisher_->publish_fill(sizeof(msg::Status), [&](void* buffer, std::size_t) -> std::size_t {
        auto* status = new (buffer) msg::Status{};
        status->t_ns = rt::now_ns();
        status->cycles = report.control.cycles;
        status->missed = report.control.missed;
        status->recorded = recorder_.count();
        status->setpoint_deg = command.setpoint_deg;
        status->angle_deg = command.angle_deg;
        status->torque = command.torque;
        status->wakeup_p999_us = static_cast<float>(report.control.wakeup.p999_us);
        status->wakeup_max_us = static_cast<float>(report.control.wakeup.max_us);
        status->end_to_end_p999_us = static_cast<float>(report.end_to_end.p999_us);
        status->end_to_end_max_us = static_cast<float>(report.end_to_end.max_us);
        return sizeof(msg::Status);
    });
    published_.fetch_add(1, std::memory_order_relaxed);
}

void StatusReporter::on_status(const void* data, std::size_t size) {
    const auto* status = msg::cast<msg::Status>(data, size);
    if (status == nullptr) return;

    // ChronoHelper::record_string 统计两次调用的间隔，约每秒返回一次报告，用来快速查看某个回调或循环准不准时。
    // 它内部没有加锁，只能由一个线程使用；会分配内存，不要放进实时循环。
    using MB_DDF::Debug::LogLevel;
    const std::string period = MB_DDF::Timer::ChronoHelper::record_string(0, cfg::kStatusPeriodUs);
    if (!period.empty()) {
        // 只有第一份报告带表头，但那时样本还太少：留下表头，显示第二份，以后的降为 DEBUG 级
        if (++period_reports_ == 1) {
            period_header_ = period.substr(0, period.find('\n') + 1);
        } else {
            LOG_IF(period_reports_ == 2 ? LogLevel::INFO : LogLevel::DEBUG, true)
                << "interval of the status messages, deviation from the period (ChronoHelper):\n" << period_header_ << period;
        }
    }

    if (received_++ % cfg::kStatusPrintEvery != 0) return;
    char line[160];
    std::snprintf(line, sizeof line, "angle %6.1f -> %6.1f deg, output %5.2f | missed %llu, wake-up %.0f/%.0f us, total %.0f/%.0f us",
                  static_cast<double>(status->angle_deg), static_cast<double>(status->setpoint_deg), static_cast<double>(status->torque),
                  static_cast<unsigned long long>(status->missed), static_cast<double>(status->wakeup_p999_us),
                  static_cast<double>(status->wakeup_max_us), static_cast<double>(status->end_to_end_p999_us),
                  static_cast<double>(status->end_to_end_max_us));
    LOG_INFO << line;
}

void StatusReporter::on_setpoint(const MB_DDF::DDS::LocalMessageView& message) {
    const auto* setpoint = msg::cast<msg::Setpoint>(message.data, message.size);
    if (setpoint == nullptr) {
        LOG_WARN << message.topic_name << " #" << message.sequence << ": unexpected size " << message.size;
        return;
    }
    const bool external = setpoint->sender_pid != getpid();
    if (external) external_setpoint_.store(true, std::memory_order_relaxed);
    LOG_INFO << message.topic_name << " #" << message.sequence << ": new target " << setpoint->angle_deg << " deg from "
             << (external ? "process " + std::to_string(setpoint->sender_pid) : std::string("the built-in demo"));
}

}  // namespace app
