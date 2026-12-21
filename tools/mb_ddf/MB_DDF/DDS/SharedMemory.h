/**
 * @file SharedMemory.h
 * @brief 共享内存管理类定义
 * @date 2025-08-03
 * @author Jiangkai
 * 
 * 提供跨进程共享内存的创建、映射和管理功能。
 * 基于POSIX共享内存API实现，支持多进程安全访问。
 */

#pragma once

#include <functional>
#include <string>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <semaphore.h>

namespace MB_DDF {
namespace DDS {

/**
 * @class SharedMemoryManager
 * @brief 共享内存管理器类
 * 
 * 负责创建、映射和管理进程间共享内存区域。
 * 提供线程安全的共享内存访问接口，支持多进程并发访问。
 */
class SharedMemoryManager {
public:
    /**
     * @brief 构造函数，创建或打开共享内存
     * @param name 共享内存名称
     * @param size 共享内存大小
     * @note 创建或映射失败时记录日志；调用方须检查地址和信号量是否有效。
     */
    SharedMemoryManager(const std::string& name, size_t size);
    
    /**
     * @brief 析构函数，清理共享内存资源
     */
    ~SharedMemoryManager();

    /**
     * @brief 获取共享内存地址
     * @return 共享内存起始地址
     */
    void* get_address() const { return shm_addr_; }
    
    /**
     * @brief 获取共享内存大小
     * @return 共享内存大小（字节）
     */
    size_t get_size() const { return shm_size_; }
    
    /**
     * @brief 获取共享内存访问信号量
     * @return 信号量指针
     */
    sem_t* get_semaphore() const { return shm_sem_; }

    /**
     * @brief 在初始化文件锁内执行一次性的共享内存初始化
     * @param fn 返回 false 表示初始化失败
     * @return 取得文件锁且 fn 成功时返回 true
     * @note 文件锁随进程退出由内核释放，持锁进程被杀死不会让其他进程永久阻塞。
     */
    bool with_init_lock(const std::function<bool()>& fn);

private:
    std::string shm_name_;    ///< 共享内存名称
    size_t shm_size_;         ///< 共享内存大小
    int shm_fd_;              ///< 共享内存文件描述符
    void* shm_addr_;          ///< 共享内存映射地址
    sem_t* shm_sem_;          ///< 共享内存访问信号量
    bool should_zero_initialize_; ///< 是否需要在映射后清零
    int init_lock_fd_;        ///< 初始化锁文件描述符

    /**
     * @brief 获取共享内存初始化锁文件路径
     * @return 锁文件路径
     */
    std::string get_init_lock_path() const;

    /**
     * @brief 获取共享内存初始化锁
     * @return 成功返回true，失败返回false
     */
    bool acquire_init_lock();

    /**
     * @brief 释放共享内存初始化锁
     */
    void release_init_lock();

    /**
     * @brief 在需要时对共享内存做零初始化
     * @return 成功返回true，失败返回false
     */
    bool zero_initialize_if_needed();

    /**
     * @brief 创建或打开共享内存对象
     * @return 成功返回true，失败返回false
     */
    bool create_or_open_shm();
    
    /**
     * @brief 映射共享内存到进程地址空间
     * @return 成功返回true，失败返回false
     */
    bool map_shm();
    
    /**
     * @brief 创建或打开共享内存访问信号量
     * @return 成功返回true，失败返回false
     */
    bool create_or_open_semaphore();
};

} // namespace DDS
} // namespace MB_DDF


