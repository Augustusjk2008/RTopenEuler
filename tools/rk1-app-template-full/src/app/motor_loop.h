// 硬实时部分：采样 → 控制 → 执行，三个线程各占一个 A76 核。
//
//   rt-sensor     周期任务。每周期开始时采样，发布 rt://motor/sensor
//   rt-control    周期任务。晚 250 us，用 poll() 取最新采样和目标，计算后发布 rt://motor/actuator
//   dds-actuator  MB_DDF 回调。指令一到就写执行器，并统计从采样到这里用了多久
#pragma once

#include "MB_DDF/DDS/DDSCore.h"
#include "app/hardware.h"
#include "app_config.h"
#include "messages.h"
#include "rt/latency.h"
#include "rt/periodic_task.h"
#include "rt/rt_log.h"

#include <atomic>
#include <cstdint>
#include <memory>

namespace app {

class MotorLoop {
public:
    struct Report {
        rt::LoopReport sensor;
        rt::LoopReport control;
        rt::LatencyHistogram::Summary callback;    // 发布指令 → 进入回调
        rt::LatencyHistogram::Summary end_to_end;  // 采样 → 写执行器
        std::uint64_t callback_heap_allocations;
        std::uint64_t bad_messages;                // 长度不符、被丢弃的指令
    };

    bool start();
    void stop();
    void drain_logs(bool final = false);           // 主循环定期调用，输出实时线程的日志
    Report report() const;
    msg::ActuatorCommand last_command() const;     // 任何线程都可以调用

    // 给看门狗用：各任务执行过的周期数
    std::uint64_t sensor_heartbeat() const { return sensor_task_.heartbeat(); }
    std::uint64_t control_heartbeat() const { return control_task_.heartbeat(); }

private:
    void sample();                                                                    // rt-sensor
    void control();                                                                   // rt-control
    void on_command(const void* data, std::size_t size, std::uint64_t t_publish_ns);  // dds-actuator

    Hardware hardware_;

    std::shared_ptr<MB_DDF::DDS::Publisher> sensor_pub_;
    std::shared_ptr<MB_DDF::DDS::Publisher> actuator_pub_;
    std::shared_ptr<MB_DDF::DDS::Subscriber> sensor_sub_;
    std::shared_ptr<MB_DDF::DDS::Subscriber> setpoint_sub_;
    std::shared_ptr<MB_DDF::DDS::Subscriber> actuator_sub_;

    // 只由采样线程使用
    std::uint32_t sample_sequence_{0};
    rt::RtLog sensor_log_{"rt-sensor"};

    // 只由控制线程使用
    msg::SensorSample sample_{};
    bool have_sample_{false};
    bool stale_{false};
    std::uint32_t stale_count_{0};
    float setpoint_deg_{0.0F};
    float integral_{0.0F};
    std::uint32_t command_sequence_{0};
    rt::RtLog control_log_{"rt-control"};

    // 回调线程写，其他线程读
    rt::LatencyHistogram callback_latency_;
    rt::LatencyHistogram end_to_end_;
    std::atomic<std::uint64_t> callback_count_{0};
    std::atomic<std::uint64_t> callback_heap_{0};
    std::uint64_t callback_heap_base_{0};
    std::atomic<std::uint64_t> bad_messages_{0};
    std::atomic<float> last_setpoint_{0.0F};
    std::atomic<float> last_angle_{0.0F};
    std::atomic<float> last_torque_{0.0F};

    // 放在最后：析构时最先停止，此时上面的对象都还在
    rt::PeriodicTask sensor_task_{cfg::kSensorThread, cfg::kPeriodNs};
    rt::PeriodicTask control_task_{cfg::kControlThread, cfg::kPeriodNs};
};

}  // namespace app
