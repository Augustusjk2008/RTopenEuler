// RK1 综合工程模板：DDS 发布订阅、回调、MB_DDF 工具、绑核、优先级和实时性。
//
//   rk1_app                      运行控制程序，按 Ctrl+C 结束并显示报告（F5 调试时就是这种）
//   rk1_app run 10               运行 10 秒后自动结束
//   rk1_app run 0 gateway 1 192.168.1.20 15000
//                                一直运行，并通过 UDP 与对端的 MB_DDF 互通：本机域号 1，对端地址，端口
// 主程序运行时，在另一个窗口里：
//   rk1_app set 45               把目标角度改为 45 度
//   rk1_app monitor 5            查看 Topic 列表、状态和告警 5 秒（省略秒数则一直显示）
//   rk1_app dump rk1_app.sdl 0 5 把数据记录从第 0 条起的 5 条导出为 JSON
//
// 建议的阅读顺序：app_config.h（线程表）、messages.h、app/motor_loop.cpp、本文件、app/status.cpp。
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include "app/commands.h"
#include "app/gateway.h"
#include "app/logging.h"
#include "app/motor_loop.h"
#include "app/recorder.h"
#include "app/report.h"
#include "app/startup.h"
#include "app/status.h"
#include "app/watchdog.h"
#include "app_config.h"
#include "messages.h"
#include "rt/clock.h"
#include "rt/process.h"

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

struct GatewayOptions {
    std::uint32_t domain{0};  // 0：不启用网关
    std::string peer_ip;
    std::uint16_t port{0};
};

// 主循环：等结束信号，顺带做不急的事。返回收到的信号；时间到了返回 0。
int wait_until_stopped(const sigset_t& stop_signals, int seconds, const app::StatusReporter& status,
                       MB_DDF::DDS::Publisher& setpoint_pub) {
    const std::int64_t end = rt::now_ns() + std::int64_t{seconds} * 1'000'000'000;
    for (int tick = 0; seconds == 0 || rt::now_ns() < end; ++tick) {
        const timespec timeout{0, 50'000'000};
        if (const int signal = sigtimedwait(&stop_signals, nullptr, &timeout); signal > 0) return signal;

        // 演示用的目标值：每 2 秒在 0 和 90 度之间切换。收到其他进程发来的目标后就不再发
        if (tick % 40 == 0 && !status.external_setpoint_seen()) {
            const msg::Setpoint setpoint{tick % 80 == 0 ? 90.0F : 0.0F, getpid()};
            setpoint_pub.publish(&setpoint, sizeof setpoint);
        }
    }
    return 0;
}

int run(int seconds, const GatewayOptions& gateway_options) {
    // 结束信号由主循环统一处理。在创建任何线程之前屏蔽，所有线程都会继承：
    // Ctrl+C 是 SIGINT，重新部署时脚本发 SIGTERM，SSH 断开是 SIGHUP。
    // 这样才能让执行器回到安全状态，写完数据记录和日志，再显示报告。
    sigset_t stop_signals;
    sigemptyset(&stop_signals);
    for (const int signal : {SIGINT, SIGTERM, SIGHUP}) sigaddset(&stop_signals, signal);
    pthread_sigmask(SIG_BLOCK, &stop_signals, nullptr);

    app::setup_logging(true);
    if (!app::only_instance()) return 1;
    app::remove_unused_segment();
    app::print_self_check();

    // 实时环境：先锁内存、限定普通线程的 CPU，再创建线程
    rt::lock_memory();
    rt::confine_to_cpus({std::begin(cfg::kNormalCpus), std::end(cfg::kNormalCpus)});
    rt::check_system({cfg::kSensorThread.cpu, cfg::kControlThread.cpu, cfg::kActuatorThread.cpu});
    const rt::DeepSleepBlocker deep_sleep_blocker(cfg::kBlockDeepSleep);

    auto& dds = MB_DDF::DDS::DDSCore::instance();
    app::MotorLoop loop;
    app::Recorder recorder;
    app::StatusReporter status(loop, recorder);
    std::shared_ptr<MB_DDF::DDS::Publisher> setpoint_pub;
    std::unique_ptr<MB_DDF::DDS::DomainGateway> gateway;
    app::Watchdog watchdog;
    watchdog.watch(cfg::kSensorThread.name, [&] { return loop.sensor_heartbeat(); });
    watchdog.watch(cfg::kControlThread.name, [&] { return loop.control_heartbeat(); });
    watchdog.watch(cfg::kStatusTimer.name, [&] { return status.published(); });

    // 启动：先消费数据的，后产生数据的
    bool ok = false;
    {
        const app::QuietScope quiet;
        if (dds.initialize()) {
            app::start_event_topic();
            setpoint_pub = dds.create_publisher(cfg::kTopicSetpoint);
            ok = setpoint_pub && recorder.start(app::beside_program(cfg::kRecordFile)) && status.start() && loop.start();
        }
    }
    if (ok && gateway_options.domain != 0) {
        gateway = app::start_gateway(gateway_options.domain, gateway_options.peer_ip, gateway_options.port);
        ok = gateway != nullptr;
    }
    ok = watchdog.start(cfg::kWatchdogThread) && ok;
    int stop_signal = 0;
    if (ok) {
        rt::print_threads();
        if (seconds > 0) {
            LOG_INFO << "running for " << seconds << " s";
        } else {
            LOG_INFO << "running, press Ctrl+C to stop";
        }
        stop_signal = wait_until_stopped(stop_signals, seconds, status, *setpoint_pub);
    } else {
        LOG_ERROR << "start-up failed, see the messages above";
    }

    // 停止：先停控制，让执行器回到安全状态，再停其余的。在那之前不写日志：终端可能正堵着（例如按了 Ctrl+S），
    // 写日志要等它恢复。终端一直不恢复时，看门狗 10 秒后结束进程。
    watchdog.begin_shutdown();
    {
        const app::QuietScope quiet;
        loop.stop();
        gateway.reset();
        status.stop();
    }
    if (stop_signal != 0) LOG_INFO << "stopped: " << strsignal(stop_signal);
    recorder.stop();
    if (ok) app::print_report(loop.report());
    app::stop_event_topic();
    dds.shutdown();
    return ok ? 0 : 1;
}

int usage(const char* program) {
    std::fprintf(stderr,
                 "usage: %s [run [SECONDS] [gateway DOMAIN PEER_IP PORT]]\n"
                 "       %s set DEGREES (%.0f to %.0f) | monitor [SECONDS] | dump FILE [FIRST [COUNT]]\n",
                 program, program, static_cast<double>(-cfg::kSetpointLimitDeg), static_cast<double>(cfg::kSetpointLimitDeg));
    return 2;
}

// 命令行参数。数字必须写完整并在范围内：“abc”“12x” 都算错，不能悄悄当成 0 发给执行器。
class Arguments {
public:
    Arguments(int argc, char** argv) : values_(argv + 1, argv + argc) {}

    std::size_t size() const { return values_.size(); }
    std::string text(std::size_t i) const { return i < values_.size() ? values_[i] : std::string(); }
    double number(std::size_t i, double fallback, double min, double max) {
        if (i >= values_.size()) return fallback;
        std::istringstream in(values_[i]);
        double value = 0;
        if (in >> value && in.peek() == std::istringstream::traits_type::eof() && value >= min && value <= max) return value;
        valid_ = false;
        return fallback;
    }
    bool valid() const { return valid_; }

private:
    std::vector<std::string> values_;
    bool valid_{true};
};

}  // namespace

int main(int argc, char** argv) {
    Arguments args(argc, argv);
    const std::string command = args.size() == 0 ? "run" : args.text(0);

    if (command == "run" && (args.size() <= 2 || (args.size() == 6 && args.text(2) == "gateway"))) {
        const auto seconds = static_cast<int>(args.number(1, 0, 0, 1e9));
        GatewayOptions gateway;
        if (args.size() == 6) {
            gateway.domain = static_cast<std::uint32_t>(args.number(3, 0, 1, 1e9));
            gateway.peer_ip = args.text(4);
            gateway.port = static_cast<std::uint16_t>(args.number(5, 0, 1, 65535));
        }
        return args.valid() ? run(seconds, gateway) : usage(argv[0]);
    }

    app::setup_logging(false);
    LOG_SET_LEVEL_WARN();  // 小工具只显示自己的结果
    if (command == "set" && args.size() == 2) {
        const auto angle_deg = static_cast<float>(args.number(1, 0, -cfg::kSetpointLimitDeg, cfg::kSetpointLimitDeg));
        return args.valid() ? app::command_set(angle_deg) : usage(argv[0]);
    }
    if (command == "monitor" && args.size() <= 2) {
        const auto seconds = static_cast<int>(args.number(1, 0, 0, 1e9));
        return args.valid() ? app::command_monitor(seconds) : usage(argv[0]);
    }
    if (command == "dump" && args.size() >= 2 && args.size() <= 4) {
        const auto first = static_cast<std::uint64_t>(args.number(2, 0, 0, 1e15));
        const auto count = static_cast<std::uint64_t>(args.number(3, 1e15, 0, 1e15));
        return args.valid() ? app::command_dump(args.text(1), first, count) : usage(argv[0]);
    }
    return usage(argv[0]);
}
