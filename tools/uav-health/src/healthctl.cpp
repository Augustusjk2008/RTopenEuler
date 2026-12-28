// rk1-healthctl: shows the report of the service, and plays an application for tests.
#include <algorithm>
#include <cinttypes>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <unistd.h>
#include <vector>

#include "names.h"

using namespace rk1::health;

namespace {

constexpr int EXIT_UNAVAILABLE = 3;
constexpr int EXIT_USAGE = 64;
constexpr uint32_t QUERY_TIMEOUT_MS = 2000;

struct Report {
    rk1_health_report head {};
    std::vector<rk1_health_app> apps;
    std::vector<rk1_health_fault> faults;
};

// 0, or a negative errno
int read_report(const char *socket_path, Report &report) {
    std::vector<uint8_t> data(RK1_HEALTH_REPORT_MAX);
    const int size = rk1_health_query(socket_path, data.data(), data.size(), QUERY_TIMEOUT_MS);
    if (size < 0) {
        return size;
    }
    std::memcpy(&report.head, data.data(), sizeof(report.head));
    const rk1_health_report &head = report.head;
    const uint64_t apps = static_cast<uint64_t>(head.app_count) * head.app_size;
    const uint64_t faults = static_cast<uint64_t>(head.fault_count) * head.fault_size;
    if (head.app_size < sizeof(rk1_health_app) || head.fault_size < sizeof(rk1_health_fault) ||
        sizeof(head) + apps + faults != static_cast<uint64_t>(size)) {
        return -EPROTO;
    }
    const uint8_t *at = data.data() + sizeof(head);
    report.apps.resize(head.app_count);
    for (rk1_health_app &app : report.apps) {
        std::memcpy(&app, at, sizeof(app));
        at += head.app_size;
    }
    report.faults.resize(head.fault_count);
    for (rk1_health_fault &fault : report.faults) {
        std::memcpy(&fault, at, sizeof(fault));
        at += head.fault_size;
    }
    return 0;
}

uint64_t ago_ms(uint64_t now, uint64_t then) {
    return now > then ? (now - then) / 1000000 : 0;
}

uint64_t boot_age_ms(uint64_t started) {
    struct timespec now {};
    clock_gettime(CLOCK_BOOTTIME, &now);
    return ago_ms(static_cast<uint64_t>(now.tv_sec) * 1000000000U + static_cast<uint64_t>(now.tv_nsec), started);
}

// ---- text -----------------------------------------------------------------------------------------------------------

std::string duration(uint64_t ms) {
    char text[40];
    const uint64_t s = ms / 1000;
    if (s < 60) {
        std::snprintf(text, sizeof(text), "%.1f s", static_cast<double>(ms) / 1000);
    } else if (s < 3600) {
        std::snprintf(text, sizeof(text), "%" PRIu64 "m%02" PRIu64 "s", s / 60, s % 60);
    } else if (s < 86400) {
        std::snprintf(text, sizeof(text), "%" PRIu64 "h%02" PRIu64 "m", s / 3600, s / 60 % 60);
    } else {
        std::snprintf(text, sizeof(text), "%" PRIu64 "d%02" PRIu64 "h", s / 86400, s / 3600 % 24);
    }
    return text;
}

// Pads to a width on the screen, where Chinese characters take two columns.
std::string padded(const std::string &text, size_t width) {
    size_t columns = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const auto byte = static_cast<unsigned char>(text[i]);
        columns += (byte & 0xC0) == 0x80 ? 0 : byte >= 0xE3 ? 2 : 1;
    }
    return columns < width ? text + std::string(width - columns, ' ') : text;
}

void print_text(const Report &report) {
    const rk1_health_report &head = report.head;
    std::string state = overall_name(head.overall);
    for (char &c : state) {
        c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    }
    std::printf("RK1 health: %s, %u active fault%s (service %.16s, running for %s)\n", state.c_str(), head.active_faults,
                head.active_faults == 1 ? "" : "s", head.service_version,
                duration(ago_ms(head.now_ns, head.started_ns)).c_str());
    if (head.active_faults > head.fault_count) {
        std::printf("  %u active faults omitted from the table, see the service journal\n",
                    head.active_faults - head.fault_count);
    }
    std::printf("  cpu %.1f %%  memory %.1f %%  temperature ", head.cpu_permille / 10.0, head.memory_used_permille / 10.0);
    if (head.temperature_millicelsius == RK1_HEALTH_NO_TEMPERATURE) {
        std::printf("no sensor");
    } else {
        std::printf("%.1f C", head.temperature_millicelsius / 1000.0);
    }
    std::printf("  data partition %s", data_state_name(head.data_state));
    if (head.data_total_bytes != 0) {
        std::printf(", %.1f of %.1f GiB free", static_cast<double>(head.data_free_bytes) / (1 << 30),
                    static_cast<double>(head.data_total_bytes) / (1 << 30));
    }
    if (head.links_watched == 0) {
        std::printf("  links not-watched\n");
    } else {
        std::printf("  links %u of %u up\n", head.links_watched - head.links_down, head.links_watched);
    }

    size_t width = 11;
    for (const rk1_health_app &app : report.apps) {
        width = std::max(width, std::min<size_t>(strnlen(app.name, sizeof(app.name)), 40));
    }
    for (const rk1_health_fault &fault : report.faults) {
        width = std::max(width, std::min<size_t>(strnlen(fault.source, sizeof(fault.source)), 40));
    }
    if (report.apps.empty()) {
        std::printf("\n  no application is registered\n");
    } else {
        std::printf("\n  %s %7s  %-8s  %-13s %9s %7s %8s  %-10s %s\n", padded("APPLICATION", width).c_str(), "PID", "STATE",
                    "LAST BEAT", "PERIOD", "MISSED", "LONGEST", "FAULT BITS", "PROGRESS");
    }
    for (const rk1_health_app &app : report.apps) {
        const bool started = app.heartbeats != 0;
        char period[24];
        char bits[16];
        std::snprintf(period, sizeof(period), "%u ms", app.heartbeat_period_ms);
        std::snprintf(bits, sizeof(bits), "0x%08x", app.fault_bits);
        std::printf("  %s %7d  %-8s  %-13s %9s %7" PRIu64 " %8s  %-10s %" PRIu64 "\n",
                    padded(std::string(app.name, strnlen(app.name, sizeof(app.name))), width).c_str(), app.pid,
                    condition_name(app.condition),
                    started ? (duration(app.heartbeat_age_ns / 1000000) + " ago").c_str() : "none yet", period,
                    app.missed_heartbeats, duration(app.longest_silence_ns / 1000000).c_str(), bits, app.progress);
    }
    if (report.faults.empty()) {
        std::printf("\n  no fault since the service started\n");
    } else {
        std::printf("\n  %-18s %s %7s %6s  %-14s %s\n", "FAULT", padded("SOURCE", width).c_str(), "PID", "COUNT", "LAST BEGAN",
                    "ENDED");
    }
    for (const rk1_health_fault &fault : report.faults) {
        std::printf("  %-18s %s %7s %6u  %-14s %s\n", fault_name(fault.code),
                    padded(std::string(fault.source, strnlen(fault.source, sizeof(fault.source))), width).c_str(),
                    fault.pid == 0 ? "-" : std::to_string(fault.pid).c_str(), fault.occurrences,
                    (duration(ago_ms(head.now_ns, fault.last_ns)) + " ago").c_str(),
                    fault.active != 0 ? "ACTIVE" : (duration(ago_ms(head.now_ns, fault.ended_ns)) + " ago").c_str());
    }
}

// ---- JSON -----------------------------------------------------------------------------------------------------------

std::string quoted(const char *text, size_t size) {
    std::string out = "\"";
    for (size_t i = 0; i < size && text[i] != '\0'; ++i) {   // the service lets only printable UTF-8 through
        if (text[i] == '"' || text[i] == '\\') {
            out += '\\';
        }
        out += text[i];
    }
    return out + "\"";
}

void print_json(const Report &report) {
    const rk1_health_report &head = report.head;
    std::printf("{\"overall\":\"%s\",\"active_faults\":%u,\"stopped_apps\":%u,\"missed_heartbeats\":%" PRIu64
                ",\"apps_closed\":%u,\"apps_exited\":%u,",
                overall_name(head.overall), head.active_faults, head.stopped_apps, head.missed_heartbeats, head.apps_closed,
                head.apps_exited);
    std::printf("\"service\":{\"version\":%s,\"protocol\":%u,\"running_ms\":%" PRIu64 ",\"sample_interval_ms\":%u},",
                quoted(head.service_version, sizeof(head.service_version)).c_str(), head.header.version,
                ago_ms(head.now_ns, head.started_ns), head.sample_interval_ms);
    std::printf("\"system\":{\"cpu_permille\":%u,\"memory_used_permille\":%u,\"temperature_millicelsius\":%s,"
                "\"data_state\":\"%s\",\"data_free_bytes\":%" PRIu64 ",\"data_total_bytes\":%" PRIu64
                ",\"links_watched\":%u,\"links_down\":%u},\"apps\":[",
                head.cpu_permille, head.memory_used_permille,
                head.temperature_millicelsius == RK1_HEALTH_NO_TEMPERATURE
                    ? "null" : std::to_string(head.temperature_millicelsius).c_str(),
                data_state_name(head.data_state), head.data_free_bytes, head.data_total_bytes, head.links_watched,
                head.links_down);
    const char *comma = "";
    for (const rk1_health_app &app : report.apps) {
        std::printf("%s{\"slot\":%u,\"name\":%s,\"version\":%s,\"pid\":%d,\"uid\":%u,\"condition\":\"%s\","
                    "\"reported_state\":\"%s\",\"fault_bits\":%u,",
                    comma, app.slot, quoted(app.name, sizeof(app.name)).c_str(),
                    quoted(app.version, sizeof(app.version)).c_str(), app.pid, app.uid, condition_name(app.condition),
                    app_state_name(app.reported_state), app.fault_bits);
        std::printf("\"heartbeat_period_ms\":%u,\"allowed_missed_heartbeats\":%u,\"startup_timeout_ms\":%u,"
                    "\"progress_timeout_ms\":%u,\"registered_ms_ago\":%" PRIu64 ",\"process_age_ms\":%" PRIu64 ",",
                    app.heartbeat_period_ms, app.allowed_missed_heartbeats, app.startup_timeout_ms, app.progress_timeout_ms,
                    ago_ms(head.now_ns, app.registered_ns),
                    app.process_started_ns == 0 ? 0 : boot_age_ms(app.process_started_ns));
        std::printf("\"heartbeats\":%" PRIu64 ",\"heartbeat_age_ms\":%" PRIu64 ",\"longest_silence_ms\":%" PRIu64
                    ",\"missed_heartbeats\":%" PRIu64 ",\"progress\":%" PRIu64 ",\"progress_age_ms\":%" PRIu64 "}",
                    app.heartbeats, app.heartbeat_age_ns / 1000000, app.longest_silence_ns / 1000000, app.missed_heartbeats,
                    app.progress, app.progress_age_ns / 1000000);
        comma = ",";
    }
    std::printf("],\"faults\":[");
    comma = "";
    for (const rk1_health_fault &fault : report.faults) {
        std::printf("%s{\"fault\":\"%s\",\"code\":%u,\"severity\":\"%s\",\"source\":%s,\"pid\":%d,\"active\":%s,"
                    "\"instances\":%u,\"occurrences\":%u,\"first_ms_ago\":%" PRIu64 ",\"last_ms_ago\":%" PRIu64
                    ",\"ended_ms_ago\":%s,\"detail\":%u}",
                    comma, fault_name(fault.code), fault.code,
                    fault.severity == RK1_HEALTH_SEVERITY_ERROR ? "error" : "warning",
                    quoted(fault.source, sizeof(fault.source)).c_str(), fault.pid, fault.active != 0 ? "true" : "false",
                    fault.active, fault.occurrences, ago_ms(head.now_ns, fault.first_ns), ago_ms(head.now_ns, fault.last_ns),
                    fault.active != 0 ? "null" : std::to_string(ago_ms(head.now_ns, fault.ended_ns)).c_str(), fault.detail);
        comma = ",";
    }
    std::printf("]}\n");
}

int status(const char *socket_path, bool json) {
    Report report;
    const int error = read_report(socket_path, report);
    if (error != 0) {
        std::fprintf(stderr, "rk1-healthctl: the health service does not answer: %s\n", std::strerror(-error));
        return EXIT_UNAVAILABLE;
    }
    if (json) {
        print_json(report);
    } else {
        print_text(report);
    }
    return static_cast<int>(report.head.overall);
}

// ---- an application for tests ---------------------------------------------------------------------------------------

struct Step {
    std::string what;
    double seconds = 0;
};

volatile sig_atomic_t stop_requested = 0;

bool read_plan(const std::string &text, std::vector<Step> &plan) {
    for (size_t start = 0; start <= text.size();) {
        const size_t end = std::min(text.find(',', start), text.size());
        const std::string item = text.substr(start, end - start);
        start = end + 1;
        const size_t colon = item.find(':');
        Step step;
        step.what = item.substr(0, colon);
        const bool last = step.what == "close" || step.what == "exit" || step.what == "kill";
        const bool timed = step.what == "run" || step.what == "hang" || step.what == "stall" || step.what == "degraded" ||
                           step.what == "failed" || step.what == "bits";
        if (colon != std::string::npos) {
            char *rest = nullptr;
            step.seconds = std::strtod(item.c_str() + colon + 1, &rest);
            if (rest == item.c_str() + colon + 1 || *rest != '\0' || !(step.seconds >= 0 && step.seconds < 1e9)) {
                return false;
            }
        }
        if ((!last && !timed) || last == (colon != std::string::npos) || (last && start <= text.size())) {
            return false;
        }
        plan.push_back(step);
    }
    return true;
}

int simulate(rk1_health_client_options_t &options, const std::vector<Step> &plan) {
    struct sigaction action {};
    action.sa_handler = [](int) { stop_requested = 1; };
    sigaction(SIGTERM, &action, nullptr);
    sigaction(SIGINT, &action, nullptr);
    rk1_health_client_t *client = rk1_health_client_open(&options);
    const int registered = rk1_health_client_status(client);
    std::printf("%s pid %d: %s\n", options.app_name, getpid(),
                registered == 0 ? "registered" : std::strerror(-registered));
    std::fflush(stdout);

    struct timespec next {};
    clock_gettime(CLOCK_MONOTONIC, &next);
    uint64_t cycle = 0;
    const char *end = "close";
    for (const Step &step : plan) {
        rk1_health_set_state(client, step.what == "degraded" ? RK1_HEALTH_APP_DEGRADED
                                     : step.what == "failed" ? RK1_HEALTH_APP_FAILED : RK1_HEALTH_APP_OK);
        rk1_health_set_fault_bits(client, step.what == "bits" ? 0x5U : 0U);
        if (step.what == "close" || step.what == "exit" || step.what == "kill") {
            end = step.what.c_str();
            break;
        }
        const auto cycles = static_cast<uint64_t>(step.seconds * 1000 / options.heartbeat_period_ms + 0.5);
        for (uint64_t i = 0; i < cycles && stop_requested == 0; ++i) {
            if (step.what != "hang") {
                rk1_health_heartbeat(client);
                if (step.what != "stall") {
                    rk1_health_set_progress(client, ++cycle);
                }
            }
            next.tv_nsec += static_cast<long>(options.heartbeat_period_ms % 1000) * 1000000L;
            next.tv_sec += options.heartbeat_period_ms / 1000 + next.tv_nsec / 1000000000L;
            next.tv_nsec %= 1000000000L;
            while (stop_requested == 0 && clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr) == EINTR) {
            }
        }
        if (stop_requested != 0) {
            break;
        }
    }
    if (std::strcmp(end, "kill") == 0) {
        kill(getpid(), SIGKILL);
    }
    if (std::strcmp(end, "exit") == 0) {
        return 0;   // as an application that forgets to unregister
    }
    rk1_health_client_close(client);
    return 0;
}

void print_usage(std::FILE *to) {
    std::fputs("usage: rk1-healthctl [status] [--json] [--socket PATH]\n"
               "       rk1-healthctl simulate [--app NAME] [--period-ms N] [--missed N] [--startup-ms N] [--progress-ms N]\n"
               "                              [--plan STEP,STEP,...] [--socket PATH]\n"
               "\n"
               "status    shows the applications, the faults and the board.\n"
               "          exit status: 0 healthy, 1 degraded, 2 fault, 3 the service does not answer, 64 wrong usage\n"
               "simulate  plays an application, for tests. Steps, with their length in seconds:\n"
               "            run:S       heartbeats and progress        hang:S      no heartbeats\n"
               "            stall:S     heartbeats without progress    bits:S      reports fault bits 0x5\n"
               "            degraded:S  reports DEGRADED               failed:S    reports FAILED\n"
               "          last step: close (unregisters, the default), exit (forgets to), kill (kills itself)\n"
               "          default: --app simulated --period-ms 100 --plan run:10,close\n", to);
}

bool read_number(const char *text, uint32_t &value) {
    char *rest = nullptr;
    const unsigned long number = std::strtoul(text, &rest, 10);
    if (*text < '0' || *text > '9' || *rest != '\0' || number > 3600000) {
        return false;
    }
    value = static_cast<uint32_t>(number);
    return true;
}

}  // namespace

int main(int argc, char **argv) {
    int at = 1;
    std::string command = "status";
    if (at < argc && argv[at][0] != '-') {
        command = argv[at++];
    }
    bool good = command == "status" || command == "simulate";
    bool json = false;
    std::string socket_path;
    std::vector<Step> plan;
    rk1_health_client_options_t options;
    rk1_health_client_options_init(&options);
    std::snprintf(options.app_name, sizeof(options.app_name), "simulated");
    std::snprintf(options.app_version, sizeof(options.app_version), "%s", RK1_UAV_HEALTH_VERSION);
    options.heartbeat_period_ms = 100;
    for (; good && at < argc; ++at) {
        const std::string option = argv[at];
        if (option == "--help" || option == "-h") {
            print_usage(stdout);
            return 0;
        }
        if (option == "--version") {
            std::printf("rk1-healthctl %s, protocol %u\n", RK1_UAV_HEALTH_VERSION, RK1_HEALTH_PROTOCOL_VERSION);
            return 0;
        }
        if (option == "--json" && command == "status") {
            json = true;
            continue;
        }
        const char *value = at + 1 < argc ? argv[++at] : nullptr;
        if (value == nullptr) {
            good = false;
        } else if (option == "--socket") {
            socket_path = value;
            good = socket_path.size() < sizeof(options.socket_path);
        } else if (command != "simulate") {
            good = false;
        } else if (option == "--app") {
            good = value[0] != '\0' && std::strlen(value) < sizeof(options.app_name);
            std::snprintf(options.app_name, sizeof(options.app_name), "%s", value);
        } else if (option == "--period-ms") {
            good = read_number(value, options.heartbeat_period_ms) && options.heartbeat_period_ms != 0;
        } else if (option == "--missed") {
            good = read_number(value, options.allowed_missed_heartbeats);
        } else if (option == "--startup-ms") {
            good = read_number(value, options.startup_timeout_ms);
        } else if (option == "--progress-ms") {
            good = read_number(value, options.progress_timeout_ms);
        } else if (option == "--plan") {
            plan.clear();
            good = read_plan(value, plan);
        } else {
            good = false;
        }
    }
    if (!good) {
        print_usage(stderr);
        return EXIT_USAGE;
    }
    if (command == "status") {
        return status(socket_path.c_str(), json);
    }
    std::snprintf(options.socket_path, sizeof(options.socket_path), "%s", socket_path.c_str());
    if (plan.empty()) {
        read_plan("run:10,close", plan);
    }
    return simulate(options, plan);
}
