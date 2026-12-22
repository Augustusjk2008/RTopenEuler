// 各 Topic 里传的消息。MB_DDF 传的是原始字节，两端用同一份结构体定义解释它：
//   - 只放定长的整数、浮点数和数组，不放指针、std::string、std::vector（指针到了另一个进程没有意义）；
//   - 改了结构体，所有用到它的程序都要重新编译。static_assert 在大小变化时提醒你。
#pragma once

#include "MB_DDF/DDS/Subscriber.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace msg {

struct SensorSample {              // rt://motor/sensor，每周期一条
    std::int64_t t_sample_ns;      // 采样时刻（CLOCK_MONOTONIC）
    std::uint32_t sequence;
    float angle_deg;
    float rate_dps;
    std::uint32_t reserved;
};
static_assert(sizeof(SensorSample) == 24);

enum ActuatorFlags : std::uint32_t {
    kInputStale = 1U << 0,         // 采样过期，输出已归零
    kSaturated = 1U << 1,          // 输出达到限幅
};

struct ActuatorCommand {           // rt://motor/actuator，每周期一条；数据记录保存的也是它
    std::int64_t t_sample_ns;      // 计算所用采样的时刻，执行器用它算端到端延迟
    std::uint32_t sequence;
    std::uint32_t flags;           // ActuatorFlags 的组合
    float setpoint_deg;
    float angle_deg;
    float rate_dps;
    float torque;                  // 输出，-1 到 1
};
static_assert(sizeof(ActuatorCommand) == 32);

struct Setpoint {                  // cmd://motor/setpoint，需要改目标时发一条
    float angle_deg;
    std::int32_t sender_pid;       // 谁发的：本程序的演示目标，还是另一个进程
};
static_assert(sizeof(Setpoint) == 8);

struct Status {                    // telemetry://motor/status，10 Hz
    std::int64_t t_ns;
    std::uint64_t cycles;          // 控制任务执行过的周期数
    std::uint64_t missed;          // 错过的周期数
    std::uint64_t recorded;        // 已写入数据文件的条数
    float setpoint_deg;
    float angle_deg;
    float torque;
    float wakeup_p999_us;          // 控制任务的唤醒延迟
    float wakeup_max_us;
    float end_to_end_p999_us;      // 从采样到写执行器
    float end_to_end_max_us;
    std::uint32_t reserved;
};
static_assert(sizeof(Status) == 64);

// 回调收到的是一段字节：长度与结构体一致才能当作 T 使用，否则返回空指针。
template <class T>
const T* cast(const void* data, std::size_t size) {
    static_assert(std::is_trivially_copyable_v<T>);
    return size == sizeof(T) ? static_cast<const T*>(data) : nullptr;
}

// 非阻塞读一条 T。latest 为 true 时跳到最新一条，为 false 时按顺序读下一条。
// poll() 不加锁、不等待，实时线程可以放心用。没有新消息或长度不符时返回 false，out 不变。
template <class T>
bool poll(MB_DDF::DDS::Subscriber& subscriber, T& out, bool latest) {
    static_assert(std::is_trivially_copyable_v<T>);
    std::byte buffer[sizeof(T) + 1];  // 多一个字节：消息比 T 长时也能发现
    if (subscriber.poll(buffer, sizeof buffer, latest) != sizeof(T)) return false;
    std::memcpy(&out, buffer, sizeof(T));
    return true;
}

}  // namespace msg
