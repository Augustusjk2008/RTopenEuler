/**
 * @file Logger.cpp
 * @brief 日志队列和输出线程
 *
 * 实时线程和正持有跨进程锁的线程只把一行文字放进队列就返回；输出线程 mbddf-log 是普通优先级，
 * 它格式化、写终端和文件、调用回调，在那里等多久都不影响别人。
 *
 * 队列是定长环形，可以有多个线程同时放。每个槽有一个轮次 turn：第 n 圈时等于 2n 表示空，等于 2n+1
 * 表示已放好一行。放的一方用一次 CAS 占住槽，写好内容后再改 turn；取的一方按次序取，遇到还没写好的
 * 槽就停下，写好的一方会再次唤醒输出线程。
 */

#include "MB_DDF/Debug/Logger.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <time.h>

namespace MB_DDF {
namespace Debug {
namespace {

constexpr std::uint64_t kSlots = 512;

struct alignas(64) Slot {
    std::atomic<std::uint64_t> turn;
    std::int64_t time_ns;
    LogLevel level;
    std::int32_t line;
    std::uint32_t size;
    bool from_callback;  // 在日志回调里写的
    char function[51];
    char text[Detail::kQueuedText];
};
static_assert(sizeof(Slot) == 320, "no padding expected");

Slot g_slots[kSlots];
alignas(64) std::atomic<std::uint64_t> g_tail;  // 已放进的行数
alignas(64) std::atomic<std::uint64_t> g_head;  // 已取出的行数，只由正在输出的线程修改
std::atomic<std::uint64_t> g_dropped;           // 队列满时丢弃的行数
std::atomic<bool> g_draining;                   // 有线程正在输出；同一时刻只有一个
std::atomic<bool> g_wake;                       // 已通知输出线程，它还没开始处理
std::atomic<bool> g_running;
std::atomic<bool> g_stop;
sem_t g_wakeup;

thread_local bool t_draining = false;           // 本线程正在输出，包括正在运行回调：不重入
thread_local bool t_drains_for_fork = false;    // fork() 期间本线程持有输出权
thread_local bool t_locked_for_fork = false;    // fork() 期间本线程持有 Logger 的锁
thread_local int t_shared_locks = 0;            // 本线程持有的跨进程锁的数量
thread_local bool t_queued_under_lock = false;

bool is_realtime_thread() noexcept {
    const int policy = sched_getscheduler(0) & ~SCHED_RESET_ON_FORK;
    return policy == SCHED_FIFO || policy == SCHED_RR || policy == SCHED_DEADLINE;
}

/// 取得输出权。wait 为真时最多等 1 秒：正在输出的线程可能卡在终端或回调里。
bool begin_draining(bool wait) {
    for (int ms = 0; g_draining.exchange(true, std::memory_order_acquire); ++ms) {
        if (!wait || ms == 1000) return false;
        const timespec pause{0, 1000000};
        nanosleep(&pause, nullptr);
    }
    return true;
}

void end_draining() noexcept { g_draining.store(false, std::memory_order_release); }

void wake_output_thread() noexcept {
    if (!g_wake.exchange(true, std::memory_order_acq_rel)) sem_post(&g_wakeup);
}

}  // namespace

namespace Detail {

class LogOutput {
public:
    LogOutput() {
        // Logger 对象和 level_to_string() 的两张表在首次使用时构造。在这里先用一遍，它们才会晚于
        // 本对象析构：析构函数写最后几行日志时还要用。
        Logger& logger = Logger::instance();
        const bool color = logger.enable_color_;
        for (const bool enabled : {true, false}) {
            logger.enable_color_ = enabled;
            logger.level_to_string(LogLevel::INFO);
        }
        logger.enable_color_ = color;
        sem_init(&g_wakeup, 0, 0);
        pthread_atfork(before_fork, after_fork_in_parent, after_fork_in_child);
    }

    /// 写出 stop() 之后才放进队列的日志。应用的全局对象此时可能已经析构，所以不调用回调。
    ~LogOutput() { drain(true, false); }

    void start() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (g_running.load(std::memory_order_acquire)) return;

        // 提前分配队列的物理页，实时线程写日志时不发生缺页
        for (Slot& slot : g_slots) slot.turn.fetch_add(0, std::memory_order_relaxed);

        // 调用者可能是实时线程，所以指定普通优先级；屏蔽全部信号，信号仍由应用自己的线程处理
        pthread_attr_t attr;
        const sched_param priority{};
        pthread_attr_init(&attr);
        pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&attr, SCHED_OTHER);
        pthread_attr_setschedparam(&attr, &priority);
        sigset_t all;
        sigset_t previous;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, &previous);
        g_stop.store(false, std::memory_order_release);
        const int error = pthread_create(&thread_, &attr, run, nullptr);
        pthread_sigmask(SIG_SETMASK, &previous, nullptr);
        pthread_attr_destroy(&attr);
        if (error != 0) {
            LOG_WARN << "cannot start the log output thread: " << strerror(error);
            return;
        }
        pthread_setname_np(thread_, "mbddf-log");
        g_running.store(true, std::memory_order_release);
        // 在 main() 里注册，所以先于应用的全局对象析构执行：日志回调可能要用到它们
        if (!exit_handler_registered_) exit_handler_registered_ = std::atexit(stop) == 0;
    }

    /// 写出调用时队列里已有的日志。返回 false 表示别的线程正在输出，或本线程正在日志回调中。
    static bool drain(bool wait, bool callbacks = true) {
        if (t_draining || !begin_draining(wait)) return false;
        const Guard guard;
        Logger& logger = Logger::instance();
        const std::uint64_t end = g_tail.load(std::memory_order_acquire);
        for (;;) {
            const std::uint64_t head = g_head.load(std::memory_order_relaxed);
            Slot& slot = g_slots[head % kSlots];
            const std::uint64_t full = 2 * (head / kSlots) + 1;
            if (head == end || slot.turn.load(std::memory_order_acquire) != full) break;
            const LogLevel level = slot.level;
            // 回调里写的日志不再调用回调，否则在回调里发布消息、而库又为此写日志时，会没完没了
            const bool with_callbacks = callbacks && !slot.from_callback;
            const std::chrono::system_clock::time_point time{
                std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::nanoseconds(slot.time_ns))};
            const std::string formatted =
                logger.format_message(level, std::string(slot.text, slot.size), "", slot.line, slot.function, time);
            g_head.store(head + 1, std::memory_order_relaxed);
            slot.turn.store(full + 1, std::memory_order_release);  // 这个槽可以再用了
            logger.write_line(level, formatted, with_callbacks);
        }
        if (const std::uint64_t dropped = g_dropped.exchange(0, std::memory_order_relaxed)) {
            logger.write_line(LogLevel::WARN,
                              logger.format_message(LogLevel::WARN,
                                                    std::to_string(dropped) + " log lines dropped, the log queue was full",
                                                    "", __LINE__, __func__),
                              callbacks);
        }
        return true;
    }

private:
    struct Guard {
        Guard() { t_draining = true; }
        ~Guard() {
            t_draining = false;
            end_draining();
        }
    };

    /// 进程正常退出：写完队列里的日志，结束输出线程。终端不通时最多等 2 秒。
    static void stop();

    static void* run(void*) {
        // 首次格式化要分配内存、读时区文件，先做一遍
        Logger::instance().format_message(LogLevel::INFO, "", "", 0, "");
        for (;;) {
            g_wake.exchange(false, std::memory_order_acq_rel);
            while (!drain(true)) {
                if (g_stop.load(std::memory_order_acquire)) return nullptr;
            }
            if (g_stop.load(std::memory_order_acquire)) return nullptr;
            while (sem_wait(&g_wakeup) != 0 && errno == EINTR) {
            }
        }
    }

    // fork()：子进程里只有调用 fork() 的线程，其他线程当时拿着的锁永远不会放开。所以先取得输出权和 Logger
    // 的锁再 fork（写日志的线程可能卡在终端上，最多等 1 秒）；子进程从空队列开始，队列里的日志由父进程写出。
    // 在日志回调里调用 fork() 时，输出权本来就在本线程。
    static void before_fork() {
        timespec deadline{};
        clock_gettime(CLOCK_MONOTONIC, &deadline);
        deadline.tv_sec += 1;
        t_drains_for_fork = !t_draining && begin_draining(true);
        t_locked_for_fork =
            pthread_mutex_clocklock(Logger::instance().mutex_.native_handle(), CLOCK_MONOTONIC, &deadline) == 0;
    }
    static void after_fork_in_parent() {
        if (t_locked_for_fork) Logger::instance().mutex_.unlock();
        if (t_drains_for_fork) end_draining();
    }
    static void after_fork_in_child() {
        pthread_mutex_init(Logger::instance().mutex_.native_handle(), nullptr);  // 没等到锁时也要能用
        if (g_tail.load(std::memory_order_relaxed) != 0) {
            for (Slot& slot : g_slots) slot.turn.store(0, std::memory_order_relaxed);
        }
        g_tail.store(0, std::memory_order_relaxed);
        g_head.store(0, std::memory_order_relaxed);
        g_dropped.store(0, std::memory_order_relaxed);
        g_wake.store(false, std::memory_order_relaxed);
        g_running.store(false, std::memory_order_relaxed);
        sem_init(&g_wakeup, 0, 0);
        if (!t_draining) end_draining();
    }

    std::mutex mutex_;
    pthread_t thread_{};
    bool exit_handler_registered_{false};
};

namespace {
LogOutput g_output;
}

void LogOutput::stop() {
    if (!g_running.load(std::memory_order_acquire)) return;
    g_stop.store(true, std::memory_order_release);
    sem_post(&g_wakeup);
    timespec deadline{};
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_sec += 2;
    if (pthread_clockjoin_np(g_output.thread_, nullptr, CLOCK_MONOTONIC, &deadline) != 0) return;
    g_running.store(false, std::memory_order_release);
    drain(true);
}

bool must_queue_log() noexcept { return t_shared_locks > 0 || is_realtime_thread(); }

void queue_log(LogLevel level, const char* text, std::size_t size, int line, const char* function) noexcept {
    timespec now{};
    clock_gettime(CLOCK_REALTIME, &now);
    if (t_shared_locks > 0) t_queued_under_lock = true;

    std::uint64_t tail = g_tail.load(std::memory_order_relaxed);
    for (;;) {
        Slot& slot = g_slots[tail % kSlots];
        const std::uint64_t empty = 2 * (tail / kSlots);
        if (slot.turn.load(std::memory_order_acquire) == empty) {
            if (!g_tail.compare_exchange_weak(tail, tail + 1, std::memory_order_acq_rel, std::memory_order_relaxed)) continue;
            slot.time_ns = now.tv_sec * std::int64_t{1000000000} + now.tv_nsec;
            slot.level = level;
            slot.line = line;
            slot.from_callback = t_draining;
            std::size_t kept = size;
            if (size > kQueuedText) {
                kept = kQueuedText - 3;
                while (kept > 0 && (static_cast<unsigned char>(text[kept]) & 0xC0) == 0x80) --kept;  // 不把一个汉字切开
                std::memcpy(slot.text + kept, "...", 3);
            }
            std::memcpy(slot.text, text, kept);
            slot.size = static_cast<std::uint32_t>(size > kQueuedText ? kept + 3 : kept);
            const std::size_t name = function ? std::min(std::strlen(function), sizeof(slot.function) - 1) : 0;
            if (name > 0) std::memcpy(slot.function, function, name);
            slot.function[name] = '\0';
            slot.turn.store(empty + 1, std::memory_order_release);
            break;
        }
        const std::uint64_t latest = g_tail.load(std::memory_order_relaxed);
        if (latest == tail) {  // 这个槽还是上一圈的内容：队列满
            g_dropped.fetch_add(1, std::memory_order_relaxed);
            break;
        }
        tail = latest;
    }
    wake_output_thread();
}

void write_orphaned_logs() {
    if (!g_running.load(std::memory_order_acquire) &&
        (g_head.load(std::memory_order_relaxed) != g_tail.load(std::memory_order_relaxed) ||
         g_dropped.load(std::memory_order_relaxed) != 0)) {
        LogOutput::drain(false);
    }
}

void shared_lock_acquired() noexcept { ++t_shared_locks; }

void shared_lock_released() {
    if (t_shared_locks > 0 && --t_shared_locks == 0 && t_queued_under_lock) {
        t_queued_under_lock = false;
        // 立即写出，保持与本线程其他日志的先后次序。不等别的线程：它正在输出，会连同这些一起写出
        if (!is_realtime_thread()) LogOutput::drain(false);
    }
}

}  // namespace Detail

void Logger::start_output_thread() { Detail::g_output.start(); }

void Logger::flush() {
    if (!Detail::must_queue_log()) Detail::LogOutput::drain(true);
}

}  // namespace Debug
}  // namespace MB_DDF
