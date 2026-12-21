// mbddf_perf: performance of libMB_DDF.so between processes on the RK1 board.
//
//   MB_DDF_SHM_NAME=/MB_DDF_SELFTEST_x mbddf_perf --config FILE [--quick] [--cpus 4,5,6,7] [--rt 80 | --no-rt]
//              [--crc hardware|table] [--deep-sleep-pass auto|always|never] [crc] [latency] [throughput] [fanout]
//
//   crc         checksum speed: CRC32 instructions against the original lookup table
//   latency     round trip ping -> pong between two processes on two CPUs, blocking and polling reads
//   throughput  one process publishes as fast as it can, another reads with blocking reads
//   fanout      fixed-rate publisher (1 kHz) to several subscriber processes; one-way latency and loss
//
// Normally started by run_tests.sh. As root the measuring threads run SCHED_FIFO (default 80) with
// locked memory; the polling round trip and the throughput test always run SCHED_OTHER, because a
// busy-polling real-time thread would trip the kernel's real-time throttling.
//
// Deep sleep: every latency figure is printed with the number of deep-sleep entries (cpuidle states
// with an exit latency of 10 us or more) that the CPUs in use made during that measurement. As root,
// the blocking round trip and the fan-out are then measured again while deep sleep is blocked
// (/dev/cpu_dma_latency held at 0), and the two runs are compared.
#include "MB_DDF/DDS/Crc32.h"
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include "MB_DDF/Tools/Version.h"
#include "test_util.h"

#include <climits>
#include <sstream>

namespace dds = MB_DDF::DDS;
using tu::now_ns;

static std::string g_config;
static std::vector<std::string> g_child_env;  // for example MB_DDF_CRC32=table
static dds::DDSCore& core() { return dds::DDSCore::instance(); }

static void set_header(std::vector<uint8_t>& b, uint32_t seq, uint64_t t_ns) {
    const uint32_t size = uint32_t(b.size());
    std::memcpy(b.data(), &seq, 4);
    std::memcpy(b.data() + 4, &size, 4);
    std::memcpy(b.data() + 8, &t_ns, 8);
}

static uint32_t get_seq(const uint8_t* p) {
    uint32_t s;
    std::memcpy(&s, p, 4);
    return s;
}

static void realtime_setup(int prio) {
    if (prio > 0) mlockall(MCL_CURRENT | MCL_FUTURE);
}

// ------------------------------------------------------------------ deep sleep (cpuidle statistics)
struct IdleCounters {
    std::vector<std::string> usage_files;  // usage counters of the deep states of the chosen CPUs
    std::string description;               // e.g. "cpu-sleep (exit 220 us)"
};

static bool read_text(const std::string& path, std::string& out) {
    std::ifstream f(path);
    if (!f) return false;
    std::getline(f, out);
    return true;
}

static IdleCounters deep_states(const std::vector<int>& cpus) {
    IdleCounters c;
    for (int cpu : cpus) {
        for (int k = 0; k < 10; ++k) {
            const std::string base = "/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/cpuidle/state" + std::to_string(k);
            std::string latency, name;
            if (!read_text(base + "/latency", latency)) break;
            if (std::atol(latency.c_str()) < 10) continue;
            c.usage_files.push_back(base + "/usage");
            read_text(base + "/name", name);
            const std::string d = name + " (exit " + latency + " us)";
            if (c.description.find(d) == std::string::npos) c.description += (c.description.empty() ? "" : ", ") + d;
        }
    }
    return c;
}

static uint64_t deep_entries(const IdleCounters& c) {
    uint64_t sum = 0;
    for (const auto& f : c.usage_files) {
        std::string v;
        if (read_text(f, v)) sum += std::strtoull(v.c_str(), nullptr, 10);
    }
    return sum;
}

// Holds the PM QoS CPU latency request at 0 while open: cpuidle then only uses WFI.
static int block_deep_sleep() {
    const int fd = open("/dev/cpu_dma_latency", O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    const int32_t zero = 0;
    if (write(fd, &zero, sizeof zero) != ssize_t(sizeof zero)) {
        close(fd);
        return -1;
    }
    return fd;
}

// ------------------------------------------------------------------ results kept for the comparison
struct Record {
    std::string phase, key, label;
    tu::Stats s;
    long long deep;  // deep-sleep entries during the measurement, -1 when unknown
};
static std::vector<Record> g_records;
static std::string g_phase = "A";

static const Record* find_record(const std::string& phase, const std::string& key) {
    for (const auto& r : g_records)
        if (r.phase == phase && r.key == key) return &r;
    return nullptr;
}

static std::string deep_text(long long n) { return n < 0 ? "-" : std::to_string(n); }

// ------------------------------------------------------------------ child roles
static int role_main(const std::vector<std::string>& a) {
    // a: role, then role-specific arguments; every role takes <cpu> <prio> first
    const std::string role = a[0];
    const int cpu = std::atoi(a[1].c_str()), prio = std::atoi(a[2].c_str());
    realtime_setup(prio);
    if (!core().initialize_from_file(g_config)) return 3;
    const bool pinned = tu::pin_thread(cpu, prio);

    if (role == "pong") {  // pong <cpu> <prio> <block|poll> <ping topic> <pong topic>: echo until a 1-byte stop message
        const bool polling = a[3] == "poll";
        auto in = core().create_reader(a[4]);
        auto out = core().create_writer(a[5]);
        if (!in || !out) return 4;
        std::printf("READY pinned=%d\n", int(pinned));
        std::fflush(stdout);
        std::vector<uint8_t> buf(70000);
        for (;;) {
            int32_t n = 0;
            if (polling) {
                const uint64_t give_up = now_ns() + 10000000000ULL;
                uint32_t spins = 0;
                while ((n = int32_t(in->poll(buf.data(), buf.size(), false))) == 0)
                    if ((++spins & 0xFFFu) == 0 && now_ns() > give_up) return 5;
            } else {
                n = in->read_blocking(buf.data(), buf.size(), 10000000, false);
                if (n <= 0) return 5;
            }
            if (n == 1) return 0;
            out->publish(buf.data(), size_t(n));
        }
    }
    if (role == "sink") {  // sink <cpu> <prio> <topic>: count messages until a 1-byte stop message
        auto in = core().create_reader(a[3]);
        if (!in) return 4;
        std::printf("READY\n");
        std::fflush(stdout);
        std::vector<uint8_t> buf(70000);
        uint64_t got = 0, bytes = 0, lost = 0;
        int64_t expect = 0;
        for (;;) {
            const int32_t n = in->read_blocking(buf.data(), buf.size(), 5000000, false);
            if (n <= 0 || n == 1) break;
            const int64_t seq = get_seq(buf.data());
            if (seq > expect) lost += uint64_t(seq - expect);
            expect = seq + 1;
            ++got;
            bytes += uint64_t(n);
        }
        std::printf("RESULT got=%llu bytes=%llu lost=%llu skipped=%llu\n", (unsigned long long)got, (unsigned long long)bytes,
                    (unsigned long long)lost, (unsigned long long)in->skipped_messages());
        return 0;
    }
    if (role == "fansub") {  // fansub <cpu> <prio> <topic> <expected>: one-way latency of each message
        auto in = core().create_reader(a[3]);
        if (!in) return 4;
        std::vector<uint64_t> lat;
        lat.reserve(size_t(std::atol(a[4].c_str())) + 16);
        std::printf("READY pinned=%d\n", int(pinned));
        std::fflush(stdout);
        std::vector<uint8_t> buf(4096);
        uint64_t lost = 0, bad = 0;
        int64_t expect = 0;
        for (;;) {
            const int32_t n = in->read_blocking(buf.data(), buf.size(), 5000000, false);
            const uint64_t t = now_ns();
            if (n <= 0 || n == 1) break;
            if (n < int32_t(tu::kHeader)) {
                ++bad;
                continue;
            }
            uint64_t t_ns;
            std::memcpy(&t_ns, buf.data() + 8, 8);
            const int64_t seq = get_seq(buf.data());
            if (seq > expect) lost += uint64_t(seq - expect);
            expect = seq + 1;
            lat.push_back(t - t_ns);
        }
        const auto s = tu::summarize(lat);
        std::printf("RESULT got=%zu lost=%llu bad=%llu skipped=%llu min=%.1f p50=%.1f p99=%.1f p999=%.1f max=%.1f\n", s.n,
                    (unsigned long long)lost, (unsigned long long)bad, (unsigned long long)in->skipped_messages(), s.min,
                    s.p50, s.p99, s.p999, s.max);
        return 0;
    }
    return 2;
}

// ------------------------------------------------------------------ tests
struct Opts {
    bool quick = false;
    std::vector<int> cpus;
    int prio = 0;
};

static std::vector<std::string> child_args(const std::string& role, int cpu, int prio) {
    return {"--config", g_config, "--role", role, std::to_string(cpu), std::to_string(prio)};
}

static void stop_children(const std::shared_ptr<dds::Publisher>& w) {
    const uint8_t stop = 0xFF;
    for (int i = 0; i < 3; ++i) {
        w->publish(&stop, 1);
        tu::sleep_ms(20);
    }
}

static void unpin_self(int prio) {
    cpu_set_t all;
    CPU_ZERO(&all);
    for (int c = 0; c < int(sysconf(_SC_NPROCESSORS_ONLN)); ++c) CPU_SET(c, &all);
    pthread_setaffinity_np(pthread_self(), sizeof all, &all);
    if (prio > 0) {
        sched_param sp{};
        pthread_setschedparam(pthread_self(), SCHED_OTHER, &sp);
    }
}

static bool crc_test(const Opts& o) {
    using dds::Crc32Implementation;
    const size_t sizes[] = {64, 1024, 16384, 65536};
    const double budget = o.quick ? 0.05 : 0.2;  // seconds per size and implementation
    tu::pin_thread(o.cpus[0], 0);
    std::vector<uint8_t> buf(65536);
    uint32_t x = 7;
    for (auto& b : buf) b = uint8_t((x = x * 1103515245u + 12345u) >> 24);
    const bool hw = dds::crc32_hardware_available();
    std::printf("\n[crc32] checksum speed on CPU %d, one thread (MB/s = 10^6 bytes per second)\n", o.cpus[0]);
    std::printf("  %6s %16s %12s %16s %12s %9s\n", "bytes", "instructions MB/s", "ns/message", "table MB/s", "ns/message", "speed-up");
    bool ok = true;
    for (const size_t size : sizes) {
        double rate[2] = {0, 0}, per[2] = {0, 0};
        uint32_t result[2] = {0, 0};
        for (int k = 0; k < 2; ++k) {
            const auto impl = k == 0 ? Crc32Implementation::Hardware : Crc32Implementation::Table;
            if (k == 0 && !hw) continue;
            uint64_t n = 0;
            uint32_t acc = 0;
            const uint64_t t0 = now_ns();
            uint64_t t = t0;
            do {
                for (int i = 0; i < 16; ++i) acc ^= dds::crc32_reflected_with(impl, buf.data(), size);
                n += 16;
                t = now_ns();
            } while (double(t - t0) < budget * 1e9);
            result[k] = dds::crc32_reflected_with(impl, buf.data(), size);
            per[k] = double(t - t0) / double(n);
            rate[k] = double(size) * double(n) / (double(t - t0) / 1e9) / 1e6;
            if (acc == 0x12345678u) std::printf(" ");  // keeps the loop from being optimised away
        }
        if (hw && result[0] != result[1]) {
            std::printf("  FAIL %zu bytes: instructions give %08x, table %08x\n", size, result[0], result[1]);
            ok = false;
        }
        if (hw)
            std::printf("  %6zu %16.0f %12.1f %16.0f %12.1f %8.1fx\n", size, rate[0], per[0], rate[1], per[1], rate[1] > 0 ? rate[0] / rate[1] : 0.0);
        else
            std::printf("  %6zu %16s %12s %16.0f %12.1f %9s\n", size, "-", "-", rate[1], per[1], "-");
    }
    unpin_self(0);
    std::printf("  messages use the %s; MB_DDF_CRC32=table selects the table\n",
                dds::crc32_implementation() == Crc32Implementation::Hardware ? "CRC32 instructions" : "lookup table");
    return ok;
}

static bool latency_test(const Opts& o, bool blocking_only) {
    const int a = o.cpus[0], b = o.cpus.size() > 1 ? o.cpus[1] : o.cpus[0];
    const size_t count = o.quick ? 2000 : 10000;
    const size_t sizes[] = {64, 1024, 16384};
    const IdleCounters idle = deep_states({a, b});
    bool ok = true;
    std::printf("\n[latency%s] round trip ping -> pong between two processes, CPU %d <-> CPU %d, %zu samples per size\n",
                g_phase == "B" ? ", deep sleep blocked" : "", a, b, count);
    std::printf("  %-28s %6s %8s %8s %8s %8s %8s %8s %6s\n", "read mode", "bytes", "min", "p50", "p90", "p99", "p99.9", "max", "deep");
    for (const bool polling : {false, true}) {
        if (polling && blocking_only) continue;
        const int prio = polling ? 0 : o.prio;
        const std::string mode = polling ? "poll" : "block";
        const std::string ping_topic = "perf://ping-" + mode + "-" + g_phase, pong_topic = "perf://pong-" + mode + "-" + g_phase;
        auto ping = core().create_writer(ping_topic);
        auto pong = core().create_reader(pong_topic);
        if (!ping || !pong) return false;
        auto args = child_args("pong", b, prio);
        args.insert(args.end(), {mode, ping_topic, pong_topic});
        auto child = tu::spawn(args, g_child_env);
        if (!tu::wait_for(child, "READY", 15000)) {
            std::printf("  FAIL pong process did not start: %s\n", child.text.c_str());
            tu::wait_exit(child, 1000);
            return false;
        }
        tu::pin_thread(a, prio);
        std::vector<uint8_t> rx(70000);
        for (const size_t size : sizes) {
            std::vector<uint8_t> tx(size);
            tu::fill_payload(tx.data(), size, 0);
            std::vector<uint64_t> rtt;
            rtt.reserve(count);
            size_t errors = 0;
            uint64_t deep0 = 0;
            for (size_t i = 0; i < count + 200; ++i) {  // the first 200 warm caches and page tables
                if (i == 200) deep0 = deep_entries(idle);
                const uint64_t t0 = now_ns();
                set_header(tx, uint32_t(i), t0);
                ping->publish(tx.data(), size);
                int32_t n = 0;
                if (polling) {
                    uint32_t spins = 0;
                    while ((n = int32_t(pong->poll(rx.data(), rx.size(), false))) == 0)
                        if ((++spins & 0xFFFu) == 0 && now_ns() - t0 > 1000000000ULL) break;
                } else {
                    n = pong->read_blocking(rx.data(), rx.size(), 1000000, false);
                }
                const uint64_t t1 = now_ns();
                if (n != int32_t(size) || get_seq(rx.data()) != uint32_t(i)) {
                    ++errors;
                    continue;
                }
                if (i >= 200) rtt.push_back(t1 - t0);
            }
            const long long deep = idle.usage_files.empty() ? -1 : (long long)(deep_entries(idle) - deep0);
            const auto s = tu::summarize(rtt);
            const std::string label = polling ? "polling (SCHED_OTHER)"
                                              : (prio > 0 ? "blocking (SCHED_FIFO " + std::to_string(prio) + ")" : "blocking (SCHED_OTHER)");
            std::printf("  %-28s %6zu %8.1f %8.1f %8.1f %8.1f %8.1f %8.1f %6s%s\n", label.c_str(), size, s.min, s.p50, s.p90, s.p99,
                        s.p999, s.max, deep_text(deep).c_str(), errors ? "  << lost or wrong replies" : "");
            g_records.push_back({g_phase, mode + "|" + std::to_string(size),
                                 std::string(polling ? "polling" : "blocking") + " round trip " + std::to_string(size) + " B", s, deep});
            if (errors) {
                std::printf("  FAIL %zu of %zu round trips got no or a wrong reply\n", errors, count + 200);
                ok = false;
            }
        }
        unpin_self(prio);
        stop_children(ping);
        const int rc = tu::wait_exit(child, 5000);
        if (rc != 0) {
            std::printf("  FAIL pong process exited with %d\n", rc);
            ok = false;
        }
    }
    std::printf("  microseconds; round trip = two one-way deliveries. \"deep\" = deep-sleep entries of CPUs %d and %d\n"
                "  during the measurement (%s)\n", a, b, idle.description.empty() ? "no deep-sleep states on these CPUs" : idle.description.c_str());
    return ok;
}

static bool throughput_test(const Opts& o) {
    const int a = o.cpus[0], b = o.cpus.size() > 1 ? o.cpus[1] : o.cpus[0];
    const double seconds = o.quick ? 1.0 : 2.0;
    const size_t sizes[] = {64, 1024, 16384, 65536};
    bool ok = true;
    std::printf("\n[throughput] publisher on CPU %d as fast as possible for %.0f s, reader process on CPU %d (blocking reads)\n", a, seconds, b);
    std::printf("  %6s %12s %10s %12s %10s %10s\n", "bytes", "publish/s", "MB/s", "read/s", "read %", "lost");
    for (const size_t size : sizes) {
        const std::string topic = "perf://tput-" + std::to_string(size) + "-" + g_phase;
        auto w = core().create_writer(topic);
        if (!w) return false;
        auto args = child_args("sink", b, 0);
        args.push_back(topic);
        auto child = tu::spawn(args, g_child_env);
        if (!tu::wait_for(child, "READY", 15000)) {
            std::printf("  FAIL reader process did not start\n");
            tu::wait_exit(child, 1000);
            return false;
        }
        tu::pin_thread(a, 0);
        std::vector<uint8_t> tx(size);
        tu::fill_payload(tx.data(), size, 0);
        uint64_t sent = 0;
        const uint64_t t0 = now_ns(), end = t0 + uint64_t(seconds * 1e9);
        uint64_t t = t0;
        while (t < end) {
            for (int k = 0; k < 64; ++k) {
                set_header(tx, uint32_t(sent), 0);
                if (w->publish(tx.data(), size)) ++sent;
            }
            t = now_ns();
        }
        const double dt = double(t - t0) / 1e9;
        unpin_self(0);
        stop_children(w);
        const int rc = tu::wait_exit(child, 10000);
        unsigned long long got = 0, bytes = 0, lost = 0, skipped = 0;
        const auto pos = child.text.find("RESULT");
        if (rc != 0 || pos == std::string::npos ||
            std::sscanf(child.text.c_str() + pos, "RESULT got=%llu bytes=%llu lost=%llu skipped=%llu", &got, &bytes, &lost, &skipped) != 4) {
            std::printf("  FAIL reader process exited with %d: %s\n", rc, child.text.c_str());
            ok = false;
            continue;
        }
        std::printf("  %6zu %12.0f %10.1f %12.0f %9.1f%% %10llu\n", size, double(sent) / dt, double(sent) * double(size) / dt / 1e6,
                    double(got) / dt, sent ? 100.0 * double(got) / double(sent) : 0.0, lost);
    }
    std::printf("  MB/s = 10^6 bytes of payload per second. MB_DDF never blocks a publisher: a reader that falls more\n"
                "  than one ring behind loses the oldest messages (\"lost\"), as designed.\n");
    return ok;
}

static bool fanout_test(const Opts& o) {
    const int rate = 1000;
    const double seconds = o.quick ? 1.0 : 3.0;
    const size_t size = 256;
    const int nsub = int(std::min<size_t>(3, o.cpus.size() > 1 ? o.cpus.size() - 1 : 1));
    const int pub_cpu = o.cpus[0];
    const uint64_t expected = uint64_t(rate * seconds);
    const std::string topic = "perf://fanout-" + g_phase;
    std::printf("\n[fanout%s] %d Hz, %zu-byte messages for %.0f s from CPU %d to %d subscriber processes, %s\n",
                g_phase == "B" ? ", deep sleep blocked" : "", rate, size, seconds, pub_cpu, nsub,
                o.prio > 0 ? ("SCHED_FIFO " + std::to_string(o.prio)).c_str() : "SCHED_OTHER");
    auto w = core().create_writer(topic);
    if (!w) return false;
    std::vector<tu::Child> subs;
    std::vector<int> sub_cpu, used{pub_cpu};
    for (int i = 0; i < nsub; ++i) {
        const int cpu = o.cpus.size() > 1 ? o.cpus[size_t(1 + i) % o.cpus.size()] : -1;
        sub_cpu.push_back(cpu);
        if (cpu >= 0) used.push_back(cpu);
        auto args = child_args("fansub", cpu, o.prio);
        args.push_back(topic);
        args.push_back(std::to_string(expected));
        subs.push_back(tu::spawn(args, g_child_env));
    }
    for (auto& c : subs)
        if (!tu::wait_for(c, "READY", 15000)) {
            std::printf("  FAIL a subscriber process did not start: %s\n", c.text.c_str());
            for (auto& x : subs) tu::wait_exit(x, 1000);
            return false;
        }
    const IdleCounters idle = deep_states(used);
    tu::pin_thread(pub_cpu, o.prio);
    std::vector<uint8_t> tx(size);
    tu::fill_payload(tx.data(), size, 0);
    const uint64_t period = 1000000000ULL / uint64_t(rate);
    uint64_t next = now_ns() + 10000000ULL;
    const uint64_t deep0 = deep_entries(idle);
    for (uint64_t i = 0; i < expected; ++i) {
        next += period;
        timespec ts{time_t(next / 1000000000ULL), long(next % 1000000000ULL)};
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {
        }
        set_header(tx, uint32_t(i), now_ns());
        w->publish(tx.data(), size);
    }
    const long long deep = idle.usage_files.empty() ? -1 : (long long)(deep_entries(idle) - deep0);
    unpin_self(o.prio);
    tu::sleep_ms(50);
    stop_children(w);
    bool ok = true;
    tu::Stats worst;
    std::printf("  %-12s %10s %8s %8s %8s %8s %8s %8s\n", "subscriber", "received", "lost", "min", "p50", "p99", "p99.9", "max");
    for (int i = 0; i < nsub; ++i) {
        const int rc = tu::wait_exit(subs[size_t(i)], 10000);
        unsigned long long got = 0, lost = 0, bad = 0, skipped = 0;
        double mn = 0, p50 = 0, p99 = 0, p999 = 0, mx = 0;
        const auto pos = subs[size_t(i)].text.find("RESULT");
        if (rc != 0 || pos == std::string::npos ||
            std::sscanf(subs[size_t(i)].text.c_str() + pos,
                        "RESULT got=%llu lost=%llu bad=%llu skipped=%llu min=%lf p50=%lf p99=%lf p999=%lf max=%lf", &got, &lost,
                        &bad, &skipped, &mn, &p50, &p99, &p999, &mx) != 9) {
            std::printf("  FAIL subscriber %d exited with %d: %s\n", i + 1, rc, subs[size_t(i)].text.c_str());
            ok = false;
            continue;
        }
        const std::string name = "#" + std::to_string(i + 1) + (sub_cpu[size_t(i)] >= 0 ? " CPU " + std::to_string(sub_cpu[size_t(i)]) : "");
        std::printf("  %-12s %10llu %8llu %8.1f %8.1f %8.1f %8.1f %8.1f\n", name.c_str(), got, lost, mn, p50, p99, p999, mx);
        worst.n += size_t(got);
        worst.min = i == 0 ? mn : std::min(worst.min, mn);
        worst.p50 = std::max(worst.p50, p50);
        worst.p99 = std::max(worst.p99, p99);
        worst.p999 = std::max(worst.p999, p999);
        worst.max = std::max(worst.max, mx);
        if (got != expected || lost != 0 || bad != 0) {
            std::printf("  FAIL subscriber %d received %llu of %llu messages (%llu lost)\n", i + 1, got, (unsigned long long)expected, lost);
            ok = false;
        }
    }
    g_records.push_back({g_phase, "fanout", "fan-out 1 kHz, worst subscriber", worst, deep});
    std::printf("  microseconds from just before publish() to the subscriber's blocking read returning.\n"
                "  Deep-sleep entries of CPUs %s during the run: %s (%s)\n",
                [&] {
                    std::string s;
                    for (int c : used) s += (s.empty() ? "" : ",") + std::to_string(c);
                    return s;
                }().c_str(),
                deep_text(deep).c_str(), idle.description.empty() ? "no deep-sleep states on these CPUs" : idle.description.c_str());
    return ok;
}

static void print_comparison() {
    std::printf("\n[deep sleep] the same measurements with deep sleep allowed (first run) and blocked (second run)\n");
    std::printf("  %-32s %26s   %26s\n", "", "deep sleep allowed", "deep sleep blocked");
    std::printf("  %-32s %8s %8s %8s %6s   %8s %8s %8s %6s\n", "measurement (microseconds)", "p50", "p99", "max", "deep", "p50", "p99", "max", "deep");
    for (const auto& b : g_records) {
        if (b.phase != "B") continue;
        const Record* a = find_record("A", b.key);
        if (a == nullptr) continue;
        std::printf("  %-32s %8.1f %8.1f %8.1f %6s   %8.1f %8.1f %8.1f %6s\n", b.label.c_str(), a->s.p50, a->s.p99, a->s.max,
                    deep_text(a->deep).c_str(), b.s.p50, b.s.p99, b.s.max, deep_text(b.deep).c_str());
    }
    std::printf("  If the second run is clearly faster, waking from deep sleep was adding latency. A real-time\n"
                "  application can avoid it by keeping /dev/cpu_dma_latency open with 0 written while it runs,\n"
                "  or by disabling the deep state on its CPUs (/sys/devices/system/cpu/cpuN/cpuidle/stateK/disable).\n");
}

// ------------------------------------------------------------------ main
static std::vector<int> parse_cpus(const std::string& s) {
    std::vector<int> v;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ','))
        if (!item.empty()) v.push_back(std::atoi(item.c_str()));
    return v;
}

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    Opts o;
    o.prio = geteuid() == 0 ? 80 : 0;
    std::string deep_pass = "auto", crc;
    std::vector<std::string> which;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& x = args[i];
        if (x == "--config" && i + 1 < args.size()) g_config = args[++i];
        else if (x == "--role") {
            LOG_SET_LEVEL_ERROR();  // "Topic already registered" is expected when helpers share a topic
            return role_main(std::vector<std::string>(args.begin() + long(i) + 1, args.end()));
        } else if (x == "--quick") o.quick = true;
        else if (x == "--cpus" && i + 1 < args.size()) o.cpus = parse_cpus(args[++i]);
        else if (x == "--rt" && i + 1 < args.size()) o.prio = std::atoi(args[++i].c_str());
        else if (x == "--no-rt") o.prio = 0;
        else if (x == "--crc" && i + 1 < args.size()) crc = args[++i];
        else if (x == "--deep-sleep-pass" && i + 1 < args.size()) deep_pass = args[++i];
        else if (x == "crc" || x == "latency" || x == "throughput" || x == "fanout") which.push_back(x);
        else {
            std::fprintf(stderr, "unknown argument: %s\n", x.c_str());
            return 2;
        }
    }
    LOG_SET_LEVEL_WARN();
    const char* shm = std::getenv("MB_DDF_SHM_NAME");
    if (g_config.empty() || shm == nullptr || std::strncmp(shm, "/MB_DDF_SELFTEST", 16) != 0 ||
        (deep_pass != "auto" && deep_pass != "always" && deep_pass != "never") ||
        (!crc.empty() && crc != "hardware" && crc != "table")) {
        std::fprintf(stderr, "usage: MB_DDF_SHM_NAME=/MB_DDF_SELFTEST_x mbddf_perf --config FILE [--quick] [--cpus A,B,...] "
                             "[--rt PRIO|--no-rt] [--crc hardware|table] [--deep-sleep-pass auto|always|never] "
                             "[crc] [latency] [throughput] [fanout]\nUse run_tests.sh.\n");
        return 2;
    }
    if (crc == "table") {
        dds::set_crc32_implementation(dds::Crc32Implementation::Table);
        g_child_env.push_back("MB_DDF_CRC32=table");
    } else if (crc == "hardware") {
        if (!dds::set_crc32_implementation(dds::Crc32Implementation::Hardware)) {
            std::fprintf(stderr, "--crc hardware: this CPU has no CRC32 instructions\n");
            return 2;
        }
        g_child_env.push_back("MB_DDF_CRC32=hardware");
    }
    const int ncpu = int(sysconf(_SC_NPROCESSORS_ONLN));
    if (o.cpus.empty()) {
        // RK3588: CPUs 4-7 are the A76 cores; CPU 0 also handles most device interrupts.
        if (ncpu >= 8) o.cpus = {4, 5, 6, 7};
        else for (int c = (ncpu > 2 ? 1 : 0); c < ncpu; ++c) o.cpus.push_back(c);
    }
    for (int c : o.cpus)
        if (c < 0 || c >= ncpu) {
            std::fprintf(stderr, "CPU %d does not exist (%d online)\n", c, ncpu);
            return 2;
        }
    if (which.empty()) which = {"crc", "latency", "throughput", "fanout"};
    auto selected = [&](const char* t) { return std::find(which.begin(), which.end(), t) != which.end(); };
    realtime_setup(o.prio);
    if (!core().initialize_from_file(g_config)) {
        std::fprintf(stderr, "initialize_from_file(%s) failed\n", g_config.c_str());
        return 3;
    }
    const auto cfg = core().configuration();
    const IdleCounters idle = deep_states(o.cpus);
    std::string cpu_list;
    for (int c : o.cpus) cpu_list += (cpu_list.empty() ? "" : ",") + std::to_string(c);
    std::printf("MB_DDF performance test%s\n  library    %s\n  CPUs       %s (of %d online)\n  priority   %s\n"
                "  ring       %zu KiB per topic\n  checksum   CRC-32 with the %s\n  deep sleep %s\n",
                o.quick ? " (quick)" : "", tu::loaded_library().c_str(), cpu_list.c_str(), ncpu,
                o.prio > 0 ? ("SCHED_FIFO " + std::to_string(o.prio) + " for the measuring threads").c_str() : "SCHED_OTHER (not root, or --no-rt)",
                cfg ? cfg->default_topic_ring_size >> 10 : 0,
                dds::crc32_implementation() == dds::Crc32Implementation::Hardware ? "CRC32 instructions" : "lookup table",
                idle.description.empty() ? "no deep-sleep states on these CPUs" : idle.description.c_str());
    int failed = 0, run = 0;
    auto count = [&](bool ok) {
        ++run;
        if (!ok) ++failed;
    };
    if (selected("crc")) count(crc_test(o));
    if (selected("latency")) count(latency_test(o, false));
    if (selected("throughput")) count(throughput_test(o));
    if (selected("fanout")) count(fanout_test(o));

    // Second run with deep sleep blocked, for the measurements that wait for messages.
    if (selected("latency") || selected("fanout")) {
        if (deep_pass == "never") {
        } else if (geteuid() != 0) {
            std::printf("\n[deep sleep] second run skipped: blocking deep sleep (/dev/cpu_dma_latency) needs root\n");
        } else if (deep_pass == "auto" && idle.usage_files.empty()) {
            std::printf("\n[deep sleep] second run skipped: these CPUs have no deep-sleep states\n");
        } else {
            const int qos = block_deep_sleep();
            if (qos < 0) {
                std::printf("\n[deep sleep] second run skipped: cannot write /dev/cpu_dma_latency: %s\n", std::strerror(errno));
            } else {
                std::printf("\n[deep sleep] second run: /dev/cpu_dma_latency held at 0, so idle CPUs only use WFI\n");
                g_phase = "B";
                if (selected("latency")) count(latency_test(o, true));
                if (selected("fanout")) count(fanout_test(o));
                close(qos);  // the kernel drops the request when the file is closed
                print_comparison();
            }
        }
    }
    core().shutdown();
    std::printf("\nRESULT performance: %d tests run, %d failed\n", run, failed);
    return failed == 0 ? 0 : 1;
}
