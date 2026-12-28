/**
 * @file RingBuffer.cpp
 * @brief 进程共享同步环形缓冲区实现
 * @date 2025-08-03
 * @author Jiangkai
 *
 * 覆盖式环形缓冲区：写入者从不等待读取者。为了让读取者可靠地判断一条消息在读取期间
 * 是否已被覆盖，写入位置使用不取模的绝对偏移：
 *  - 每条消息头部记录自己的绝对偏移 position；
 *  - 写入者在覆盖任何旧数据之前先发布预留末端 reserve_head（单调递增）；
 *  - 读取者拷贝消息后再读 reserve_head，若 reserve_head > position + capacity，
 *    说明写入者已经绕回到这条消息的位置，拷贝作废。
 */

#include "MB_DDF/DDS/RingBuffer.h"
#include "MB_DDF/DDS/BeforeVisibleContext.h"
#include "MB_DDF/Debug/Logger.h"
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <limits>
#include <semaphore.h>
#include <stdexcept>
#include <unistd.h>

namespace MB_DDF {
namespace DDS {

namespace {

constexpr size_t max_message_payload = std::numeric_limits<decltype(MessageHeader::data_size)>::max();

/// 单次读取的最大重试次数。每次重试都会推进读取进度，不会原地打转；
/// 因覆盖而重试时还会离写入位置更远（见 scan），所以写入者不停时也能读到消息。
constexpr int max_read_attempts = 8;

uint64_t current_process_id() noexcept {
    return static_cast<uint64_t>(static_cast<unsigned long>(::getpid()));
}

bool process_is_definitely_dead(uint64_t owner_pid) noexcept {
    if (owner_pid == 0 ||
        owner_pid > static_cast<uint64_t>(std::numeric_limits<pid_t>::max())) {
        return false;
    }

    errno = 0;
    const int result = ::kill(static_cast<pid_t>(owner_pid), 0);
    return result == -1 && errno == ESRCH;
}

void clear_subscriber_state(SubscriberState& state) noexcept {
    // 先释放槽位：中途退出时该槽已是空闲状态。
    state.subscriber_id = 0;
    state.owner_pid = 0;
    state.read_pos.store(0, std::memory_order_release);
    state.last_read_sequence.store(0, std::memory_order_release);
    state.timestamp.store(0, std::memory_order_release);
    state.skipped_messages.store(0, std::memory_order_release);
    state.subscriber_name[0] = '\0';
}

} // namespace

RingBuffer::RingBuffer(void* buffer, size_t size, sem_t* sem, bool enable_checksum)
    : RingBuffer(buffer, size, RegistryLock{sem, nullptr}, enable_checksum) {}

RingBuffer::RingBuffer(void* buffer, size_t size, const RegistryLock& registry_lock, bool enable_checksum)
    : registry_lock_(registry_lock), enable_checksum_(enable_checksum) {
    const size_t metadata_size = metadata_size_bytes();
    if (buffer == nullptr) {
        LOG_ERROR << "RingBuffer construction failed, buffer is null";
        throw std::invalid_argument("RingBuffer buffer is null");
    }
    if (size <= metadata_size) {
        LOG_ERROR << "RingBuffer construction failed, buffer too small: size=" << size
                  << ", required>" << metadata_size;
        throw std::invalid_argument("RingBuffer buffer too small");
    }

    // 计算各部分在共享内存中的布局
    char* base = static_cast<char*>(buffer);
    LOG_DEBUG << "RingBuffer buffer address: " << (void*)base;
    
    // 头部结构
    header_ = reinterpret_cast<RingHeader*>(base);
    
    // 订阅者注册表
    registry_ = reinterpret_cast<SubscriberRegistry*>(base + sizeof(RingHeader));

    // 同步状态
    sync_ = reinterpret_cast<RingSyncState*>(base + sizeof(RingHeader) + sizeof(SubscriberRegistry));
    
    // 数据存储区
    data_ = base + metadata_size;
    capacity_ = size - metadata_size;
    
    {
        RegistryGuard guard(registry_lock_);
        if (!guard.acquired()) {
            LOG_ERROR << "RingBuffer construction failed, registry lock acquire failed";
            throw std::runtime_error("RingBuffer registry lock acquire failed");
        }

        // 初始化头部（仅在首次创建时）。魔数最后写入：初始化中途退出时，下一个进程会重做。
        if (header_->magic_number != RingHeader::MAGIC) {
            new (header_) RingHeader();
            header_->capacity = capacity_;
            header_->data_offset = metadata_size;

            // 初始化订阅者注册表和同步状态
            new (registry_) SubscriberRegistry();
            if (!initialize_sync_state()) {
                LOG_ERROR << "RingBuffer sync init failed";
                throw std::runtime_error("RingBuffer sync init failed");
            }
            std::atomic_thread_fence(std::memory_order_release);
            header_->magic_number = RingHeader::MAGIC;
        } else if (sync_->magic != RingSyncState::MAGIC || !Sync::mutex_is_usable(sync_->write_mutex)) {
            LOG_WARN << "RingBuffer sync state invalid, reinitializing";
            // 只是写锁不可用时只重建写锁：可能有线程正在等待，notify_word 要保留。
            const bool ok = sync_->magic == RingSyncState::MAGIC
                                ? Sync::init_process_shared_mutex(sync_->write_mutex, true)
                                : initialize_sync_state();
            if (!ok) {
                LOG_ERROR << "RingBuffer sync reinit failed";
                throw std::runtime_error("RingBuffer sync reinit failed");
            }
        }
    }

    if (sync_->magic != RingSyncState::MAGIC) {
        LOG_ERROR << "RingBuffer sync state not initialized";
        throw std::runtime_error("RingBuffer sync state not initialized");
    }

    LOG_DEBUG << "RingBuffer created with capacity " << capacity_ << " and data offset " << header_->data_offset;
}

bool RingBuffer::initialize_sync_state() {
    new (sync_) RingSyncState();
    if (!Sync::init_process_shared_mutex(sync_->write_mutex, true)) {
        return false;
    }
    sync_->magic = RingSyncState::MAGIC;
    return true;
}

RingBuffer::WriteLock::WriteLock(RingBuffer* rb)
    : rb_(rb), locked_(false) {
    if (Detail::before_visible_callback_active()) {
        LOG_ERROR << "RingBuffer write rejected during before_visible callback";
        return;
    }
    if (rb_ && rb_->sync_) {
        locked_ = Sync::lock_mutex(rb_->sync_->write_mutex);
    }
}

RingBuffer::WriteLock::~WriteLock() {
    if (locked_ && rb_ && rb_->sync_) {
        Sync::unlock_mutex(rb_->sync_->write_mutex);
    }
}

RingBuffer::WriteLock RingBuffer::acquire_write_lock() {
    return WriteLock(this);
}

RingBuffer::ReserveToken RingBuffer::reserve_locked(size_t max_size, size_t alignment) {
    return reserve(max_size, alignment);
}

bool RingBuffer::commit_locked(const ReserveToken& token, size_t used, uint32_t topic_id) {
    return commit(token, used, topic_id);
}

bool RingBuffer::commit_locked(const ReserveToken& token,
                               size_t used,
                               uint32_t topic_id,
                               uint64_t* out_sequence) {
    return commit(token, used, topic_id, out_sequence);
}

void RingBuffer::abort_locked(const ReserveToken& token) {
    abort(token);
}

bool RingBuffer::publish_message(const void* data, size_t size) {
    return publish_message(data, size, nullptr);
}

bool RingBuffer::publish_message(const void* data, size_t size, uint64_t* out_sequence) {
    return publish_message(data, size, out_sequence, {});
}

bool RingBuffer::publish_message(
    const void* data,
    size_t size,
    uint64_t* out_sequence,
    const std::function<void(uint64_t)>& before_visible) {
    if (out_sequence != nullptr) {
        *out_sequence = 0;
    }

    if (data == nullptr && size > 0) {
        LOG_ERROR << "publish_message failed, data is null for a non-empty payload";
        return false;
    }

    // 使用减法式边界检查，避免 size + header 在极端输入下回绕。
    if (size > max_message_payload || capacity_ < sizeof(MessageHeader) ||
        size > capacity_ - sizeof(MessageHeader)) {
        LOG_ERROR << "publish_message failed, message too large for ring capacity";
        return false;
    }

    auto lock = acquire_write_lock();
    if (!lock.locked()) {
        LOG_ERROR << "publish_message failed, write lock failed";
        return false;
    }

    // 使用零拷贝预留/提交流程以确保连续写入并正确回绕
    ReserveToken token = reserve_locked(size);
    if (!token.valid || token.msg == nullptr) {
        LOG_ERROR << "publish_message failed, reserve returned invalid token";
        return false;
    }

    // 拷贝载荷
    if (data != nullptr && size > 0) {
        std::memcpy(token.msg->get_data(), data, size);
    }

    // 提交，topic_id保持为0以与旧实现一致
    bool ok = commit_impl(token, size, 0, out_sequence, before_visible);
    if (!ok) {
        LOG_ERROR << "publish_message failed, commit failed";
        return false;
    }

    LOG_DEBUG << "publish_message committed with size " << size;
    return true;
}

// ---------------------------------------------------------------------------
// 读取路径
// ---------------------------------------------------------------------------

uint64_t RingBuffer::message_end(uint64_t position, uint32_t data_size) const {
    const uint64_t total = sizeof(MessageHeader) + uint64_t{data_size};
    return position + ((total + ALIGNMENT - 1) & ~uint64_t{ALIGNMENT - 1});
}

bool RingBuffer::header_at(size_t pos, uint64_t head, Candidate& out) const {
    if (pos >= capacity_ || capacity_ - pos < sizeof(MessageHeader)) {
        return false;
    }
    auto* msg = reinterpret_cast<Message*>(data_ + pos);
    // 取一次头部快照，之后的判断都基于这份快照；快照本身是否被撕裂由覆盖检查兜底。
    MessageHeader header;
    std::memcpy(&header, &msg->header, sizeof(header));
    if (!header.is_valid() ||
        header.data_size > capacity_ - pos - sizeof(MessageHeader)) {
        return false;
    }
    // 绝对偏移必须与所在位置吻合，且在读取开始时已经提交；载荷里偶然出现的
    // 魔数或正在写入的新消息都会在这里被排除。
    if (header.position % capacity_ != pos || header.position >= head) {
        return false;
    }
    out.msg = msg;
    out.pos = pos;
    out.position = header.position;
    out.sequence = header.sequence;
    out.timestamp = header.timestamp;
    out.data_size = header.data_size;
    out.checksum = header.checksum;
    out.has_checksum = header.has_checksum();
    return true;
}

bool RingBuffer::probe(uint64_t position, uint64_t head, uint64_t sequence, Candidate& out) const {
    Candidate candidate;
    if (!header_at(static_cast<size_t>(position % capacity_), head, candidate)) {
        return false;
    }
    if (candidate.position != position || candidate.sequence != sequence) {
        return false;
    }
    out = candidate;
    return true;
}

bool RingBuffer::scan(uint64_t last,
                      uint64_t current,
                      uint64_t head,
                      uint64_t target,
                      bool want_newest,
                      bool exact_only,
                      int lost_races,
                      Candidate& out) const {
    // 只遍历整环一次：在有效头部之间按消息长度跳跃，其余位置按对齐步进。
    //
    // 环尾放不下一条消息时，写入者跳过那段空间，其中可能留着更早几圈的消息：头部完好，
    // 但已不在保留范围内（still_intact 不成立），不能作为候选。
    const uint64_t reserved = header_->reserve_head.load(std::memory_order_acquire);
    const uint64_t oldest = reserved > capacity_ ? reserved - capacity_ : 0;
    // 最早的消息也最先被覆盖：写入者不停时，刚找到就可能又被覆盖。本次读取每因此失败一次，
    // 就从离写入位置再远八分之一圈的地方开始；那里没有消息时取最接近的，即最新的一条。
    const uint64_t safe =
        oldest + capacity_ / max_read_attempts * static_cast<uint64_t>(lost_races);
    const auto preferred = [&](const Candidate& a, const Candidate& b) {
        if (want_newest) {
            return a.sequence > b.sequence;
        }
        const bool a_safe = a.position >= safe;
        const bool b_safe = b.position >= safe;
        if (a_safe != b_safe) {
            return a_safe;
        }
        return a_safe ? a.sequence < b.sequence : a.sequence > b.sequence;
    };
    bool found = false;
    Candidate best;
    size_t pos = 0;
    while (pos < capacity_) {
        Candidate candidate;
        if (!header_at(pos, head, candidate)) {
            pos += ALIGNMENT;
            continue;
        }
        if (candidate.position >= oldest && candidate.sequence > last &&
            candidate.sequence <= current) {
            if (candidate.sequence == target && candidate.position >= safe) {
                out = candidate;
                return true;
            }
            if (!exact_only && (!found || preferred(candidate, best))) {
                best = candidate;
                found = true;
            }
        }
        pos += static_cast<size_t>(message_end(0, candidate.data_size));
    }
    if (found) {
        out = best;
    }
    return found;
}

bool RingBuffer::locate(SubscriberState* subscriber,
                        ReadMode mode,
                        uint64_t last,
                        uint64_t current,
                        uint64_t head,
                        uint64_t exact,
                        int lost_races,
                        Candidate& out) const {
    const uint64_t target =
        exact != 0 ? exact : (mode == ReadMode::Latest ? current : last + 1);

    if (mode != ReadMode::Latest || exact != 0) {
        // 顺序读取时下一条消息紧跟在上一条之后；环尾放不下时写入者从下一圈起点继续。
        const uint64_t expected = subscriber->read_pos.load(std::memory_order_acquire);
        if (probe(expected, head, target, out)) {
            return true;
        }
        const uint64_t next_lap = expected - (expected % capacity_) + capacity_;
        if (next_lap < head && probe(next_lap, head, target, out)) {
            return true;
        }
    }
    if (target == current &&
        probe(header_->latest_position.load(std::memory_order_acquire), head, target, out)) {
        return true;
    }
    // 读取者落后超过一圈或刚注册：扫描整环，找到目标或仍保留的最早/最新消息。
    // Next 取仍保留的最早消息；Latest / NextOrLatest 取最新消息。
    return scan(last, current, head, target,
                mode != ReadMode::Next && exact == 0, exact != 0, lost_races, out);
}

bool RingBuffer::payload_ok(const void* data, const Candidate& candidate) const {
    if (!enable_checksum_ || candidate.data_size == 0) {
        return true;
    }
    if (!candidate.has_checksum) {
        // 发布者关闭了 checksum：无法校验，但消息本身有效，必须照常交付。
        if (!unchecked_warning_logged_.exchange(true, std::memory_order_relaxed)) {
            LOG_WARN << "RingBuffer receives messages published without checksum; "
                     << "checksum verification is skipped for them";
        }
        return true;
    }
    return MessageHeader::calculate_checksum(data, candidate.data_size) == candidate.checksum;
}

bool RingBuffer::still_intact(uint64_t position) const {
    // 先完成对消息的全部读取，再读取预留末端（与写入者发布 reserve_head 后的
    // release fence 配对）。写入者只有在 reserve_head 超过 position + capacity
    // 之后才会写到这条消息所在的位置。
    std::atomic_thread_fence(std::memory_order_acquire);
    return header_->reserve_head.load(std::memory_order_relaxed) <= position + capacity_;
}

void RingBuffer::skip_through(SubscriberState* subscriber,
                              uint64_t last,
                              uint64_t sequence,
                              bool count_lost) {
    if (sequence <= last) {
        return;
    }
    if (count_lost) {
        subscriber->skipped_messages.fetch_add(sequence - last, std::memory_order_relaxed);
    }
    subscriber->last_read_sequence.store(sequence, std::memory_order_release);
}

void RingBuffer::commit_read(SubscriberState* subscriber,
                             const Candidate& candidate,
                             uint64_t last,
                             bool count_lost) {
    // 只统计顺序读取时因覆盖而丢失的消息；Latest 和按序列号读取是调用方主动跳过。
    if (count_lost && candidate.sequence > last + 1) {
        subscriber->skipped_messages.fetch_add(candidate.sequence - last - 1, std::memory_order_relaxed);
    }
    // read_pos 先于 last_read_sequence 发布，避免观察者看到新序列号和旧位置。
    subscriber->read_pos.store(message_end(candidate.position, candidate.data_size),
                               std::memory_order_release);
    subscriber->timestamp.store(candidate.timestamp, std::memory_order_release);
    subscriber->last_read_sequence.store(candidate.sequence, std::memory_order_release);
}

bool RingBuffer::read_pointer(SubscriberState* subscriber,
                              ReadMode mode,
                              uint64_t exact,
                              Message*& out_message) {
    if (subscriber == nullptr) {
        LOG_ERROR << "read failed, subscriber is nullptr";
        return false;
    }
    int lost_races = 0;
    for (int attempt = 0; attempt < max_read_attempts; ++attempt) {
        const uint64_t last = subscriber->last_read_sequence.load(std::memory_order_acquire);
        const uint64_t current = header_->current_sequence.load(std::memory_order_acquire);
        if (current <= last || (exact != 0 && (exact <= last || exact > current))) {
            return false;
        }
        const uint64_t head = header_->write_pos.load(std::memory_order_acquire);

        const bool count_lost = mode != ReadMode::Latest && exact == 0;
        Candidate candidate;
        if (!locate(subscriber, mode, last, current, head, exact, lost_races, candidate)) {
            if (exact != 0) {
                return false;
            }
            // 与 read_copy_impl 相同：追到 current，再看有没有更新的消息。
            skip_through(subscriber, last, current, count_lost);
            ++lost_races;
            continue;
        }
        const bool checksum_ok = payload_ok(candidate.msg->get_data(), candidate);
        const bool intact = still_intact(candidate.position);
        if (!intact || !checksum_ok) {
            if (intact) {
                LOG_ERROR << "RingBuffer message " << candidate.sequence << " failed checksum";
            }
            if (exact != 0) {
                return false;
            }
            skip_through(subscriber, last, candidate.sequence, count_lost);
            lost_races += intact ? 0 : 1;
            continue;
        }
        commit_read(subscriber, candidate, last, count_lost);
        out_message = candidate.msg;
        return true;
    }
    return false;
}

bool RingBuffer::read_copy_impl(SubscriberState* subscriber,
                                ReadMode mode,
                                void* buffer,
                                size_t capacity,
                                std::vector<uint8_t>* grow,
                                CopyResult& result) {
    result = CopyResult{};
    if (subscriber == nullptr) {
        LOG_ERROR << "read_copy failed, subscriber is nullptr";
        return false;
    }
    int lost_races = 0;
    for (int attempt = 0; attempt < max_read_attempts; ++attempt) {
        const uint64_t last = subscriber->last_read_sequence.load(std::memory_order_acquire);
        const uint64_t current = header_->current_sequence.load(std::memory_order_acquire);
        if (current <= last) {
            return false;
        }
        const uint64_t head = header_->write_pos.load(std::memory_order_acquire);

        const bool count_lost = mode != ReadMode::Latest;
        Candidate candidate;
        if (!locate(subscriber, mode, last, current, head, 0, lost_races, candidate)) {
            // (last, current] 内的消息已全部被覆盖：直接追到 current，
            // 订阅者不会停在已经不存在的序列号上反复扫描。再看一次：此时可能已有更新的消息，
            // 没有时下一次循环开头即返回。
            skip_through(subscriber, last, current, count_lost);
            ++lost_races;
            continue;
        }

        const void* payload = candidate.msg->get_data();
        void* destination = buffer;
        size_t copied = 0;
        if (grow != nullptr) {
            grow->resize(candidate.data_size);
            destination = grow->data();
            copied = candidate.data_size;
        } else {
            copied = std::min<size_t>(candidate.data_size, capacity);
        }
        if (copied > 0) {
            std::memcpy(destination, payload, copied);
        }
        // 完整拷贝时校验拷贝结果；截断时只能就地校验。两种情况都在覆盖检查之前完成。
        const bool checksum_ok =
            payload_ok(copied == candidate.data_size ? destination : payload, candidate);
        if (!still_intact(candidate.position)) {
            // 读取期间写入者已覆盖这条消息，它和更早的消息都不可再读。
            skip_through(subscriber, last, candidate.sequence, count_lost);
            ++lost_races;
            continue;
        }
        if (!checksum_ok) {
            LOG_ERROR << "RingBuffer message " << candidate.sequence << " failed checksum, skipped";
            skip_through(subscriber, last, candidate.sequence, count_lost);
            continue;
        }
        commit_read(subscriber, candidate, last, count_lost);
        result.sequence = candidate.sequence;
        result.timestamp = candidate.timestamp;
        result.size = candidate.data_size;
        result.copied = copied;
        result.skipped = count_lost ? candidate.sequence - last - 1 : 0;
        return true;
    }
    return false;
}

bool RingBuffer::read_copy(SubscriberState* subscriber,
                           ReadMode mode,
                           void* buffer,
                           size_t capacity,
                           CopyResult& result) {
    if (buffer == nullptr && capacity > 0) {
        LOG_ERROR << "read_copy failed, buffer is null";
        result = CopyResult{};
        return false;
    }
    return read_copy_impl(subscriber, mode, buffer, capacity, nullptr, result);
}

bool RingBuffer::read_copy(SubscriberState* subscriber,
                           ReadMode mode,
                           std::vector<uint8_t>& buffer,
                           CopyResult& result) {
    return read_copy_impl(subscriber, mode, nullptr, 0, &buffer, result);
}

bool RingBuffer::read_expected(SubscriberState* subscriber, Message*& out_message, uint64_t next_expected_sequence) {
    if (subscriber == nullptr) {
        LOG_ERROR << "read_expected failed, subscriber is nullptr";
        return false;
    }
    if (next_expected_sequence == 0) {
        return false;
    }
    return read_pointer(subscriber, ReadMode::Next, next_expected_sequence, out_message);
}

bool RingBuffer::read_next(SubscriberState* subscriber, Message*& out_message) {
    return read_pointer(subscriber, ReadMode::Next, 0, out_message);
}

uint64_t RingBuffer::get_unread_count(SubscriberState* subscriber) {
    if (subscriber == nullptr) {
        LOG_ERROR << "get_unread_count failed, subscriber is nullptr";
        return 0;
    }

    uint64_t buffer_current_seq = header_->current_sequence.load(std::memory_order_acquire);
    const uint64_t last_read_sequence = subscriber->last_read_sequence.load(std::memory_order_acquire);
    
    // 如果缓冲区当前序号小于等于已读序号，说明没有未读消息
    if (buffer_current_seq <= last_read_sequence) {
        LOG_DEBUG << "get_unread_count failed, buffer_current_seq " << buffer_current_seq << " <= last_read_sequence " << last_read_sequence;
        return 0;
    }
    
    // 计算未读消息数量
    return buffer_current_seq - last_read_sequence;
}

bool RingBuffer::read_latest(SubscriberState* subscriber, Message*& out_message) {
    return read_pointer(subscriber, ReadMode::Latest, 0, out_message);
}

bool RingBuffer::set_publisher(uint64_t publisher_id, const std::string& publisher_name) {
    auto lock = acquire_write_lock();
    if (!lock.locked()) {
        LOG_ERROR << "set_publisher failed, write lock failed";
        return false;
    }

    // 多发布者允许共用Topic，此处仅保留最近发布者信息用于诊断。
    header_->publisher_id = publisher_id;
    size_t name_len = std::min(publisher_name.length(), sizeof(header_->publisher_name) - 1);
    std::strncpy(header_->publisher_name, publisher_name.c_str(), name_len);
    header_->publisher_name[name_len] = '\0';

    LOG_INFO << "set_publisher " << publisher_id << " " << publisher_name;
    return true;
}

void RingBuffer::remove_publisher() {
    header_->publisher_id = 0;
    header_->publisher_name[0] = '\0';
    LOG_INFO << "remove_publisher";
}

SubscriberState* RingBuffer::register_subscriber(
    uint64_t subscriber_id,
    const std::string& subscriber_name) {
    return register_subscriber_after_sequence(
        subscriber_id, subscriber_name, uint64_t{0});
}

SubscriberState* RingBuffer::register_subscriber(
    uint64_t subscriber_id,
    const std::string& subscriber_name,
    bool start_from_latest) {
    if (!start_from_latest) {
        return register_subscriber_after_sequence(
            subscriber_id, subscriber_name, uint64_t{0});
    }

    uint64_t start_after_sequence = 0;
    {
        // 保留旧 bool 接口的快照语义：先等待正在提交的写入完成，再捕获当前
        // 可见序列。快照后释放写锁，避免在后续注册时形成 write_mutex ->
        // 注册锁的持锁链；期间新提交的消息仍会由显式边界路径补读。
        auto snapshot_lock = acquire_write_lock();
        if (!snapshot_lock.locked()) {
            LOG_ERROR << "register_subscriber failed, latest snapshot write lock failed";
            return nullptr;
        }
        start_after_sequence = header_->current_sequence.load(std::memory_order_acquire);
    }

    return register_subscriber_after_sequence(
        subscriber_id, subscriber_name, start_after_sequence);
}

SubscriberState* RingBuffer::register_subscriber_after_sequence(
    uint64_t subscriber_id,
    const std::string& subscriber_name,
    uint64_t start_after_sequence) {
    // before_visible 在本 Topic 写锁内执行，注册/Topic API 若在该回调中重入会自锁。
    // 在获取注册锁前统一快速失败。
    if (Detail::before_visible_callback_active()) {
        LOG_ERROR << "register_subscriber rejected during before_visible callback";
        return nullptr;
    }

    RegistryGuard guard(registry_lock_);
    if (!guard.acquired()) {
        LOG_ERROR << "register_subscriber failed, registry lock acquire failed";
        return nullptr;
    }

    uint32_t count = registry_->count.load(std::memory_order_acquire);
    if (count > SubscriberRegistry::MAX_SUBSCRIBERS) {
        uint32_t repaired = 0;
        for (uint32_t i = 0; i < SubscriberRegistry::MAX_SUBSCRIBERS; ++i) {
            if (registry_->subscribers[i].subscriber_id != 0) ++repaired;
        }
        registry_->count.store(repaired, std::memory_order_release);
        count = repaired;
        LOG_WARN << "register_subscriber repaired registry count to " << count;
    }

    SubscriberState* id_match = nullptr;
    uint32_t free_index = SubscriberRegistry::MAX_SUBSCRIBERS;
    uint32_t stale_index = SubscriberRegistry::MAX_SUBSCRIBERS;
    const uint64_t owner_pid = current_process_id();
    for (uint32_t i = 0; i < SubscriberRegistry::MAX_SUBSCRIBERS; ++i) {
        auto& s = registry_->subscribers[i];
        if (s.subscriber_id != 0 && s.owner_pid != owner_pid &&
            stale_index == SubscriberRegistry::MAX_SUBSCRIBERS &&
            process_is_definitely_dead(s.owner_pid)) {
            stale_index = i;
            continue;
        }
        if (s.subscriber_id == subscriber_id && s.owner_pid == owner_pid) {
            id_match = &s;
            break;
        }
        if (free_index == SubscriberRegistry::MAX_SUBSCRIBERS && s.subscriber_id == 0) {
            free_index = i;
        }
    }

    // 起点由 Gateway 扫描时显式捕获，数值边界注册阶段不获取 Topic 写锁。只考虑
    // current_sequence 快照内已经正式可见的消息；before_visible 中已经写好消息头但
    // 尚未推进 current_sequence 的消息不属于本次扫描，稍后会作为新消息被读取。
    const uint64_t visible_sequence =
        header_->current_sequence.load(std::memory_order_acquire);
    const uint64_t head = header_->write_pos.load(std::memory_order_acquire);
    uint64_t initial_sequence = std::max(start_after_sequence, visible_sequence);
    uint64_t initial_read_pos = head;

    if (start_after_sequence < visible_sequence) {
        // 补读仍保留的消息：从其中序列号最小的一条开始。这里不在注册锁内计算
        // checksum，首次读取会校验并跳过损坏或已被覆盖的消息。
        Candidate earliest;
        if (scan(start_after_sequence, visible_sequence, head, 0, false, false, 0, earliest)) {
            // sequence 严格大于 start_after_sequence，因此减一不会下溢。
            initial_sequence = earliest.sequence - 1U;
            initial_read_pos = earliest.position;
        }
    }

    auto initialize_read_state = [&](SubscriberState& state) {
        state.read_pos.store(initial_read_pos, std::memory_order_release);
        state.timestamp.store(0, std::memory_order_release);
        state.skipped_messages.store(0, std::memory_order_release);
        state.last_read_sequence.store(initial_sequence, std::memory_order_release);
    };

    auto update_subscriber_name = [&](SubscriberState& state) {
        const size_t name_len =
            std::min(subscriber_name.length(), sizeof(state.subscriber_name) - 1);
        std::strncpy(state.subscriber_name, subscriber_name.c_str(), name_len);
        state.subscriber_name[name_len] = '\0';
    };

    if (id_match) {
        // 保留旧接口的幂等返回行为，但每次成功注册都必须兑现本次请求的起点。
        update_subscriber_name(*id_match);
        initialize_read_state(*id_match);
        LOG_DEBUG << "register_subscriber " << subscriber_id << " " << subscriber_name
                  << " start_sequence=" << initial_sequence << " (id reused)";
        return id_match;
    }

    const uint32_t target_index =
        stale_index != SubscriberRegistry::MAX_SUBSCRIBERS ? stale_index : free_index;
    if (target_index == SubscriberRegistry::MAX_SUBSCRIBERS) {
        LOG_ERROR << "register_subscriber failed, no free subscriber slot";
        return nullptr;
    }

    SubscriberState& new_sub = registry_->subscribers[target_index];
    if (stale_index != SubscriberRegistry::MAX_SUBSCRIBERS) {
        LOG_WARN << "register_subscriber reclaiming exited owner pid=" << new_sub.owner_pid
                 << " subscriber_id=" << new_sub.subscriber_id;
        clear_subscriber_state(new_sub);
    }
    // subscriber_id 最后写入：中途退出时该槽要么仍空闲，要么带着已退出的
    // owner_pid，下一次注册会把它当作陈旧槽回收。
    new_sub.owner_pid = owner_pid;
    update_subscriber_name(new_sub);
    initialize_read_state(new_sub);
    std::atomic_thread_fence(std::memory_order_release);
    new_sub.subscriber_id = subscriber_id;

    uint32_t active = 0;
    for (uint32_t i = 0; i < SubscriberRegistry::MAX_SUBSCRIBERS; ++i) {
        if (registry_->subscribers[i].subscriber_id != 0) ++active;
    }
    registry_->count.store(active, std::memory_order_release);

    LOG_DEBUG << "register_subscriber " << subscriber_id << " " << subscriber_name
              << " start_sequence=" << initial_sequence;
    return &registry_->subscribers[target_index];
}

void RingBuffer::unregister_subscriber(SubscriberState* subscriber) {
    if (Detail::before_visible_callback_active()) {
        LOG_ERROR << "unregister_subscriber rejected during before_visible callback";
        return;
    }
    RegistryGuard guard(registry_lock_);
    if (!guard.acquired()) {
        LOG_ERROR << "unregister_subscriber failed, registry lock acquire failed";
        return;
    }

    if (subscriber == nullptr) {
        LOG_ERROR << "unregister_subscriber failed, subscriber is nullptr";
        return;
    }

    // 不同进程允许使用相同的实体 ID，因此不能仅按 subscriber_id 查找。
    // subscriber 应直接指向本 RingBuffer 的共享注册槽；先按地址精确定位，再校验
    // owner_pid，避免 fork 后的子进程或错误调用清掉其他活进程的槽。
    SubscriberState* registered_subscriber = nullptr;
    for (uint32_t i = 0; i < SubscriberRegistry::MAX_SUBSCRIBERS; ++i) {
        if (&registry_->subscribers[i] == subscriber) {
            registered_subscriber = &registry_->subscribers[i];
            break;
        }
    }

    if (registered_subscriber == nullptr) {
        LOG_WARN << "unregister_subscriber ignored pointer outside subscriber registry";
        return;
    }

    const uint64_t subscriber_id = registered_subscriber->subscriber_id;
    if (subscriber_id == 0) {
        LOG_WARN << "unregister_subscriber ignored empty subscriber slot";
        return;
    }

    const uint64_t owner_pid = current_process_id();
    if (registered_subscriber->owner_pid != owner_pid) {
        LOG_WARN << "unregister_subscriber ignored foreign owner pid="
                 << registered_subscriber->owner_pid
                 << " current_pid=" << owner_pid
                 << " subscriber_id=" << subscriber_id;
        return;
    }

    LOG_INFO << "unregister_subscriber " << subscriber_id << " "
             << registered_subscriber->subscriber_name;
    clear_subscriber_state(*registered_subscriber);

    uint32_t active = 0;
    for (uint32_t i = 0; i < SubscriberRegistry::MAX_SUBSCRIBERS; ++i) {
        if (registry_->subscribers[i].subscriber_id != 0) ++active;
    }
    registry_->count.store(active, std::memory_order_release);
}

bool RingBuffer::wait_for_message(SubscriberState* subscriber, uint32_t timeout_ms) {
    return wait_for_message_result(subscriber, timeout_ms) == WaitResult::MessageAvailable;
}

RingBuffer::WaitResult RingBuffer::wait_for_message_result(SubscriberState* subscriber,
                                                           uint32_t timeout_ms) {
    if (Detail::before_visible_callback_active()) {
        LOG_ERROR << "wait_for_message rejected during before_visible callback";
        return WaitResult::Error;
    }
    if (subscriber == nullptr) {
        LOG_ERROR << "wait_for_message failed, subscriber is nullptr";
        return WaitResult::Error;
    }

    auto has_message = [&]() {
        const uint64_t last_read_sequence =
            subscriber->last_read_sequence.load(std::memory_order_acquire);
        const uint64_t current_seq = header_->current_sequence.load(std::memory_order_acquire);
        return current_seq > last_read_sequence;
    };

    if (has_message()) {
        return WaitResult::MessageAvailable;
    }

    // 截止时间只计算一次，虚假唤醒不会把等待时间拉长。
    const timespec deadline = Sync::monotonic_deadline(timeout_ms);
    auto& notify_word = sync_->notify_word;  // 用法见 RingSyncState
    for (;;) {
        uint32_t word = notify_word.load(std::memory_order_acquire);
        if (has_message()) {
            return WaitResult::MessageAvailable;
        }
        if ((word & RingSyncState::WAITING) == 0) {
            if (!notify_word.compare_exchange_strong(word, word | RingSyncState::WAITING, std::memory_order_acq_rel,
                                                     std::memory_order_relaxed)) {
                continue;
            }
            word |= RingSyncState::WAITING;
        }
        const int error = Sync::futex_wait(notify_word, word, timeout_ms == 0 ? nullptr : &deadline);
        if (error == ETIMEDOUT) {
            return has_message() ? WaitResult::MessageAvailable : WaitResult::Timeout;
        }
        if (error != 0 && error != EAGAIN && error != EINTR) {
            LOG_ERROR << "futex wait failed: " << strerror(error);
            return WaitResult::Error;
        }
    }
}

bool RingBuffer::empty() const {
    return header_->current_sequence.load(std::memory_order_acquire) == 0;
}

bool RingBuffer::full() const {
    // 缓冲区可以被覆盖，所以永远不会满
    return false;
}

size_t RingBuffer::available_space() const {
    // 总是有空间可写（通过覆盖实现）
    return capacity_;
}

size_t RingBuffer::available_data() const {
    return header_->current_sequence.load(std::memory_order_acquire);
}

RingBuffer::Statistics RingBuffer::get_statistics() const {
    Statistics stats;
    stats.current_sequence = header_->current_sequence.load(std::memory_order_acquire);
    stats.total_messages = stats.current_sequence;
    const uint32_t notify_word = sync_->notify_word.load(std::memory_order_acquire);
    stats.notify_generation = notify_word / RingSyncState::GENERATION;
    stats.waiting_subscribers = (notify_word & RingSyncState::WAITING) != 0 ? 1 : 0;
    
    // 计算可用空间（write_pos 是绝对偏移，环内位置需取模）
    const uint64_t write_pos = header_->write_pos.load(std::memory_order_acquire);
    stats.available_space = capacity_ - static_cast<size_t>(write_pos % capacity_);
    
    stats.active_subscribers = 0;
    stats.subscribers.clear();
    for (uint32_t i = 0; i < SubscriberRegistry::MAX_SUBSCRIBERS; ++i) {
        if (registry_->subscribers[i].subscriber_id != 0) {
            ++stats.active_subscribers;
            stats.subscribers.push_back({
                registry_->subscribers[i].subscriber_id,
                registry_->subscribers[i].subscriber_name});
        }
    }
    
    return stats;
}

// 私有方法实现
bool RingBuffer::can_write(size_t message_size) const {
    if (message_size > capacity_) {
        return false;
    } else {
        return true;
    }
}

SubscriberState* RingBuffer::find_subscriber(uint64_t subscriber_id) const {
    uint32_t count = registry_->count.load(std::memory_order_acquire);
    for (uint32_t i = 0; i < count; ++i) {
        if (registry_->subscribers[i].subscriber_id == subscriber_id) {
            return &registry_->subscribers[i];
        }
    }
    return nullptr;
}

Message* RingBuffer::read_message_at(size_t pos) const {
    if (pos >= capacity_ || capacity_ - pos < sizeof(MessageHeader)) {
        return nullptr;
    }
    
    return reinterpret_cast<Message*>(data_ + pos);
}

bool RingBuffer::validate_message(const Message* message) const {
    if (message == nullptr) {
        return false;
    }

    const auto data_begin = reinterpret_cast<uintptr_t>(data_);
    const auto message_begin = reinterpret_cast<uintptr_t>(message);
    if (message_begin < data_begin) {
        return false;
    }

    const size_t pos = static_cast<size_t>(message_begin - data_begin);
    if (pos >= capacity_ || capacity_ - pos < sizeof(MessageHeader)) {
        return false;
    }

    const size_t remaining_payload = capacity_ - pos - sizeof(MessageHeader);
    if (!message->header.is_valid() ||
        message->header.data_size > remaining_payload) {
        return false;
    }

    return message->is_valid(enable_checksum_);
}

bool RingBuffer::find_next_valid_message(size_t start_pos, size_t& out_pos) const {
    for (size_t i = 0; i < capacity_; i += ALIGNMENT) {
        size_t pos = (start_pos + i) % capacity_;
        Message* msg = read_message_at(pos);
        
        if (msg != nullptr && validate_message(msg)) {
            out_pos = pos;
            return true;
        }
    }
    
    LOG_DEBUG << "find_next_valid_message failed, no valid message found";
    return false;
}

void RingBuffer::notify_subscribers() {
    header_->notification_count.fetch_add(1, std::memory_order_acq_rel);

    constexpr uint32_t flags = RingSyncState::WAITING | RingSyncState::WAKING;
    auto& notify_word = sync_->notify_word;
    uint32_t word = notify_word.load(std::memory_order_relaxed);
    uint32_t next = 0;
    do {
        next = (word & ~flags) + RingSyncState::GENERATION + ((word & flags) != 0 ? RingSyncState::WAKING : 0);
    } while (!notify_word.compare_exchange_weak(word, next, std::memory_order_acq_rel, std::memory_order_relaxed));
    if ((word & flags) != 0) {
        Sync::futex_wake_all(notify_word);
        notify_word.fetch_and(~RingSyncState::WAKING, std::memory_order_acq_rel);
    }
}

size_t RingBuffer::calculate_message_total_size(size_t data_size) {
    // 检查溢出：data_size 是否超过 capacity_ 减去消息头大小
    if (data_size > capacity_ - sizeof(MessageHeader)) {
        return 0;  // 溢出：请求大小超过缓冲区容量
    }

    size_t total = Message::total_size(data_size);

    // 检查溢出：加法是否溢出
    size_t align_mask = ALIGNMENT - 1;
    if (total > SIZE_MAX - align_mask) {
        return 0;  // 溢出：对齐操作将溢出
    }

    // 对齐到ALIGNMENT边界
    size_t aligned = (total + align_mask) & ~align_mask;

    // 再次检查对齐后的值（保险检查）
    if (aligned < total) {
        return 0;  // 溢出：对齐后值回绕
    }

    return aligned;
}

bool RingBuffer::is_checksum_enabled() const {
    return enable_checksum_;
}

void RingBuffer::publish_reservation(uint64_t end) {
    // 只在写锁内调用。先让读取者看到新的预留末端，再写入任何会覆盖旧消息的字节；
    // 与 still_intact() 中的 acquire fence 配对。
    if (end > header_->reserve_head.load(std::memory_order_relaxed)) {
        header_->reserve_head.store(end, std::memory_order_relaxed);
    }
    std::atomic_thread_fence(std::memory_order_release);
}

// 写槽预留（零拷贝支持）
RingBuffer::ReserveToken RingBuffer::reserve(size_t max_size, size_t alignment) {
    ReserveToken token;
    if (Detail::before_visible_callback_active()) {
        LOG_ERROR << "reserve rejected during before_visible callback";
        return token;
    }
    if (alignment < ALIGNMENT || (alignment & (alignment - 1)) != 0) {
        LOG_ERROR << "reserve failed, alignment must be a power of two >= " << ALIGNMENT;
        return token;
    }
    if (max_size > max_message_payload || capacity_ < sizeof(MessageHeader) ||
        max_size > capacity_ - sizeof(MessageHeader)) {
        LOG_ERROR << "reserve failed, requested size too large";
        return token; // invalid
    }

    const uint64_t head = header_->write_pos.load(std::memory_order_acquire);
    const size_t ring_pos = static_cast<size_t>(head % capacity_);
    size_t pos = (ring_pos + alignment - 1) & ~(alignment - 1);
    uint64_t offset = head + (pos - ring_pos);

    // 环尾放不下整条消息时从下一圈起点写；跳过的尾部空间不会被写入。
    if (pos >= capacity_ || capacity_ - pos < sizeof(MessageHeader) ||
        capacity_ - pos - sizeof(MessageHeader) < max_size) {
        pos = 0;
        offset = head - ring_pos + capacity_;
    }

    // 覆盖旧数据之前先发布预留末端。
    publish_reservation(message_end(offset, static_cast<uint32_t>(max_size)));

    Message* msg = reinterpret_cast<Message*>(data_ + pos);
    // 在填充期间设置为不可见
    msg->header.magic = 0;
    msg->header.data_size = 0;

    token.pos = pos;
    token.offset = offset;
    // 只能写入请求的大小：超出部分不在已发布的预留范围内，读取者无法察觉覆盖。
    token.capacity = max_size;
    token.msg = msg;
    token.valid = true;
    return token;
}

// 提交写槽（更新头并通知订阅者）
bool RingBuffer::commit(const ReserveToken& token, size_t used, uint32_t topic_id) {
    return commit(token, used, topic_id, nullptr);
}

bool RingBuffer::commit(const ReserveToken& token,
                         size_t used,
                         uint32_t topic_id,
                         uint64_t* out_sequence) {
    return commit_impl(token, used, topic_id, out_sequence, {});
}

bool RingBuffer::commit_impl(
    const ReserveToken& token,
    size_t used,
    uint32_t topic_id,
    uint64_t* out_sequence,
    const std::function<void(uint64_t)>& before_visible) {
    if (out_sequence != nullptr) {
        *out_sequence = 0;
    }
    if (Detail::before_visible_callback_active()) {
        LOG_ERROR << "commit rejected during before_visible callback";
        return false;
    }
    if (!token.valid || token.msg == nullptr) {
        LOG_ERROR << "commit failed, invalid token";
        return false;
    }
    if (used > token.capacity) {
        LOG_ERROR << "commit failed, used > capacity";
        return false;
    }

    Message* buffer_msg = token.msg;

    // 先保证载荷写入对其他线程可见
    std::atomic_thread_fence(std::memory_order_release);

    // 填充消息头（先写头，后发布序列号）；update() 同时按 checksum 设置写入魔数
    uint64_t seq = header_->current_sequence.load(std::memory_order_acquire) + 1;
    buffer_msg->header.topic_id = topic_id;
    buffer_msg->header.sequence = seq;
    buffer_msg->header.data_size = static_cast<uint32_t>(used);
    buffer_msg->header.position = token.offset;
    buffer_msg->update(enable_checksum_);

    const uint64_t new_write_pos = message_end(token.offset, static_cast<uint32_t>(used));

    // 必须严格早于current_sequence.store：observer既可能等待通知，也可能主动轮询。
    if (before_visible) {
        try {
            Detail::BeforeVisibleCallbackScope callback_scope;
            before_visible(seq);
        } catch (const std::exception& e) {
            buffer_msg->header.magic = 0;
            buffer_msg->header.data_size = 0;
            LOG_ERROR << "commit before_visible callback failed: " << e.what();
            return false;
        } catch (...) {
            buffer_msg->header.magic = 0;
            buffer_msg->header.data_size = 0;
            LOG_ERROR << "commit before_visible callback failed with unknown exception";
            return false;
        }
    }

    // 更新环形缓冲区头部。写入位置和最新消息位置先于序列号发布：读取者看到
    // current_sequence 后，读到的 write_pos 一定覆盖这条消息。
    std::atomic_thread_fence(std::memory_order_release);
    header_->write_pos.store(new_write_pos, std::memory_order_release);
    header_->latest_position.store(token.offset, std::memory_order_release);
    header_->current_sequence.store(seq, std::memory_order_release);
    header_->timestamp.store(buffer_msg->header.timestamp, std::memory_order_release);
    notify_subscribers();

    if (out_sequence != nullptr) {
        *out_sequence = seq;
    }

    LOG_DEBUG << "commit message seq " << seq << " size " << used;
    return true;
}

// 新增：放弃写槽（不推进写指针）
void RingBuffer::abort(const ReserveToken& token) {
    if (Detail::before_visible_callback_active()) {
        LOG_ERROR << "abort rejected during before_visible callback";
        return;
    }
    if (!token.valid || token.msg == nullptr) {
        return;
    }
    // 保持该区域不可见，供后续写操作覆盖
    token.msg->header.magic = 0;
    token.msg->header.data_size = 0;
}

} // namespace DDS
} // namespace MB_DDF
