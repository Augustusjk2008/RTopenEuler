// Tests of the judging, the settings and the readings of the board, with a simulated clock: hours pass in a moment.
#include "check.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <functional>
#include <sched.h>
#include <string>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "config.h"
#include "metrics.h"
#include "monitor.h"
#include "names.h"
#include "rk1/uav_health.h"

using namespace rk1::health;

namespace {

std::vector<std::string> log_lines;

void keep_line(int, const char *line) {
    log_lines.emplace_back(line);
}

int lines_with(const std::string &text) {
    int count = 0;
    for (const std::string &line : log_lines) {
        count += line.find(text) != std::string::npos ? 1 : 0;
    }
    return count;
}

struct Report {
    rk1_health_report head {};
    std::vector<rk1_health_app> apps;
    std::vector<rk1_health_fault> faults;

    const rk1_health_fault *fault(uint32_t code, const char *source) const {
        for (const rk1_health_fault &entry : faults) {
            if (entry.code == code && std::strcmp(entry.source, source) == 0) {
                return &entry;
            }
        }
        return nullptr;
    }
    bool active(uint32_t code, const char *source) const {
        const rk1_health_fault *entry = fault(code, source);
        return entry != nullptr && entry->active != 0;
    }
};

// A monitor with a clock, and applications that beat when they are told to
class Bench {
public:
    explicit Bench(const Config &config = Config()) : monitor(config, now, keep_line), interval(config.sample_interval_ms) {
        log_lines.clear();
    }

    struct App {
        rk1_health_block block {};
        AppInfo info;
        int slot = -1;
        bool beating = true;       // a heartbeat in each period
        bool progressing = true;
        uint64_t next = 0;
    };

    App &add(const char *name, uint32_t period_ms = 100, uint32_t missed = 2, uint32_t progress_ms = 0, int32_t pid = 0) {
        apps.push_back(new App);
        App &app = *apps.back();
        std::snprintf(app.info.name, sizeof(app.info.name), "%s", name);
        app.info.pid = pid != 0 ? pid : static_cast<int32_t>(100 + apps.size());
        app.info.heartbeat_period_ms = period_ms;
        app.info.allowed_missed_heartbeats = missed;
        app.info.startup_timeout_ms = 30000;
        app.info.progress_timeout_ms = progress_ms;
        app.next = now;
        app.slot = monitor.add(app.info, &app.block, now);
        return app;
    }
    void leave(App &app, bool closed) {
        monitor.remove(app.slot, closed, now);
        app.slot = -1;
    }
    void look() {
        monitor.read();
        monitor.judge(now, now);
    }
    // Lets time pass: applications beat, the monitor looks at its interval
    void run(double seconds) {
        const uint64_t end = now + static_cast<uint64_t>(seconds * 1000) * MILLISECOND;
        while (now < end) {
            now += MILLISECOND;
            for (App *app : apps) {
                if (app->slot >= 0 && now >= app->next) {
                    app->next += app->info.heartbeat_period_ms * MILLISECOND;
                    if (app->beating) {
                        ++app->block.heartbeats;
                        app->block.progress += app->progressing ? 1 : 0;
                    }
                }
            }
            if (sampling && (now / MILLISECOND) % interval == 0) {
                look();
            }
        }
    }
    Report report() const {
        std::vector<uint8_t> data(RK1_HEALTH_REPORT_MAX);
        const size_t size = monitor.report(now, data.data());
        Report result;
        std::memcpy(&result.head, data.data(), sizeof(result.head));
        CHECK_IS(result.head.header.size, size);
        CHECK_IS(result.head.header.magic, RK1_HEALTH_MAGIC);
        CHECK_IS(result.head.app_size, sizeof(rk1_health_app));
        CHECK_IS(result.head.fault_size, sizeof(rk1_health_fault));
        CHECK_IS(size, sizeof(result.head) + result.head.app_count * sizeof(rk1_health_app) +
                           result.head.fault_count * sizeof(rk1_health_fault));
        const uint8_t *at = data.data() + sizeof(result.head);
        for (uint32_t i = 0; i < result.head.app_count; ++i, at += sizeof(rk1_health_app)) {
            result.apps.emplace_back();
            std::memcpy(&result.apps.back(), at, sizeof(rk1_health_app));
        }
        for (uint32_t i = 0; i < result.head.fault_count; ++i, at += sizeof(rk1_health_fault)) {
            result.faults.emplace_back();
            std::memcpy(&result.faults.back(), at, sizeof(rk1_health_fault));
        }
        return result;
    }
    ~Bench() {
        for (App *app : apps) {
            delete app;
        }
    }

    uint64_t now = 1000 * SECOND;
    Monitor monitor;
    uint32_t interval;
    bool sampling = true;
    std::vector<App *> apps;
};

// ---- conditions and heartbeats --------------------------------------------------------------------------------------

void test_condition() {
    using Change = Condition::Change;
    Condition condition;
    CHECK(condition.update(false, 0, 10, 10) == Change::None);
    CHECK(condition.update(true, 100, 10, 20) == Change::None);
    CHECK(condition.update(true, 109, 10, 20) == Change::None);
    CHECK(condition.update(false, 110, 10, 20) == Change::None);   // was not wrong for long enough: starts again
    CHECK(condition.update(true, 120, 10, 20) == Change::None);
    CHECK(condition.update(true, 130, 10, 20) == Change::Raised);
    CHECK(condition.active());
    CHECK(condition.update(false, 200, 10, 20) == Change::None);
    CHECK(condition.update(false, 220, 10, 20) == Change::None);   // exactly as long as required is not longer
    CHECK(condition.update(false, 221, 10, 20) == Change::Ended);
    CHECK(!condition.active());
    CHECK(condition.update(true, 300, 0, 0) == Change::Raised);    // no delay asked for
}

void test_healthy() {
    Bench bench;
    bench.add("fast", 10);
    bench.add("equal", 250);       // as often as the service looks
    bench.add("slow", 5000, 1);
    bench.run(3600);
    const Report report = bench.report();
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_HEALTHY);
    CHECK_IS(report.head.app_count, 3);
    CHECK_IS(report.head.fault_count, 0);
    CHECK_IS(report.head.missed_heartbeats, 0);
    CHECK_IS(lines_with("fault"), 0);
    for (const rk1_health_app &app : report.apps) {
        CHECK_IS(app.condition, RK1_HEALTH_CONDITION_OK);
        CHECK(app.heartbeat_age_ns <= app.heartbeat_period_ms * MILLISECOND);
        CHECK_IS(app.progress, app.heartbeats);
        CHECK(app.longest_silence_ns <= app.heartbeat_period_ms * MILLISECOND);
    }
    CHECK(report.apps[0].heartbeats >= 359990);
}

// Heartbeats that are 40 ms early or late, at the smallest tolerance: neither faults nor missed heartbeats
void test_jitter() {
    Bench bench;
    Bench::App &app = bench.add("jitter", 250, 1);
    app.beating = false;
    unsigned seed = 1;
    uint64_t due = bench.now + 250 * MILLISECOND;
    for (int i = 0; i < 20000; ++i) {
        const auto jitter = static_cast<int64_t>(rand_r(&seed) % 81) - 40;
        const uint64_t at = due + static_cast<uint64_t>(jitter * static_cast<int64_t>(MILLISECOND));
        while (bench.now < at) {
            bench.now += MILLISECOND;
            if ((bench.now / MILLISECOND) % bench.interval == 0) {
                bench.look();
            }
        }
        ++app.block.heartbeats;
        due += 250 * MILLISECOND;
    }
    CHECK_IS(lines_with("fault"), 0);
    CHECK_IS(bench.report().head.missed_heartbeats, 0);
}

void test_hang() {
    Bench bench;
    Bench::App &app = bench.add("navigation", 100, 2);   // limit 300 ms
    bench.run(5);
    app.beating = false;
    bench.run(0.25);
    CHECK_IS(bench.report().head.overall, RK1_HEALTH_OVERALL_HEALTHY);   // two missing heartbeats are allowed
    bench.run(0.55);
    Report report = bench.report();
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_FAULT);
    CHECK_IS(report.head.stopped_apps, 1);
    CHECK_IS(report.head.active_faults, 1);
    CHECK_IS(report.apps[0].condition, RK1_HEALTH_CONDITION_STOPPED);
    const rk1_health_fault *fault = report.fault(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "navigation");
    if (CHECK(fault != nullptr)) {
        CHECK_IS(fault->active, 1);
        CHECK_IS(fault->severity, RK1_HEALTH_SEVERITY_ERROR);
        CHECK_IS(fault->occurrences, 1);
        CHECK_IS(fault->pid, app.info.pid);
        CHECK_IS(fault->ended_ns, 0);
        CHECK(fault->detail > 300 && fault->detail <= 750);
        CHECK(bench.now - fault->last_ns < SECOND);
    }
    bench.run(60);
    CHECK_IS(lines_with("fault"), 1);   // one line however long it lasts
    CHECK_IS(bench.report().head.active_faults, 1);
    app.beating = true;
    bench.run(0.2);
    CHECK_IS(bench.report().head.active_faults, 1);   // not yet: it must keep beating for longer than the limit
    bench.run(1);
    report = bench.report();
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_HEALTHY);
    CHECK_IS(report.head.stopped_apps, 0);
    CHECK_IS(report.apps[0].condition, RK1_HEALTH_CONDITION_OK);
    fault = report.fault(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "navigation");
    if (CHECK(fault != nullptr)) {
        CHECK_IS(fault->active, 0);
        CHECK(fault->ended_ns > fault->last_ns);
    }
    CHECK_IS(lines_with("fault raised: heartbeat-stopped"), 1);
    CHECK_IS(lines_with("fault ended: heartbeat-stopped"), 1);
    app.beating = false;
    bench.run(2);
    report = bench.report();
    fault = report.fault(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "navigation");
    CHECK(fault != nullptr && fault->occurrences == 2 && fault->active == 1 && fault->first_ns < fault->last_ns);
    CHECK_IS(report.head.fault_count, 1);
}

// One heartbeat now and then is one long fault, not a new one each time
void test_limping() {
    Bench bench;
    Bench::App &app = bench.add("limping", 250, 2);   // limit 750 ms
    bench.run(2);
    app.beating = false;
    for (int i = 0; i < 100; ++i) {
        bench.run(2.013);
        ++app.block.heartbeats;
    }
    CHECK_IS(lines_with("fault raised"), 1);
    CHECK_IS(lines_with("fault ended"), 0);
    CHECK_IS(bench.report().apps[0].condition, RK1_HEALTH_CONDITION_STOPPED);
    bench.sampling = false;
    bench.look();
    for (int i = 0; i < 2; ++i) {
        bench.run(0.25);
        ++app.block.heartbeats;
        bench.look();
    }
    CHECK_IS(lines_with("fault ended"), 0);  // still within the 750 ms recovery window
}

// The service gets no CPU for a while. Applications that kept beating are not to blame, those that stopped are.
// Something else can come in between at any point of a look, and take long: here 5 s, while the application goes on.
void test_interrupted_look() {
    Bench bench;
    bench.add("slow", 1000, 2, 2000);   // a hang after 3 s, a stall after 2 s
    bench.run(4.5);
    bench.sampling = false;
    uint64_t before = bench.now;        // after the time was taken, before the values are read
    bench.run(5);
    bench.monitor.read();
    bench.monitor.judge(before, bench.now);
    bench.sampling = true;
    bench.run(2);
    CHECK_IS(lines_with("raised"), 0);
    bench.sampling = false;             // after the values were read, before they are judged
    before = bench.now;
    bench.monitor.read();
    bench.run(5);
    bench.monitor.judge(before, bench.now);
    bench.sampling = true;
    bench.run(2);
    CHECK_IS(lines_with("raised"), 0);
    const Report report = bench.report();
    CHECK_IS(report.head.missed_heartbeats, 0);
    CHECK(report.apps[0].longest_silence_ns <= 1250 * MILLISECOND);
}

void test_service_held_up() {
    Bench bench;
    Bench::App &good = bench.add("good", 100);
    Bench::App &bad = bench.add("bad", 100);
    bench.run(3);
    bench.sampling = false;
    bad.beating = false;
    bench.run(5);
    bench.sampling = true;
    bench.look();
    CHECK_IS(lines_with("source=good"), 0);
    for (int i = 0; i < 20; ++i) {
        bench.look();   // late calls that come all at once
    }
    CHECK_IS(lines_with("source=good"), 0);
    bench.run(1);
    const Report report = bench.report();
    CHECK(!report.active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "good"));
    CHECK(report.active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "bad"));
    CHECK_IS(report.apps[static_cast<size_t>(good.slot)].missed_heartbeats, 0);
}

void test_slow_counter() {
    Bench bench;
    auto &app = bench.add("sparse", 10, 2);
    app.beating = false;
    for (int n = 0; n < 300; ++n) {
        ++app.block.heartbeats;
        bench.run(0.2);
    }
    auto report = bench.report();
    CHECK(report.active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "sparse"));
    CHECK(report.head.missed_heartbeats > 5000);
    CHECK_IS(lines_with("fault raised: heartbeat-stopped"), 1);
    app.beating = true;
    bench.run(1);
    CHECK_IS(bench.report().head.active_faults, 0);

    // One new beat each 40 ms cannot keep a 30 ms deadline indefinitely, even with extra queries.
    bench.sampling = false;
    app.beating = false;
    for (int n = 0; n < 5; ++n) {
        bench.run(0.04);
        ++app.block.heartbeats;
        bench.look();
    }
    CHECK(bench.report().active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "sparse"));
    for (int n = 0; n < 20; ++n) {
        bench.run(0.04);
        ++app.block.heartbeats;
        bench.look();
    }
    CHECK_IS(lines_with("fault ended: heartbeat-stopped"), 1);  // only the earlier genuine recovery
    CHECK_IS(lines_with("fault raised: heartbeat-stopped"), 2);
    // A valid 28 ms rhythm in 125 ms observations alternates four and five beats. One
    // interval with four is insufficient evidence on its own, but must not reset recovery.
    for (int ms = 1; ms <= 2500; ++ms) {
        bench.now += MILLISECOND;
        if (ms % 28 == 0) {
            ++app.block.heartbeats;
        }
        if (ms % 125 == 0) {
            bench.look();
        }
    }
    CHECK_IS(bench.report().head.active_faults, 0);
    CHECK_IS(lines_with("fault ended: heartbeat-stopped"), 2);
}

// Five heartbeats, a hang, then heartbeats every interval_ms again, with the looks of the default settings. Returns how
// long after the hang the fault ended, in ms; -1: not within for_ms. queries: more looks, at any moment.
int64_t end_of_hang(uint32_t period_ms, uint32_t missed, uint64_t interval_ms, uint64_t hang_ms, uint64_t phase_ms,
                    uint64_t for_ms, bool queries = false) {
    Bench bench;
    bench.sampling = false;
    Bench::App &app = bench.add("rhythm", period_ms, missed);
    app.beating = false;
    const uint64_t resumed_ms = phase_ms + 4 * interval_ms + hang_ms;
    uint64_t next_ms = phase_ms;
    int beats = 0;
    uint32_t random = 1;
    for (uint64_t ms = 1; ms <= resumed_ms + for_ms; ++ms) {
        bench.now += MILLISECOND;
        if (ms == next_ms) {
            ++app.block.heartbeats;
            next_ms = ++beats == 5 ? resumed_ms : ms + interval_ms;
        }
        random = random * 1664525U + 1013904223U;
        if (ms % 125 == 0 || (queries && random >> 28 == 0)) {
            bench.look();
            if (ms >= resumed_ms && lines_with("fault ended") != 0) {
                CHECK_IS(lines_with("fault raised: heartbeat-stopped"), 1);
                return static_cast<int64_t>(ms - resumed_ms);
            }
        }
    }
    CHECK(bench.report().active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "rhythm"));
    return -1;
}

// The gap itself says nothing against the heartbeats after it: the fault ends one limit later, not when they have made
// up for the gap.
void test_recovery_time() {
    struct Rhythm {
        uint32_t period_ms, missed;
        uint64_t interval_ms;
        int64_t longest_ms;   // the limit and two looks; close to the limit it takes some beats to tell them from late ones
    };
    for (const Rhythm &r : {Rhythm {250, 2, 250, 1000}, Rhythm {1000, 2, 1000, 3250}, Rhythm {1000, 1, 1000, 2250},
                            Rhythm {1000, 2, 2500, 3250}, Rhythm {60000, 1, 60000, 120250}, Rhythm {1000, 2, 2900, 9000},
                            Rhythm {5000, 2, 14900, 60000}}) {
        const uint64_t limit_ms = static_cast<uint64_t>(r.period_ms) * (r.missed + 1);
        for (const uint64_t hang_ms : {limit_ms * 3 / 2, limit_ms * 5 / 2}) {   // less and more than two limits
            for (const uint64_t phase_ms : {1U, 40U, 77U, 125U}) {
                const int64_t took_ms = end_of_hang(r.period_ms, r.missed, r.interval_ms, hang_ms, phase_ms, 200000);
                if (!CHECK(took_ms > static_cast<int64_t>(limit_ms) - 125 && took_ms <= r.longest_ms)) {
                    std::printf("  limit %d ms, a hang of %d ms, then every %d ms from %d ms: ended after %d ms\n",
                                static_cast<int>(limit_ms), static_cast<int>(hang_ms), static_cast<int>(r.interval_ms),
                                static_cast<int>(phase_ms), static_cast<int>(took_ms));
                }
            }
        }
    }
}

// Heartbeats that are always a little too late are one fault that lasts, however the looks fall
void test_always_late() {
    for (const uint64_t phase_ms : {1U, 40U, 77U, 125U}) {
        for (const uint64_t interval_ms : {306U, 315U, 330U, 360U}) {
            CHECK_IS(end_of_hang(100, 2, interval_ms, 750, phase_ms, 300000), -1);   // limit 300 ms
            CHECK_IS(end_of_hang(100, 2, interval_ms, 750, phase_ms, 300000, true), -1);
        }
        for (const uint64_t interval_ms : {41U, 43U, 50U, 70U}) {   // limit 40 ms, new ones at every look
            CHECK_IS(end_of_hang(20, 1, interval_ms, 400, phase_ms, 300000), -1);
            CHECK_IS(end_of_hang(20, 1, interval_ms, 400, phase_ms, 300000, true), -1);
        }
    }
}

void test_missed_count() {
    Bench bench;
    Bench::App &app = bench.add("slow", 1000, 2);
    bench.run(10.5);
    app.beating = false;
    bench.run(5);
    const uint64_t during = bench.report().apps[0].missed_heartbeats;
    CHECK(during >= 4 && during <= 5);
    app.beating = true;
    bench.run(10);
    const Report report = bench.report();
    CHECK(report.apps[0].missed_heartbeats >= 4 && report.apps[0].missed_heartbeats <= 6);
    CHECK(report.apps[0].longest_silence_ns >= 5 * SECOND && report.apps[0].longest_silence_ns <= 6 * SECOND);
    bench.leave(app, true);
    CHECK_IS(bench.report().head.missed_heartbeats, report.apps[0].missed_heartbeats);   // kept when the application goes
}

void test_startup() {
    Bench bench;
    Bench::App &app = bench.add("camera", 100);
    app.beating = false;
    bench.run(29);   // an application may prepare itself for a long time before its loop starts
    Report report = bench.report();
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_HEALTHY);
    CHECK_IS(report.apps[0].condition, RK1_HEALTH_CONDITION_STARTING);
    CHECK_IS(report.apps[0].missed_heartbeats, 0);
    bench.run(2);
    report = bench.report();
    CHECK(report.active(RK1_HEALTH_FAULT_STARTUP_TIMEOUT, "camera"));
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_FAULT);
    CHECK_IS(report.apps[0].condition, RK1_HEALTH_CONDITION_STOPPED);
    app.beating = true;
    bench.run(1);
    report = bench.report();
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_HEALTHY);
    CHECK_IS(report.apps[0].condition, RK1_HEALTH_CONDITION_OK);
    CHECK_IS(lines_with("heartbeat-stopped"), 0);
    // Registers again after a restart of the service: it has beaten before, so there is no start to wait for.
    Bench again;
    auto *running = new Bench::App;
    again.apps.push_back(running);
    std::strcpy(running->info.name, "old");
    running->info.heartbeat_period_ms = 100;
    running->info.allowed_missed_heartbeats = 2;
    running->info.startup_timeout_ms = 30000;
    running->block.heartbeats = 12345;
    running->beating = false;
    running->next = again.now;
    running->slot = again.monitor.add(running->info, &running->block, again.now);
    again.run(1);
    CHECK(again.report().active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "old"));
}

void test_progress() {
    Bench bench;
    Bench::App &watched = bench.add("watched", 100, 2, 2000);
    Bench::App &free_app = bench.add("free", 100, 2, 0);
    bench.run(5);
    watched.progressing = free_app.progressing = false;
    bench.run(1.5);
    CHECK_IS(bench.report().head.active_faults, 0);
    bench.run(1);
    Report report = bench.report();
    CHECK(report.active(RK1_HEALTH_FAULT_PROGRESS_STALLED, "watched"));
    CHECK_IS(report.apps[0].condition, RK1_HEALTH_CONDITION_FAILED);
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_FAULT);
    CHECK_IS(report.apps[1].condition, RK1_HEALTH_CONDITION_OK);   // it did not ask for this
    watched.progressing = true;
    bench.run(1);
    CHECK_IS(bench.report().head.active_faults, 0);
    // Without heartbeats there is no progress either: one fault is enough.
    watched.beating = false;
    bench.run(10);
    report = bench.report();
    CHECK(report.active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "watched"));
    CHECK(!report.active(RK1_HEALTH_FAULT_PROGRESS_STALLED, "watched"));
}

// ---- what applications report ---------------------------------------------------------------------------------------

void test_reported_state() {
    Bench bench;
    Bench::App &app = bench.add("sensor");
    app.block.state = RK1_HEALTH_APP_OK;
    bench.run(2);
    app.block.state = RK1_HEALTH_APP_DEGRADED;
    bench.run(0.5);
    Report report = bench.report();
    CHECK(report.active(RK1_HEALTH_FAULT_APP_DEGRADED, "sensor"));
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_DEGRADED);
    CHECK_IS(report.apps[0].condition, RK1_HEALTH_CONDITION_DEGRADED);
    CHECK_IS(report.apps[0].reported_state, RK1_HEALTH_APP_DEGRADED);
    app.block.state = RK1_HEALTH_APP_FAILED;
    bench.run(0.5);
    report = bench.report();
    CHECK(report.active(RK1_HEALTH_FAULT_APP_FAILED, "sensor"));
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_FAULT);
    CHECK_IS(report.apps[0].condition, RK1_HEALTH_CONDITION_FAILED);
    for (int i = 0; i < 100; ++i) {   // hovers: one fault, not a hundred
        app.block.state = i % 2 == 0 ? RK1_HEALTH_APP_OK : RK1_HEALTH_APP_FAILED;
        bench.run(0.5);
    }
    CHECK_IS(lines_with("fault raised: app-failed"), 1);
    app.block.state = RK1_HEALTH_APP_OK;
    bench.run(3);
    CHECK_IS(bench.report().head.overall, RK1_HEALTH_OVERALL_HEALTHY);
    app.block.state = 7;              // no such state
    bench.run(0.5);
    CHECK(bench.report().active(RK1_HEALTH_FAULT_APP_FAILED, "sensor"));
}

void test_fault_bits() {
    Bench bench;
    Bench::App &app = bench.add("imu");
    bench.run(1);
    app.block.fault_bits = 0x1;
    bench.run(0.5);
    Report report = bench.report();
    const rk1_health_fault *fault = report.fault(RK1_HEALTH_FAULT_APP_FAULT_BITS, "imu");
    CHECK(fault != nullptr && fault->active == 1 && fault->detail == 0x1 && fault->severity == RK1_HEALTH_SEVERITY_WARNING);
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_DEGRADED);
    CHECK_IS(report.apps[0].fault_bits, 0x1);
    app.block.fault_bits = 0x5;
    bench.run(0.5);
    report = bench.report();
    fault = report.fault(RK1_HEALTH_FAULT_APP_FAULT_BITS, "imu");
    CHECK(fault != nullptr && fault->detail == 0x5 && fault->occurrences == 1);
    CHECK_IS(lines_with("fault changed: app-fault-bits source=imu"), 1);
    CHECK_IS(lines_with("0x00000005"), 1);
    for (int i = 0; i < 1000; ++i) {   // a flickering bit does not fill the log
        app.block.fault_bits = i % 2 == 0 ? 0x4 : 0x5;
        bench.run(0.25);
    }
    CHECK_IS(lines_with("app-fault-bits"), 2);
    app.block.fault_bits = 0;
    bench.run(3);
    CHECK_IS(bench.report().head.overall, RK1_HEALTH_OVERALL_HEALTHY);
    CHECK_IS(lines_with("fault ended: app-fault-bits"), 1);
    app.block.fault_bits = 0x2;        // a new fault tells its bits again
    bench.run(0.5);
    CHECK_IS(lines_with("fault raised: app-fault-bits"), 2);
}

// ---- applications come and go ---------------------------------------------------------------------------------------

void test_exit() {
    Bench bench;
    Bench::App *app = &bench.add("navigation");
    bench.run(1);
    bench.leave(*app, false);
    Report report = bench.report();   // at once, without waiting for a sample
    const rk1_health_fault *fault = report.fault(RK1_HEALTH_FAULT_APP_EXITED, "navigation");
    CHECK(fault != nullptr && fault->active == 1 && fault->pid == app->info.pid);
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_FAULT);
    CHECK_IS(report.head.app_count, 0);
    CHECK_IS(report.head.apps_exited, 1);
    CHECK_IS(report.head.apps_closed, 0);
    bench.run(3600);
    CHECK(bench.report().active(RK1_HEALTH_FAULT_APP_EXITED, "navigation"));   // stays until it is back
    app = &bench.add("other");
    CHECK(bench.report().active(RK1_HEALTH_FAULT_APP_EXITED, "navigation"));
    app = &bench.add("navigation");
    report = bench.report();
    CHECK(!report.active(RK1_HEALTH_FAULT_APP_EXITED, "navigation"));
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_HEALTHY);
    bench.leave(*app, false);
    report = bench.report();
    fault = report.fault(RK1_HEALTH_FAULT_APP_EXITED, "navigation");
    CHECK(fault != nullptr && fault->active == 1 && fault->occurrences == 2);
    app = &bench.add("navigation");
    bench.run(1);
    bench.leave(*app, true);
    report = bench.report();
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_HEALTHY);   // an orderly end is no fault
    CHECK_IS(report.head.apps_closed, 1);
    CHECK_IS(report.head.apps_exited, 2);
    CHECK_IS(lines_with("application unregistered: navigation"), 1);
}

// The worst active fault decides, in whatever order they come
void test_overall() {
    for (const bool error_first : {true, false}) {
        Bench bench;
        Bench::App &one = bench.add("one");
        Bench::App &two = bench.add("two");
        bench.run(1);
        one.block.state = error_first ? RK1_HEALTH_APP_FAILED : RK1_HEALTH_APP_DEGRADED;
        bench.run(1);
        two.block.state = error_first ? RK1_HEALTH_APP_DEGRADED : RK1_HEALTH_APP_FAILED;
        bench.run(1);
        CHECK_IS(bench.report().head.active_faults, 2);
        CHECK_IS(bench.report().head.overall, RK1_HEALTH_OVERALL_FAULT);
        (error_first ? one : two).block.state = RK1_HEALTH_APP_OK;
        bench.run(3);
        CHECK_IS(bench.report().head.overall, RK1_HEALTH_OVERALL_DEGRADED);
    }
}

// Whatever was wrong with an application ends with it
void test_exit_with_faults() {
    for (const bool closed : {true, false}) {
        Bench bench;
        Bench::App &app = bench.add("camera", 100, 2, 500);
        bench.run(1);
        app.block.state = RK1_HEALTH_APP_FAILED;
        app.block.fault_bits = 3;
        app.beating = false;
        bench.run(2);
        CHECK_IS(bench.report().head.active_faults, 3);
        bench.leave(app, closed);
        const Report report = bench.report();
        CHECK_IS(report.head.active_faults, closed ? 0 : 1);
        CHECK(!report.active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "camera"));
        CHECK_IS(report.active(RK1_HEALTH_FAULT_APP_EXITED, "camera"), !closed);
        CHECK_IS(report.head.overall, closed ? RK1_HEALTH_OVERALL_HEALTHY : RK1_HEALTH_OVERALL_FAULT);
    }
}

void test_same_name() {
    Bench bench;
    Bench::App &first = bench.add("worker", 100, 2, 0, 501);
    Bench::App &second = bench.add("worker", 100, 2, 0, 502);
    bench.run(1);
    second.beating = false;
    bench.run(2);
    Report report = bench.report();
    const rk1_health_fault *fault = report.fault(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "worker");
    CHECK(fault != nullptr && fault->active == 1 && fault->pid == 502);
    CHECK_IS(report.head.stopped_apps, 1);
    first.beating = false;
    bench.run(2);
    report = bench.report();
    fault = report.fault(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "worker");
    CHECK(fault != nullptr && fault->active == 2 && fault->occurrences == 2);
    first.beating = true;
    bench.run(2);
    report = bench.report();
    CHECK(report.active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "worker"));   // the other one is still hanging
    second.beating = true;
    bench.run(2);
    CHECK_IS(bench.report().head.overall, RK1_HEALTH_OVERALL_HEALTHY);
    bench.leave(first, false);
    bench.leave(second, false);
    CHECK_IS(bench.report().head.active_faults, 1);
    bench.add("worker");
    CHECK_IS(bench.report().head.active_faults, 0);
}

void test_places() {
    Bench bench;
    for (unsigned i = 0; i < RK1_HEALTH_MAX_APPS; ++i) {
        CHECK_IS(bench.add(("app-" + std::to_string(i)).c_str()).slot, i);
    }
    CHECK_IS(bench.add("one-too-many").slot, -ENOSPC);
    bench.leave(*bench.apps[17], true);
    CHECK_IS(bench.add("fits-again").slot, 17);
    CHECK_IS(bench.report().head.app_count, RK1_HEALTH_MAX_APPS);
}

// Names that never repeat must not make the service grow, and must not push out what is wrong now
void test_fault_table_limit() {
    Bench bench;
    Bench::App &hanging = bench.add("hanging");
    bench.run(1);
    hanging.beating = false;
    bench.run(1);
    for (int i = 0; i < 1000; ++i) {
        const std::string name = "job-" + std::to_string(i);
        Bench::App &crashed = bench.add(name.c_str());
        bench.now += SECOND;
        bench.leave(crashed, false);
        Bench::App &back = bench.add(name.c_str());
        bench.now += SECOND;
        bench.leave(back, true);
    }
    Report report = bench.report();
    CHECK_IS(report.head.fault_count, RK1_HEALTH_MAX_FAULTS);
    CHECK(report.active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "hanging"));
    CHECK(report.fault(RK1_HEALTH_FAULT_APP_EXITED, "job-999") != nullptr);
    CHECK(report.fault(RK1_HEALTH_FAULT_APP_EXITED, "job-0") == nullptr);
    CHECK(report.faults[0].active != 0);                                       // active ones first
    CHECK(report.faults[1].last_ns >= report.faults[2].last_ns);               // then the latest
    for (int i = 0; i < 1000; ++i) {
        bench.leave(bench.add(("lost-" + std::to_string(i)).c_str()), false);   // now all of them stay active
    }
    report = bench.report();
    CHECK_IS(report.head.fault_count, RK1_HEALTH_MAX_FAULTS);
    CHECK_IS(report.head.active_faults, RK1_HEALTH_MAX_FAULTS + 2);  // 256 exits, excess group, hang
    CHECK(report.active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "hanging"));
    bench.leave(hanging, true);
    for (unsigned i = 0; i < RK1_HEALTH_MAX_FAULTS; ++i) {
        bench.leave(bench.add(("lost-" + std::to_string(i)).c_str()), true);
    }
    report = bench.report();
    CHECK_IS(report.head.active_faults, 1);
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_FAULT);
    CHECK(report.active(RK1_HEALTH_FAULT_APP_EXITED, "[additional exits]"));
}

void test_overflow_recovery() {
    Bench bench;
    for (unsigned i = 0; i < RK1_HEALTH_MAX_FAULTS; ++i) {
        bench.leave(bench.add(("job-" + std::to_string(i)).c_str()), false);
    }
    auto &app = bench.add("hung");
    bench.run(1);
    app.beating = false;
    bench.run(1);
    auto report = bench.report();
    CHECK_IS(report.head.fault_count, RK1_HEALTH_MAX_FAULTS);
    CHECK_IS(report.head.active_faults, RK1_HEALTH_MAX_FAULTS + 1);
    CHECK(report.active(RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, "hung"));
    for (unsigned i = 0; i < RK1_HEALTH_MAX_FAULTS; ++i) {
        bench.leave(bench.add(("job-" + std::to_string(i)).c_str()), true);
    }
    report = bench.report();
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_FAULT);
    CHECK_IS(report.head.active_faults, 1);
    CHECK_IS(report.head.stopped_apps, 1);
    app.beating = true;
    bench.run(2);
    CHECK_IS(bench.report().head.overall, RK1_HEALTH_OVERALL_HEALTHY);
}

// ---- the board ------------------------------------------------------------------------------------------------------

// Gives the monitor one reading a second
void pass(Bench &bench, SystemState &state, int seconds) {
    for (int i = 0; i < seconds; ++i) {
        bench.now += SECOND;
        bench.monitor.system(state, bench.now);
    }
}

void test_temperature() {
    Config config;
    config.temperature_limit_c = 85;
    Bench bench(config);
    SystemState state;
    pass(bench, state, 10);
    CHECK_IS(bench.report().head.temperature_millicelsius, RK1_HEALTH_NO_TEMPERATURE);
    state.temperature_millicelsius = -5000;
    pass(bench, state, 10);
    CHECK_IS(bench.report().head.temperature_millicelsius, -5000);
    CHECK_IS(bench.report().head.active_faults, 0);
    state.temperature_millicelsius = 90000;
    pass(bench, state, 1);
    CHECK_IS(bench.report().head.active_faults, 0);   // one reading may be wrong
    state.temperature_millicelsius = 84000;
    pass(bench, state, 1);
    state.temperature_millicelsius = 85000;
    pass(bench, state, 3);
    const Report report = bench.report();
    CHECK(report.active(RK1_HEALTH_FAULT_TEMPERATURE_HIGH, "temperature"));
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_DEGRADED);
    for (int i = 0; i < 100; ++i) {
        state.temperature_millicelsius = i % 2 == 0 ? 80500 : 85500;
        pass(bench, state, 3);
    }
    CHECK_IS(lines_with("temperature-high"), 1);
    state.temperature_millicelsius = 79000;
    pass(bench, state, 3);
    CHECK_IS(bench.report().head.active_faults, 0);
    config.temperature_limit_c = 0;
    Bench off(config);
    state.temperature_millicelsius = 120000;
    pass(off, state, 10);
    CHECK_IS(off.report().head.active_faults, 0);
}

void test_data_partition() {
    Config config;
    config.data_min_free_mib = 1000;
    Bench bench(config);
    SystemState state;
    state.data_state = RK1_HEALTH_DATA_NOT_MOUNTED;
    pass(bench, state, 29);   // early in the boot it may still be checked or even be made
    CHECK_IS(bench.report().head.active_faults, 0);
    pass(bench, state, 3);
    Report report = bench.report();
    const rk1_health_fault *fault = report.fault(RK1_HEALTH_FAULT_DATA_UNAVAILABLE, "/data");
    CHECK(fault != nullptr && fault->active == 1 && fault->detail == RK1_HEALTH_DATA_NOT_MOUNTED);
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_FAULT);
    CHECK_IS(report.head.data_state, RK1_HEALTH_DATA_NOT_MOUNTED);
    CHECK(!report.active(RK1_HEALTH_FAULT_DATA_LOW_SPACE, "/data"));
    state.data_state = RK1_HEALTH_DATA_OK;
    state.data_free_bytes = 5000ULL << 20;
    state.data_total_bytes = 20000ULL << 20;
    pass(bench, state, 3);
    CHECK_IS(bench.report().head.active_faults, 0);
    state.data_state = RK1_HEALTH_DATA_READ_ONLY;
    pass(bench, state, 4);
    report = bench.report();
    fault = report.fault(RK1_HEALTH_FAULT_DATA_UNAVAILABLE, "/data");
    CHECK(fault != nullptr && fault->active == 1 && fault->detail == RK1_HEALTH_DATA_READ_ONLY && fault->occurrences == 2);
    state.data_state = RK1_HEALTH_DATA_OK;
    pass(bench, state, 3);
    state.data_free_bytes = 999ULL << 20;
    pass(bench, state, 4);
    report = bench.report();
    fault = report.fault(RK1_HEALTH_FAULT_DATA_LOW_SPACE, "/data");
    CHECK(fault != nullptr && fault->active == 1 && fault->detail == 999);
    CHECK_IS(report.head.overall, RK1_HEALTH_OVERALL_DEGRADED);
    CHECK_IS(report.head.data_free_bytes, 999ULL << 20);
    for (int i = 0; i < 100; ++i) {
        state.data_free_bytes = (i % 2 == 0 ? 1050ULL : 950ULL) << 20;
        pass(bench, state, 3);
    }
    CHECK_IS(lines_with("data-low-space"), 1);
    state.data_free_bytes = 1200ULL << 20;
    pass(bench, state, 3);
    CHECK_IS(bench.report().head.overall, RK1_HEALTH_OVERALL_HEALTHY);
    state.data_state = RK1_HEALTH_DATA_NOT_MOUNTED;
    pass(bench, state, 1);
    CHECK_IS(bench.report().head.active_faults, 0);
    pass(bench, state, 2);
    CHECK(bench.report().active(RK1_HEALTH_FAULT_DATA_UNAVAILABLE, "/data"));
    state.data_state = RK1_HEALTH_DATA_OK;
    pass(bench, state, 3);
    CHECK_IS(bench.report().head.active_faults, 0);
}

void test_links() {
    Config config;
    config.links = {"eth0", "can0"};
    Bench bench(config);
    SystemState state;
    state.links.resize(2);
    pass(bench, state, 29);   // the ports come up some time after the start
    CHECK_IS(bench.report().head.active_faults, 0);
    CHECK_IS(bench.report().head.links_down, 2);
    state.links[0].up = true;
    pass(bench, state, 5);
    Report report = bench.report();
    CHECK(!report.active(RK1_HEALTH_FAULT_LINK_DOWN, "eth0"));
    CHECK(report.active(RK1_HEALTH_FAULT_LINK_DOWN, "can0"));   // never came up
    CHECK_IS(report.head.links_watched, 2);
    CHECK_IS(report.head.links_down, 1);
    state.links[1].up = true;
    pass(bench, state, 5);
    CHECK_IS(bench.report().head.overall, RK1_HEALTH_OVERALL_HEALTHY);
    state.links[0].up = false;
    state.links[0].down_count = 1;
    pass(bench, state, 1);
    CHECK(bench.report().active(RK1_HEALTH_FAULT_LINK_DOWN, "eth0"));   // at once
    CHECK_IS(bench.report().head.overall, RK1_HEALTH_OVERALL_FAULT);
    state.links[0].up = true;
    pass(bench, state, 2);
    CHECK(bench.report().active(RK1_HEALTH_FAULT_LINK_DOWN, "eth0"));
    pass(bench, state, 3);
    CHECK(!bench.report().active(RK1_HEALTH_FAULT_LINK_DOWN, "eth0"));
    // An interruption between two readings: only the kernel's counter tells.
    state.links[0].down_count = 2;
    pass(bench, state, 1);
    report = bench.report();
    CHECK(report.active(RK1_HEALTH_FAULT_LINK_DOWN, "eth0"));
    CHECK_IS(report.fault(RK1_HEALTH_FAULT_LINK_DOWN, "eth0")->occurrences, 2);
    CHECK_IS(lines_with("short interruption"), 1);
    pass(bench, state, 5);
    CHECK_IS(bench.report().head.overall, RK1_HEALTH_OVERALL_HEALTHY);
    // A counter that is not zero when the service starts belongs to the past.
    Bench later(config);
    state.links[0].down_count = 77;
    pass(later, state, 5);
    CHECK_IS(later.report().head.fault_count, 0);
}

// ---- settings -------------------------------------------------------------------------------------------------------

std::string scratch;   // a folder for the files of these tests

void write(const std::string &path, const std::string &text) {
    std::string folder;
    for (size_t slash = path.find('/', 1); slash != std::string::npos; slash = path.find('/', slash + 1)) {
        mkdir(path.substr(0, slash).c_str(), 0755);
    }
    std::ofstream(path) << text;
}

void test_config() {
    const std::string path = scratch + "/test.conf";
    Config config;
    std::vector<std::string> problems;
    write(path, "# comment\n\n sample_interval_ms = 100 # behind it\r\ntemperature_limit_c=70\r\ndata_path=/mnt/disk\n"
                "data_min_free_mib=5\nlinks = eth0 , can0,eth0\n");
    load_config(path, config, problems);
    CHECK_IS(problems.size(), 0);
    CHECK_IS(config.sample_interval_ms, 100);
    CHECK_IS(config.temperature_limit_c, 70);
    CHECK(config.data_path == "/mnt/disk");
    CHECK_IS(config.data_min_free_mib, 5);
    CHECK(config.links == (std::vector<std::string> {"eth0", "can0"}));

    write(path, "links=\ndata_path=\n");
    problems.clear();
    load_config(path, config, problems);
    CHECK_IS(problems.size(), 0);
    CHECK(config.links.empty() && config.data_path.empty());

    // Every mistake is reported with its line and changes nothing.
    const Config defaults;
    for (const char *wrong : {"sample_interval_ms=49", "sample_interval_ms=1001", "sample_interval_ms=", "sample_interval_ms=1e2",
                              "sample_interval_ms=-1", "temperature_limit_c=200", "data_path=data", "links=eth0,,eth1",
                              "links=../x", "links=averyveryverylongname", "fault_debounce_samples=2", "nonsense"}) {
        Config changed;
        problems.clear();
        write(path, std::string("\n") + wrong + "\n");
        load_config(path, changed, problems);
        CHECK_IS(problems.size(), 1);
        CHECK(!problems.empty() && problems[0].find(":2: ") != std::string::npos && problems[0].find(wrong) != std::string::npos);
        CHECK_IS(changed.sample_interval_ms, defaults.sample_interval_ms);
        CHECK_IS(changed.temperature_limit_c, defaults.temperature_limit_c);
        CHECK(changed.data_path == defaults.data_path && changed.links == defaults.links);
    }
    problems.clear();
    load_config(scratch + "/no-such-file", config, problems);
    CHECK_IS(problems.size(), 1);
}

// ---- readings -------------------------------------------------------------------------------------------------------

void test_reader() {
    const std::string root = scratch + "/root";
    Config config;
    config.links = {"eth0", "eth1", "eth2", "can0"};
    write(root + "/proc/stat", "cpu  1000 0 0 9000 0 0 0 0 0 0\ncpu0 1 1 1 1 1 1 1 1 1 1\n");
    write(root + "/proc/meminfo", "MemTotal:        8000000 kB\nMemFree:          100000 kB\nMemAvailable:    6000000 kB\n");
    write(root + "/sys/class/net/eth0/carrier", "1\n");
    write(root + "/sys/class/net/eth0/carrier_down_count", "3\n");
    write(root + "/sys/class/net/eth1/carrier", "0\n");
    write(root + "/sys/class/net/can0/carrier", "");          // reading fails while the interface is switched off
    write(root + "/sys/class/net/dummy0/carrier", "0\n");     // nobody asked for it
    mkdir((root + "/data").c_str(), 0755);
    SystemReader reader(config, root);
    SystemState state = reader.read();
    CHECK_IS(state.cpu_permille, 0);                          // nothing to compare with yet
    CHECK_IS(state.memory_used_permille, 250);
    CHECK_IS(state.temperature_millicelsius, RK1_HEALTH_NO_TEMPERATURE);
    CHECK_IS(state.links.size(), 4);
    CHECK(state.links[0].up && state.links[0].down_count == 3);
    CHECK(!state.links[1].up && !state.links[2].up && !state.links[3].up);
    // A folder on the root file system is not the data partition, and its free space means nothing.
    CHECK_IS(state.data_state, RK1_HEALTH_DATA_NOT_MOUNTED);
    CHECK_IS(state.data_total_bytes, 0);

    write(root + "/proc/stat", "cpu  1100 50 50 9700 100 0 0 0 0 0\n");   // 200 of 1000 ticks busy
    write(root + "/sys/class/thermal/thermal_zone0/temp", "-12500\n");
    state = reader.read();
    CHECK_IS(state.cpu_permille, 200);
    CHECK_IS(state.temperature_millicelsius, -12500);
    write(root + "/sys/class/thermal/thermal_zone1/temp", "48300\n");
    write(root + "/sys/class/thermal/thermal_zone2/temp", "");             // a sensor that cannot be read
    write(root + "/sys/class/thermal/thermal_zone3/temp", "31000\n");
    write(root + "/sys/class/thermal/cooling_device0/temp", "99000\n");
    state = reader.read();
    CHECK_IS(state.temperature_millicelsius, 48300);

    config.data_path = "/dev/shm";
    state = SystemReader(config, "").read();
    CHECK_IS(state.data_state, RK1_HEALTH_DATA_OK);
    CHECK(state.data_total_bytes > 0 && state.data_free_bytes <= state.data_total_bytes);
    config.data_path = "/";
    CHECK_IS(SystemReader(config, "").read().data_state, RK1_HEALTH_DATA_OK);
    config.data_path = "";
    CHECK_IS(SystemReader(config, "").read().data_state, RK1_HEALTH_DATA_NOT_WATCHED);
}

// Mounts, makes read-only and unmounts a partition, in a namespace of its own that needs no privileges
void test_reader_mounts() {
    const std::string root = scratch + "/root";
    mkdir((root + "/data").c_str(), 0755);
    std::fflush(stdout);
    const pid_t child = fork();
    if (child == 0) {
        const uid_t uid = getuid();
        if (unshare(CLONE_NEWUSER | CLONE_NEWNS) != 0) {
            _exit(77);
        }
        std::ofstream("/proc/self/setgroups") << "deny";
        std::ofstream("/proc/self/uid_map") << "0 " << uid << " 1\n";
        const std::string data = root + "/data";
        if (mount("tmpfs", data.c_str(), "tmpfs", 0, "size=64m") != 0) {
            _exit(77);
        }
        SystemReader reader(Config(), root);
        const SystemState usable = reader.read();
        CHECK_IS(usable.data_state, RK1_HEALTH_DATA_OK);
        CHECK_IS(usable.data_total_bytes, 64 << 20);
        CHECK(usable.data_free_bytes > 60 << 20);
        CHECK_IS(mount(nullptr, data.c_str(), nullptr, MS_REMOUNT | MS_RDONLY, nullptr), 0);
        CHECK_IS(reader.read().data_state, RK1_HEALTH_DATA_READ_ONLY);
        CHECK_IS(umount(data.c_str()), 0);
        CHECK_IS(reader.read().data_state, RK1_HEALTH_DATA_NOT_MOUNTED);
        std::fflush(stdout);
        _exit(failures == 0 ? 0 : 1);
    }
    int status = 0;
    if (!CHECK(child > 0 && waitpid(child, &status, 0) == child)) {
        return;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 77) {
        std::printf("  [SKIPPED] this system does not let ordinary users mount in a namespace of their own\n");
        return;
    }
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

}  // namespace

int main() {
    char folder[] = "/tmp/rk1-health-logic-XXXXXX";
    if (mkdtemp(folder) == nullptr) {
        std::perror("mkdtemp");
        return 1;
    }
    scratch = folder;
    const std::pair<const char *, std::function<void()>> tests[] = {
        {"condition", test_condition},       {"healthy", test_healthy},
        {"jitter", test_jitter},             {"hang", test_hang},
        {"limping", test_limping},           {"service held up", test_service_held_up},
        {"interrupted look", test_interrupted_look},
        {"missed count", test_missed_count}, {"startup", test_startup},
        {"progress", test_progress},         {"reported state", test_reported_state},
        {"fault bits", test_fault_bits},     {"exit", test_exit},
        {"overall", test_overall},           {"exit with faults", test_exit_with_faults},
        {"same name", test_same_name},
        {"places", test_places},             {"fault table limit", test_fault_table_limit},
        {"overflow recovery", test_overflow_recovery}, {"slow counter", test_slow_counter},
        {"recovery time", test_recovery_time}, {"always late", test_always_late},
        {"temperature", test_temperature},   {"data partition", test_data_partition},
        {"links", test_links},               {"config", test_config},
        {"reader", test_reader},             {"reader mounts", test_reader_mounts},
    };
    for (const auto &test : tests) {
        const int before = failures;
        test.second();
        std::printf("%-18s %s\n", test.first, failures == before ? "ok" : "FAILED");
    }
    const std::string cleanup = std::string("rm -rf ") + folder;
    if (std::system(cleanup.c_str()) != 0) {
        std::printf("could not remove %s\n", folder);
    }
    std::printf("%d checks, %d unexpected\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
