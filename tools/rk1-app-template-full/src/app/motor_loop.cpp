#include "app/motor_loop.h"

#include "MB_DDF/Debug/Logger.h"
#include "app/dds_thread.h"
#include "rt/clock.h"
#include "rt/heap_count.h"

#include <algorithm>
#include <cmath>

namespace app {

bool MotorLoop::start() {
    if (!hardware_.open()) return false;

    // 所有发布者、订阅者都在实时线程启动之前创建好。创建它们要分配内存、加锁、打印，不能放在循环里。
    //
    // 共享内存里还留着以前的消息。控制的输入用 create_reader_after_current_sequence()，只收从现在起的新消息，
    // 免得把上次运行的旧采样、旧目标当成真的。
    auto& dds = MB_DDF::DDS::DDSCore::instance();
    sensor_sub_ = dds.create_reader_after_current_sequence(cfg::kTopicSensor);
    setpoint_sub_ = dds.create_reader_after_current_sequence(cfg::kTopicSetpoint);
    actuator_sub_ = dds.create_reader_after_current_sequence(
        cfg::kTopicActuator, true,
        [this](const void* data, std::size_t size, std::uint64_t t_publish_ns) { on_command(data, size, t_publish_ns); });
    sensor_pub_ = dds.create_publisher(cfg::kTopicSensor);
    actuator_pub_ = dds.create_publisher(cfg::kTopicActuator);
    if (!sensor_sub_ || !setpoint_sub_ || !actuator_sub_ || !sensor_pub_ || !actuator_pub_) return false;
    apply_plan(*actuator_sub_, cfg::kActuatorThread);

    // 两个周期任务从同一时刻起算，控制任务固定晚一个相位：每次用的都是本周期刚到的采样。
    const std::int64_t first = rt::now_ns() + 100'000'000;
    return sensor_task_.start(first, [this] { sample(); }) &&
           control_task_.start(first + cfg::kControlOffsetNs, [this] { control(); });
}

void MotorLoop::stop() {
    // 先停产生数据的线程，再注销回调（reset 会等回调线程结束），最后让执行器回到安全状态。
    control_task_.stop();
    sensor_task_.stop();
    actuator_sub_.reset();
    hardware_.write(0.0F);
    sensor_sub_.reset();
    setpoint_sub_.reset();
    MB_DDF::Debug::Logger::instance().flush();  // 等实时线程写的日志都输出，再显示报告
}

// ------------------------------------------------------------------ 以下三个函数在实时线程里运行：
// 不分配内存、不加锁等别的线程、不读写文件。
//
// LOG_* 可以直接用：在实时线程里它只把这一行放进 MB_DDF 的日志队列，由普通线程 mbddf-log 写到终端和文件。
// 但循环每秒执行一千次，每次都写会把日志文件塞满，所以只在情况改变时写一行。

void MotorLoop::sample() {
    msg::SensorSample sample{};
    sample.t_sample_ns = rt::now_ns();
    const Hardware::Reading reading = hardware_.read();
    sample.sequence = ++sample_sequence_;
    sample.angle_deg = reading.angle_deg;
    sample.rate_dps = reading.rate_dps;
    const bool published = sensor_pub_->publish(&sample, sizeof sample);
    if (!published && sample_published_) LOG_ERROR << "rt-sensor: publish failed";
    sample_published_ = published;
}

void MotorLoop::control() {
    // 1. 取输入：只要最新的一条
    if (msg::poll(*sensor_sub_, sample_, true)) have_sample_ = true;
    msg::Setpoint setpoint{};
    if (msg::poll(*setpoint_sub_, setpoint, true) && std::isfinite(setpoint.angle_deg)) {
        setpoint_deg_ = std::clamp(setpoint.angle_deg, -cfg::kSetpointLimitDeg, cfg::kSetpointLimitDeg);
    }
    if (!have_sample_) return;

    // 2. 检查输入是否过期。只在刚过期时写日志；反复过期时每秒最多一行，次数写在里面
    const std::int64_t now = rt::now_ns();
    const bool stale = now - sample_.t_sample_ns > cfg::kSensorTimeoutNs;
    if (stale && !stale_) {
        ++stale_count_;
        if (now >= next_stale_log_ns_) {
            LOG_WARN << "rt-control: sensor data is stale, output set to 0; times so far: " << stale_count_;
            next_stale_log_ns_ = now + 1'000'000'000;
        }
    }
    stale_ = stale;

    // 3. 计算：PID，输出限幅，饱和或误差较大时不积分
    msg::ActuatorCommand command{};
    command.t_sample_ns = sample_.t_sample_ns;
    command.sequence = ++command_sequence_;
    command.setpoint_deg = setpoint_deg_;
    command.angle_deg = sample_.angle_deg;
    command.rate_dps = sample_.rate_dps;
    if (stale) {
        integral_ = 0.0F;
        command.flags = msg::kInputStale;
    } else {
        constexpr float kDt = static_cast<float>(cfg::kPeriodNs) * 1e-9F;
        const float error = setpoint_deg_ - sample_.angle_deg;
        const float output = cfg::kKp * error + integral_ - cfg::kKd * sample_.rate_dps;
        command.torque = std::clamp(output, -1.0F, 1.0F);
        if (command.torque != output) {
            command.flags = msg::kSaturated;
        } else if (std::fabs(error) < cfg::kIntegralZoneDeg) {
            integral_ += cfg::kKi * error * kDt;
        }
    }

    // 4. 发布。小消息直接用 publish()：不分配内存，最多等同一 Topic 的其他发布者（这里没有）
    const bool published = actuator_pub_->publish(&command, sizeof command);
    if (!published && command_published_) LOG_ERROR << "rt-control: publish failed";
    command_published_ = published;
}

void MotorLoop::on_command(const void* data, std::size_t size, std::uint64_t t_publish_ns) {
    const auto* command = msg::cast<msg::ActuatorCommand>(data, size);
    if (command == nullptr) {
        bad_messages_.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    hardware_.write(command->torque);

    // 统计。前 100 条是预热，不计入
    const std::int64_t now = rt::now_ns();
    const std::uint64_t count = callback_count_.fetch_add(1, std::memory_order_relaxed);
    if (count == 100) callback_heap_base_ = rt::heap_allocations();
    if (count >= 100) {
        callback_latency_.add(now - static_cast<std::int64_t>(t_publish_ns));
        end_to_end_.add(now - command->t_sample_ns);
        callback_heap_.store(rt::heap_allocations() - callback_heap_base_, std::memory_order_relaxed);
    }
    last_setpoint_.store(command->setpoint_deg, std::memory_order_relaxed);
    last_angle_.store(command->angle_deg, std::memory_order_relaxed);
    last_torque_.store(command->torque, std::memory_order_relaxed);
}

// ------------------------------------------------------------------ 以下在普通线程里调用

msg::ActuatorCommand MotorLoop::last_command() const {
    msg::ActuatorCommand command{};
    command.setpoint_deg = last_setpoint_.load(std::memory_order_relaxed);
    command.angle_deg = last_angle_.load(std::memory_order_relaxed);
    command.torque = last_torque_.load(std::memory_order_relaxed);
    return command;
}

MotorLoop::Report MotorLoop::report() const {
    Report r{};
    r.sensor = sensor_task_.report();
    r.control = control_task_.report();
    r.callback = callback_latency_.summary();
    r.end_to_end = end_to_end_.summary();
    r.callback_heap_allocations = callback_heap_.load(std::memory_order_relaxed);
    r.bad_messages = bad_messages_.load(std::memory_order_relaxed);
    return r;
}

}  // namespace app
