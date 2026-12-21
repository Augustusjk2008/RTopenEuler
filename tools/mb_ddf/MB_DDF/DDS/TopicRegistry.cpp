/**
 * @file TopicRegistry.cpp
 * @brief Topic注册表管理类实现
 * @date 2025-08-03
 * @author Jiangkai
 * 
 * 实现Topic的注册、查询和管理功能。
 * 维护Topic元数据信息，支持多进程间的Topic发现。
 */

#include "MB_DDF/DDS/TopicRegistry.h"
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/DDS/SharedMemory.h"
#include "MB_DDF/Debug/Logger.h"
#include "MB_DDF/DDS/ProcessSharedSync.h"
#include "MB_DDF/DDS/RegistryLock.h"
#include <cstring>
#include <ios>

namespace MB_DDF {
namespace DDS {

// 向前声明DDSCore类，用于获取版本号
class DDSCore;

TopicRegistry::TopicRegistry(void* shm_base_addr, size_t shm_size, SharedMemoryManager* shm_manager)
    : shm_base_addr_(shm_base_addr), shm_size_(shm_size), shm_manager_(shm_manager),
      header_(nullptr), metadata_array_(nullptr) {
    
    static const uint32_t MAGIC_NUMBER = 0x4C444453; // "LDDS"
    
    if (shm_base_addr_ == nullptr || shm_base_addr_ == MAP_FAILED ||
        shm_size_ < DATA_OFFSET || shm_manager_ == nullptr ||
        shm_manager_->get_semaphore() == nullptr ||
        shm_manager_->get_semaphore() == SEM_FAILED) {
        LOG_ERROR << "TopicRegistry received invalid shared-memory resources";
        return;
    }

    // 初始化共享内存中的注册表头部
    header_ = static_cast<TopicRegistryHeader*>(shm_base_addr_);
    
    // 一次性初始化放在文件锁内。文件锁随进程退出由内核释放；魔数最后写入，
    // 初始化中途被杀死时下一个进程会重新完成整套初始化。
    const bool initialized = shm_manager_->with_init_lock([this]() {
        if (header_->magic_number != MAGIC_NUMBER) {
            // 第一个进程初始化：将整个共享内存置0
            std::memset(shm_base_addr_, 0, shm_size_);
            header_->version = DDSCore::VERSION;
            header_->next_topic_id.store(1, std::memory_order_relaxed);
            header_->topic_count.store(0, std::memory_order_relaxed);
            if (!Sync::init_process_shared_mutex(header_->registry_mutex, true)) {
                LOG_ERROR << "TopicRegistry registry mutex init failed";
                return false;
            }
            std::atomic_thread_fence(std::memory_order_release);
            header_->magic_number = MAGIC_NUMBER;
            LOG_DEBUG << "TopicRegistry initialized with magic number: " << MAGIC_NUMBER;
            return true;
        }
        if (header_->version != DDSCore::VERSION) {
            LOG_ERROR << "DDS version mismatch: expected 0x" << std::hex << DDSCore::VERSION
                      << ", found 0x" << header_->version << std::dec
                      << ". Stop all MB_DDF processes and remove the old "
                      << "shared memory segment (or reboot) before starting this version.";
            return false;
        }
        return true;
    });
    if (!initialized) {
        header_ = nullptr;
        metadata_array_ = nullptr;
        return;
    }
    
    // 元数据数组位于头部之后
    metadata_array_ = reinterpret_cast<TopicMetadata*>(
        static_cast<char*>(shm_base_addr_) + METADATA_OFFSET);
    
    // 记录初始化日志
    LOG_DEBUG << "TopicRegistry initialized with " << MAX_TOPICS << " slots";
}

TopicMetadata* TopicRegistry::register_topic(const std::string& name, size_t rb_size) {
    if (!valid()) {
        LOG_ERROR << "TopicRegistry is invalid";
        return nullptr;
    }

    // 检查Topic名称是否合法
    if (!is_valid_topic_name(name)) {
        LOG_ERROR << "Invalid topic name format: " << name;
        return nullptr;
    }

    // 使用RAII守护对象保护整个操作
    {
        RegistryGuard guard(registry_lock());
        if (!guard.acquired()) {
            LOG_ERROR << "TopicRegistry registry lock failed";
            return nullptr;
        }
        LOG_DEBUG << "TopicRegistry registry lock acquired";
        
        // 首先检查是否已经存在
        TopicMetadata* existing = get_topic_metadata(name);
        if (existing) {
            LOG_WARN << "Topic already registered: " << name;
            return existing;
        }
        
        // 原子地读取当前计数并检查是否还有空间
        uint32_t current_count = header_->topic_count.load(std::memory_order_acquire);
        LOG_DEBUG << "Current topic count: " << current_count;
        if (current_count >= MAX_TOPICS) {
            LOG_ERROR << "Maximum number of topics reached: " << MAX_TOPICS;
            return nullptr;
        }
        
        // Topic 从不删除，已注册的槽总是 [0, topic_count)。直接使用 topic_count 号槽：
        // 上一个注册者若在递增计数前异常退出，这个槽里只有未发布的残留，覆盖即可。
        TopicMetadata* metadata = &metadata_array_[current_count];
        LOG_DEBUG << "Using metadata slot at index: " << current_count;
        
        // 计算对齐后的RingBuffer大小和偏移量，检查溢出
        if (rb_size > SIZE_MAX - ALIGNMENT + 1) {
            LOG_ERROR << "Ring buffer size too large, would cause overflow: " << rb_size;
            return nullptr;
        }
        size_t aligned_rb_size = ((rb_size + ALIGNMENT - 1) / ALIGNMENT) * ALIGNMENT;
        LOG_DEBUG << "Aligned ring buffer size: " << aligned_rb_size;
        
        // 计算RingBuffer在共享内存中的偏移量，考虑内存对齐
        size_t rb_offset = DATA_OFFSET;
        for (size_t i = 0; i < current_count; ++i) {
            if (metadata_array_[i].topic_id != 0) {
                size_t existing_size = metadata_array_[i].ring_buffer_size;
                // 检查对齐计算是否会溢出
                if (existing_size > SIZE_MAX - ALIGNMENT + 1) {
                    LOG_ERROR << "Existing ring buffer size would cause overflow: " << existing_size;
                    return nullptr;
                }
                size_t existing_aligned_size = ((existing_size + ALIGNMENT - 1) / ALIGNMENT) * ALIGNMENT;
                // 检查偏移量累加是否会溢出
                if (rb_offset > SIZE_MAX - existing_aligned_size) {
                    LOG_ERROR << "Ring buffer offset would overflow";
                    return nullptr;
                }
                rb_offset += existing_aligned_size;
            }
        }
        LOG_DEBUG << "Calculated ring buffer offset for new topic: " << rb_offset;
        
        // 检查是否超出共享内存边界
        if (rb_offset + aligned_rb_size > shm_size_) {
            LOG_ERROR << "Not enough shared memory for new topic: " << name 
                      << " (required: " << aligned_rb_size << ", available: " << (shm_size_ - rb_offset) << ")";
            return nullptr;
        }
        
        // 填充元数据；topic_count 最后递增，其他进程只会看到完整写好的槽。
        std::memset(metadata->topic_name, 0, sizeof(metadata->topic_name));
        strncpy(metadata->topic_name, name.c_str(), sizeof(metadata->topic_name) - 1);
        metadata->ring_buffer_offset = rb_offset;
        metadata->ring_buffer_size = rb_size; // 保存原始大小
        metadata->topic_id = header_->next_topic_id.fetch_add(1, std::memory_order_acq_rel);
        
        // 原子地更新Topic计数
        LOG_DEBUG << "Updating topic count to: " << (current_count + 1);
        header_->topic_count.fetch_add(1, std::memory_order_acq_rel);
        
        LOG_INFO << "Registered topic: " << name << " with ID: " << metadata->topic_id 
                  << " at offset: " << rb_offset << " (aligned size: " << aligned_rb_size << ")";
        
        return metadata;
    }
}

RegistryLock TopicRegistry::registry_lock() const {
    RegistryLock lock;
    if (header_ != nullptr) {
        lock.mutex = &header_->registry_mutex;
    }
    return lock;
}

TopicMetadata* TopicRegistry::get_topic_metadata(const std::string& name) {
    if (!valid()) {
        LOG_ERROR << "TopicRegistry is invalid";
        return nullptr;
    }

    // 原子地读取topic计数，避免竞态条件
    uint32_t count = header_->topic_count.load(std::memory_order_acquire);
    
    for (size_t i = 0; i < MAX_TOPICS && i < count; ++i) {
        if (metadata_array_[i].topic_id != 0 && 
            strcmp(metadata_array_[i].topic_name, name.c_str()) == 0) {
            return &metadata_array_[i];
        }
    }
    
    LOG_DEBUG << "Topic not found: " << name;
    return nullptr;
}

TopicMetadata* TopicRegistry::get_topic_metadata(uint32_t topic_id) {
    if (!valid()) {
        LOG_ERROR << "TopicRegistry is invalid";
        return nullptr;
    }

    // 原子地读取topic计数，避免竞态条件
    uint32_t count = header_->topic_count.load(std::memory_order_acquire);
    
    for (size_t i = 0; i < MAX_TOPICS && i < count; ++i) {
        if (metadata_array_[i].topic_id == topic_id) {
            return &metadata_array_[i];
        }
    }
    
    LOG_DEBUG << "Topic not found with ID: " << topic_id;
    return nullptr;
}

std::vector<TopicMetadata*> TopicRegistry::get_all_topics() const {
    std::vector<TopicMetadata*> topics;
    if (!valid()) {
        LOG_ERROR << "TopicRegistry is invalid";
        return topics;
    }

    // 原子地读取topic计数，避免竞态条件
    uint32_t count = header_->topic_count.load(std::memory_order_acquire);
    
    for (size_t i = 0; i < MAX_TOPICS && topics.size() < count; ++i) {
        if (metadata_array_[i].topic_id != 0) {
            topics.push_back(&metadata_array_[i]);
        }
    }
    
    return topics;
}

bool TopicRegistry::is_valid_topic_name(const std::string& name) {
    // 元数据使用固定 64 字节数组保存名称；必须为结尾的 NUL 留出一个字节。
    if (name.empty() || name.size() >= sizeof(TopicMetadata::topic_name)) {
        LOG_DEBUG << "Invalid topic name length: " << name.size();
        return false;
    }
    if (name.find('\0') != std::string::npos) {
        LOG_DEBUG << "Invalid topic name: embedded NUL";
        return false;
    }
    
    // 查找 "://" 分隔符
    size_t separator_pos = name.find("://");
    if (separator_pos == std::string::npos) {
        LOG_DEBUG << "Invalid topic name format: " << name << " (missing \"://\")";
        return false;
    }
    
    // 提取域名称（分隔符之前的部分）
    std::string domain = name.substr(0, separator_pos);
    if (domain.empty()) {
        LOG_DEBUG << "Invalid topic name format: " << name << " (empty domain)";
        return false;
    }
    
    // 提取地址名称（分隔符之后的部分）
    std::string address = name.substr(separator_pos + 3);
    if (address.empty()) {
        LOG_DEBUG << "Invalid topic name format: " << name << " (empty address)";
        return false;
    }
    
    return true;
}

} // namespace DDS
} // namespace MB_DDF

