// 本程序的全部设置：线程放在哪个 CPU、什么优先级、周期多长、Topic 叫什么。
// 从模板新建工程时，先改这个文件和 messages.h。
#pragma once

#include "rt/thread.h"

#include <cstdint>
#include <sched.h>

namespace cfg {

// ------------------------------------------------------------------ 线程表
// RK3588J 的 CPU 0–3 是 Cortex-A55，CPU 4–7 是 Cortex-A76；设备中断默认都在 CPU 0 上处理。
//   实时线程    每个独占一个 A76 核，SCHED_FIFO 70–89。内核的中断线程是 50，处理定时器的 ktimers 线程是 1；
//               99 留给内核，不要用。
//   普通线程    SCHED_OTHER，留在 A55 核上：打印、写文件、上网，不去打扰实时线程。
// CPU 7 空着，留给你新增的实时任务。
//                                                线程名          CPU  策略         优先级
inline constexpr rt::ThreadPlan kSensorThread   {"rt-sensor",      4, SCHED_FIFO,  85};  // 采样时刻的抖动就是测量误差，优先级最高
inline constexpr rt::ThreadPlan kControlThread  {"rt-control",     5, SCHED_FIFO,  80};
inline constexpr rt::ThreadPlan kActuatorThread {"dds-actuator",   6, SCHED_FIFO,  75};  // MB_DDF 的回调线程
inline constexpr rt::ThreadPlan kStatusTimer    {"tmr-status",     1, SCHED_FIFO,  30};  // MB_DDF 的 SystemTimer
inline constexpr rt::ThreadPlan kStatusCallback {"dds-status",     2, SCHED_OTHER, 0};
inline constexpr rt::ThreadPlan kCommandObserver{"dds-setpoint",   2, SCHED_OTHER, 0};
inline constexpr rt::ThreadPlan kRecorderThread {"recorder",       3, SCHED_OTHER, 0};
inline constexpr rt::ThreadPlan kWatchdogThread {"watchdog",       1, SCHED_OTHER, 0};

// 主线程和其他没有列在表里的线程（例如网关的线程）只用这些 CPU。
inline constexpr int kNormalCpus[] = {0, 1, 2, 3};

// 运行期间不让空闲的核进入深度睡眠，唤醒更快，空闲功耗略高。
inline constexpr bool kBlockDeepSleep = true;

// ------------------------------------------------------------------ 控制周期
inline constexpr std::int64_t kPeriodNs = 1'000'000;         // 1 ms
inline constexpr std::int64_t kControlOffsetNs = 250'000;    // 控制比采样晚 250 us，等本周期的采样到位
inline constexpr std::int64_t kSensorTimeoutNs = 5'000'000;  // 采样超过 5 ms 没有更新，控制输出归零

// ------------------------------------------------------------------ 控制参数
inline constexpr float kKp = 0.02F;            // 输出 / 度
inline constexpr float kKi = 0.05F;            // 输出 / (度·秒)
inline constexpr float kKd = 0.001F;           // 输出 / (度/秒)
inline constexpr float kIntegralZoneDeg = 5.0F;  // 误差小于它才积分，免得大幅转动时积分积得过多而超调
inline constexpr float kSetpointLimitDeg = 170.0F;

// ------------------------------------------------------------------ Topic
// 名字必须是“域://地址”，总长不超过 63 字节。
// rt:// 开头的只在实时线程之间使用：普通线程可以用 poll() 旁听，但不要在上面阻塞等待（原因见 docs/guide.md 第 3 节）。
inline constexpr char kTopicSensor[] = "rt://motor/sensor";
inline constexpr char kTopicActuator[] = "rt://motor/actuator";
inline constexpr char kTopicSetpoint[] = "cmd://motor/setpoint";
inline constexpr char kTopicStatus[] = "telemetry://motor/status";
inline constexpr char kTopicEvents[] = "log://events";
inline constexpr char kRealtimeTopicPrefix[] = "rt://";

// ------------------------------------------------------------------ 状态、日志和数据记录
inline constexpr char kStatusPeriod[] = "100ms";              // SystemTimer 的周期写法：数字加 s、ms、us 或 ns
inline constexpr std::int64_t kStatusPeriodUs = 100'000;      // 与上一行一致
inline constexpr int kStatusPrintEvery = 10;                  // 每 10 条状态在终端打印 1 条
inline constexpr char kLogFile[] = "rk1_app.log";             // 在程序所在目录；上一次的改名为 .1
inline constexpr char kRecordFile[] = "rk1_app.sdl";          // 控制数据记录，在程序所在目录，每次运行重新生成
inline constexpr std::uint64_t kRecordLimit = 600'000;        // 最多记录的条数（1 kHz 时 10 分钟，约 19 MB）

}  // namespace cfg
