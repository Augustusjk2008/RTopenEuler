// 创建时就带好名字、CPU、调度策略和栈大小的线程。
// std::thread 只能在线程跑起来以后再改这些，开头一段会以错误的优先级、在错误的 CPU 上运行。
#pragma once

#include <cstddef>
#include <functional>
#include <pthread.h>
#include <sched.h>

namespace rt {

struct ThreadPlan {
    const char* name;             // 最多 15 个字符，top -H、gdb 和启动时的线程表里显示它
    int cpu;                      // 绑定的 CPU；-1 表示不绑定
    int policy;                   // SCHED_FIFO：实时；SCHED_OTHER：普通
    int priority;                 // SCHED_FIFO 用 1–98；SCHED_OTHER 写 0
    std::size_t stack_kib = 512;  // 锁定内存后整个栈都占物理内存，不必用默认的 8 MiB
};

class Thread {
public:
    Thread() = default;
    ~Thread() { join(); }
    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;

    // 按 plan 创建线程并运行 body。没有实时权限（不是 root）或 CPU 不存在时告警，退回普通方式，
    // 这样在普通账号下也能调试功能。线程创建不了时返回 false。
    bool start(const ThreadPlan& plan, std::function<void()> body);
    void join();

private:
    static void* entry(void* self);

    pthread_t handle_{};
    bool started_{false};
    std::function<void()> body_;
};

// 给库内部创建的线程（MB_DDF 的回调线程、定时器线程）起名。
void set_thread_name(pthread_t thread, const char* name);

}  // namespace rt
