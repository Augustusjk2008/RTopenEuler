#include "rt/process.h"

#include "MB_DDF/Debug/Logger.h"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <malloc.h>
#include <pthread.h>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <unistd.h>

namespace rt {
namespace {

std::string read_line(const std::string& path) {
    std::ifstream file(path);
    std::string line;
    std::getline(file, line);
    return line;
}

// {4,5,6,7} -> "4-7"
std::string cpu_list(const cpu_set_t& cpus) {
    std::string text;
    for (int i = 0; i < CPU_SETSIZE; ++i) {
        if (!CPU_ISSET(i, &cpus)) continue;
        int last = i;
        while (last + 1 < CPU_SETSIZE && CPU_ISSET(last + 1, &cpus)) ++last;
        text += (text.empty() ? "" : ",") + std::to_string(i) + (last > i ? "-" + std::to_string(last) : "");
        i = last;
    }
    return text;
}

}  // namespace

bool lock_memory() {
    // 只用一个内存池，空闲内存留在进程里，大块也从堆里分配。否则某个线程第一次 malloc 会新建内存池，
    // 在锁定内存的进程里一次要几毫秒。
    mallopt(M_ARENA_MAX, 1);
    mallopt(M_TRIM_THRESHOLD, -1);
    mallopt(M_MMAP_MAX, 0);

    // 库内部创建的线程用默认栈大小。锁定内存后 8 MiB 的默认栈会整个占物理内存，改成 1 MiB。
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 1024 * 1024);
    pthread_setattr_default_np(&attr);
    pthread_attr_destroy(&attr);

    // 普通用户能锁定的内存有限，超出后连共享内存都映射不了，所以有限额时干脆不锁
    rlimit limit{};
    getrlimit(RLIMIT_MEMLOCK, &limit);
    if (geteuid() != 0 && limit.rlim_cur != RLIM_INFINITY) {
        LOG_WARN << "memory is not locked (run as root), page faults may delay real-time threads";
        return false;
    }
    if (mlockall(MCL_CURRENT | MCL_FUTURE) != 0) {
        LOG_WARN << "mlockall failed: " << std::strerror(errno) << "; page faults may delay real-time threads";
        return false;
    }
    // 先把堆撑大再放掉，以后的小块分配不用再向内核要内存。
    constexpr std::size_t kHeapReserve = 8 * 1024 * 1024;
    if (auto* heap = static_cast<volatile char*>(std::malloc(kHeapReserve))) {
        for (std::size_t i = 0; i < kHeapReserve; i += 4096) heap[i] = 0;
        std::free(const_cast<char*>(heap));
    }
    return true;
}

void confine_to_cpus(const std::vector<int>& cpus) {
    cpu_set_t set;
    CPU_ZERO(&set);
    for (const int cpu : cpus) CPU_SET(cpu, &set);
    if (sched_setaffinity(0, sizeof set, &set) != 0) {
        LOG_WARN << "cannot confine the process to CPUs " << cpu_list(set) << ": " << std::strerror(errno);
    }
}

DeepSleepBlocker::DeepSleepBlocker(bool enable) {
    if (!enable) return;
    // 内核的 PM QoS 接口：写入允许的最长唤醒延迟（us），文件保持打开期间有效。
    fd_ = open("/dev/cpu_dma_latency", O_WRONLY | O_CLOEXEC);
    const std::int32_t latency_us = 0;
    if (fd_ < 0 || write(fd_, &latency_us, sizeof latency_us) != static_cast<ssize_t>(sizeof latency_us)) {
        LOG_WARN << "cannot block CPU deep sleep (/dev/cpu_dma_latency): " << std::strerror(errno);
    }
}

DeepSleepBlocker::~DeepSleepBlocker() {
    if (fd_ >= 0) close(fd_);
}

void check_system(const std::vector<int>& realtime_cpus) {
    utsname kernel{};
    uname(&kernel);
    const bool preempt_rt = read_line("/sys/kernel/realtime") == "1";
    LOG_INFO << "kernel " << kernel.release << (preempt_rt ? " PREEMPT_RT" : "") << ", " << sysconf(_SC_NPROCESSORS_ONLN)
             << " CPUs online, uid " << geteuid();
    if (!preempt_rt) LOG_WARN << "this is not a PREEMPT_RT kernel, latencies will not be bounded";
    for (const int cpu : realtime_cpus) {
        const std::string governor =
            read_line("/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/cpufreq/scaling_governor");
        if (!governor.empty() && governor != "performance") {
            LOG_WARN << "CPU " << cpu << " uses the " << governor << " frequency governor, not performance";
        }
    }
}

void print_threads() {
    std::map<int, std::string> threads;  // 按线程号排序
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator("/proc/self/task", error)) {
        threads[std::atoi(entry.path().filename().c_str())] = read_line(entry.path().string() + "/comm");
    }
    LOG_INFO << "  thread           policy  priority  CPUs";
    for (const auto& [tid, name] : threads) {
        sched_param param{};
        cpu_set_t cpus;
        CPU_ZERO(&cpus);
        if (sched_getparam(tid, &param) != 0 || sched_getaffinity(tid, sizeof cpus, &cpus) != 0) continue;
        const int policy = sched_getscheduler(tid);
        char line[96];
        std::snprintf(line, sizeof line, "  %-15s  %-6s  %8d  %s", name.c_str(),
                      policy == SCHED_FIFO ? "FIFO" : policy == SCHED_RR ? "RR" : "normal", param.sched_priority,
                      cpu_list(cpus).c_str());
        LOG_INFO << line;
    }
}

}  // namespace rt
