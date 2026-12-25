// Helpers shared by mbddf_selftest and mbddf_perf: child processes, payloads, timing, statistics.
#pragma once

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

namespace tu {

inline uint64_t now_ns() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);  // the same clock as the MB_DDF message timestamp
    return uint64_t(ts.tv_sec) * 1000000000ULL + uint64_t(ts.tv_nsec);
}

inline void sleep_ms(long ms) {
    timespec ts{ms / 1000, (ms % 1000) * 1000000L};
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

// Computes until the calling thread has used `ms` of CPU time.
inline void use_cpu_ms(long ms) {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    const int64_t end = int64_t(ts.tv_sec) * 1000000000LL + ts.tv_nsec + int64_t(ms) * 1000000LL;
    do {
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    } while (int64_t(ts.tv_sec) * 1000000000LL + ts.tv_nsec < end);
}

// Payload: [u32 seq][u32 size][u64 send time ns][pseudo-random bytes derived from seq].
constexpr size_t kHeader = 16;

inline void fill_payload(uint8_t* p, size_t n, uint32_t seq, uint64_t t_ns = 0) {
    uint32_t x = seq * 2654435761u ^ 0x9e3779b9u;
    for (size_t i = 0; i < n; ++i) {
        x = x * 1664525u + 1013904223u;
        p[i] = uint8_t(x >> 24);
    }
    if (n >= kHeader) {
        const uint32_t size = uint32_t(n);
        std::memcpy(p, &seq, 4);
        std::memcpy(p + 4, &size, 4);
        std::memcpy(p + 8, &t_ns, 8);
    }
}

struct PayloadInfo {
    uint32_t seq{0};
    uint64_t t_ns{0};
};

// Checks the header and every pattern byte; fills `info` when the header is present.
inline bool check_payload(const uint8_t* p, size_t n, PayloadInfo& info) {
    if (n < kHeader) return false;
    uint32_t seq = 0, size = 0;
    std::memcpy(&seq, p, 4);
    std::memcpy(&size, p + 4, 4);
    std::memcpy(&info.t_ns, p + 8, 8);
    info.seq = seq;
    if (size != n) return false;
    uint32_t x = seq * 2654435761u ^ 0x9e3779b9u;
    for (size_t i = 0; i < n; ++i) {
        x = x * 1664525u + 1013904223u;
        if (i >= kHeader && p[i] != uint8_t(x >> 24)) return false;
    }
    return true;
}

// Path of the loaded libMB_DDF.so, from /proc/self/maps.
inline std::string loaded_library() {
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        const auto pos = line.find('/');
        if (pos != std::string::npos && line.find("libMB_DDF.so") != std::string::npos) return line.substr(pos);
    }
    return "(not found)";
}

// A child process: this program re-executed with role arguments, stdout connected to a pipe.
struct Child {
    pid_t pid{-1};
    int out{-1};
    std::string text;  // everything read from the child's stdout so far
};

// `extra_env` entries ("NAME=value") are added to, or replace, the child's environment.
inline Child spawn(const std::vector<std::string>& args, const std::vector<std::string>& extra_env = {}) {
    Child c;
    // Build argv and envp before fork: the parent has other threads, so the child may only make
    // async-signal-safe calls (dup2, execve, _exit) until exec.
    std::vector<std::string> all{"/proc/self/exe"};
    all.insert(all.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& a : all) argv.push_back(a.data());
    argv.push_back(nullptr);
    std::vector<std::string> env;
    for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
        const std::string entry(*e);
        bool replaced = false;
        for (const auto& x : extra_env)
            if (entry.compare(0, x.find('=') + 1, x, 0, x.find('=') + 1) == 0) replaced = true;
        if (!replaced) env.push_back(entry);
    }
    env.insert(env.end(), extra_env.begin(), extra_env.end());
    std::vector<char*> envp;
    for (auto& e : env) envp.push_back(e.data());
    envp.push_back(nullptr);
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) return c;
    c.pid = fork();
    if (c.pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGKILL);  // nothing stays behind when a test run is aborted
        dup2(fds[1], STDOUT_FILENO);  // dup2 clears close-on-exec on the new descriptor
        execve(argv[0], argv.data(), envp.data());
        _exit(127);
    }
    close(fds[1]);
    c.out = fds[0];
    return c;
}

// Reads the child's output until `token` appears or the timeout expires.
inline bool wait_for(Child& c, const std::string& token, int timeout_ms) {
    const uint64_t end = now_ns() + uint64_t(timeout_ms) * 1000000ULL;
    while (c.text.find(token) == std::string::npos) {
        const uint64_t now = now_ns();
        if (now >= end || c.out < 0) return false;
        pollfd pfd{c.out, POLLIN, 0};
        const int rc = poll(&pfd, 1, int((end - now) / 1000000ULL) + 1);
        if (rc < 0 && errno == EINTR) continue;
        if (rc <= 0) continue;
        char buf[4096];
        const ssize_t n = read(c.out, buf, sizeof buf);
        if (n <= 0) return c.text.find(token) != std::string::npos;
        c.text.append(buf, size_t(n));
    }
    return true;
}

// Waits for the child to exit; kills it after the timeout. Returns the exit code, or -signal.
inline int wait_exit(Child& c, int timeout_ms) {
    if (c.pid <= 0) return -999;
    const uint64_t end = now_ns() + uint64_t(timeout_ms) * 1000000ULL;
    int status = 0;
    for (;;) {
        const pid_t r = waitpid(c.pid, &status, WNOHANG);
        if (r == c.pid) break;
        if (now_ns() >= end) {
            kill(c.pid, SIGKILL);
            waitpid(c.pid, &status, 0);
            break;
        }
        // drain output so a chatty child never blocks on a full pipe
        if (c.out >= 0) {
            pollfd pfd{c.out, POLLIN, 0};
            if (poll(&pfd, 1, 5) > 0) {
                char buf[4096];
                const ssize_t n = read(c.out, buf, sizeof buf);
                if (n > 0) c.text.append(buf, size_t(n));
            }
        } else {
            sleep_ms(5);
        }
    }
    if (c.out >= 0) {
        char buf[4096];
        ssize_t n;
        while ((n = read(c.out, buf, sizeof buf)) > 0) c.text.append(buf, size_t(n));
        close(c.out);
        c.out = -1;
    }
    c.pid = -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return -WTERMSIG(status);
    return -998;
}

// Pins the calling thread and, when `prio` > 0, makes it SCHED_FIFO. Returns false on failure.
inline bool pin_thread(int cpu, int prio) {
    bool ok = true;
    if (cpu >= 0) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(cpu, &set);
        ok = pthread_setaffinity_np(pthread_self(), sizeof set, &set) == 0;
    }
    if (prio > 0) {
        sched_param sp{};
        sp.sched_priority = prio;
        ok = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0 && ok;
    }
    return ok;
}

struct Stats {
    size_t n{0};
    double min{0}, p50{0}, p90{0}, p99{0}, p999{0}, max{0}, mean{0};
};

// Percentiles of samples in nanoseconds, returned in microseconds.
inline Stats summarize(std::vector<uint64_t> v) {
    Stats s;
    s.n = v.size();
    if (v.empty()) return s;
    std::sort(v.begin(), v.end());
    auto at = [&](double q) {
        size_t i = size_t(q * double(v.size() - 1) + 0.5);
        return double(v[std::min(i, v.size() - 1)]) / 1000.0;
    };
    double sum = 0;
    for (auto x : v) sum += double(x);
    s.min = double(v.front()) / 1000.0;
    s.p50 = at(0.50);
    s.p90 = at(0.90);
    s.p99 = at(0.99);
    s.p999 = at(0.999);
    s.max = double(v.back()) / 1000.0;
    s.mean = sum / double(v.size()) / 1000.0;
    return s;
}

}  // namespace tu
