/**
 * @file RegistryLock.h
 * @brief 保护 Topic/订阅者注册和环形缓冲区初始化的跨进程锁
 *
 * DDSCore 使用共享内存中的 robust 进程共享互斥锁：持锁进程异常退出后，内核把锁
 * 交给下一个等待者并返回 EOWNERDEAD，Sync::lock_mutex 会恢复一致性后继续。
 * 命名信号量没有这种恢复能力，持有者被杀死后所有进程都会永久阻塞，因此只保留给
 * 旧的 RingBuffer(void*, size_t, sem_t*, bool) 构造接口。
 */
#pragma once

#include "MB_DDF/DDS/ProcessSharedSync.h"
#include "MB_DDF/Debug/Logger.h"

#include <cerrno>
#include <cstring>
#include <pthread.h>
#include <semaphore.h>

namespace MB_DDF {
namespace DDS {

/// 注册锁的位置：设置了 mutex 时使用 robust 互斥锁，否则使用旧接口传入的命名信号量。
struct RegistryLock {
    sem_t* semaphore{nullptr};
    pthread_mutex_t* mutex{nullptr};

    bool valid() const noexcept {
        return mutex != nullptr || (semaphore != nullptr && semaphore != SEM_FAILED);
    }
};

/// RAII 持有 RegistryLock。信号量等待被信号打断时会重试，不会误报失败。
class RegistryGuard {
public:
    explicit RegistryGuard(const RegistryLock& lock) : lock_(lock) {
        if (lock_.mutex != nullptr) {
            acquired_ = Sync::lock_mutex(*lock_.mutex);
            return;
        }
        if (lock_.semaphore == nullptr || lock_.semaphore == SEM_FAILED) {
            LOG_ERROR << "registry lock is invalid";
            return;
        }
        int rc = 0;
        do {
            rc = ::sem_wait(lock_.semaphore);
        } while (rc != 0 && errno == EINTR);
        if (rc == 0) {
            acquired_ = true;
        } else {
            LOG_ERROR << "registry semaphore wait failed: " << std::strerror(errno);
        }
    }

    ~RegistryGuard() {
        if (!acquired_) {
            return;
        }
        if (lock_.mutex != nullptr) {
            Sync::unlock_mutex(*lock_.mutex);
        } else if (::sem_post(lock_.semaphore) != 0) {
            LOG_ERROR << "registry semaphore post failed: " << std::strerror(errno);
        }
    }

    bool acquired() const noexcept { return acquired_; }

    RegistryGuard(const RegistryGuard&) = delete;
    RegistryGuard& operator=(const RegistryGuard&) = delete;

private:
    RegistryLock lock_;
    bool acquired_{false};
};

} // namespace DDS
} // namespace MB_DDF
