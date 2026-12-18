// SPDX-License-Identifier: GPL-2.0
// rk1-rtbench: board-side real-time latency runner for RK1 (C++17, no Python on the board).
//
//   rk1-rtbench info                 print the board environment as one JSON object
//   rk1-rtbench run --out DIR [...]  run a test plan, stream JSON-line progress on stdout
//
// Timer paths (backends):
//   hard     kernel hrtimer callback in hard interrupt context (rk1_rtbench.ko)
//   soft     kernel soft hrtimer; the thread that runs timer softirqs is raised to SCHED_FIFO:
//            ktimers/N on kernels with the PREEMPT_RT timer thread, ksoftirqd/N otherwise
//   rt       user real-time thread (SCHED_FIFO) woken by clock_nanosleep(TIMER_ABSTIME)
//   timerfd  user real-time thread woken by timerfd; the timer softirq thread raised as for soft
// Every sample is tagged with the idle state its CPU left to serve the deadline:
// busy, shallow (WFI) or deep (power-down), using the module's idle-tracking page.
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cinttypes>
#include <climits>
#include <csignal>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <malloc.h>
#include <dirent.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <map>
#include <mutex>
#include <net/if.h>
#include <memory>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <set>
#include <sstream>
#include <string>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/timerfd.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include "rtbench_abi.h"

#define TOOL_VERSION "1.5.0"
static const char *DEVICE = "/dev/rk1-rtbench";

using u64 = uint64_t;
using s64 = int64_t;
using s32 = int32_t;
using u32 = uint32_t;
static const u64 NS = 1000000000ULL;
static std::atomic<int> g_stop{0};

// ---------------------------------------------------------------- utilities
static u64 mono_ns() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * NS + (u64)ts.tv_nsec;
}
static struct timespec to_ts(u64 ns) {
    struct timespec ts;
    ts.tv_sec = (time_t)(ns / NS);
    ts.tv_nsec = (long)(ns % NS);
    return ts;
}
static void sleep_ns(u64 ns) {
    struct timespec ts = to_ts(ns);
    while (nanosleep(&ts, &ts) && errno == EINTR && !g_stop) {}
}
static std::string read_file(const std::string &path) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return "";
    std::string out;
    char buf[4096];
    for (;;) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0) break;
        out.append(buf, (size_t)n);
    }
    close(fd);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\0' || out.back() == ' ')) out.pop_back();
    return out;
}
static bool read_u64(const std::string &path, u64 &v) {
    std::string s = read_file(path);
    if (s.empty()) return false;
    char *end;
    errno = 0;
    unsigned long long x = strtoull(s.c_str(), &end, 10);
    if (errno || end == s.c_str()) return false;
    v = x;
    return true;
}
static bool exists(const std::string &p) { struct stat st; return stat(p.c_str(), &st) == 0; }
static std::vector<std::string> list_dir(const std::string &path) {
    std::vector<std::string> v;
    DIR *d = opendir(path.c_str());
    if (!d) return v;
    while (struct dirent *e = readdir(d)) {
        if (e->d_name[0] != '.') v.emplace_back(e->d_name);
    }
    closedir(d);
    std::sort(v.begin(), v.end());
    return v;
}
static bool mkdirs(const std::string &path) {
    std::string cur;
    for (size_t i = 0; i < path.size(); i++) {
        cur += path[i];
        if ((path[i] == '/' && i > 0) || i + 1 == path.size()) {
            if (mkdir(cur.c_str(), 0755) && errno != EEXIST) return false;
        }
    }
    return true;
}
static std::vector<std::string> split(const std::string &s, char sep) {
    std::vector<std::string> v;
    std::string cur;
    for (char c : s) {
        if (c == sep) { v.push_back(cur); cur.clear(); }
        else cur += c;
    }
    v.push_back(cur);
    return v;
}
static std::string trim(const std::string &s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// JSON string literal with escaping (board files are untrusted text).
static std::string q(const std::string &s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
            else o += (char)c;
        }
    }
    return o + "\"";
}
static std::string num(double v, int prec = 3) {
    if (v != v) return "null";
    char b[64];
    snprintf(b, sizeof b, "%.*f", prec, v);
    std::string s(b);
    if (s.find('.') != std::string::npos) {
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    return s;
}
template <class T> static std::string arr(const std::vector<T> &v) {
    std::ostringstream o;
    o << '[';
    for (size_t i = 0; i < v.size(); i++) o << (i ? "," : "") << v[i];
    o << ']';
    return o.str();
}

// ---------------------------------------------------------------- event output
static FILE *g_events = nullptr;
static bool g_stdout_ok = true;
static std::mutex g_emit_mu;   // the link watcher emits from its own thread
static void emit(const std::string &line) {
    std::lock_guard<std::mutex> lock(g_emit_mu);
    if (g_stdout_ok) {
        if (fputs(line.c_str(), stdout) < 0 || fputc('\n', stdout) < 0 || fflush(stdout)) g_stdout_ok = false;
    }
    if (g_events) {
        fputs(line.c_str(), g_events);
        fputc('\n', g_events);
        fflush(g_events);
    }
}
static void emit_log(const char *level, const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    emit("{\"type\":\"log\",\"level\":" + q(level) + ",\"t\":" + num(mono_ns() / 1e9, 3) + ",\"msg\":" + q(buf) + "}");
}

// ---------------------------------------------------------------- CPU and idle topology
struct CpuDesc { int cpu; std::string part, group; };
static std::vector<CpuDesc> cpu_topology() {
    std::vector<CpuDesc> v;
    std::istringstream in(read_file("/proc/cpuinfo"));
    std::string line;
    int cur = -1;
    while (std::getline(in, line)) {
        auto pos = line.find(':');
        if (pos == std::string::npos) continue;
        std::string key = trim(line.substr(0, pos)), val = trim(line.substr(pos + 1));
        if (key == "processor") { cur = atoi(val.c_str()); v.push_back({cur, "", ""}); }
        else if (key == "CPU part" && cur >= 0 && !v.empty()) v.back().part = val;
    }
    for (auto &c : v) {
        if (c.part == "0xd05") c.group = "A55";
        else if (c.part == "0xd0b") c.group = "A76";
        else if (c.part == "0xd08") c.group = "A72";
        else if (c.part == "0xd03") c.group = "A53";
        else c.group = c.part.empty() ? "CPU" : "part " + c.part;
    }
    return v;
}
// CPU list in the kernel's sysfs format ("0-3,5"); empty or "(null)" gives an empty list.
static std::vector<int> parse_cpu_list(const std::string &text) {
    std::vector<int> v;
    std::string s = trim(text);
    if (s.empty() || s == "(null)") return v;
    for (auto &tok : split(s, ',')) {
        auto t = trim(tok);
        if (t.empty()) continue;
        auto r = split(t, '-');
        int a = atoi(r[0].c_str()), b = r.size() > 1 ? atoi(r[1].c_str()) : a;
        for (int c = a; c <= b && c < CPU_SETSIZE; c++) v.push_back(c);
    }
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}
// CPUs this process may run on. With isolcpus= the isolated CPUs are missing here: every task
// started normally inherits the housekeeping CPUs only.
static std::vector<int> affinity_cpus() {
    std::vector<int> v;
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof set, &set)) return v;
    for (int i = 0; i < CPU_SETSIZE; i++) if (CPU_ISSET(i, &set)) v.push_back(i);
    return v;
}
// Online CPUs, isolated ones included: measurement and load threads pin themselves to their CPU,
// which root may do on an isolated CPU too.
static std::vector<int> online_cpus() {
    auto v = parse_cpu_list(read_file("/sys/devices/system/cpu/online"));
    return v.empty() ? affinity_cpus() : v;
}
static std::vector<int> isolated_cpus() { return parse_cpu_list(read_file("/sys/devices/system/cpu/isolated")); }

struct IdleState { int index; std::string name, desc; u64 latency_us = 0, residency_us = 0; bool disabled = false; };
struct IdleTable {
    std::string driver, governor;
    std::vector<IdleState> states;
    u64 deep_latency_us = 10;
    bool active() const { return !driver.empty() && driver != "none"; }
    // Class of a tagged sample: 0 busy, 1 shallow (WFI-like), 2 deep (power-down), 3 unknown.
    int classify(s32 state) const {
        if (state == RTB_STATE_UNKNOWN) return 3;
        if (state < 0) return 0;
        if (!active()) return 1;  // default_idle_call() reports WFI as state 1
        for (auto &s : states)
            if (s.index == state) return s.latency_us >= deep_latency_us ? 2 : 1;
        return state > 0 ? 2 : 1;
    }
};
static IdleTable idle_table(int cpu) {
    IdleTable t;
    t.driver = read_file("/sys/devices/system/cpu/cpuidle/current_driver");
    t.governor = read_file("/sys/devices/system/cpu/cpuidle/current_governor_ro");
    if (t.governor.empty()) t.governor = read_file("/sys/devices/system/cpu/cpuidle/current_governor");
    std::string base = "/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/cpuidle";
    for (auto &n : list_dir(base)) {
        if (n.rfind("state", 0) != 0) continue;
        IdleState s;
        s.index = atoi(n.c_str() + 5);
        s.name = read_file(base + "/" + n + "/name");
        s.desc = read_file(base + "/" + n + "/desc");
        read_u64(base + "/" + n + "/latency", s.latency_us);
        read_u64(base + "/" + n + "/residency", s.residency_us);
        u64 dis = 0;
        read_u64(base + "/" + n + "/disable", dis);
        s.disabled = dis != 0;
        t.states.push_back(s);
    }
    std::sort(t.states.begin(), t.states.end(), [](const IdleState &a, const IdleState &b) { return a.index < b.index; });
    return t;
}

// ---------------------------------------------------------------- module access
struct Module {
    bool present = false;
    rtb_info info{};
    const rtb_idle *page = nullptr;
    int fd = -1;
    void open_dev() {
        fd = open(DEVICE, O_RDWR | O_CLOEXEC);
        if (fd < 0) return;
        if (ioctl(fd, RTB_INFO, &info) || info.abi != RTB_ABI_VERSION) { close(fd); fd = -1; return; }
        present = true;
        void *p = mmap(nullptr, 4096, PROT_READ, MAP_SHARED, fd, 0);
        if (p != MAP_FAILED && info.idle_tracking) page = (const rtb_idle *)p;
    }
};
static Module g_mod;

struct IdleSnap { s32 state; u64 enter, exit; };
static IdleSnap idle_snapshot(int cpu, u64 deadline) {
    IdleSnap s{RTB_STATE_UNKNOWN, 0, 0};
    if (!g_mod.page || cpu >= RTB_MAX_CPUS) return s;
    const rtb_idle *r = &g_mod.page[cpu];
    for (int tries = 0; tries < 100; tries++) {
        u32 a = __atomic_load_n(&r->seq, __ATOMIC_ACQUIRE);
        if (a & 1) continue;
        s32 st = __atomic_load_n(&r->state, __ATOMIC_RELAXED);
        u64 en = __atomic_load_n(&r->enter_ns, __ATOMIC_RELAXED);
        u64 ex = __atomic_load_n(&r->exit_ns, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&r->seq, __ATOMIC_RELAXED) != a) continue;
        s.enter = en; s.exit = ex;
        s.state = (en && ex >= en && en <= deadline && ex >= deadline) ? st : RTB_STATE_BUSY;
        return s;
    }
    return s;
}

// ---------------------------------------------------------------- statistics
// Integer microseconds rounded up: 1 us bins up to 4095 us, then 16 bins per octave.
static const unsigned BINS = 4096 + 64 * 16;
static unsigned bin_for(u64 ns) {
    u64 us = (ns + 999) / 1000;
    if (us < 4096) return (unsigned)us;
    unsigned g = 63U - (unsigned)__builtin_clzll(us) - 12;
    unsigned b = 4096 + 16 * g + (unsigned)(us >> (g + 8)) - 16;
    return b < BINS ? b : BINS - 1;
}
static u64 bin_upper(unsigned i) {
    if (i < 4096) return i;
    unsigned g = (i - 4096) / 16;
    return ((17ULL + (i - 4096) % 16) << (g + 8)) - 1;
}
static const char *CLASS_NAMES[4] = {"busy", "shallow", "deep", "unknown"};

struct Window {
    std::atomic<u64> samples{0}, max_ns{0}, max_nodeep_ns{0}, skipped{0}, deep{0}, over{0};
};
struct Outlier { u64 late, t_rel; int cls; s32 state; u64 exit_to_obs; };
struct OutlierCmp { bool operator()(const Outlier &a, const Outlier &b) const { return a.late > b.late; } };

struct CpuStats {
    int cpu = 0;
    std::vector<u64> hist[4];
    std::vector<u64> jhist;
    u64 samples = 0, skipped = 0, dropped = 0, wrong_cpu = 0, over = 0, warm = 0, warm_max = 0, warm_max_nd = 0, max_ns = 0;
    u64 class_count[4]{}, class_max[4]{};
    u64 wake_sum[4]{}, wake_n[4]{};  // idle exit -> observation, per class
    s64 jmin = 0, jmax = 0;
    u64 intervals = 0, prev_obs = 0, prev_due = 0, prev_ticks = 0;
    bool have_prev = false;
    std::unique_ptr<Window[]> windows;
    unsigned nwin = 0;
    // Min-heap of the worst samples. Capacity is reserved in init(): the sampling path never
    // allocates (a first malloc in a new real-time thread builds a glibc heap and stalls it).
    std::vector<Outlier> top;
    // plan
    u64 start = 0, measure_start = 0, period = 0, warm_ticks = 0, budget = 0;
    unsigned keep = 32;
    const IdleTable *idle = nullptr;

    void init(int c, u64 st, u64 per, u64 warmt, unsigned seconds, u64 bud, const IdleTable *it) {
        cpu = c; start = st; period = per; warm_ticks = warmt; budget = bud; idle = it;
        measure_start = st + warmt * per;
        for (auto &h : hist) h.assign(BINS, 0);
        jhist.assign(BINS, 0);
        nwin = seconds + 1;
        windows.reset(new Window[nwin]);
        top.clear();
        top.reserve(keep);
    }
    void record(u64 due, u64 obs, u64 ticks, s32 state, u64 idle_exit) {
        if (obs < due) obs = due;  // the clock read cannot precede the deadline; guard rounding
        if (ticks == 0) ticks = 1;
        u64 idx = (due - start) / period;
        u64 late = obs - due;
        if (idx < warm_ticks) {
            warm++;
            warm_max = std::max(warm_max, late);
            if (!idle || idle->classify(state) != 2) warm_max_nd = std::max(warm_max_nd, late);
            prev_obs = obs; prev_due = due; prev_ticks = ticks; have_prev = true;
            return;
        }
        int cls = idle ? idle->classify(state) : 3;
        hist[cls][bin_for(late)]++;
        class_count[cls]++;
        class_max[cls] = std::max(class_max[cls], late);
        if (state >= 0 && idle_exit && obs >= idle_exit) { wake_sum[cls] += obs - idle_exit; wake_n[cls]++; }
        samples++;
        skipped += ticks - 1;
        if (budget && late > budget) over++;
        max_ns = std::max(max_ns, late);
        u64 sec = obs > measure_start ? (obs - measure_start) / NS : 0;
        Window &w = windows[sec < nwin ? sec : nwin - 1];
        w.samples.store(w.samples.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        if (late > w.max_ns.load(std::memory_order_relaxed)) w.max_ns.store(late, std::memory_order_relaxed);
        if (cls != 2 && late > w.max_nodeep_ns.load(std::memory_order_relaxed)) w.max_nodeep_ns.store(late, std::memory_order_relaxed);
        if (ticks > 1) w.skipped.store(w.skipped.load(std::memory_order_relaxed) + ticks - 1, std::memory_order_relaxed);
        if (cls == 2) w.deep.store(w.deep.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        if (budget && late > budget) w.over.store(w.over.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        if (have_prev && due == prev_due + prev_ticks * period) {
            s64 delta = (s64)(obs - prev_obs) - (s64)(due - prev_due);
            u64 mag = (u64)(delta < 0 ? -delta : delta);
            if (!intervals || delta < jmin) jmin = delta;
            if (!intervals || delta > jmax) jmax = delta;
            jhist[bin_for(mag)]++;
            intervals++;
        }
        prev_obs = obs; prev_due = due; prev_ticks = ticks; have_prev = true;
        Outlier o{late, obs - measure_start, cls, state, (state >= 0 && idle_exit && obs >= idle_exit) ? obs - idle_exit : 0};
        if (top.size() < keep) {
            top.push_back(o);
            std::push_heap(top.begin(), top.end(), OutlierCmp());
        } else if (late > top.front().late) {
            std::pop_heap(top.begin(), top.end(), OutlierCmp());
            top.back() = o;
            std::push_heap(top.begin(), top.end(), OutlierCmp());
        }
    }
};

static std::string hist_json(const std::vector<u64> &h) {
    std::ostringstream o;
    o << '[';
    bool first = true;
    for (unsigned i = 0; i < h.size(); i++) if (h[i]) {
        o << (first ? "" : ",") << '[' << bin_upper(i) << ',' << h[i] << ']';
        first = false;
    }
    o << ']';
    return o.str();
}
static u64 hist_quantile_us(const std::vector<const std::vector<u64> *> &hs, double q) {
    u64 total = 0;
    for (auto *h : hs) for (u64 c : *h) total += c;
    if (!total) return 0;
    u64 rank = (u64)((double)total * q);
    if (rank >= total) rank = total - 1;
    u64 seen = 0;
    for (unsigned i = 0; i < BINS; i++) {
        for (auto *h : hs) seen += (*h)[i];
        if (seen > rank) return bin_upper(i);
    }
    return bin_upper(BINS - 1);
}

// ---------------------------------------------------------------- scheduling helpers
static bool pin_to(int cpu) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    return sched_setaffinity(0, sizeof set, &set) == 0;
}
static bool set_fifo(int prio) {
    struct sched_param sp{};
    sp.sched_priority = prio;
    return sched_setscheduler(0, prio ? SCHED_FIFO : SCHED_OTHER, &sp) == 0;
}
static void block_signals() {
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, SIGINT);
    sigaddset(&s, SIGTERM);
    sigaddset(&s, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &s, nullptr);
}
static void prefault_stack() {
    volatile char buf[64 * 1024];
    memset((char *)buf, 0, sizeof buf);
}

// Per-CPU thread that runs the timer softirqs (soft hrtimers, timer_list, timerfd, POSIX timers):
// "ktimers" on PREEMPT_RT kernels with the timer thread (RK1 from 20261218-1635), else "ksoftirqd".
static std::string timer_thread_name() {
    for (auto &d : list_dir("/proc")) {
        if (d.find_first_not_of("0123456789") != std::string::npos) continue;
        if (read_file("/proc/" + d + "/comm").rfind("ktimers/", 0) == 0) return "ktimers";
    }
    return "ksoftirqd";
}
struct KsoftBoost { int pid, cpu, policy, prio; };
static std::vector<KsoftBoost> boost_ksoftirqd(const std::vector<int> &cpus, int prio, const std::string &name) {
    std::vector<KsoftBoost> done;
    std::set<int> want(cpus.begin(), cpus.end());
    std::string prefix = name + "/";
    for (auto &d : list_dir("/proc")) {
        if (d.find_first_not_of("0123456789") != std::string::npos) continue;
        std::string comm = read_file("/proc/" + d + "/comm");
        if (comm.rfind(prefix, 0) != 0) continue;
        int cpu = atoi(comm.c_str() + prefix.size()), pid = atoi(d.c_str());
        if (!want.count(cpu)) continue;
        struct sched_param sp{};
        int pol = sched_getscheduler(pid);
        if (pol < 0 || sched_getparam(pid, &sp)) continue;
        struct sched_param np{};
        np.sched_priority = prio;
        if (sched_setscheduler(pid, SCHED_FIFO, &np) == 0) done.push_back({pid, cpu, pol, sp.sched_priority});
    }
    return done;
}
static void restore_ksoftirqd(std::vector<KsoftBoost> &v) {
    for (auto &b : v) {
        struct sched_param sp{};
        sp.sched_priority = b.prio;
        sched_setscheduler(b.pid, b.policy, &sp);
    }
    v.clear();
}

// ---------------------------------------------------------------- stress loads (child processes)
enum LoadKind { L_CPU, L_MEM, L_SCHED, L_UDP, L_DISK, L_COUNT };
static const char *LOAD_NAMES[L_COUNT] = {"cpu", "memory", "sched", "udp", "disk"};
static const char *LOAD_UNITS[L_COUNT] = {"MiB", "MiB", "round trips", "packets", "transactions"};
static const unsigned MAX_WORKERS = 256;
struct SharedCtl {
    std::atomic<int> stop;
    std::atomic<int> burst;
    std::atomic<u64> epoch_ns;
    std::atomic<u64> on_ns, off_ns;
    std::atomic<u64> counter[MAX_WORKERS];
    std::atomic<int> ready[MAX_WORKERS];
    std::atomic<int> failed[MAX_WORKERS];
};
static_assert(std::atomic<u64>::is_always_lock_free, "64-bit atomics must be lock-free for shared memory");

struct LoadOpts { u64 memory_mib = 8, io_kib = 64, io_mib = 32, udp_bytes = 512; std::string io_dir; };

// Burst gate: returns false when the worker should stop.
static bool gate(SharedCtl *c) {
    if (c->stop.load(std::memory_order_relaxed)) return false;
    if (!c->burst.load(std::memory_order_relaxed)) return true;
    u64 on = c->on_ns.load(), off = c->off_ns.load(), ep = c->epoch_ns.load();
    for (;;) {
        if (c->stop.load(std::memory_order_relaxed)) return false;
        u64 now = mono_ns();
        if (now < ep) { sleep_ns(std::min<u64>(ep - now, 50000000)); continue; }
        u64 ph = (now - ep) % (on + off);
        if (ph < on) return true;
        sleep_ns(std::min<u64>(on + off - ph, 50000000));
    }
}

static void load_cpu(SharedCtl *c, unsigned slot) {
    static u64 buf[2048];  // 16 KiB, stays in L1
    for (unsigned i = 0; i < 2048; i++) buf[i] = i * 0x9e3779b97f4a7c15ULL;
    u64 x = 0xcbf29ce484222325ULL;
    c->ready[slot] = 1;
    while (gate(c)) {
        for (int r = 0; r < 64; r++)  // 1 MiB per counter step
            for (unsigned i = 0; i < 2048; i++) {
                x = (x ^ buf[i]) * 0x100000001b3ULL;
                x ^= x >> 29;
                buf[i] = x + i;
            }
        c->counter[slot].fetch_add(1, std::memory_order_relaxed);
    }
    if (x == 42) fprintf(stderr, "#");
}
static void load_memory(SharedCtl *c, unsigned slot, const LoadOpts &o) {
    size_t bytes = (size_t)o.memory_mib << 20;
    char *a = (char *)malloc(bytes), *b = (char *)malloc(bytes);
    if (!a || !b) { c->failed[slot] = 1; c->ready[slot] = 1; return; }
    memset(a, 0x5a, bytes);
    memset(b, 0xa5, bytes);
    c->ready[slot] = 1;
    bool dir = false;
    while (gate(c)) {
        for (size_t off = 0; off < bytes && !c->stop.load(std::memory_order_relaxed); off += 1 << 20) {
            memcpy(dir ? a + off : b + off, dir ? b + off : a + off, 1 << 20);
            c->counter[slot].fetch_add(1, std::memory_order_relaxed);
        }
        dir = !dir;
    }
}
static void load_sched(SharedCtl *c, unsigned slot, int cpu) {
    int ab[2], ba[2];
    if (pipe(ab) || pipe(ba)) { c->failed[slot] = 1; c->ready[slot] = 1; return; }
    std::thread peer([&] {
        pin_to(cpu);
        char ch;
        while (read(ab[0], &ch, 1) == 1) {
            if (ch == 'q') break;
            if (write(ba[1], &ch, 1) != 1) break;
        }
    });
    c->ready[slot] = 1;
    char ch = 'p';
    while (gate(c)) {
        for (int i = 0; i < 64; i++) {
            if (write(ab[1], &ch, 1) != 1 || read(ba[0], &ch, 1) != 1) { c->failed[slot] = 1; break; }
        }
        c->counter[slot].fetch_add(64, std::memory_order_relaxed);
    }
    ch = 'q';
    if (write(ab[1], &ch, 1) != 1) {}
    peer.join();
}
static void load_udp(SharedCtl *c, unsigned slot, const LoadOpts &o) {
    int a = socket(AF_INET, SOCK_DGRAM, 0), b = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in sa{}, sb{};
    socklen_t len = sizeof sa;
    sa.sin_family = sb.sin_family = AF_INET;
    sa.sin_addr.s_addr = sb.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (a < 0 || b < 0 || bind(a, (sockaddr *)&sa, sizeof sa) || bind(b, (sockaddr *)&sb, sizeof sb) ||
        getsockname(a, (sockaddr *)&sa, &len) || (len = sizeof sb, getsockname(b, (sockaddr *)&sb, &len)) ||
        connect(a, (sockaddr *)&sb, sizeof sb) || connect(b, (sockaddr *)&sa, sizeof sa)) {
        c->failed[slot] = 1; c->ready[slot] = 1; return;
    }
    struct timeval tv{0, 200000};
    setsockopt(b, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    std::vector<char> buf(std::max<u64>(o.udp_bytes, 8)), in(buf.size());
    c->ready[slot] = 1;
    u64 seq = 0;
    while (gate(c)) {
        for (int i = 0; i < 32; i++) {
            memcpy(buf.data(), &seq, sizeof seq);
            if (send(a, buf.data(), buf.size(), 0) < 0) continue;
            ssize_t n = recv(b, in.data(), in.size(), 0);
            if (n == (ssize_t)buf.size() && !memcmp(in.data(), &seq, sizeof seq)) c->counter[slot].fetch_add(1, std::memory_order_relaxed);
            seq++;
        }
    }
    close(a);
    close(b);
}
static void load_disk(SharedCtl *c, unsigned slot, const LoadOpts &o) {
    std::string path = o.io_dir + "/rtbench-disk-" + std::to_string(getpid()) + ".bin";
    int fd = open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) { c->failed[slot] = 1; c->ready[slot] = 1; return; }
    size_t blk = (size_t)o.io_kib << 10, span = (size_t)o.io_mib << 20;
    std::vector<char> w(blk), r(blk);
    c->ready[slot] = 1;
    u64 n = 0;
    while (gate(c)) {
        for (size_t i = 0; i < blk; i++) w[i] = (char)(n * 131 + i);
        off_t off = (off_t)((n * blk) % std::max(span, blk));
        if (pwrite(fd, w.data(), blk, off) != (ssize_t)blk || fdatasync(fd) ||
            pread(fd, r.data(), blk, off) != (ssize_t)blk || memcmp(w.data(), r.data(), blk)) {
            c->failed[slot] = 1;
            break;
        }
        c->counter[slot].fetch_add(1, std::memory_order_relaxed);
        n++;
    }
    close(fd);
    unlink(path.c_str());
}

struct Worker { LoadKind kind; int cpu; unsigned slot; pid_t pid; };
static pid_t spawn_worker(SharedCtl *c, const Worker &w, const LoadOpts &o) {
    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid) return pid;
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    if (getppid() != parent) _exit(0);
    signal(SIGINT, SIG_IGN);
    signal(SIGTERM, SIG_DFL);
    signal(SIGHUP, SIG_IGN);
    sigset_t s;
    sigemptyset(&s);
    sigprocmask(SIG_SETMASK, &s, nullptr);
    pin_to(w.cpu);
    set_fifo(0);
    switch (w.kind) {
    case L_CPU: load_cpu(c, w.slot); break;
    case L_MEM: load_memory(c, w.slot, o); break;
    case L_SCHED: load_sched(c, w.slot, w.cpu); break;
    case L_UDP: load_udp(c, w.slot, o); break;
    case L_DISK: load_disk(c, w.slot, o); break;
    default: break;
    }
    _exit(0);
}

// ---------------------------------------------------------------- telemetry
struct ProcStat { std::vector<u64> busy, total; u64 ctxt = 0, intr = 0; };
static ProcStat read_proc_stat(int ncpu) {
    ProcStat p;
    p.busy.assign(ncpu, 0);
    p.total.assign(ncpu, 0);
    std::istringstream in(read_file("/proc/stat"));
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("cpu", 0) == 0 && line.size() > 3 && isdigit((unsigned char)line[3])) {
            std::istringstream ls(line);
            std::string name;
            u64 v[10]{};
            ls >> name;
            for (int i = 0; i < 10 && (ls >> v[i]); i++) {}
            int cpu = atoi(name.c_str() + 3);
            if (cpu < ncpu) {
                u64 idle = v[3] + v[4], tot = 0;
                for (int i = 0; i < 8; i++) tot += v[i];
                p.total[cpu] = tot;
                p.busy[cpu] = tot - idle;
            }
        } else if (line.rfind("ctxt ", 0) == 0) p.ctxt = strtoull(line.c_str() + 5, nullptr, 10);
        else if (line.rfind("intr ", 0) == 0) p.intr = strtoull(line.c_str() + 5, nullptr, 10);
    }
    return p;
}
static std::map<std::string, u64> read_softirqs() {
    std::map<std::string, u64> m;
    std::istringstream in(read_file("/proc/softirqs"));
    std::string line;
    std::getline(in, line);
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string name;
        ls >> name;
        if (name.empty()) continue;
        name.pop_back();
        u64 v, sum = 0;
        while (ls >> v) sum += v;
        m[name] = sum;
    }
    return m;
}
struct IdleUse { std::vector<std::vector<u64>> usage, time_us; };
static IdleUse read_idle_use(const std::vector<int> &cpus, size_t nstates) {
    IdleUse u;
    for (int c : cpus) {
        std::vector<u64> us(nstates, 0), tm(nstates, 0);
        for (size_t s = 0; s < nstates; s++) {
            std::string b = "/sys/devices/system/cpu/cpu" + std::to_string(c) + "/cpuidle/state" + std::to_string(s);
            read_u64(b + "/usage", us[s]);
            read_u64(b + "/time", tm[s]);
        }
        u.usage.push_back(us);
        u.time_us.push_back(tm);
    }
    return u;
}
struct Thermal { std::string name, path; };
static std::vector<Thermal> thermal_zones() {
    std::vector<Thermal> v;
    for (auto &z : list_dir("/sys/class/thermal")) {
        if (z.rfind("thermal_zone", 0) != 0) continue;
        std::string b = "/sys/class/thermal/" + z;
        std::string t = read_file(b + "/type");
        v.push_back({t.empty() ? z : t, b + "/temp"});
    }
    return v;
}
static std::vector<std::string> cpufreq_policies() {
    std::vector<std::string> v;
    for (auto &p : list_dir("/sys/devices/system/cpu/cpufreq"))
        if (p.rfind("policy", 0) == 0) v.push_back(p);
    return v;
}

// CPUs on which an idle state is disabled (/sys/.../cpuN/cpuidle/stateK/disable), e.g. by rk1-cpuidle.
static std::vector<int> idle_disabled_cpus(const std::vector<int> &online, int index) {
    std::vector<int> v;
    for (int c : online) {
        u64 dis = 0;
        if (read_u64("/sys/devices/system/cpu/cpu" + std::to_string(c) + "/cpuidle/state" + std::to_string(index) + "/disable", dis) && dis)
            v.push_back(c);
    }
    return v;
}

// ---------------------------------------------------------------- environment report
// ---------------------------------------------------------------- network links
// Link state of every network interface during the run, from rtnetlink (RTMGRP_LINK), timestamped
// with CLOCK_MONOTONIC like the measurement windows. A port that loses its link during a case
// carries no traffic and raises no interrupts meanwhile, so that case's results are optimistic.
#ifndef IFF_LOWER_UP
#define IFF_LOWER_UP 0x10000
#endif
struct LinkIf { std::string name, state = "absent", why; bool physical = false; };
struct LinkEvent { u64 t; int index; std::string state, why; };

static void link_state(unsigned flags, std::string &state, std::string &why) {
    state = "down";
    if (!(flags & IFF_UP)) why = "admin";            // switched off (ip link set ... down)
    else if (!(flags & IFF_LOWER_UP)) why = "carrier"; // no link partner: cable, peer, PHY
    else if (!(flags & IFF_RUNNING)) why = "dormant";
    else { state = "up"; why = ""; }
}

// The interface that holds the SSH connection the runner was started from (SSH_CONNECTION).
static std::string control_interface() {
    const char *sc = getenv("SSH_CONNECTION");
    if (!sc) return "";
    auto f = split(trim(sc), ' ');
    if (f.size() < 4) return "";
    std::string ip = f[2];
    if (ip.rfind("::ffff:", 0) == 0 && ip.find('.') != std::string::npos) ip = ip.substr(7);
    auto pct = ip.find('%');
    if (pct != std::string::npos) ip = ip.substr(0, pct);
    struct ifaddrs *list = nullptr;
    if (getifaddrs(&list)) return "";
    std::string name;
    for (auto *a = list; a && name.empty(); a = a->ifa_next) {
        if (!a->ifa_addr) continue;
        char buf[INET6_ADDRSTRLEN] = "";
        if (a->ifa_addr->sa_family == AF_INET) inet_ntop(AF_INET, &((sockaddr_in *)a->ifa_addr)->sin_addr, buf, sizeof buf);
        else if (a->ifa_addr->sa_family == AF_INET6) inet_ntop(AF_INET6, &((sockaddr_in6 *)a->ifa_addr)->sin6_addr, buf, sizeof buf);
        else continue;
        if (ip == buf) name = a->ifa_name;
    }
    freeifaddrs(list);
    return name;
}

// Calls fn(index, flags, name) for each RTM_NEWLINK message in buf; returns false on NLMSG_DONE/ERROR.
template <class F> static bool parse_links(const char *buf, size_t len, F fn) {
    for (auto *nh = (const nlmsghdr *)buf; NLMSG_OK(nh, len); nh = NLMSG_NEXT(nh, len)) {
        if (nh->nlmsg_type == NLMSG_DONE || nh->nlmsg_type == NLMSG_ERROR) return false;
        if (nh->nlmsg_type != RTM_NEWLINK && nh->nlmsg_type != RTM_DELLINK) continue;
        auto *ifi = (const ifinfomsg *)NLMSG_DATA(nh);
        std::string name;
        int alen = (int)IFLA_PAYLOAD(nh);
        for (auto *ra = (const rtattr *)IFLA_RTA(ifi); RTA_OK(ra, alen); ra = RTA_NEXT(ra, alen))
            if (ra->rta_type == IFLA_IFNAME) name = std::string((const char *)RTA_DATA(ra), strnlen((const char *)RTA_DATA(ra), RTA_PAYLOAD(ra)));
        if (ifi->ifi_flags & IFF_LOOPBACK) continue;
        fn(ifi->ifi_index, nh->nlmsg_type == RTM_DELLINK ? ~0u : ifi->ifi_flags, name);
    }
    return true;
}

// One RTM_GETLINK dump: the current state of every interface.
static bool dump_links(std::map<int, LinkIf> &out) {
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0) return false;
    struct { nlmsghdr nh; ifinfomsg ifi; } req{};
    req.nh.nlmsg_len = sizeof req;
    req.nh.nlmsg_type = RTM_GETLINK;
    req.nh.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    req.nh.nlmsg_seq = 1;
    req.ifi.ifi_family = AF_UNSPEC;
    bool ok = send(fd, &req, sizeof req, 0) == (ssize_t)sizeof req;
    std::vector<char> buf(65536);
    while (ok) {
        ssize_t n = recv(fd, buf.data(), buf.size(), 0);
        if (n <= 0) { ok = false; break; }
        bool more = parse_links(buf.data(), (size_t)n, [&](int index, unsigned flags, const std::string &name) {
            LinkIf &l = out[index];
            l.name = name;
            l.physical = exists("/sys/class/net/" + name + "/device");
            if (flags == ~0u) { l.state = "absent"; l.why = ""; } else link_state(flags, l.state, l.why);
        });
        if (!more) break;
    }
    close(fd);
    return ok;
}

struct LinkWatch {
    int fd = -1, wake[2] = {-1, -1};
    std::thread th;
    std::mutex mu;
    std::map<int, LinkIf> ifs, initial;
    std::vector<LinkEvent> events;
    bool overrun = false, active = false;
    std::string control;

    void start() {
        control = control_interface();
        // Subscribe first, then dump: a change in between shows up as an event, never gets lost.
        fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
        sockaddr_nl sa{};
        sa.nl_family = AF_NETLINK;
        sa.nl_groups = RTMGRP_LINK;
        if (fd < 0 || bind(fd, (sockaddr *)&sa, sizeof sa) || pipe2(wake, O_CLOEXEC) || !dump_links(ifs)) {
            emit_log("warn", "network link monitoring unavailable: %s", strerror(errno));
            stop();
            return;
        }
        initial = ifs;
        active = true;
        th = std::thread([this] { loop(); });
    }
    bool is_control(const std::string &name) const { return !control.empty() && name == control; }
    // Called with mu held.
    void record(int index, const std::string &name, const std::string &state, const std::string &why, u64 t) {
        LinkIf &l = ifs[index];
        if (!name.empty()) { l.name = name; l.physical = exists("/sys/class/net/" + name + "/device"); }
        if (state == l.state && why == l.why) return;
        l.state = state;
        l.why = why;
        events.push_back({t, index, state, why});
        emit("{\"type\":\"link\",\"t\":" + num(t / 1e9, 3) + ",\"ifname\":" + q(l.name) + ",\"state\":" + q(state) +
             ",\"why\":" + q(why) + ",\"physical\":" + (l.physical ? "true" : "false") +
             ",\"control\":" + (is_control(l.name) ? "true" : "false") + "}");
    }
    void loop() {
        block_signals();
        std::vector<char> buf(65536);
        for (;;) {
            pollfd p[2] = {{fd, POLLIN, 0}, {wake[0], POLLIN, 0}};
            if (poll(p, 2, -1) < 0) { if (errno == EINTR) continue; break; }
            if (p[1].revents) break;
            for (;;) {
                ssize_t n = recv(fd, buf.data(), buf.size(), MSG_DONTWAIT);
                u64 t = mono_ns();
                if (n < 0 && errno == ENOBUFS) {
                    // Messages were dropped: take the current state from a dump instead.
                    std::map<int, LinkIf> now;
                    bool got = dump_links(now);
                    std::lock_guard<std::mutex> lock(mu);
                    overrun = true;
                    if (got) {
                        for (auto &kv : ifs) if (!now.count(kv.first)) record(kv.first, "", "absent", "", t);
                        for (auto &kv : now) record(kv.first, kv.second.name, kv.second.state, kv.second.why, t);
                    }
                    continue;
                }
                if (n <= 0) break;
                std::lock_guard<std::mutex> lock(mu);
                parse_links(buf.data(), (size_t)n, [&](int index, unsigned flags, const std::string &name) {
                    std::string state = "absent", why;
                    if (flags != ~0u) link_state(flags, state, why);
                    record(index, name, state, why, t);
                });
            }
        }
    }
    void stop() {
        if (th.joinable()) {
            if (write(wake[1], "x", 1) < 0) {}
            th.join();
        }
        for (int *f : {&fd, &wake[0], &wake[1]}) if (*f >= 0) { close(*f); *f = -1; }
    }
    // The state of every interface at t0 and its changes in [t0, t1], for one case file.
    std::string case_json(u64 t0, u64 t1) {
        std::lock_guard<std::mutex> lock(mu);
        std::ostringstream o;
        o << "{\"monitored\":" << (active ? "true" : "false") << ",\"overrun\":" << (overrun ? "true" : "false")
          << ",\"from_ns\":" << t0 << ",\"to_ns\":" << t1 << ",\"interfaces\":[";
        bool first = true;
        for (auto &kv : ifs) {
            const LinkIf &l = kv.second;
            auto it = initial.find(kv.first);
            std::string st = it == initial.end() ? "absent" : it->second.state, why = it == initial.end() ? "" : it->second.why;
            std::ostringstream ev;
            bool any = false;
            for (auto &e : events) {
                if (e.index != kv.first) continue;
                if (e.t < t0) { st = e.state; why = e.why; continue; }
                if (e.t > t1) break;
                ev << (any ? "," : "") << '[' << e.t << ',' << q(e.state) << ',' << q(e.why) << ']';
                any = true;
            }
            if (st == "absent" && !any) continue;
            o << (first ? "" : ",") << "{\"name\":" << q(l.name) << ",\"physical\":" << (l.physical ? "true" : "false")
              << ",\"control\":" << (is_control(l.name) ? "true" : "false") << ",\"at_start\":[" << q(st) << ',' << q(why)
              << "],\"events\":[" << ev.str() << "]}";
            first = false;
        }
        o << "]}";
        return o.str();
    }
};
static LinkWatch g_links;

static std::string links_now_json() {
    std::map<int, LinkIf> now;
    std::string control = control_interface();
    std::ostringstream o;
    o << '[';
    if (dump_links(now)) {
        bool first = true;
        for (auto &kv : now) {
            const LinkIf &l = kv.second;
            o << (first ? "" : ",") << "{\"name\":" << q(l.name) << ",\"state\":" << q(l.state) << ",\"why\":" << q(l.why)
              << ",\"physical\":" << (l.physical ? "true" : "false") << ",\"control\":" << (!control.empty() && l.name == control ? "true" : "false") << '}';
            first = false;
        }
    }
    o << ']';
    return o.str();
}

static std::string environment_json() {
    struct utsname u{};
    uname(&u);
    auto cpus = cpu_topology();
    auto online = online_cpus();
    IdleTable it = idle_table(online.empty() ? 0 : online[0]);
    std::ostringstream o;
    o << "{\"tool\":" << q("rk1-rtbench") << ",\"tool_version\":" << q(TOOL_VERSION) << ",\"abi\":" << RTB_ABI_VERSION
      << ",\"kernel_release\":" << q(u.release) << ",\"kernel_version\":" << q(u.version) << ",\"machine\":" << q(u.machine)
      << ",\"hostname\":" << q(u.nodename)
      << ",\"model\":" << q(read_file("/proc/device-tree/model"))
      << ",\"realtime\":" << q(read_file("/sys/kernel/realtime"))
      << ",\"cmdline\":" << q(read_file("/proc/cmdline"))
      << ",\"clocksource\":" << q(read_file("/sys/devices/system/clocksource/clocksource0/current_clocksource"))
      << ",\"sched_rt_runtime_us\":" << q(read_file("/proc/sys/kernel/sched_rt_runtime_us"))
      << ",\"sched_rt_period_us\":" << q(read_file("/proc/sys/kernel/sched_rt_period_us"))
      << ",\"isolated\":" << q(read_file("/sys/devices/system/cpu/isolated"))
      << ",\"isolated_cpus\":" << arr(isolated_cpus())
      << ",\"nohz_full\":" << q(read_file("/sys/devices/system/cpu/nohz_full"))
      << ",\"affinity\":" << arr(affinity_cpus())
      << ",\"irq_default_affinity\":" << q(read_file("/proc/irq/default_smp_affinity"))
      << ",\"timer_thread\":" << q(timer_thread_name())
      << ",\"online\":" << arr(online) << ",\"cpus\":[";
    for (size_t i = 0; i < cpus.size(); i++)
        o << (i ? "," : "") << "{\"cpu\":" << cpus[i].cpu << ",\"part\":" << q(cpus[i].part) << ",\"group\":" << q(cpus[i].group) << "}";
    o << "],\"cpufreq\":[";
    bool first = true;
    for (auto &p : cpufreq_policies()) {
        std::string b = "/sys/devices/system/cpu/cpufreq/" + p + "/";
        o << (first ? "" : ",") << "{\"policy\":" << q(p) << ",\"cpus\":" << q(read_file(b + "related_cpus"))
          << ",\"governor\":" << q(read_file(b + "scaling_governor")) << ",\"cur_khz\":" << q(read_file(b + "scaling_cur_freq"))
          << ",\"max_khz\":" << q(read_file(b + "scaling_max_freq")) << ",\"min_khz\":" << q(read_file(b + "scaling_min_freq")) << "}";
        first = false;
    }
    o << "],\"cpuidle\":{\"driver\":" << q(it.driver) << ",\"governor\":" << q(it.governor) << ",\"deep_latency_us\":" << it.deep_latency_us << ",\"states\":[";
    for (size_t i = 0; i < it.states.size(); i++) {
        auto &s = it.states[i];
        o << (i ? "," : "") << "{\"index\":" << s.index << ",\"name\":" << q(s.name) << ",\"desc\":" << q(s.desc)
          << ",\"latency_us\":" << s.latency_us << ",\"residency_us\":" << s.residency_us << ",\"disabled\":" << (s.disabled ? "true" : "false")
          << ",\"disabled_cpus\":" << arr(idle_disabled_cpus(online, s.index))
          << ",\"class\":" << q(it.active() ? (s.latency_us >= it.deep_latency_us ? "deep" : "shallow") : "shallow") << "}";
    }
    o << "]},\"devfreq\":[";
    // Frequency scaling of other devices, above all the DDR controller (dmc).
    first = true;
    for (auto &d : list_dir("/sys/class/devfreq")) {
        std::string b = "/sys/class/devfreq/" + d + "/";
        o << (first ? "" : ",") << "{\"name\":" << q(d) << ",\"governor\":" << q(read_file(b + "governor"))
          << ",\"cur_freq\":" << q(read_file(b + "cur_freq")) << ",\"min_freq\":" << q(read_file(b + "min_freq"))
          << ",\"max_freq\":" << q(read_file(b + "max_freq")) << ",\"available\":" << q(read_file(b + "available_frequencies")) << "}";
        first = false;
    }
    o << "],\"thermal\":[";
    auto tz = thermal_zones();
    for (size_t i = 0; i < tz.size(); i++) o << (i ? "," : "") << q(tz[i].name);
    struct statvfs sv{};
    u64 data_free = statvfs("/data", &sv) == 0 ? (u64)sv.f_bavail * sv.f_frsize : 0;
    o << "],\"data_free_bytes\":" << data_free << ",\"data_mounted\":" << (read_file("/proc/mounts").find(" /data ") != std::string::npos ? "true" : "false");
    Module m;
    m.open_dev();
    o << ",\"module\":{\"present\":" << (m.present ? "true" : "false") << ",\"idle_tracking\":" << (m.page ? "true" : "false")
      << ",\"abi\":" << m.info.abi << "}";
    if (m.fd >= 0) close(m.fd);
    o << ",\"mem_total_kb\":";
    std::string mi = read_file("/proc/meminfo");
    auto p = mi.find("MemTotal:");
    o << (p == std::string::npos ? 0 : strtoull(mi.c_str() + p + 9, nullptr, 10));
    o << ",\"net_links\":" << links_now_json();
    o << ",\"uid\":" << getuid() << "}";
    return o.str();
}

// ---------------------------------------------------------------- plan
struct Plan {
    std::vector<std::string> scenarios{"idle", "cpu", "memory", "sched", "udp", "disk", "mixed", "burst"};
    std::vector<std::string> backends{"hard", "soft", "rt"};
    std::vector<u64> periods_us{1000};
    u64 seconds = 30, repeats = 1, warmup_s = 2, warmup_ms = 1000, warm_ticks = 0, budget_us = 0, monitor_ms = 1000;
    int priority = 80, soft_priority = 80;
    std::vector<int> cpus, load_cpus;
    std::map<std::string, unsigned> workers;
    LoadOpts load;
    u64 on_ms = 500, off_ms = 500;
    unsigned outliers = 32;
    std::string out, run_id, label;
};
static const std::set<std::string> SCENARIOS{"idle", "idle-nodeep", "cpu", "memory", "sched", "udp", "disk", "mixed", "burst"};
static const std::set<std::string> BACKENDS{"hard", "soft", "rt", "timerfd"};
// "all": every online CPU, isolated ones included. "auto": the online CPUs that are not isolated
// (all of them when none is), the default for the load: on a system with isolcpus=, real-time work
// runs on the isolated CPUs and everything else on the others.
static std::vector<int> parse_cpus(const std::string &s, const std::vector<int> &allowed, const std::vector<int> &isolated) {
    if (s.empty() || s == "all") return allowed;
    if (s == "auto") {
        std::vector<int> v;
        for (int c : allowed) if (std::find(isolated.begin(), isolated.end(), c) == isolated.end()) v.push_back(c);
        return v.empty() ? allowed : v;
    }
    std::set<int> v;
    for (auto &tok : split(s, ',')) {
        auto r = split(tok, '-');
        int a = atoi(r[0].c_str()), b = r.size() > 1 ? atoi(r[1].c_str()) : a;
        if (r[0].empty() || a > b) throw std::runtime_error("invalid CPU list " + s);
        for (int c = a; c <= b; c++) {
            if (std::find(allowed.begin(), allowed.end(), c) == allowed.end()) throw std::runtime_error("CPU " + std::to_string(c) + " is not online");
            v.insert(c);
        }
    }
    return std::vector<int>(v.begin(), v.end());
}
static u64 parse_u64(const std::string &s, u64 lo, u64 hi, const char *what) {
    char *end;
    errno = 0;
    unsigned long long v = strtoull(s.c_str(), &end, 10);
    if (s.empty() || *end || errno || v < lo || v > hi)
        throw std::runtime_error(std::string("invalid ") + what + ": " + s);
    return v;
}

static std::vector<LoadKind> loads_for(const std::string &sc) {
    if (sc == "cpu") return {L_CPU};
    if (sc == "memory") return {L_MEM};
    if (sc == "sched") return {L_SCHED};
    if (sc == "udp") return {L_UDP};
    if (sc == "disk") return {L_DISK};
    if (sc == "mixed" || sc == "burst") return {L_CPU, L_MEM, L_SCHED, L_UDP, L_DISK};
    return {};
}

// ---------------------------------------------------------------- one test case
struct CaseSpec { unsigned index; std::string scenario, backend; u64 period_us, repeat; };

struct CaseResult {
    std::string status = "complete", error;
    std::vector<std::unique_ptr<CpuStats>> stats;
    std::map<std::string, std::pair<unsigned, double>> load_total;  // kind -> (workers, units)
    std::vector<std::string> load_failures;
    std::vector<std::string> telemetry;
    std::vector<KsoftBoost> boosted;
    size_t boosted_count = 0;
    std::string timer_thread;
    u64 warm_ticks = 0;
    bool deep_blocked = false;
    u64 start_ns = 0, measure_start = 0, measure_end = 0;
    u64 case_begin = 0, case_end = 0;   // the whole case, loads and warm-up included (link events)
};

struct Runner {
    Plan plan;
    IdleTable idle;
    std::vector<CpuDesc> topo;
    std::vector<int> online;
    std::vector<Thermal> zones;
    std::vector<std::string> policies;

    static void rt_probe(CpuStats *st, int cpu, int prio, bool use_timerfd, u64 total, std::atomic<int> *err) {
        block_signals();
        if (!pin_to(cpu)) { err->store(1); return; }
        if (!set_fifo(prio)) { err->store(2); return; }
        prefault_stack();
        u64 period = st->period, next = st->start, k = 0;
        int tfd = -1;
        if (use_timerfd) {
            tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
            struct itimerspec its{};
            its.it_value = to_ts(next);
            its.it_interval = to_ts(period);
            if (tfd < 0 || timerfd_settime(tfd, TFD_TIMER_ABSTIME, &its, nullptr)) { err->store(3); if (tfd >= 0) close(tfd); return; }
        }
        while (k < total && !g_stop.load(std::memory_order_relaxed)) {
            u64 count = 1;
            if (use_timerfd) {
                if (read(tfd, &count, sizeof count) != (ssize_t)sizeof count || !count) { err->store(4); break; }
            } else {
                struct timespec ts = to_ts(next);
                int r = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
                if (r == EINTR) continue;
                if (r) { err->store(5); break; }
            }
            u64 now = mono_ns();
            IdleSnap s = idle_snapshot(cpu, next);
            u64 elapsed = use_timerfd ? count : (now >= next ? (now - next) / period + 1 : 1);
            if (k + elapsed > total) elapsed = total - k;
            st->record(next, now, elapsed, s.state, s.exit);
            k += elapsed;
            next += elapsed * period;
        }
        if (tfd >= 0) close(tfd);
    }

    static void module_probe_setup(int cpu, const rtb_plan &p, int *fd_out, int *err_out) {
        block_signals();
        *fd_out = -1;
        if (!pin_to(cpu)) { *err_out = errno; return; }
        int fd = open(DEVICE, O_RDWR | O_CLOEXEC);
        if (fd < 0) { *err_out = errno; return; }
        rtb_plan pl = p;
        pl.cpu = (u32)cpu;
        if (ioctl(fd, RTB_START, &pl)) { *err_out = errno; close(fd); return; }
        *fd_out = fd;
        *err_out = 0;
    }

    static void drain(std::vector<int> fds, std::vector<CpuStats *> st, std::atomic<int> *finished) {
        block_signals();
        set_fifo(1);
        std::vector<bool> done(fds.size(), false);
        rtb_event buf[32];
        for (;;) {
            bool all = true;
            for (size_t i = 0; i < fds.size(); i++) {
                if (done[i]) continue;
                for (;;) {
                    ssize_t r = read(fds[i], buf, sizeof buf);
                    if (r > 0) {
                        for (size_t j = 0; j < (size_t)r / sizeof(rtb_event); j++)
                            st[i]->record(buf[j].deadline_ns, buf[j].observed_ns, buf[j].ticks, buf[j].idle_state, buf[j].idle_exit_ns);
                    } else if (r == 0) { done[i] = true; break; }
                    else if (errno == EAGAIN) break;
                    else if (errno == EINTR) continue;
                    else { done[i] = true; break; }
                }
                if (!done[i]) all = false;
            }
            if (all || g_stop.load()) break;
            sleep_ns(5000000);
        }
        finished->store(1);
    }

    std::string telemetry_sample(double t, const ProcStat &a, const ProcStat &b, const std::map<std::string, u64> &sa,
                                 const std::map<std::string, u64> &sb, const IdleUse &ia, const IdleUse &ib, double dt) {
        std::ostringstream o;
        o << "{\"t\":" << num(t, 2) << ",\"util\":[";
        for (size_t i = 0; i < online.size(); i++) {
            int c = online[i];
            u64 tot = b.total[c] - a.total[c], busy = b.busy[c] - a.busy[c];
            o << (i ? "," : "") << num(tot ? 100.0 * busy / tot : 0, 1);
        }
        o << "],\"ctxt_s\":" << num((b.ctxt - a.ctxt) / dt, 0) << ",\"intr_s\":" << num((b.intr - a.intr) / dt, 0) << ",\"softirq_s\":{";
        bool first = true;
        for (auto &kv : sb) {
            auto it = sa.find(kv.first);
            u64 prev = it == sa.end() ? kv.second : it->second;
            o << (first ? "" : ",") << q(kv.first) << ":" << num((kv.second - prev) / dt, 0);
            first = false;
        }
        o << "},\"temp_c\":{";
        first = true;
        for (auto &z : zones) {
            u64 v;
            if (!read_u64(z.path, v)) continue;
            o << (first ? "" : ",") << q(z.name) << ":" << num(v / 1000.0, 1);
            first = false;
        }
        o << "},\"freq_mhz\":{";
        first = true;
        for (auto &p : policies) {
            u64 v;
            if (!read_u64("/sys/devices/system/cpu/cpufreq/" + p + "/scaling_cur_freq", v)) continue;
            o << (first ? "" : ",") << q(p) << ":" << num(v / 1000.0, 0);
            first = false;
        }
        o << "},\"deep_idle_pct\":[";
        for (size_t i = 0; i < online.size(); i++) {
            double deep = 0;
            for (size_t s = 0; s < idle.states.size() && s < ia.time_us[i].size(); s++)
                if (idle.active() && idle.states[s].latency_us >= idle.deep_latency_us) deep += (double)(ib.time_us[i][s] - ia.time_us[i][s]);
            o << (i ? "," : "") << num(dt > 0 ? std::min(100.0, deep / (dt * 1e6) * 100.0) : 0, 1);
        }
        o << "]}";
        return o.str();
    }

    void run_case(const CaseSpec &cs, CaseResult &res) {
        res.case_begin = mono_ns();
        run_case_body(cs, res);
        res.case_end = mono_ns();
    }

    void run_case_body(const CaseSpec &cs, CaseResult &res) {
        const std::vector<int> &cpus = plan.cpus;
        u64 period = cs.period_us * 1000;
        u64 ticks = plan.seconds * NS / period;
        // Probe warm-up: the first warmup_ms of every case (thread start, cold caches, the first wake
        // after a long sleep) is recorded separately and kept out of the statistics.
        u64 warm_ticks = plan.warm_ticks ? plan.warm_ticks : std::max<u64>(1, (plan.warmup_ms * 1000 + cs.period_us - 1) / cs.period_us);
        res.warm_ticks = warm_ticks;
        u64 total = ticks + warm_ticks;
        bool module_backend = cs.backend == "hard" || cs.backend == "soft";
        if (module_backend && !g_mod.present) { res.status = "failed"; res.error = "kernel module not loaded"; return; }

        // Loads
        std::vector<LoadKind> kinds = loads_for(cs.scenario);
        SharedCtl *ctl = nullptr;
        std::vector<Worker> workers;
        if (!kinds.empty()) {
            void *p = mmap(nullptr, sizeof(SharedCtl), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
            if (p == MAP_FAILED) { res.status = "failed"; res.error = "mmap shared"; return; }
            ctl = new (p) SharedCtl();
            ctl->burst = cs.scenario == "burst";
            ctl->on_ns = plan.on_ms * 1000000;
            ctl->off_ns = plan.off_ms * 1000000;
            ctl->epoch_ns = mono_ns() + 200000000;
            unsigned slot = 0;
            for (LoadKind k : kinds) {
                unsigned n = plan.workers.count(LOAD_NAMES[k]) ? plan.workers[LOAD_NAMES[k]] : (k == L_DISK ? 1 : (unsigned)plan.load_cpus.size());
                for (unsigned i = 0; i < n && slot < MAX_WORKERS; i++, slot++)
                    workers.push_back({k, plan.load_cpus[i % plan.load_cpus.size()], slot, -1});
            }
            if (std::find(kinds.begin(), kinds.end(), L_DISK) != kinds.end() && !mkdirs(plan.load.io_dir)) {
                res.status = "failed"; res.error = "cannot create I/O directory " + plan.load.io_dir;
                munmap(p, sizeof(SharedCtl));
                return;
            }
            for (auto &w : workers) w.pid = spawn_worker(ctl, w, plan.load);
            u64 deadline = mono_ns() + 15 * NS;
            for (;;) {
                bool all = true;
                for (auto &w : workers) if (!ctl->ready[w.slot]) all = false;
                if (all || g_stop || mono_ns() > deadline) break;
                sleep_ns(20000000);
            }
        }
        // Deep idle blocking (PM QoS) and soft-timer thread priority
        int qos = -1;
        if (cs.scenario == "idle-nodeep") {
            qos = open("/dev/cpu_dma_latency", O_WRONLY | O_CLOEXEC);
            int32_t zero = 0;
            if (qos >= 0 && write(qos, &zero, sizeof zero) == (ssize_t)sizeof zero) res.deep_blocked = true;
            else emit_log("warn", "cannot block deep idle: /dev/cpu_dma_latency unavailable");
        }
        if ((cs.backend == "soft" || cs.backend == "timerfd") && plan.soft_priority > 0) {
            res.timer_thread = timer_thread_name();
            res.boosted = boost_ksoftirqd(cpus, plan.soft_priority, res.timer_thread);
            res.boosted_count = res.boosted.size();
            if (res.boosted.size() != cpus.size())
                emit_log("warn", "raised %zu of %zu %s threads to FIFO %d", res.boosted.size(), cpus.size(), res.timer_thread.c_str(), plan.soft_priority);
        }
        // Load warm-up
        u64 warm_end = mono_ns() + plan.warmup_s * NS;
        while (!g_stop && mono_ns() < warm_end) sleep_ns(50000000);

        // Probes: one common absolute schedule on every measured CPU. The first deadline
        // leaves time for thread setup; a slow start (ETIME) is retried with more lead time.
        std::vector<std::thread> threads;
        std::vector<std::atomic<int>> errs(cpus.size());
        for (auto &e : errs) e = 0;
        std::atomic<int> drained{0};
        std::vector<int> fds(cpus.size(), -1);
        u64 lead = 1000000000ULL + 100000000ULL * cpus.size();
        for (int attempt = 0;; attempt++) {
            u64 start = (mono_ns() + lead) / period * period + period;
            res.start_ns = start;
            res.measure_start = start + warm_ticks * period;
            res.measure_end = res.measure_start + ticks * period;
            res.stats.clear();
            for (int c : cpus) {
                auto s = std::make_unique<CpuStats>();
                s->keep = plan.outliers;
                s->init(c, start, period, warm_ticks, (unsigned)plan.seconds, plan.budget_us * 1000, &idle);
                res.stats.push_back(std::move(s));
            }
            if (!module_backend) break;
            rtb_plan p{};
            p.first_ns = start;
            p.period_ns = period;
            p.ticks = total;
            p.soft = cs.backend == "soft";
            std::vector<int> errv(cpus.size(), 0);
            std::vector<std::thread> setup;
            for (size_t i = 0; i < cpus.size(); i++)
                setup.emplace_back(module_probe_setup, cpus[i], p, &fds[i], &errv[i]);
            for (auto &t : setup) t.join();
            bool late = false;
            for (size_t i = 0; i < cpus.size(); i++) if (fds[i] < 0 && errv[i] == ETIME) late = true;
            if (late && attempt < 3) {
                for (int &fd : fds) if (fd >= 0) { close(fd); fd = -1; }
                lead *= 3;
                emit_log("warn", "probe setup missed the first deadline; retrying with %.1f s lead time", lead / 1e9);
                continue;
            }
            for (size_t i = 0; i < cpus.size(); i++)
                if (fds[i] < 0) { res.status = "failed"; res.error = "CPU " + std::to_string(cpus[i]) + ": RTB_START " + strerror(errv[i]); }
            break;
        }
        if (module_backend) {
            if (res.status == "complete") {
                std::vector<CpuStats *> st;
                for (auto &s : res.stats) st.push_back(s.get());
                threads.emplace_back(drain, fds, st, &drained);
            }
        } else {
            for (size_t i = 0; i < cpus.size(); i++)
                threads.emplace_back(rt_probe, res.stats[i].get(), cpus[i], plan.priority, cs.backend == "timerfd", total, &errs[i]);
        }

        // Monitor while measuring
        if (res.status == "complete") {
            std::vector<u64> load_at_start(MAX_WORKERS, 0);
            bool load_marked = false, mon_based = false;
            ProcStat pa = read_proc_stat(1024);
            auto sa = read_softirqs();
            IdleUse ia = read_idle_use(online, idle.states.size());
            u64 last_mon = mono_ns(), next_tick = res.measure_start + NS + 200000000;
            u64 mon_step = plan.monitor_ms * 1000000;
            u64 next_mon = res.measure_start + mon_step;
            std::vector<u64> prev_max(cpus.size(), 0);
            for (;;) {
                u64 now = mono_ns();
                if (!load_marked && now >= res.measure_start && ctl) {
                    for (auto &w : workers) load_at_start[w.slot] = ctl->counter[w.slot].load();
                    load_marked = true;
                }
                // System-state rates start with the measurement: before it the probes are not running yet
                // (thread setup and warm-up), so an earlier baseline would mix idle time into the first second.
                if (!mon_based && now >= res.measure_start) {
                    pa = read_proc_stat(1024);
                    sa = read_softirqs();
                    ia = read_idle_use(online, idle.states.size());
                    last_mon = now;
                    mon_based = true;
                }
                if (now >= next_mon && now <= res.measure_end + mon_step) {
                    ProcStat pb = read_proc_stat(1024);
                    auto sb = read_softirqs();
                    IdleUse ib = read_idle_use(online, idle.states.size());
                    double dt = (now - last_mon) / 1e9;
                    res.telemetry.push_back(telemetry_sample((now - res.measure_start) / 1e9, pa, pb, sa, sb, ia, ib, dt));
                    pa = pb; sa = sb; ia = ib; last_mon = now;
                    next_mon += mon_step;
                }
                if (now >= next_tick && now <= res.measure_end + 2 * NS) {
                    u64 sec = (now - res.measure_start) / NS;
                    if (sec > 0) sec--;
                    std::ostringstream o;
                    o << "{\"type\":\"tick\",\"case\":" << cs.index << ",\"sec\":" << sec << ",\"seconds\":" << plan.seconds
                      << ",\"cpus\":" << arr(cpus) << ",\"max_us\":[";
                    for (size_t i = 0; i < cpus.size(); i++) {
                        Window &w = res.stats[i]->windows[std::min<u64>(sec, res.stats[i]->nwin - 1)];
                        o << (i ? "," : "") << num(w.max_ns.load() / 1000.0, 1);
                    }
                    o << "],\"max_nodeep_us\":[";
                    for (size_t i = 0; i < cpus.size(); i++) {
                        Window &w = res.stats[i]->windows[std::min<u64>(sec, res.stats[i]->nwin - 1)];
                        o << (i ? "," : "") << num(w.max_nodeep_ns.load() / 1000.0, 1);
                    }
                    o << "],\"samples\":[";
                    for (size_t i = 0; i < cpus.size(); i++)
                        o << (i ? "," : "") << res.stats[i]->windows[std::min<u64>(sec, res.stats[i]->nwin - 1)].samples.load();
                    o << "],\"deep\":[";
                    for (size_t i = 0; i < cpus.size(); i++)
                        o << (i ? "," : "") << res.stats[i]->windows[std::min<u64>(sec, res.stats[i]->nwin - 1)].deep.load();
                    o << "],\"skipped\":[";
                    for (size_t i = 0; i < cpus.size(); i++)
                        o << (i ? "," : "") << res.stats[i]->windows[std::min<u64>(sec, res.stats[i]->nwin - 1)].skipped.load();
                    o << "]";
                    if (ctl) {
                        o << ",\"load\":{";
                        bool first = true;
                        for (LoadKind k : kinds) {
                            u64 sum = 0;
                            for (auto &w : workers) if (w.kind == k) sum += ctl->counter[w.slot].load();
                            o << (first ? "" : ",") << q(LOAD_NAMES[k]) << ":" << sum;
                            first = false;
                        }
                        o << "}";
                    }
                    if (!res.telemetry.empty()) o << ",\"telemetry\":" << res.telemetry.back();
                    o << "}";
                    emit(o.str());
                    next_tick += NS;
                }
                bool finished = module_backend ? drained.load() != 0 : true;
                if (!module_backend) {
                    // RT probes finish on their own; poll their completion through the window counters.
                    finished = now > res.measure_end + 300000000;
                }
                if (g_stop || (finished && now > res.measure_end)) break;
                if (now > res.measure_end + 30 * NS) { res.status = "failed"; res.error = "probes did not finish"; break; }
                sleep_ns(20000000);
            }
            if (ctl) {
                double dur = std::max(1e-9, (std::min(mono_ns(), res.measure_end) - res.measure_start) / 1e9);
                for (LoadKind k : kinds) {
                    unsigned n = 0;
                    u64 sum = 0;
                    for (auto &w : workers) if (w.kind == k) { n++; sum += ctl->counter[w.slot].load() - load_at_start[w.slot]; }
                    res.load_total[LOAD_NAMES[k]] = {n, sum / dur};
                }
            }
        }
        // Probe threads and the drainer observe g_stop themselves; close timers only after they exit.
        for (auto &t : threads) t.join();
        for (size_t i = 0; i < fds.size(); i++) {
            if (fds[i] < 0) continue;
            rtb_counts c{};
            if (!ioctl(fds[i], RTB_COUNTS, &c)) { res.stats[i]->dropped = c.dropped; res.stats[i]->wrong_cpu = c.wrong_cpu; }
            close(fds[i]);
        }
        for (size_t i = 0; i < errs.size(); i++)
            if (errs[i]) { res.status = "failed"; res.error = "CPU " + std::to_string(cpus[i]) + ": real-time probe setup failed (" + std::to_string(errs[i].load()) + ")"; }
        // Tear down loads
        if (ctl) {
            ctl->stop = 1;
            u64 deadline = mono_ns() + 3 * NS;
            for (auto &w : workers) {
                for (;;) {
                    int st;
                    pid_t r = waitpid(w.pid, &st, WNOHANG);
                    if (r == w.pid || r < 0) break;
                    if (mono_ns() > deadline) { kill(w.pid, SIGKILL); waitpid(w.pid, &st, 0); break; }
                    sleep_ns(10000000);
                }
                if (ctl->failed[w.slot]) res.load_failures.push_back(std::string(LOAD_NAMES[w.kind]) + "@" + std::to_string(w.cpu));
            }
            ctl->~SharedCtl();
            munmap(ctl, sizeof(SharedCtl));
        }
        restore_ksoftirqd(res.boosted);
        if (qos >= 0) close(qos);
        if (g_stop && res.status == "complete") res.status = "interrupted";
    }

    std::string case_json(const CaseSpec &cs, const CaseResult &res) {
        std::ostringstream o;
        o << "{\"schema\":1,\"index\":" << cs.index << ",\"scenario\":" << q(cs.scenario) << ",\"backend\":" << q(cs.backend)
          << ",\"period_us\":" << cs.period_us << ",\"repeat\":" << cs.repeat << ",\"seconds\":" << plan.seconds
          << ",\"warmup_ticks\":" << res.warm_ticks << ",\"warmup_ms\":" << plan.warmup_ms << ",\"status\":" << q(res.status) << ",\"error\":" << q(res.error)
          << ",\"priority\":" << plan.priority << ",\"soft_priority\":" << ((cs.backend == "soft" || cs.backend == "timerfd") ? plan.soft_priority : 0)
          << ",\"ksoftirqd_boosted\":" << res.boosted_count << ",\"timer_thread\":" << q(res.timer_thread)
          << ",\"deep_idle_blocked\":" << (res.deep_blocked ? "true" : "false")
          << ",\"budget_us\":" << plan.budget_us << ",\"start_mono_ns\":" << res.start_ns << ",\"measure_start_ns\":" << res.measure_start
          << ",\"measure_end_ns\":" << res.measure_end << ",\"cpus\":" << arr(plan.cpus) << ",\"load_cpus\":" << arr(plan.load_cpus)
          << ",\"loads\":{";
        bool first = true;
        for (auto &kv : res.load_total) {
            int k = 0;
            for (; k < L_COUNT; k++) if (kv.first == LOAD_NAMES[k]) break;
            o << (first ? "" : ",") << q(kv.first) << ":{\"workers\":" << kv.second.first << ",\"unit\":" << q(k < L_COUNT ? LOAD_UNITS[k] : "")
              << ",\"per_s\":" << num(kv.second.second, 2) << "}";
            first = false;
        }
        o << "},\"load_failures\":[";
        for (size_t i = 0; i < res.load_failures.size(); i++) o << (i ? "," : "") << q(res.load_failures[i]);
        o << "],\"per_cpu\":{";
        for (size_t i = 0; i < res.stats.size(); i++) {
            const CpuStats &s = *res.stats[i];
            o << (i ? "," : "") << q(std::to_string(s.cpu)) << ":{\"samples\":" << s.samples << ",\"skipped\":" << s.skipped
              << ",\"dropped\":" << s.dropped << ",\"wrong_cpu\":" << s.wrong_cpu << ",\"over_budget\":" << s.over
              << ",\"warmup_samples\":" << s.warm << ",\"warmup_max_ns\":" << s.warm_max << ",\"warmup_max_nodeep_ns\":" << s.warm_max_nd
              << ",\"max_ns\":" << s.max_ns
              << ",\"class_counts\":{";
            for (int c = 0; c < 4; c++) o << (c ? "," : "") << q(CLASS_NAMES[c]) << ":" << s.class_count[c];
            o << "},\"class_max_ns\":{";
            for (int c = 0; c < 4; c++) o << (c ? "," : "") << q(CLASS_NAMES[c]) << ":" << s.class_max[c];
            o << "},\"wake_mean_ns\":{";
            for (int c = 0; c < 4; c++) o << (c ? "," : "") << q(CLASS_NAMES[c]) << ":" << (s.wake_n[c] ? s.wake_sum[c] / s.wake_n[c] : 0);
            o << "},\"hist\":{";
            for (int c = 0; c < 4; c++) o << (c ? "," : "") << q(CLASS_NAMES[c]) << ":" << hist_json(s.hist[c]);
            o << "},\"jitter\":{\"intervals\":" << s.intervals << ",\"min_ns\":" << s.jmin << ",\"max_ns\":" << s.jmax
              << ",\"hist\":" << hist_json(s.jhist) << "},\"windows\":[";
            for (unsigned w = 0; w < s.nwin; w++) {
                const Window &x = s.windows[w];
                if (w == s.nwin - 1 && !x.samples.load()) break;
                o << (w ? "," : "") << '[' << w << ',' << x.samples.load() << ',' << x.max_ns.load() << ',' << x.max_nodeep_ns.load()
                  << ',' << x.skipped.load() << ',' << x.deep.load() << ',' << x.over.load() << ']';
            }
            o << "],\"outliers\":[";
            std::vector<Outlier> v = s.top;
            std::sort(v.begin(), v.end(), [](const Outlier &a, const Outlier &b) { return a.late > b.late; });
            for (size_t k = 0; k < v.size(); k++)
                o << (k ? "," : "") << '[' << v[k].t_rel << ',' << v[k].late << ',' << q(CLASS_NAMES[v[k].cls]) << ',' << v[k].state << ',' << v[k].exit_to_obs << ']';
            o << "]}";
        }
        o << "},\"telemetry\":[";
        for (size_t i = 0; i < res.telemetry.size(); i++) o << (i ? "," : "") << res.telemetry[i];
        o << "],\"links\":" << g_links.case_json(res.case_begin, res.case_end) << "}";
        return o.str();
    }

    std::string case_summary(const CaseResult &res) {
        // per CPU group: samples, max, p99, p99.9, deep share, skipped
        std::map<std::string, std::vector<const CpuStats *>> groups;
        for (auto &s : res.stats) {
            std::string g = "CPU";
            for (auto &d : topo) if (d.cpu == s->cpu) g = d.group;
            groups[g].push_back(s.get());
        }
        std::ostringstream o;
        o << '{';
        bool first = true;
        for (auto &kv : groups) {
            std::vector<const std::vector<u64> *> all, nodeep;
            u64 samples = 0, deep = 0, skipped = 0, mx = 0, mxnd = 0;
            for (auto *s : kv.second) {
                for (int c = 0; c < 4; c++) { all.push_back(&s->hist[c]); if (c != 2) nodeep.push_back(&s->hist[c]); }
                samples += s->samples; deep += s->class_count[2]; skipped += s->skipped; mx = std::max(mx, s->max_ns);
                for (int c = 0; c < 4; c++) if (c != 2) mxnd = std::max(mxnd, s->class_max[c]);
            }
            o << (first ? "" : ",") << q(kv.first) << ":{\"samples\":" << samples << ",\"p99_us\":" << hist_quantile_us(all, 0.99)
              << ",\"p999_us\":" << hist_quantile_us(all, 0.999) << ",\"nd_p99_us\":" << hist_quantile_us(nodeep, 0.99)
              << ",\"nd_p999_us\":" << hist_quantile_us(nodeep, 0.999) << ",\"max_us\":" << num(mx / 1000.0, 1)
              << ",\"max_nodeep_us\":" << num(mxnd / 1000.0, 1) << ",\"deep\":" << deep << ",\"skipped\":" << skipped << "}";
            first = false;
        }
        o << '}';
        return o.str();
    }

    int run() {
        std::vector<CaseSpec> cases;
        unsigned idx = 1;
        for (u64 r = 1; r <= plan.repeats; r++)
            for (u64 per : plan.periods_us)
                for (auto &sc : plan.scenarios)
                    for (auto &be : plan.backends)
                        cases.push_back({idx++, sc, be, per, r});
        std::string casedir = plan.out + "/cases";
        if (!mkdirs(casedir)) { fprintf(stderr, "cannot create %s\n", casedir.c_str()); return 1; }
        g_events = fopen((plan.out + "/events.jsonl").c_str(), "w");
        std::string env = environment_json();
        {
            FILE *f = fopen((plan.out + "/env.json").c_str(), "w");
            if (f) { fputs(env.c_str(), f); fputc('\n', f); fclose(f); }
        }
        std::ostringstream pl;
        pl << "{\"run_id\":" << q(plan.run_id) << ",\"label\":" << q(plan.label) << ",\"scenarios\":[";
        for (size_t i = 0; i < plan.scenarios.size(); i++) pl << (i ? "," : "") << q(plan.scenarios[i]);
        pl << "],\"backends\":[";
        for (size_t i = 0; i < plan.backends.size(); i++) pl << (i ? "," : "") << q(plan.backends[i]);
        pl << "],\"periods_us\":" << arr(plan.periods_us) << ",\"seconds\":" << plan.seconds << ",\"repeats\":" << plan.repeats
           << ",\"warmup_s\":" << plan.warmup_s << ",\"warmup_ms\":" << plan.warmup_ms << ",\"priority\":" << plan.priority
           << ",\"soft_priority\":" << plan.soft_priority << ",\"budget_us\":" << plan.budget_us << ",\"cpus\":" << arr(plan.cpus)
           << ",\"load_cpus\":" << arr(plan.load_cpus) << ",\"memory_mib\":" << plan.load.memory_mib << ",\"io_dir\":" << q(plan.load.io_dir)
           << ",\"io_kib\":" << plan.load.io_kib << ",\"io_mib\":" << plan.load.io_mib << ",\"udp_bytes\":" << plan.load.udp_bytes
           << ",\"on_ms\":" << plan.on_ms << ",\"off_ms\":" << plan.off_ms << ",\"monitor_ms\":" << plan.monitor_ms << ",\"cases\":" << cases.size() << "}";
        {
            FILE *f = fopen((plan.out + "/plan.json").c_str(), "w");
            if (f) { fputs(pl.str().c_str(), f); fputc('\n', f); fclose(f); }
        }
        if (mlockall(MCL_CURRENT | MCL_FUTURE)) emit_log("warn", "mlockall failed: %s", strerror(errno));
        g_links.start();
        emit("{\"type\":\"start\",\"run_id\":" + q(plan.run_id) + ",\"cases\":" + std::to_string(cases.size()) +
             ",\"case_seconds\":" + std::to_string(plan.seconds + plan.warmup_s + 2) + ",\"plan\":" + pl.str() + ",\"env\":" + env + "}");
        std::ostringstream summary;
        std::string status = "finished";
        summary << "[";
        for (size_t i = 0; i < cases.size(); i++) {
            const CaseSpec &cs = cases[i];
            char name[160];
            snprintf(name, sizeof name, "%03u-%s-%s-%" PRIu64 "us-r%" PRIu64 ".json", cs.index, cs.scenario.c_str(), cs.backend.c_str(), cs.period_us, cs.repeat);
            if (g_stop) {
                summary << (i ? "," : "") << "{\"index\":" << cs.index << ",\"file\":null,\"scenario\":" << q(cs.scenario) << ",\"backend\":" << q(cs.backend)
                        << ",\"period_us\":" << cs.period_us << ",\"repeat\":" << cs.repeat << ",\"status\":\"skipped\"}";
                continue;
            }
            emit("{\"type\":\"case_start\",\"index\":" + std::to_string(cs.index) + ",\"total\":" + std::to_string(cases.size()) +
                 ",\"scenario\":" + q(cs.scenario) + ",\"backend\":" + q(cs.backend) + ",\"period_us\":" + std::to_string(cs.period_us) +
                 ",\"repeat\":" + std::to_string(cs.repeat) + ",\"seconds\":" + std::to_string(plan.seconds) + "}");
            CaseResult res;
            run_case(cs, res);
            std::string body = case_json(cs, res);
            FILE *f = fopen((casedir + "/" + name).c_str(), "w");
            if (f) { fputs(body.c_str(), f); fputc('\n', f); fclose(f); }
            emit("{\"type\":\"case_end\",\"index\":" + std::to_string(cs.index) + ",\"total\":" + std::to_string(cases.size()) +
                 ",\"status\":" + q(res.status) + ",\"error\":" + q(res.error) + ",\"file\":" + q(std::string("cases/") + name) +
                 ",\"groups\":" + case_summary(res) + "}");
            summary << (i ? "," : "") << "{\"index\":" << cs.index << ",\"file\":" << q(std::string("cases/") + name) << ",\"scenario\":" << q(cs.scenario)
                    << ",\"backend\":" << q(cs.backend) << ",\"period_us\":" << cs.period_us << ",\"repeat\":" << cs.repeat << ",\"status\":" << q(res.status) << "}";
            if (res.status == "interrupted") status = "interrupted";
        }
        summary << "]";
        if (g_stop) status = "interrupted";
        FILE *f = fopen((plan.out + "/summary.json").c_str(), "w");
        if (f) {
            fprintf(f, "{\"schema\":1,\"run_id\":%s,\"status\":%s,\"cases\":%s}\n", q(plan.run_id).c_str(), q(status).c_str(), summary.str().c_str());
            fclose(f);
        }
        g_links.stop();
        emit("{\"type\":\"done\",\"status\":" + q(status) + ",\"run_id\":" + q(plan.run_id) + "}");
        if (g_events) fclose(g_events);
        return status == "finished" ? 0 : 130;
    }
};

static void on_signal(int) { g_stop = 1; }

static void usage() {
    fputs("usage: rk1-rtbench info\n"
          "       rk1-rtbench run --out DIR [--scenarios LIST] [--backends LIST] [--periods-us LIST]\n"
          "            [--seconds N] [--repeats N] [--warmup-s N] [--warmup-ms N] [--cpus LIST] [--load-cpus LIST]\n"
          "            [--priority N] [--soft-priority N] [--budget-us N] [--workers kind=N,...] [--memory-mib N]\n"
          "            [--io-dir DIR] [--io-kib N] [--io-mib N] [--udp-bytes N] [--on-ms N] [--off-ms N]\n"
          "            [--monitor-ms N] [--outliers N] [--run-id ID] [--label TEXT]\n"
          "       CPU LIST: all (every online CPU, isolated ones included; default for --cpus), auto (the online\n"
          "       CPUs that are not isolated; default for --load-cpus), or numbers such as 1-3,5\n", stderr);
}

int main(int argc, char **argv) {
    if (argc < 2) { usage(); return 2; }
    std::string cmd = argv[1];
    if (cmd == "info") {
        puts(environment_json().c_str());
        return 0;
    }
    if (cmd == "version") { puts(TOOL_VERSION); return 0; }
    if (cmd != "run") { usage(); return 2; }
    Runner R;
    R.online = online_cpus();
    R.topo = cpu_topology();
    try {
        std::string cpus = "all", load_cpus = "auto";
        R.plan.load.io_dir = "/data/rk1-rtbench/io";
        for (int i = 2; i < argc; i++) {
            std::string a = argv[i];
            auto val = [&]() -> std::string {
                if (i + 1 >= argc) throw std::runtime_error("missing value for " + a);
                return argv[++i];
            };
            if (a == "--out") R.plan.out = val();
            else if (a == "--scenarios") R.plan.scenarios = split(val(), ',');
            else if (a == "--backends") R.plan.backends = split(val(), ',');
            else if (a == "--periods-us") {
                R.plan.periods_us.clear();
                for (auto &p : split(val(), ',')) R.plan.periods_us.push_back(parse_u64(p, 50, 1000000, "period"));
            } else if (a == "--seconds") R.plan.seconds = parse_u64(val(), 1, 86400, "seconds");
            else if (a == "--repeats") R.plan.repeats = parse_u64(val(), 1, 100, "repeats");
            else if (a == "--warmup-s") R.plan.warmup_s = parse_u64(val(), 0, 600, "warm-up");
            else if (a == "--warmup-ticks") R.plan.warm_ticks = parse_u64(val(), 1, 1000000, "warm-up ticks");
            else if (a == "--warmup-ms") R.plan.warmup_ms = parse_u64(val(), 0, 60000, "probe warm-up ms");
            else if (a == "--cpus") cpus = val();
            else if (a == "--load-cpus") load_cpus = val();
            else if (a == "--priority") R.plan.priority = (int)parse_u64(val(), 1, 99, "priority");
            else if (a == "--soft-priority") R.plan.soft_priority = (int)parse_u64(val(), 0, 99, "soft priority");
            else if (a == "--budget-us") R.plan.budget_us = parse_u64(val(), 0, 1000000000, "budget");
            else if (a == "--memory-mib") R.plan.load.memory_mib = parse_u64(val(), 1, 2048, "memory MiB");
            else if (a == "--io-dir") R.plan.load.io_dir = val();
            else if (a == "--io-kib") R.plan.load.io_kib = parse_u64(val(), 1, 4096, "I/O KiB");
            else if (a == "--io-mib") R.plan.load.io_mib = parse_u64(val(), 1, 4096, "I/O MiB");
            else if (a == "--udp-bytes") R.plan.load.udp_bytes = parse_u64(val(), 8, 65000, "UDP bytes");
            else if (a == "--on-ms") R.plan.on_ms = parse_u64(val(), 1, 3600000, "on ms");
            else if (a == "--off-ms") R.plan.off_ms = parse_u64(val(), 1, 3600000, "off ms");
            else if (a == "--monitor-ms") R.plan.monitor_ms = parse_u64(val(), 100, 10000, "monitor ms");
            else if (a == "--outliers") R.plan.outliers = (unsigned)parse_u64(val(), 1, 1000, "outliers");
            else if (a == "--run-id") R.plan.run_id = val();
            else if (a == "--label") R.plan.label = val();
            else if (a == "--workers") {
                for (auto &kv : split(val(), ',')) {
                    auto p = split(kv, '=');
                    if (p.size() != 2) throw std::runtime_error("invalid --workers entry " + kv);
                    R.plan.workers[p[0]] = (unsigned)parse_u64(p[1], 0, MAX_WORKERS, "workers");
                }
            } else throw std::runtime_error("unknown option " + a);
        }
        if (R.plan.out.empty()) throw std::runtime_error("--out is required");
        if (exists(R.plan.out + "/summary.json") || exists(R.plan.out + "/events.jsonl")) throw std::runtime_error("output directory already holds a run: " + R.plan.out);
        for (auto &s : R.plan.scenarios) if (!SCENARIOS.count(s)) throw std::runtime_error("unknown scenario " + s);
        for (auto &b : R.plan.backends) if (!BACKENDS.count(b)) throw std::runtime_error("unknown backend " + b);
        auto iso = isolated_cpus();
        R.plan.cpus = parse_cpus(cpus, R.online, iso);
        R.plan.load_cpus = parse_cpus(load_cpus, R.online, iso);
        if (R.plan.cpus.empty() || R.plan.load_cpus.empty()) throw std::runtime_error("empty CPU set");
        if (R.plan.run_id.empty()) R.plan.run_id = std::to_string(time(nullptr));
    } catch (std::exception &e) {
        fprintf(stderr, "rk1-rtbench: %s\n", e.what());
        usage();
        return 2;
    }
    if (geteuid() != 0) { fprintf(stderr, "rk1-rtbench: run as root\n"); return 2; }
    // Real-time allocator settings: a single arena (new threads never build their own heap),
    // freed memory stays mapped and locked, large blocks come from the locked heap too.
    mallopt(M_ARENA_MAX, 1);
    mallopt(M_TRIM_THRESHOLD, -1);
    mallopt(M_MMAP_MAX, 0);
    pthread_attr_t attr;  // every thread stack is locked by mlockall(MCL_FUTURE): keep them small
    if (!pthread_attr_init(&attr)) {
        pthread_attr_setstacksize(&attr, 512 * 1024);
        pthread_setattr_default_np(&attr);
        pthread_attr_destroy(&attr);
    }
    struct sigaction sa{};
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
    signal(SIGHUP, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
    g_mod.open_dev();
    R.idle = idle_table(R.plan.cpus[0]);
    R.zones = thermal_zones();
    R.policies = cpufreq_policies();
    for (int c : R.plan.cpus)
        if (c >= RTB_MAX_CPUS && g_mod.page) { fprintf(stderr, "rk1-rtbench: CPU %d beyond idle-tracking range\n", c); return 2; }
    return R.run();
}
