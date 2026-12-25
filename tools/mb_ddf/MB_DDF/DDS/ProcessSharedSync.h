#pragma once

#include <atomic>
#include <cstdint>
#include <pthread.h>
#include <time.h>

namespace MB_DDF {
namespace DDS {
namespace Sync {

/**
 * @brief 在共享内存中建立一个跨进程的互斥锁
 *
 * 锁带优先级继承：持锁的线程优先级较低而有实时线程在等时，内核让它按等待者的优先级运行，直到放开锁。
 * 否则中等优先级的线程可以一直占着 CPU，持锁的线程得不到运行，实时线程要陪着它们一起等。
 * 锁的种类记在锁里，由建立它的进程决定；1.2.0 建立的段里是没有优先级继承的锁，照常可用。
 */
bool init_process_shared_mutex(pthread_mutex_t& mutex, bool robust);
bool mutex_is_usable(pthread_mutex_t& mutex);

/// 加锁成功到 unlock_mutex() 返回之间，本线程的日志只进队列（见 Logger.h）：持锁时不等终端，
/// 否则其他进程要陪它一起等。
bool lock_mutex(pthread_mutex_t& mutex);
void unlock_mutex(pthread_mutex_t& mutex);

/// 从现在起 timeout_ms 毫秒的截止时间（CLOCK_MONOTONIC）。
timespec monotonic_deadline(uint32_t timeout_ms);

/**
 * @brief 在共享内存中的 word 上睡眠，直到被 futex_wake_all() 唤醒
 * @param expected word 已经不等于它时立即返回 EAGAIN
 * @param deadline CLOCK_MONOTONIC 绝对时间，nullptr 表示不限时
 * @return 被唤醒返回 0，否则返回 EAGAIN、EINTR、ETIMEDOUT 等错误码
 *
 * 不用 pthread_cond_t：它在共享内存里记录等待者，等待中的进程被杀死后记录清不掉，以后的
 * broadcast 会一直等这个不存在的等待者。futex 的等待者只记在内核里，进程结束时随之消失。
 *
 * 与 pthread_cond_wait() 一样是取消点：pthread_cancel() 能结束睡在这里的线程，所以不能标 noexcept。
 */
int futex_wait(std::atomic<uint32_t>& word, uint32_t expected, const timespec* deadline);
void futex_wake_all(std::atomic<uint32_t>& word) noexcept;

} // namespace Sync
} // namespace DDS
} // namespace MB_DDF
