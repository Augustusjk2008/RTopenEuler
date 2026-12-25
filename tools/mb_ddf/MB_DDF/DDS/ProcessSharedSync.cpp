#include "MB_DDF/DDS/ProcessSharedSync.h"
#include "MB_DDF/Debug/Logger.h"

#include <cerrno>
#include <climits>
#include <cstring>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace MB_DDF {
namespace DDS {
namespace Sync {

bool init_process_shared_mutex(pthread_mutex_t& mutex, bool robust) {
    pthread_mutexattr_t attr;
    if (pthread_mutexattr_init(&attr) != 0) {
        return false;
    }

    bool ok = pthread_mutexattr_setpshared(&attr, PTHREAD_PROCESS_SHARED) == 0;
    if (ok && robust) {
        const int rc = pthread_mutexattr_setrobust(&attr, PTHREAD_MUTEX_ROBUST);
        if (rc != 0) {
            LOG_WARN << "pthread robust mutex unsupported: " << strerror(rc);
        }
    }
    if (ok) {
        ok = pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_INHERIT) == 0;
    }
    if (ok) {
        int rc = pthread_mutex_init(&mutex, &attr);
        if (rc == ENOTSUP) {
            LOG_WARN << "priority inheritance unsupported by this kernel, topic locks work without it";
            pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_NONE);
            rc = pthread_mutex_init(&mutex, &attr);
        }
        ok = rc == 0;
    }

    pthread_mutexattr_destroy(&attr);
    return ok;
}

bool mutex_is_usable(pthread_mutex_t& mutex) {
    const int rc = pthread_mutex_trylock(&mutex);
    if (rc == EBUSY) {
        return true;
    }
    if (rc != 0 && rc != EOWNERDEAD) {
        LOG_WARN << "process-shared mutex unusable: " << strerror(rc);
        return false;
    }

    Debug::Detail::shared_lock_acquired();
    bool usable = true;
    if (rc == EOWNERDEAD) {
        LOG_WARN << "recovering robust mutex during startup probe";
        usable = pthread_mutex_consistent(&mutex) == 0;
    }
    unlock_mutex(mutex);
    return usable;
}

bool lock_mutex(pthread_mutex_t& mutex) {
    const int rc = pthread_mutex_lock(&mutex);
    if (rc != 0 && rc != EOWNERDEAD) {
        LOG_ERROR << "pthread_mutex_lock failed: " << strerror(rc);
        return false;
    }

    Debug::Detail::shared_lock_acquired();
    if (rc == EOWNERDEAD) {
        LOG_WARN << "recovering robust mutex after owner death";
        const int error = pthread_mutex_consistent(&mutex);
        if (error != 0) {
            LOG_ERROR << "pthread_mutex_consistent failed: " << strerror(error);
            unlock_mutex(mutex);
            return false;
        }
    }
    return true;
}

void unlock_mutex(pthread_mutex_t& mutex) {
    const int rc = pthread_mutex_unlock(&mutex);
    Debug::Detail::shared_lock_released();
    if (rc != 0) {
        LOG_ERROR << "pthread_mutex_unlock failed: " << strerror(rc);
    }
}

timespec monotonic_deadline(uint32_t timeout_ms) {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    ts.tv_sec += timeout_ms / 1000;
    ts.tv_nsec += static_cast<long>(timeout_ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    return ts;
}

static_assert(sizeof(std::atomic<uint32_t>) == sizeof(uint32_t) && std::atomic<uint32_t>::is_always_lock_free,
              "a futex word must be a plain 32-bit integer");

int futex_wait(std::atomic<uint32_t>& word, uint32_t expected, const timespec* deadline) {
    // syscall() 本身不是取消点，所以睡眠期间改为可以随时取消；其间只有这一次系统调用，在哪里中断都安全。
    int cancel_type = PTHREAD_CANCEL_DEFERRED;
    pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, &cancel_type);
    // 不带 FUTEX_PRIVATE_FLAG：等待者和唤醒者在不同的进程里。FUTEX_WAIT_BITSET 的超时是绝对时间。
    const long rc = syscall(SYS_futex, reinterpret_cast<uint32_t*>(&word), FUTEX_WAIT_BITSET, expected,
                            deadline, nullptr, FUTEX_BITSET_MATCH_ANY);
    const int error = rc == 0 ? 0 : errno;
    pthread_setcanceltype(cancel_type, &cancel_type);
    return error;
}

void futex_wake_all(std::atomic<uint32_t>& word) noexcept {
    syscall(SYS_futex, reinterpret_cast<uint32_t*>(&word), FUTEX_WAKE, INT_MAX, nullptr, nullptr, 0);
}

} // namespace Sync
} // namespace DDS
} // namespace MB_DDF
