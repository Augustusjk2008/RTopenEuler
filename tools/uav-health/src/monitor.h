// Decides what is wrong. No input or output and no clock of its own: every call gets the time, so that the tests can run
// through hours in a moment and a late call never leads to a wrong verdict.
#ifndef RK1_UAV_HEALTH_MONITOR_H
#define RK1_UAV_HEALTH_MONITOR_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "config.h"
#include "metrics.h"
#include "rk1/uav_health_protocol.h"

namespace rk1::health {

constexpr uint64_t MILLISECOND = 1000000U;
constexpr uint64_t SECOND = 1000000000U;

// Something that can be wrong. It counts as wrong once it has been seen wrong for raise_after, and as right again once
// it has been seen right for longer than clear_after: a value that hovers around its limit is one fault, not a hundred.
class Condition {
public:
    enum class Change { None, Raised, Ended };
    Change update(bool wrong, uint64_t now, uint64_t raise_after, uint64_t clear_after);
    bool active() const { return active_; }

private:
    bool active_ = false;
    bool changing_ = false;
    uint64_t since_ = 0;
};

struct AppInfo {
    char name[64] {};
    char version[32] {};
    int32_t pid = 0;
    uint32_t uid = 0;
    uint64_t process_started_ns = 0;
    uint32_t heartbeat_period_ms = 0;
    uint32_t allowed_missed_heartbeats = 0;
    uint32_t startup_timeout_ms = 0;
    uint32_t progress_timeout_ms = 0;
};

class Monitor {
public:
    // The logger gets one line, without a newline, for each fault that begins or ends and each application that
    // comes or goes. priority as for syslog: 3 error, 4 warning, 6 information.
    using Logger = void (*)(int priority, const char *line);

    Monitor(const Config &config, uint64_t now, Logger logger);

    // block stays valid until remove(). Returns the slot, or -ENOSPC.
    int add(const AppInfo &info, const rk1_health_block *block, uint64_t now);
    // closed: the application had unregistered, so its end is no fault
    void remove(int slot, bool closed, uint64_t now);

    // One look at the applications: read() takes the values from every status block, judge() decides. before and after are
    // the times around read(). Something else can always come in between and take seconds, so a change counts from after,
    // and a silence ends at before: what is held against an application is never longer than it really was.
    // Looks may come late, early or twice: only times count, never the number of calls.
    void read();
    void judge(uint64_t before, uint64_t after);
    void system(const SystemState &state, uint64_t now);

    // Writes a report of at most RK1_HEALTH_REPORT_MAX bytes and returns its size.
    size_t report(uint64_t now, uint8_t *buffer) const;

private:
    enum Watch { HEARTBEAT, STARTUP, PROGRESS, FAILED, DEGRADED, FAULT_BITS, WATCHES };
    struct App {
        bool used = false;
        AppInfo info;
        const rk1_health_block *block = nullptr;
        struct {                        // the values of the present look
            uint64_t beats = 0;
            uint64_t progress = 0;
            uint32_t state = 0;
            uint32_t fault_bits = 0;
        } seen;
        uint64_t registered_ns = 0;
        bool started = false;           // there has been a heartbeat
        uint64_t beats = 0;
        uint64_t beat_ns = 0;           // when the counter was last seen to change
        uint64_t latest_ns = 0;         // latest possible beat if no deadline was missed
        uint64_t steady_ns = 0;         // after a gap: how far the beats since then reach if each came as late as allowed
        bool silent = false;            // the last look has proven a gap that still goes on
        uint64_t progress = 0;
        uint64_t progress_ns = 0;
        uint32_t state = 0;
        uint32_t fault_bits = 0;
        uint32_t reported_bits = 0;     // bits already in the log since the fault began
        uint64_t longest_silence_ns = 0;
        uint64_t missed = 0;            // in silences that are over
        uint64_t missing = 0;           // in the present silence
        Condition watch[WATCHES];
    };
    struct Link {
        Condition condition;
        bool seen_up = false;
        bool known = false;
        uint64_t down_count = 0;
    };

    void judge(App &app, uint64_t before, uint64_t after);
    // Feeds a condition and ends its fault when it is over. True: the fault begins now, the caller raises it.
    bool begins(App &app, Watch watch, bool wrong, uint64_t now, uint64_t clear_after);
    bool begins(Condition &condition, uint32_t code, const char *source, int32_t pid, bool wrong, uint64_t now,
                uint64_t raise_after, uint64_t clear_after);
    rk1_health_fault *find_fault(uint32_t code, const char *source);
    rk1_health_fault *make_fault(uint32_t code, const char *source);
    void raise(uint32_t code, const char *source, int32_t pid, uint32_t detail, uint64_t now, const char *format, ...)
        __attribute__((format(printf, 7, 8)));
    void log(int priority, const char *format, ...) __attribute__((format(printf, 3, 4)));
    void clear(uint32_t code, const char *source, int32_t pid, uint64_t now, const char *why);
    uint32_t condition_of(const App &app) const;

    Config config_;
    Logger logger_;
    uint64_t started_ns_;
    uint64_t looked_ns_ = 0;                 // the look before this one: what is new has come since then
    std::array<App, RK1_HEALTH_MAX_APPS> apps_;
    std::vector<rk1_health_fault> faults_;   // history plus all currently monitored conditions
    rk1_health_fault extra_exits_ {};        // latched if more distinct crashes than we can track
    uint64_t missed_by_gone_apps_ = 0;
    uint32_t apps_closed_ = 0;
    uint32_t apps_exited_ = 0;
    SystemState system_;
    Condition hot_;
    bool data_seen_ = false;
    Condition data_lost_;
    Condition data_low_;
    std::vector<Link> links_;                // one for each of config_.links
};

}  // namespace rk1::health

#endif
