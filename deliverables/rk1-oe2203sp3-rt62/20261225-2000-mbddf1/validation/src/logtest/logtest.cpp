// What MB_DDF's log does to a real-time thread. Uses only the public API, so the same source is built
// against the 1.1.0 headers and against the prototype.
//
//   logtest stall-app     a normal thread logs while the console is not being read; then a SCHED_FIFO
//                         thread logs one line. How long does that one line take?
//   logtest stall-lib     the same, but the real-time thread logs nothing itself: it only calls
//                         publish() with a message that is too large, and the library logs the error.
//   logtest inversion     the normal thread that is logging is preempted by an unrelated FIFO 50 thread
//                         (200 ms of work); the FIFO 80 thread on another, idle CPU logs one line.
//   logtest heap          C++ heap allocations and time of one log line on a real-time thread.
//   logtest order         real-time and normal threads log together; every line must come out once.
//
// Results go to the file named by LOGTEST_OUT, because stdout and stderr are what is being stalled.
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <new>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <thread>
#include <time.h>
#include <unistd.h>
#include <vector>

static thread_local std::uint64_t t_allocations = 0;
void* operator new(std::size_t n) {
    ++t_allocations;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

std::FILE* g_out = nullptr;

std::int64_t now_ns() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1'000'000'000LL + ts.tv_nsec;
}
void sleep_ms(long ms) {
    timespec ts{ms / 1000, (ms % 1000) * 1000000L};
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}
bool make_rt(int cpu, int priority) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    sched_param sp{};
    sp.sched_priority = priority;
    return pthread_setaffinity_np(pthread_self(), sizeof set, &set) == 0 &&
           (priority == 0 || pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0);
}

// stdout and stderr become a pipe that nobody reads until drain() runs: a terminal stopped with
// Ctrl+S, an SSH session whose network is gone, a slow serial console.
struct StalledConsole {
    int read_end{-1};
    int saved_out{-1}, saved_err{-1};
    std::string text;
    StalledConsole() {
        int fds[2];
        if (pipe(fds) != 0) std::abort();
        read_end = fds[0];
        saved_out = dup(1);
        saved_err = dup(2);
        dup2(fds[1], 1);
        dup2(fds[1], 2);
        close(fds[1]);
    }
    void drain(int ms) {
        const std::int64_t end = now_ns() + ms * 1'000'000LL;
        while (now_ns() < end) {
            pollfd p{read_end, POLLIN, 0};
            if (poll(&p, 1, 10) > 0) {
                char buf[4096];
                const ssize_t n = read(read_end, buf, sizeof buf);
                if (n > 0) text.append(buf, static_cast<std::size_t>(n));
            }
        }
    }
};

struct Rt {
    std::atomic<bool> go{false}, done{false};
    std::int64_t took_ns{0};
    std::uint64_t allocations{0};
};

template <class F>
std::thread rt_thread(Rt& rt, int cpu, F work) {
    return std::thread([&rt, cpu, work] {
        if (!make_rt(cpu, 80)) std::fprintf(g_out, "  (no real-time priority: run as root)\n");
        while (!rt.go.load(std::memory_order_acquire)) sleep_ms(1);
        const std::uint64_t before = t_allocations;
        const std::int64_t t0 = now_ns();
        work();
        rt.took_ns = now_ns() - t0;
        rt.allocations = t_allocations - before;
        rt.done.store(true, std::memory_order_release);
    });
}

// The console stays unread for `stall_ms`. Reports whether the real-time call returned meanwhile.
template <class F>
void stalled(const char* what, F work) {
    constexpr int stall_ms = 1000;
    Rt rt;
    std::thread real_time = rt_thread(rt, 5, work);
    StalledConsole console;
    std::atomic<bool> stop{false};
    std::atomic<int> lines{0};
    std::thread normal([&] {
        while (!stop.load()) {
            LOG_INFO << "ordinary status line " << lines.fetch_add(1);
            if (lines.load() > 20000) break;
        }
    });
    sleep_ms(300);  // the pipe (64 KiB) is full by now and the normal thread is inside write()
    rt.go.store(true, std::memory_order_release);
    sleep_ms(stall_ms);
    const bool returned = rt.done.load(std::memory_order_acquire);
    stop.store(true);
    console.drain(1500);
    real_time.join();
    normal.join();
    std::fprintf(g_out, "%-10s returned while the console was stalled: %s; the call took %.3f ms\n", what,
                 returned ? "yes" : "NO", static_cast<double>(rt.took_ns) / 1e6);
}

void inversion() {
    // CPU 2: the normal thread that logs, and the unrelated FIFO 50 thread. CPU 5: the FIFO 80 thread.
    const int null = open("/dev/null", O_WRONLY);
    dup2(null, 1);
    dup2(null, 2);
    MB_DDF::Debug::Logger::instance().set_file_output("/data/logtest.tmp");
    std::vector<double> took;
    for (int round = 0; round < 10; ++round) {
        std::atomic<bool> stop{false};
        std::thread normal([&] {
            make_rt(2, 0);
            while (!stop.load()) LOG_INFO << "ordinary status line";
        });
        Rt rt;
        std::thread real_time = rt_thread(rt, 5, [] { LOG_WARN << "one line from the real-time thread"; });
        std::thread medium([&] {
            make_rt(2, 50);
            sleep_ms(50);
            rt.go.store(true, std::memory_order_release);
            const std::int64_t end = now_ns() + 200'000'000;
            while (now_ns() < end) {
            }
        });
        medium.join();
        real_time.join();
        stop.store(true);
        normal.join();
        took.push_back(static_cast<double>(rt.took_ns) / 1e6);
    }
    std::fprintf(g_out, "inversion  the real-time thread's line took, in 10 rounds (ms):");
    for (double t : took) std::fprintf(g_out, " %.3f", t);
    std::fprintf(g_out, "\n");
    unlink("/data/logtest.tmp");
}

void heap() {
    const int null = open("/dev/null", O_WRONLY);
    dup2(null, 1);
    dup2(null, 2);
    LOG_INFO << "warm up";
    for (int kind = 0; kind < 2; ++kind) {
        Rt rt;
        constexpr int n = 200;
        std::thread t = rt_thread(rt, 5, [kind] {
            for (int i = 0; i < n; ++i) {
                if (kind == 0) LOG_WARN << "sensor data is stale, output set to 0; times so far: " << i << ' ' << 1.5 * i;
                if (kind == 1) LOG_DEBUG << "filtered out by the level" << i;
                if (kind == 0) sleep_ms(1);
            }
        });
        rt.go.store(true, std::memory_order_release);
        t.join();
        std::fprintf(g_out, "heap       %s: %.1f heap allocations per line\n",
                     kind == 0 ? "a WARN line" : "a line below the level", static_cast<double>(rt.allocations) / n);
    }
}

void order(int pause_ms) {
    StalledConsole console;
    constexpr int per_thread = 300;
    std::vector<std::thread> threads;
    std::atomic<bool> go{false};
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([t, pause_ms, &go] {
            make_rt(t < 2 ? 4 + t : t, t < 2 ? 80 : 0);
            while (!go.load(std::memory_order_acquire)) sleep_ms(1);
            for (int i = 0; i < per_thread; ++i) {
                LOG_INFO << "thread " << t << " line " << i << " end";
                if (i % 10 == 0) sleep_ms(pause_ms);
            }
        });
    }
    // Creating a thread in a process with locked memory fills its 8 MiB stack under the kernel's
    // memory-map lock; do all of that before the burst, as an application does at start-up.
    std::thread reader([&] { console.drain(3000); });
    sleep_ms(500);
    go.store(true, std::memory_order_release);
    for (auto& t : threads) t.join();
    reader.join();
    int missing = 0, repeated = 0, disordered = 0;
    for (int t = 0; t < 4; ++t) {
        std::size_t last = 0;
        for (int i = 0; i < per_thread; ++i) {
            const std::string line = "thread " + std::to_string(t) + " line " + std::to_string(i) + " end\n";
            const std::size_t at = console.text.find(line);
            if (at == std::string::npos) {
                ++missing;
                continue;
            }
            if (console.text.find(line, at + 1) != std::string::npos) ++repeated;
            if (at < last) ++disordered;
            last = at;
        }
    }
    int dropped = 0, normal_missing = 0;
    const std::string tail = " log lines dropped, the log queue was full";
    for (std::size_t at = 0; (at = console.text.find(tail, at)) != std::string::npos; ++at)
        dropped += std::atoi(console.text.c_str() + console.text.rfind(' ', at - 1) + 1);
    for (int t = 2; t < 4; ++t)
        for (int i = 0; i < per_thread; ++i)
            if (console.text.find("thread " + std::to_string(t) + " line " + std::to_string(i) + " end\n") == std::string::npos) ++normal_missing;
    std::fprintf(g_out, "order      4 threads x %d lines (2 real-time, 2 normal), pause %d ms per 10 lines: %d missing (reported dropped %d, "
                 "from normal threads %d), %d repeated, %d out of order\n",
                 per_thread, pause_ms, missing, dropped, normal_missing, repeated, disordered);
}

// The console is stalled and the real-time thread logs far more than the queue holds.
void flood() {
    constexpr int n = 3000;
    Rt rt;
    std::thread real_time = rt_thread(rt, 5, [] {
        for (int i = 0; i < n; ++i) LOG_INFO << "flood line " << i << " end";
    });
    StalledConsole console;
    std::string fill(200, 'x');
    std::thread normal([&] { for (int i = 0; i < 400; ++i) LOG_INFO << fill; });
    sleep_ms(300);
    rt.go.store(true, std::memory_order_release);
    sleep_ms(1500);
    const bool returned = rt.done.load(std::memory_order_acquire);
    console.drain(3000);
    real_time.join();
    normal.join();
    int printed = 0;
    for (std::size_t at = 0; (at = console.text.find("flood line ", at)) != std::string::npos; ++at) ++printed;
    const std::size_t report = console.text.find(" log lines dropped, the log queue was full");
    const std::size_t start = report == std::string::npos ? 0 : console.text.rfind(' ', report - 1) + 1;
    const int dropped = report == std::string::npos ? 0 : std::atoi(console.text.c_str() + start);
    std::fprintf(g_out, "flood      %d lines while the console was stalled: returned %s; printed %d + reported dropped %d = %d\n", n,
                 returned ? "yes" : "NO", printed, dropped, printed + dropped);
}

// One line from a real-time thread, then the process dies at once. The caller looks for the line.
void crash() {
    std::thread t([] {
        make_rt(5, 80);
        LOG_ERROR << "last words";
        _exit(0);
    });
    t.join();
}

}  // namespace

int main(int argc, char** argv) {
    const std::string what = argc > 1 ? argv[1] : "";
    const char* path = std::getenv("LOGTEST_OUT");
    g_out = std::fopen(path ? path : "/dev/stderr", "a");
    if (!g_out) return 2;
    std::setvbuf(g_out, nullptr, _IOLBF, 0);
    mlockall(MCL_CURRENT | MCL_FUTURE);
    LOG_DISABLE_COLOR();
    auto& dds = MB_DDF::DDS::DDSCore::instance();
    if (!dds.initialize()) return 3;
    if (what == "stall-app") {
        stalled("stall-app", [] { LOG_WARN << "one line from the real-time thread"; });
    } else if (what == "stall-lib") {
        auto publisher = dds.create_publisher("test://log");
        std::vector<char> big(2 * 1024 * 1024);  // the topic's ring buffer is 1 MiB
        stalled("stall-lib", [publisher, &big] { publisher->publish(big.data(), big.size()); });
        publisher.reset();
    } else if (what == "inversion") {
        inversion();
    } else if (what == "heap") {
        heap();
    } else if (what == "order") {
        order(1);
    } else if (what == "order-paced") {
        order(20);
    } else if (what == "flood") {
        flood();
    } else if (what == "crash") {
        crash();
    } else {
        std::fprintf(stderr, "usage: logtest stall-app|stall-lib|inversion|heap|order\n");
        return 2;
    }
    dds.shutdown();
    std::fclose(g_out);
    return 0;
}
