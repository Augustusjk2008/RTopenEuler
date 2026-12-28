#include "monitor.h"

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "names.h"

namespace rk1::health {
namespace {

constexpr uint64_t STATE_CLEAR_AFTER = SECOND;             // a state or fault bits reported by the application
constexpr uint64_t TEMPERATURE_RAISE_AFTER = 2 * SECOND;
constexpr int32_t TEMPERATURE_MARGIN = 5000;               // in 1/1000 degree
constexpr uint64_t BOOT_GRACE = 30 * SECOND;               // for the data partition to be mounted and links to come up
constexpr uint64_t DATA_RAISE_AFTER = 2 * SECOND;
constexpr uint64_t LINK_CLEAR_AFTER = 2 * SECOND;

double seconds(uint64_t ns) {
    return static_cast<double>(ns) / 1e9;
}

uint32_t milliseconds(uint64_t ns) {
    return static_cast<uint32_t>(std::min<uint64_t>(ns / MILLISECOND, UINT32_MAX));
}

// 0 when begin is the later one
uint64_t elapsed(uint64_t begin, uint64_t now) {
    return now > begin ? now - begin : 0;
}

uint32_t load(const uint32_t &value) {
    return __atomic_load_n(&value, __ATOMIC_RELAXED);
}

uint64_t load(const uint64_t &value) {
    return __atomic_load_n(&value, __ATOMIC_RELAXED);
}

}  // namespace

Condition::Change Condition::update(bool wrong, uint64_t now, uint64_t raise_after, uint64_t clear_after) {
    if (wrong == active_) {
        changing_ = false;
        return Change::None;
    }
    if (!changing_) {
        changing_ = true;
        since_ = now;
    }
    const uint64_t held = now - since_;
    if (wrong ? held < raise_after : held <= clear_after) {
        return Change::None;
    }
    active_ = wrong;
    changing_ = false;
    return wrong ? Change::Raised : Change::Ended;
}

Monitor::Monitor(const Config &config, uint64_t now, Logger logger)
    : config_(config), logger_(logger), started_ns_(now), links_(config.links.size()) {
    // Only exits can outlive the source. Reserve room for those, every app watch and every board watch.
    faults_.reserve(RK1_HEALTH_MAX_FAULTS + WATCHES * apps_.size() + 3 + links_.size());
}

// ---- faults ---------------------------------------------------------------------------------------------------------

rk1_health_fault *Monitor::find_fault(uint32_t code, const char *source) {
    for (rk1_health_fault &fault : faults_) {
        if (fault.code == code && std::strcmp(fault.source, source) == 0) {
            return &fault;
        }
    }
    return nullptr;
}

// A new entry. When the table is full, the one that ended first makes room: names that never repeat cannot make the
// service grow. Live conditions keep their own records even when the wire report cannot fit them all.
rk1_health_fault *Monitor::make_fault(uint32_t code, const char *source) {
    rk1_health_fault *place = nullptr;
    if (faults_.size() < RK1_HEALTH_MAX_FAULTS) {
        faults_.emplace_back();
        place = &faults_.back();
    } else {
        for (rk1_health_fault &fault : faults_) {
            if (fault.active == 0 && (place == nullptr || fault.ended_ns < place->ended_ns)) {
                place = &fault;
            }
        }
        if (place == nullptr) {
            faults_.emplace_back();
            place = &faults_.back();
        }
        *place = rk1_health_fault {};
    }
    place->code = code;
    place->severity = fault_severity(code);
    std::snprintf(place->source, sizeof(place->source), "%s", source);
    return place;
}

void Monitor::log(int priority, const char *format, ...) {
    char line[400];
    va_list values;
    va_start(values, format);
    std::vsnprintf(line, sizeof(line), format, values);
    va_end(values);
    logger_(priority, line);
}

void Monitor::raise(uint32_t code, const char *source, int32_t pid, uint32_t detail, uint64_t now, const char *format, ...) {
    char why[160];
    va_list values;
    va_start(values, format);
    std::vsnprintf(why, sizeof(why), format, values);
    va_end(values);
    rk1_health_fault *fault = find_fault(code, source);
    // A sequence of exits with unique names is unbounded. Keep a single latched error for the excess:
    // we cannot prove recovery by name once we have stopped keeping names. Never lose a live watch.
    if (code == RK1_HEALTH_FAULT_APP_EXITED && (fault == nullptr || !fault->active) &&
        std::count_if(faults_.begin(), faults_.end(), [](const rk1_health_fault &f) {
            return f.code == RK1_HEALTH_FAULT_APP_EXITED && f.active;
        }) >= RK1_HEALTH_MAX_FAULTS) {
        fault = &extra_exits_;
        if (!fault->active) {
            fault->code = code;
            fault->severity = fault_severity(code);
            std::strcpy(fault->source, "[additional exits]");
            log(3, "too many distinct exits: further exits grouped until service restart");
        }
    }
    if (fault == nullptr) {
        fault = make_fault(code, source);
    }
    if (fault->occurrences == 0) {
        fault->first_ns = now;
    }
    const uint32_t count = ++fault->occurrences;
    ++fault->active;
    fault->last_ns = now;
    fault->ended_ns = 0;
    fault->pid = pid;
    fault->detail = detail;
    log(fault_severity(code) == RK1_HEALTH_SEVERITY_ERROR ? 3 : 4, "fault raised: %s source=%s pid=%d count=%u: %s",
        fault_name(code), source, pid, count, why);
}

void Monitor::clear(uint32_t code, const char *source, int32_t pid, uint64_t now, const char *why) {
    rk1_health_fault *fault = find_fault(code, source);
    double lasted = 0;
    if (fault != nullptr && fault->active != 0) {
        lasted = seconds(now - fault->last_ns);
        if (--fault->active == 0) {
            fault->ended_ns = now;
        }
    }
    log(6, "fault ended: %s source=%s pid=%d after %.1f s: %s", fault_name(code), source, pid, lasted, why);
}

bool Monitor::begins(Condition &condition, uint32_t code, const char *source, int32_t pid, bool wrong, uint64_t now,
                     uint64_t raise_after, uint64_t clear_after) {
    const Condition::Change change = condition.update(wrong, now, raise_after, clear_after);
    if (change == Condition::Change::Ended) {
        clear(code, source, pid, now, "back to normal");
    }
    return change == Condition::Change::Raised;
}

// ---- applications ---------------------------------------------------------------------------------------------------

namespace {
constexpr uint32_t WATCH_CODES[] = {
    RK1_HEALTH_FAULT_HEARTBEAT_STOPPED, RK1_HEALTH_FAULT_STARTUP_TIMEOUT, RK1_HEALTH_FAULT_PROGRESS_STALLED,
    RK1_HEALTH_FAULT_APP_FAILED,        RK1_HEALTH_FAULT_APP_DEGRADED,    RK1_HEALTH_FAULT_APP_FAULT_BITS,
};
}

int Monitor::add(const AppInfo &info, const rk1_health_block *block, uint64_t now) {
    static_assert(sizeof(WATCH_CODES) / sizeof(WATCH_CODES[0]) == WATCHES);
    const auto place = std::find_if(apps_.begin(), apps_.end(), [](const App &app) { return !app.used; });
    if (place == apps_.end()) {
        log(4, "application refused, all %u places are taken: %s pid=%d", RK1_HEALTH_MAX_APPS, info.name, info.pid);
        return -ENOSPC;
    }
    App &app = *place;
    app = App {};
    app.used = true;
    app.info = info;
    app.block = block;
    // The counters are taken for 0. An application that registers again after a restart of the service has been running
    // for a while; the first look finds that out.
    app.registered_ns = app.beat_ns = app.progress_ns = now;
    log(6, "application registered: %s%s%s pid=%d uid=%u, a heartbeat every %u ms, %u may be missing", info.name,
        info.version[0] != '\0' ? " " : "", info.version, info.pid, info.uid, info.heartbeat_period_ms,
        info.allowed_missed_heartbeats);
    // It is back: every earlier crash under this name is over.
    const rk1_health_fault *exited = find_fault(RK1_HEALTH_FAULT_APP_EXITED, info.name);
    while (exited != nullptr && exited->active != 0) {
        clear(RK1_HEALTH_FAULT_APP_EXITED, info.name, info.pid, now, "an application of this name has registered");
    }
    return static_cast<int>(place - apps_.begin());
}

void Monitor::remove(int slot, bool closed, uint64_t now) {
    App &app = apps_[static_cast<size_t>(slot)];
    if (!app.used) {
        return;
    }
    for (int watch = 0; watch < WATCHES; ++watch) {
        if (app.watch[watch].active()) {
            clear(WATCH_CODES[watch], app.info.name, app.info.pid, now, "the application is gone");
        }
    }
    missed_by_gone_apps_ += app.missed + app.missing;
    if (closed) {
        ++apps_closed_;
        log(6, "application unregistered: %s pid=%d", app.info.name, app.info.pid);
    } else {
        ++apps_exited_;
        raise(RK1_HEALTH_FAULT_APP_EXITED, app.info.name, app.info.pid, 0, now,
              "the process ended without unregistering");
    }
    app = App {};
}

bool Monitor::begins(App &app, Watch watch, bool wrong, uint64_t now, uint64_t clear_after) {
    return begins(app.watch[watch], WATCH_CODES[watch], app.info.name, app.info.pid, wrong, now, 0, clear_after);
}

void Monitor::read() {
    for (App &app : apps_) {
        if (app.used) {
            app.seen.beats = load(app.block->heartbeats);
            app.seen.progress = load(app.block->progress);
            app.seen.state = load(app.block->state);
            app.seen.fault_bits = load(app.block->fault_bits);
        }
    }
}

void Monitor::judge(uint64_t before, uint64_t after) {
    for (App &app : apps_) {
        if (app.used) {
            judge(app, before, after);
        }
    }
    looked_ns_ = before;
}

void Monitor::judge(App &app, uint64_t before, uint64_t after) {
    const uint64_t now = before;
    const char *name = app.info.name;
    const int32_t pid = app.info.pid;
    const uint64_t period = app.info.heartbeat_period_ms * MILLISECOND;
    const uint64_t limit = period * (app.info.allowed_missed_heartbeats + 1);

    // Each additional beat can advance the latest possible time of the last beat by at most one
    // deadline. Carry that bound across observations: even a counter that changes at every look
    // can prove a gap. Use before for proof and after for observations, including interrupted reads.
    const uint64_t delta = app.seen.beats - app.beats;
    const uint64_t span = elapsed(app.latest_ns, before);
    const bool too_few = app.started && span > limit && (span - 1) / limit > delta;
    // A gap that an earlier look has proven is over with the first new beat, and says nothing against the beats after it.
    const bool resumed = app.silent && delta != 0;
    const bool overdue = too_few && !resumed;
    app.silent = overdue && delta == 0;
    if (delta != 0) {
        if (too_few) {
            const uint64_t due = elapsed(app.beat_ns, before) / period;
            app.missing = std::max(app.missing, due > delta ? due - delta : 1);
        }
        // Compare before multiplying, since the counter is supplied by the application.
        const auto advance = [limit, after](uint64_t from, uint64_t beats) {
            return beats > elapsed(from, after) / limit ? after : from + beats * limit;
        };
        app.latest_ns = !app.started || too_few || resumed ? after : advance(app.latest_ns, delta);
        // The same from the other side, to prove that beats are in time again: after a gap the first one counts from the
        // look before it, the earliest it can have come. Beats that are always late never catch up with the clock.
        app.steady_ns = overdue ? looked_ns_ : resumed ? advance(looked_ns_, delta - 1) : advance(app.steady_ns, delta);
        app.missed += app.missing;
        app.missing = 0;
        app.beats = app.seen.beats;
        app.beat_ns = after;
        if (!app.started) {
            app.started = true;
            app.progress_ns = after;
        }
    }
    // There was no heartbeat between beat_ns and now. The real silence is never shorter than this, so a service that is
    // held up for a while cannot accuse an application that kept beating.
    const uint64_t silence = elapsed(app.beat_ns, now);
    if (app.started) {
        app.longest_silence_ns = std::max(app.longest_silence_ns, silence);
        app.missing = 2 * silence > period ? (2 * silence - period) / (2 * period) : 0;
    }
    const uint64_t startup = app.info.startup_timeout_ms * MILLISECOND;
    if (begins(app, STARTUP, !app.started && silence > startup, now, 0)) {
        raise(WATCH_CODES[STARTUP], name, pid, milliseconds(silence), now,
              "no heartbeat within %.1f s after registering", seconds(startup));
    }
    // The fault ends when beats have kept coming for longer than the limit and were in time altogether. Only proven
    // lateness starts that again. A slow-looking interval can be offset by the next (e.g. alternating 4 and 5 beats per
    // look): defer the verdict until the beats have caught up.
    const bool recovering = app.watch[HEARTBEAT].active();
    const bool caught_up = app.steady_ns >= app.beat_ns;
    if ((!recovering || overdue || resumed || caught_up) && begins(app, HEARTBEAT, overdue, now, limit)) {
        if (silence > limit) {
            raise(WATCH_CODES[HEARTBEAT], name, pid, milliseconds(silence), now, "no heartbeat for %.2f s, limit %.2f s",
                  seconds(silence), seconds(limit));
        } else {
            raise(WATCH_CODES[HEARTBEAT], name, pid, milliseconds(limit), now,
                  "too few heartbeats to meet the %.3f s limit", seconds(limit));
        }
    }

    if (app.seen.progress != app.progress) {
        app.progress = app.seen.progress;
        app.progress_ns = after;
    }
    if (app.info.progress_timeout_ms != 0 && app.started && !app.watch[HEARTBEAT].active()) {
        const uint64_t allowed = app.info.progress_timeout_ms * MILLISECOND;
        const uint64_t unchanged = elapsed(app.progress_ns, now);
        if (begins(app, PROGRESS, unchanged > allowed, now, 0)) {
            raise(WATCH_CODES[PROGRESS], name, pid, milliseconds(unchanged), now,
                  "progress has been %" PRIu64 " for %.2f s, limit %.2f s", app.progress, seconds(unchanged),
                  seconds(allowed));
        }
    }

    // A state that does not exist can only come from a program that does not use the library: no reason for trust.
    app.state = app.seen.state;
    if (begins(app, FAILED, app.state >= RK1_HEALTH_APP_FAILED, now, STATE_CLEAR_AFTER)) {
        raise(WATCH_CODES[FAILED], name, pid, app.state, now, "the application reports state %u (%s)", app.state,
              app_state_name(app.state));
    }
    if (begins(app, DEGRADED, app.state == RK1_HEALTH_APP_DEGRADED, now, STATE_CLEAR_AFTER)) {
        raise(WATCH_CODES[DEGRADED], name, pid, app.state, now, "the application reports state %u (%s)", app.state,
              app_state_name(app.state));
    }

    app.fault_bits = app.seen.fault_bits;
    if (begins(app, FAULT_BITS, app.fault_bits != 0, now, STATE_CLEAR_AFTER)) {
        app.reported_bits = app.fault_bits;
        raise(WATCH_CODES[FAULT_BITS], name, pid, app.fault_bits, now, "the application reports fault bits 0x%08x",
              app.fault_bits);
    } else if (app.fault_bits != 0) {
        if (rk1_health_fault *fault = find_fault(WATCH_CODES[FAULT_BITS], name)) {
            fault->detail = app.fault_bits;
        }
        // Only bits that are new go to the log: a bit that flickers cannot fill it.
        if ((app.fault_bits & ~app.reported_bits) != 0) {
            app.reported_bits |= app.fault_bits;
            log(4, "fault changed: %s source=%s pid=%d: the application reports fault bits 0x%08x",
                fault_name(WATCH_CODES[FAULT_BITS]), name, pid, app.fault_bits);
        }
    }
}

// ---- the board ------------------------------------------------------------------------------------------------------

void Monitor::system(const SystemState &state, uint64_t now) {
    system_ = state;

    if (config_.temperature_limit_c != 0 && state.temperature_millicelsius != RK1_HEALTH_NO_TEMPERATURE) {
        const int32_t limit = static_cast<int32_t>(config_.temperature_limit_c) * 1000;
        const int32_t edge = hot_.active() ? limit - TEMPERATURE_MARGIN : limit;
        constexpr uint32_t code = RK1_HEALTH_FAULT_TEMPERATURE_HIGH;
        if (begins(hot_, code, "temperature", 0, state.temperature_millicelsius >= edge, now, TEMPERATURE_RAISE_AFTER, 0)) {
            raise(code, "temperature", 0, static_cast<uint32_t>(state.temperature_millicelsius), now, "%.1f C, limit %u C",
                  state.temperature_millicelsius / 1000.0, config_.temperature_limit_c);
        }
    }

    if (state.data_state != RK1_HEALTH_DATA_NOT_WATCHED) {
        const char *path = config_.data_path.c_str();
        data_seen_ = data_seen_ || state.data_state != RK1_HEALTH_DATA_NOT_MOUNTED;
        const uint64_t wait = data_seen_ ? DATA_RAISE_AFTER : BOOT_GRACE;
        if (begins(data_lost_, RK1_HEALTH_FAULT_DATA_UNAVAILABLE, path, 0, state.data_state != RK1_HEALTH_DATA_OK, now,
                   wait, 0)) {
            raise(RK1_HEALTH_FAULT_DATA_UNAVAILABLE, path, 0, state.data_state, now, "%s", data_state_name(state.data_state));
        }
        if (state.data_state != RK1_HEALTH_DATA_NOT_MOUNTED && config_.data_min_free_mib != 0) {
            const uint64_t free_mib = state.data_free_bytes >> 20;
            const uint64_t least = config_.data_min_free_mib;
            const uint64_t edge = data_low_.active() ? least + least / 10 : least;
            if (begins(data_low_, RK1_HEALTH_FAULT_DATA_LOW_SPACE, path, 0, free_mib < edge, now, DATA_RAISE_AFTER, 0)) {
                raise(RK1_HEALTH_FAULT_DATA_LOW_SPACE, path, 0, static_cast<uint32_t>(free_mib), now,
                      "%" PRIu64 " MiB free, limit %" PRIu64 " MiB", free_mib, least);
            }
        }
    }

    for (size_t i = 0; i < links_.size() && i < state.links.size(); ++i) {
        Link &link = links_[i];
        const LinkState &seen = state.links[i];
        const char *name = config_.links[i].c_str();
        // The kernel's counter tells about interruptions that were over before anyone looked.
        const bool dropped = link.known && link.seen_up && seen.down_count != link.down_count;
        link.known = true;
        link.down_count = seen.down_count;
        link.seen_up = link.seen_up || seen.up;
        if (begins(link.condition, RK1_HEALTH_FAULT_LINK_DOWN, name, 0, !seen.up || dropped, now,
                   link.seen_up ? 0 : BOOT_GRACE, LINK_CLEAR_AFTER)) {
            raise(RK1_HEALTH_FAULT_LINK_DOWN, name, 0, static_cast<uint32_t>(seen.down_count), now, "%s",
                  seen.up ? "short interruption" : "no connection");
        }
    }
}

// ---- report ---------------------------------------------------------------------------------------------------------

uint32_t Monitor::condition_of(const App &app) const {
    if (app.watch[HEARTBEAT].active() || app.watch[STARTUP].active()) {
        return RK1_HEALTH_CONDITION_STOPPED;
    }
    if (!app.started) {
        return RK1_HEALTH_CONDITION_STARTING;
    }
    if (app.watch[PROGRESS].active() || app.watch[FAILED].active()) {
        return RK1_HEALTH_CONDITION_FAILED;
    }
    return app.watch[DEGRADED].active() || app.watch[FAULT_BITS].active() ? RK1_HEALTH_CONDITION_DEGRADED
                                                                          : RK1_HEALTH_CONDITION_OK;
}

size_t Monitor::report(uint64_t now, uint8_t *buffer) const {
    rk1_health_report report {};
    size_t used = sizeof(report);
    report.missed_heartbeats = missed_by_gone_apps_;
    for (size_t slot = 0; slot < apps_.size(); ++slot) {
        const App &app = apps_[slot];
        if (!app.used) {
            continue;
        }
        rk1_health_app entry {};
        entry.slot = static_cast<uint32_t>(slot);
        entry.pid = app.info.pid;
        entry.uid = app.info.uid;
        entry.condition = condition_of(app);
        entry.reported_state = app.state;
        entry.fault_bits = app.fault_bits;
        entry.heartbeat_period_ms = app.info.heartbeat_period_ms;
        entry.allowed_missed_heartbeats = app.info.allowed_missed_heartbeats;
        entry.startup_timeout_ms = app.info.startup_timeout_ms;
        entry.progress_timeout_ms = app.info.progress_timeout_ms;
        entry.registered_ns = app.registered_ns;
        entry.process_started_ns = app.info.process_started_ns;
        entry.heartbeats = app.beats;
        entry.heartbeat_age_ns = now - app.beat_ns;
        entry.longest_silence_ns = app.longest_silence_ns;
        entry.missed_heartbeats = app.missed + app.missing;
        entry.progress = app.progress;
        entry.progress_age_ns = now - app.progress_ns;
        std::memcpy(entry.name, app.info.name, sizeof(entry.name));
        std::memcpy(entry.version, app.info.version, sizeof(entry.version));
        std::memcpy(buffer + used, &entry, sizeof(entry));
        used += sizeof(entry);
        ++report.app_count;
        report.missed_heartbeats += entry.missed_heartbeats;
        report.stopped_apps += entry.condition == RK1_HEALTH_CONDITION_STOPPED ? 1U : 0U;
    }

    // Active faults first, the latest of each kind on top
    std::vector<const rk1_health_fault *> order;
    order.reserve(faults_.size() + 1);
    const auto include = [&](const rk1_health_fault &fault) {
        order.push_back(&fault);
        if (fault.active != 0) {
            ++report.active_faults;
            report.overall = std::max(report.overall, fault.severity == RK1_HEALTH_SEVERITY_ERROR
                                                          ? static_cast<uint32_t>(RK1_HEALTH_OVERALL_FAULT)
                                                          : static_cast<uint32_t>(RK1_HEALTH_OVERALL_DEGRADED));
        }
    };
    for (const rk1_health_fault &fault : faults_) {
        include(fault);
    }
    if (extra_exits_.active) {
        include(extra_exits_);
    }
    std::sort(order.begin(), order.end(), [](const rk1_health_fault *a, const rk1_health_fault *b) {
        // Show active board and application watches before old crashes if space is tight.
        if (a->active && b->active && (a->code == RK1_HEALTH_FAULT_APP_EXITED) != (b->code == RK1_HEALTH_FAULT_APP_EXITED)) {
            return a->code != RK1_HEALTH_FAULT_APP_EXITED;
        }
        return (a->active != 0) != (b->active != 0) ? a->active != 0 : a->last_ns > b->last_ns;
    });
    if (order.size() > RK1_HEALTH_MAX_FAULTS) {
        order.resize(RK1_HEALTH_MAX_FAULTS);
    }
    for (const rk1_health_fault *fault : order) {
        std::memcpy(buffer + used, fault, sizeof(*fault));
        used += sizeof(*fault);
    }

    report.header.magic = RK1_HEALTH_MAGIC;
    report.header.version = RK1_HEALTH_PROTOCOL_VERSION;
    report.header.type = RK1_HEALTH_MESSAGE_REPORT;
    report.header.size = static_cast<uint32_t>(used);
    report.now_ns = now;
    report.started_ns = started_ns_;
    report.app_size = sizeof(rk1_health_app);
    report.fault_count = static_cast<uint32_t>(order.size());
    report.fault_size = sizeof(rk1_health_fault);
    report.sample_interval_ms = config_.sample_interval_ms;
    report.apps_closed = apps_closed_;
    report.apps_exited = apps_exited_;
    report.cpu_permille = system_.cpu_permille;
    report.memory_used_permille = system_.memory_used_permille;
    report.temperature_millicelsius = system_.temperature_millicelsius;
    report.data_state = system_.data_state;
    report.data_free_bytes = system_.data_free_bytes;
    report.data_total_bytes = system_.data_total_bytes;
    report.links_watched = static_cast<uint32_t>(config_.links.size());
    for (const LinkState &link : system_.links) {
        report.links_down += link.up ? 0U : 1U;
    }
    std::snprintf(report.service_version, sizeof(report.service_version), "%s", RK1_UAV_HEALTH_VERSION);
    std::memcpy(buffer, &report, sizeof(report));
    return used;
}

}  // namespace rk1::health
