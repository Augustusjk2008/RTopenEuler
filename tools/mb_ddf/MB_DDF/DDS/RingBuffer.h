/**
 * @file RingBuffer.h
 * @brief 进程共享同步环形缓冲区
 * @date 2025-08-03
 * @author Jiangkai
 * 
 * 提供覆盖式共享内存环形缓冲区，支持多发布者和多订阅者。
 * 基于原子操作和内存屏障确保多进程安全，适用于高频消息传递场景。
 * 直接集成Message结构，避免序列号重复，支持消息损坏检测。
 */

#pragma once

#include "MB_DDF/DDS/Message.h"
#include "MB_DDF/DDS/ProcessSharedSync.h"
#include "MB_DDF/DDS/RegistryLock.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <semaphore.h>
#include <vector>
#include <pthread.h>

namespace MB_DDF {
namespace DDS {

/**
 * @struct SubscriberState
 * @brief 订阅者状态结构，存储在共享内存中
 * 
 * 每个订阅者维护自己的读取进度，支持多进程安全访问。
 */
struct alignas(64) SubscriberState {
    std::atomic<uint64_t> read_pos;              ///< 下一条待读消息的环形流绝对偏移
    std::atomic<uint64_t> last_read_sequence;    ///< 最后成功读取的消息序列号
    std::atomic<uint64_t> timestamp;             ///< 最后读取消息时间戳（纳秒精度）
    uint64_t subscriber_id;                      ///< 订阅者唯一标识符
    char subscriber_name[64];                    ///< 订阅者名称（最大63字符 + 终止符）
    uint64_t owner_pid;                          ///< 注册槽所属进程PID，用于确认异常退出后安全回收
    std::atomic<uint64_t> skipped_messages;      ///< 读取前已被写入者覆盖而跳过的消息累计数
    
    SubscriberState() : read_pos(0), last_read_sequence(0), 
                       timestamp(0), subscriber_id(0), owner_pid(0), skipped_messages(0) {
        subscriber_name[0] = '\0';
    }
};

static_assert(offsetof(SubscriberState, owner_pid) == 96,
              "SubscriberState owner_pid must use the former tail padding");
static_assert(offsetof(SubscriberState, skipped_messages) == 104,
              "SubscriberState skipped_messages must use the remaining tail padding");
static_assert(sizeof(SubscriberState) == 128,
              "SubscriberState shared-memory size must remain 128 bytes");


/**
 * @struct Header
 * @brief 环形缓冲区头部结构，存储在共享内存中
 */
struct alignas(64) RingHeader {
    /// 已提交数据在环形流中的绝对末端（不取模，环内位置为 write_pos % capacity）
    std::atomic<uint64_t> write_pos;
    std::atomic<uint64_t> current_sequence;   ///< 当前消息序列号
    std::atomic<uint32_t> notification_count; ///< 兼容保留的通知计数
    std::atomic<uint64_t> timestamp;          ///< 最新消息时间戳（纳秒精度）
    size_t capacity;                          ///< 数据区容量
    size_t data_offset;                       ///< 数据区起始偏移
    uint32_t magic_number;                    ///< 魔数，其余字段初始化完成后最后写入
    uint64_t publisher_id;                    ///< 发布者唯一标识符
    char publisher_name[64];                  ///< 发布者名称（最大63字符 + 终止符）
    /// 写入者已预留区间的绝对末端，单调递增。写入者先发布它再覆盖旧数据，
    /// 读取者拷贝后据此判断消息是否在拷贝期间被覆盖。
    std::atomic<uint64_t> reserve_head;
    std::atomic<uint64_t> latest_position;    ///< 最新已提交消息的绝对偏移
        
    static constexpr uint32_t MAGIC = 0x52494E47; // "RING"
        
    RingHeader() : write_pos(0), current_sequence(0), notification_count(0),
              capacity(0), data_offset(0), magic_number(0), publisher_id(0),
              reserve_head(0), latest_position(0) {
        publisher_name[0] = '\0';
    }
};

/**
 * @class RingBuffer
 * @brief 使用进程共享同步的覆盖式环形缓冲区
 * 
 * 基于共享内存的环形缓冲区，直接存储Message结构，避免序列号重复。
 * 支持多进程安全访问，订阅者自管理读取进度，提供消息损坏检测功能。
 */
class RingBuffer {
public:
    static constexpr size_t metadata_size_bytes() {
        return sizeof(RingHeader) + sizeof(SubscriberRegistry) + sizeof(RingSyncState);
    }

    /**
     * @brief 构造函数
     * @param buffer 缓冲区内存地址（由TopicRegistry分配）
     * @param size 缓冲区总大小
     * @param sem 共享内存信号量（用于发布者和订阅者注册保护）
     * @param enable_checksum 是否启用校验和验证（默认true）
     */
    RingBuffer(void* buffer, size_t size, sem_t* sem, bool enable_checksum = true);

    /**
     * @brief 使用注册锁构造（DDSCore 使用）
     * @param registry_lock Linux 上为共享内存中的 robust 互斥锁，持锁进程异常退出可恢复
     */
    RingBuffer(void* buffer, size_t size, const RegistryLock& registry_lock, bool enable_checksum = true);
    
    // 写槽预留与提交（零拷贝发布支持）
    struct ReserveToken {
        size_t pos;           // 数据区内偏移（消息头起始）
        size_t capacity;      // 可写载荷容量（不含消息头），等于预留时请求的大小
        Message* msg;         // 指向消息头位置
        bool valid;
        uint64_t offset;      // 消息在环形流中的绝对偏移
        ReserveToken() : pos(0), capacity(0), msg(nullptr), valid(false), offset(0) {}
    };

    ReserveToken reserve(size_t max_size, size_t alignment = ALIGNMENT);
    bool commit(const ReserveToken& token, size_t used, uint32_t topic_id);
    bool commit(const ReserveToken& token, size_t used, uint32_t topic_id, uint64_t* out_sequence);
    void abort(const ReserveToken& token);

    class WriteLock {
    public:
        explicit WriteLock(RingBuffer* rb);
        ~WriteLock();

        bool locked() const { return locked_; }

        WriteLock(const WriteLock&) = delete;
        WriteLock& operator=(const WriteLock&) = delete;

    private:
        RingBuffer* rb_;
        bool locked_;
    };

    WriteLock acquire_write_lock();
    ReserveToken reserve_locked(size_t max_size, size_t alignment = ALIGNMENT);
    bool commit_locked(const ReserveToken& token, size_t used, uint32_t topic_id);
    bool commit_locked(const ReserveToken& token, size_t used, uint32_t topic_id, uint64_t* out_sequence);
    void abort_locked(const ReserveToken& token);

    /**
     * @brief 发布消息到环形缓冲区
     * @param data 要发布的消息数据指针
     * @param size 消息数据大小（字节数）
     * @return 发布成功返回true，缓冲区满时返回false
     */
    bool publish_message(const void* data, size_t size);
    bool publish_message(const void* data, size_t size, uint64_t* out_sequence);
    bool publish_message(const void* data,
                         size_t size,
                         uint64_t* out_sequence,
                         const std::function<void(uint64_t)>& before_visible);
    
    /**
     * @brief 订阅者读取下一条消息
     * @param subscriber 输入/输出参数，订阅者状态结构体，包含读取位置和最后读取序列号
     * @param out_message 输出参数，返回读取到的消息
     * @param next_expected_sequence 输入参数，期望的下一条消息序列号
     * @return 读取成功返回true，无新消息返回false
     */
    bool read_expected(SubscriberState* subscriber, Message*& out_message, uint64_t next_expected_sequence);

    /// read_copy 的读取位置
    enum class ReadMode {
        Next,         ///< 下一条未读消息；它已被覆盖时从仍保留的最早消息继续
        Latest,       ///< 最新消息
        NextOrLatest  ///< 下一条未读消息；它已被覆盖时直接跳到最新消息（回调线程的原有策略）
    };

    /// read_copy 读到的消息信息
    struct CopyResult {
        uint64_t sequence{0};   ///< 消息序列号
        uint64_t timestamp{0};  ///< 消息时间戳（纳秒）
        size_t size{0};         ///< 消息载荷的完整大小
        size_t copied{0};       ///< 实际拷贝到调用方缓冲区的字节数
        uint64_t skipped{0};    ///< 本次读取前因覆盖而跳过的消息数（Latest 模式主动跳过的不计）
    };

    /**
     * @brief 把消息拷贝到调用方缓冲区，并确认拷贝期间未被写入者覆盖
     * @param buffer 目标缓冲区；载荷超过 capacity 时截断
     * @return 读到消息返回 true。没有可读消息时返回 false，并把已被覆盖的序列号计入跳过数，
     *         订阅者不会停在已经不存在的消息上。
     */
    bool read_copy(SubscriberState* subscriber, ReadMode mode, void* buffer, size_t capacity,
                   CopyResult& result);

    /// 同上，buffer 自动调整为载荷完整大小。
    bool read_copy(SubscriberState* subscriber, ReadMode mode, std::vector<uint8_t>& buffer,
                   CopyResult& result);
    
    /**
     * @brief 订阅者读取下一条消息
     * @param subscriber 输入/输出参数，订阅者状态结构体，包含读取位置和最后读取序列号
     * @param out_message 输出参数，返回读取到的消息
     * @return 读取成功返回true，无新消息返回false
     */
    bool read_next(SubscriberState* subscriber, Message*& out_message);
    
    /**
     * @brief 订阅者跳转到最新消息
     * @param subscriber 输入/输出参数，订阅者状态结构体，包含读取位置和最后读取序列号
     * @param out_message 输出参数，返回最新消息
     * @return 成功返回true，无消息返回false
     */
    bool read_latest(SubscriberState* subscriber, Message*& out_message);
    
    /**
     * @brief 获取订阅者未读消息数量
     * @param subscriber 输入参数，订阅者状态结构体，包含读取位置和最后读取序列号
     * @return 未读消息数量
     */
    uint64_t get_unread_count(SubscriberState* subscriber);

    /**
     * @brief 设置发布者信息
     * @param publisher_id 发布者唯一标识符
     * @param publisher_name 发布者名称
     * @return 设置成功返回true，失败返回false
     */
    bool set_publisher(uint64_t publisher_id, const std::string& publisher_name);

    /**
     * @brief 移除发布者信息
     */
    void remove_publisher();
    
    /**
     * @brief 注册新的订阅者（使用信号量保护）
     * @param subscriber_id 订阅者唯一标识符
     * @param subscriber_name 订阅者名称
     * @return 注册成功返回订阅者状态结构体指针，失败返回nullptr
     */
    SubscriberState* register_subscriber(uint64_t subscriber_id,
                                         const std::string& subscriber_name);

    /**
     * @brief 按旧接口语义注册订阅者
     * @param subscriber_id 订阅者唯一标识符
     * @param subscriber_name 订阅者名称
     * @param start_from_latest true 时跳过注册快照前已经存在的消息
     * @return 注册成功返回订阅者状态结构体指针，失败返回nullptr
     */
    SubscriberState* register_subscriber(uint64_t subscriber_id,
                                         const std::string& subscriber_name,
                                         bool start_from_latest);

    /**
     * @brief 从指定序列号之后注册订阅者
     * @param subscriber_id 订阅者唯一标识符
     * @param subscriber_name 订阅者名称
     * @param start_after_sequence 跳过不大于该序列号的消息；0 表示从仍保留的最早消息开始
     * @return 注册成功返回订阅者状态结构体指针，失败返回nullptr
     */
    SubscriberState* register_subscriber_after_sequence(
        uint64_t subscriber_id,
        const std::string& subscriber_name,
        uint64_t start_after_sequence);

    /// 返回当前已经发布可见的最新序列号。
    uint64_t current_sequence() const {
        return header_ ? header_->current_sequence.load(std::memory_order_acquire) : 0U;
    }
    
    /**
     * @brief 注销订阅者（使用信号量保护）
     * @param subscriber 输入参数，订阅者状态结构体指针
     */
    void unregister_subscriber(SubscriberState* subscriber);
    
    /**
     * @brief 等待新消息
     * @param subscriber 输入参数，register_subscriber() 返回的订阅者状态结构体指针
     * @param timeout_ms 超时时间（毫秒），0表示无限等待
     * @return 有新消息返回true，超时返回false
     *
     * 等待期间不持有任何锁。等待中的进程可以随时被杀死，不影响发布者和其他订阅者。
     */
    bool wait_for_message(SubscriberState* subscriber, uint32_t timeout_ms = 0);

    /// wait_for_message 的详细结果，区分正常超时与同步错误。
    enum class WaitResult {
        MessageAvailable,
        Timeout,
        Error
    };

    /**
     * @brief 等待新消息并返回详细结果
     * @param timeout_ms 超时时间（毫秒），0 表示无限等待；截止时间只计算一次
     */
    WaitResult wait_for_message_result(SubscriberState* subscriber, uint32_t timeout_ms = 0);
    
    /**
     * @brief 检查缓冲区是否为空
     * @return 缓冲区为空返回true，否则返回false
     */
    bool empty() const;
    
    /**
     * @brief 检查缓冲区是否已满
     * @return 缓冲区已满返回true，否则返回false
     */
    bool full() const;
    
    /**
     * @brief 获取可用写入空间大小
     * @return 可用空间大小（字节）
     */
    size_t available_space() const;
    
    /**
     * @brief 获取可读取数据大小
     * @return 可读取数据大小（字节）
     */
    size_t available_data() const;
    
    /**
     * @brief 获取缓冲区统计信息
     */
    struct Statistics {
        uint64_t total_messages;      ///< 总消息数
        uint64_t current_sequence;    ///< 当前序列号
        size_t available_space;       ///< 可用空间
        uint32_t active_subscribers;  ///< 活跃订阅者数
        uint64_t notify_generation;   ///< 通知代数
        uint32_t waiting_subscribers; ///< 有订阅者在等待新消息时为 1，否则为 0
        //所有订阅者的名字和ID
        std::vector<std::pair<uint64_t, std::string>> subscribers;
    };
    
    /**
     * @brief 获取缓冲区统计信息
     * @return 缓冲区统计信息结构体
     */
    Statistics get_statistics() const;

    /**
     * @brief 检查缓冲区是否启用校验和验证
     * @return 启用校验和验证返回true，否则返回false
     */
    bool is_checksum_enabled() const;

private:    
    /**
     * @struct SubscriberRegistry
     * @brief 订阅者注册表，存储在共享内存中
     */
    struct alignas(64) SubscriberRegistry {
        static constexpr size_t MAX_SUBSCRIBERS = 64;
        std::atomic<uint32_t> count;              ///< 当前订阅者数量
        SubscriberState subscribers[MAX_SUBSCRIBERS]; ///< 订阅者状态数组
        
        SubscriberRegistry() : count(0) {}
    };

    /**
     * @struct RingSyncState
     * @brief 写锁和新消息通知，存储在共享内存中
     *
     * notify_word 的低两位是标志，其余位是通知代数；等待者就睡在这个 futex 上。
     * - 等待者：读出 notify_word，再检查有没有新消息；没有就置上 WAITING，按这个值睡下。其间有新的通知时
     *   值已经改变，置位或睡眠不会成功，于是重新检查。
     * - 发布者（持有写锁）：先发布消息，再把代数加一，同时把 WAITING 换成 WAKING；唤醒全部等待者之后清掉
     *   WAKING。原来两个标志都没有时不必唤醒：没有人在等，或者他们已被上一次发布唤醒，只是还没有运行。
     * 进程在任何一步被杀死，留下的标志只会让下一次发布多唤醒一次；不会漏掉唤醒，也不会让发布者等待。
     */
    struct alignas(64) RingSyncState {
        static constexpr uint32_t MAGIC = 0x53594E43; // "SYNC"
        static constexpr uint32_t WAITING = 1;        ///< 有线程睡下或即将睡下
        static constexpr uint32_t WAKING = 2;         ///< 发布者正在唤醒它们
        static constexpr uint32_t GENERATION = 4;     ///< 代数的最低位
        pthread_mutex_t write_mutex;         ///< 写锁（robust）
        std::atomic<uint32_t> notify_word;   ///< 通知代数和标志
        uint32_t magic;

        RingSyncState() : notify_word(0), magic(0) {}
    };

    RingHeader* header_;                ///< 缓冲区头部指针
    SubscriberRegistry* registry_;      ///< 订阅者注册表指针
    RingSyncState* sync_;              ///< 进程共享同步状态
    char* data_;                       ///< 数据存储区指针
    size_t capacity_;                  ///< 数据区容量
    RegistryLock registry_lock_;       ///< 注册锁
    bool enable_checksum_;             ///< 是否启用校验和验证
    mutable std::atomic<bool> unchecked_warning_logged_{false}; ///< 已提示过无 checksum 消息

    /// 从共享内存头部取出的一份消息快照，读路径只依据这份快照做判断。
    struct Candidate {
        Message* msg{nullptr};
        size_t pos{0};
        uint64_t position{0};
        uint64_t sequence{0};
        uint64_t timestamp{0};
        uint32_t data_size{0};
        uint32_t checksum{0};
        bool has_checksum{false};
    };

    bool header_at(size_t pos, uint64_t head, Candidate& out) const;
    bool probe(uint64_t position, uint64_t head, uint64_t sequence, Candidate& out) const;
    bool scan(uint64_t last, uint64_t current, uint64_t head, uint64_t target, bool want_newest,
              bool exact_only, int lost_races, Candidate& out) const;
    bool locate(SubscriberState* subscriber, ReadMode mode, uint64_t last, uint64_t current,
                uint64_t head, uint64_t exact, int lost_races, Candidate& out) const;
    bool payload_ok(const void* data, const Candidate& candidate) const;
    bool still_intact(uint64_t position) const;
    uint64_t message_end(uint64_t position, uint32_t data_size) const;
    void publish_reservation(uint64_t end);
    void skip_through(SubscriberState* subscriber, uint64_t last, uint64_t sequence, bool count_lost);
    void commit_read(SubscriberState* subscriber, const Candidate& candidate, uint64_t last, bool count_lost);
    bool read_pointer(SubscriberState* subscriber, ReadMode mode, uint64_t exact, Message*& out_message);
    bool read_copy_impl(SubscriberState* subscriber, ReadMode mode, void* buffer, size_t capacity,
                        std::vector<uint8_t>* grow, CopyResult& result);

    /// 完成消息头并在正式发布可见前执行可选序列号回调。
    bool commit_impl(const ReserveToken& token,
                     size_t used,
                     uint32_t topic_id,
                     uint64_t* out_sequence,
                     const std::function<void(uint64_t)>& before_visible);

    bool initialize_sync_state();

    /// 唤醒正在等待新消息的订阅者。调用者持有写锁，消息已经可见。
    void notify_subscribers();
    
    /**
     * @brief 检查是否可以写入指定大小的消息
     * @param message_size 消息大小
     * @return 可以写入返回true，否则返回false
     */
    bool can_write(size_t message_size) const;
    
    /**
     * @brief 查找订阅者状态
     * @param subscriber_id 订阅者ID
     * @return 订阅者状态指针，未找到返回nullptr
     */
    SubscriberState* find_subscriber(uint64_t subscriber_id) const;
    
    /**
     * @brief 在指定位置读取消息
     * @param pos 消息位置
     * @return 消息指针，失败返回nullptr
     */
    Message* read_message_at(size_t pos) const;
    
    /**
     * @brief 验证消息完整性
     * @param message 消息指针
     * @return 消息有效返回true，否则返回false
     */
    bool validate_message(const Message* message) const;
    
    /**
     * @brief 查找下一条有效消息
     * @param start_pos 开始搜索位置
     * @param out_pos 输出参数，找到的消息位置
     * @return 找到有效消息返回true，否则返回false
     */
    bool find_next_valid_message(size_t start_pos, size_t& out_pos) const;
    
    /**
     * @brief 计算消息在缓冲区中的总大小（包含对齐）
     * @param data_size 消息数据大小
     * @return 总大小
     */
    size_t calculate_message_total_size(size_t data_size);
    
    /**
     * @brief 内存对齐大小
     */
    static constexpr size_t ALIGNMENT = 8;
};

} // namespace DDS
} // namespace MB_DDF

