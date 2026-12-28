/**
 * @file mbddf_topic.h
 * @brief MB_DDF 上层 Topic 框架（docs/mbddf-topic-framework.md，V4.1）的源码库：整个库就是这一个头文件。
 * @version 1.1.0
 *
 * 用法：把本文件放进工程，包含它，链接 MB_DDF。需要 C++17。
 *
 *   状态 Topic（通常一个写入者，任意多个读取者）
 *     bus::StateWriter<DeviceState> device("local://device1/state", 5);   // 5 是本程序的发送方编号
 *     device->slow.mode = 2;                  // 直接改镜像
 *     device.publish();                       // 库自己找出改了哪些地方，决定发全量还是增量
 *
 *     bus::StateReader<DeviceState> device("local://device1/state");
 *     if (const DeviceState* s = device.read()) { ... }   // 有可用的数据才返回指针，否则返回 nullptr
 *
 *   主备：两个写入者用不同的编号向同一个状态 Topic 发送，用哪一个由读取者决定
 *     bus::MultiStateReader<DeviceState> device("local://device1/state", {5, 6});
 *     device.read();                                       // 每个周期调用一次
 *     const DeviceState* s = device.get(5, 300);           // 主：副本可用，而且 300 ms 之内发过报文
 *     if (s == nullptr) s = device.get(6, 300);            // 否则用备；也没有时仍是 nullptr
 *
 *   事件 Topic（任意多个发送方和读取者）
 *     bus::EventWriter events("local://device1/event", 5);
 *     events.send(0x0100, bus::Level::Error, fault);      // fault 是任意一个可按字节复制的结构体
 *     events.text(bus::Level::Info, "calibration done");
 *
 *     bus::EventReader events("local://device1/event");
 *     bus::Event event;
 *     while (events.next(event)) { ... }
 *
 * 约定：
 *   - 一个对象只在一个线程里使用。读写报文时不分配内存，可以在实时线程里调用。
 *   - 同一个 Topic 上的每个写入者对象（StateWriter、EventWriter）各用一个发送方编号，不能重复：每个对象各自计数。
 *   - 构造失败（Topic 名称不合规、MB_DDF 不可用等）不抛异常：ok() 返回 false，原因写进 MB_DDF 的日志，
 *     此后写入者的 publish() 返回 false，读取者的 read() 返回 nullptr。
 */
#pragma once

#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace bus {

// =====================================================================================================================
// 1 报文定义：与《MB_DDF 上层 Topic 框架设计》2.1、5.2 的代码块相同
// =====================================================================================================================

constexpr uint16_t MAGIC = 0x424D;   // 报文的前两个字节依次是 'M'、'B'
constexpr uint8_t VERSION = 1;       // 业务头版本

constexpr uint8_t KIND_STATE = 1;
constexpr uint8_t KIND_EVENT = 2;

constexpr uint8_t FLAG_FULL = 0x01;  // 状态：本条携带完整镜像
constexpr uint8_t FLAG_TEXT = 0x02;  // 事件：消息体是一行文本

struct Header {
    uint16_t magic;     // MAGIC
    uint8_t version;    // VERSION
    uint8_t kind;       // KIND_*
    uint8_t flags;      // FLAG_*，未定义的位为 0
    uint8_t source;     // 发送方编号
    uint8_t reserved;   // 0
    uint8_t schema;     // 消息体格式版本
    uint32_t seq;       // 发送方在本 Topic 上的报文计数
    uint16_t a;         // 状态：镜像总长；事件：事件号
    uint16_t b;         // 状态：区段个数；事件：级别
};
static_assert(sizeof(Header) == 16 && alignof(Header) == 4, "业务头必须是 16 字节");

/// 状态镜像里的一个区段 [offset, offset + len)。增量报文里每个区段的数据前面都有这 4 个字节。
struct Range {
    uint16_t offset;
    uint16_t len;
};
static_assert(sizeof(Range) == 4, "区段头必须是 4 字节");

/// 状态镜像开头的 8 字节。
struct ImageHead {
    uint32_t cycle;      // 镜像内容每改变一次加 1
    uint16_t status;     // 位 0：内容可用（IMAGE_OK）；其余位由项目定义
    uint16_t reserved;   // 0
};
static_assert(sizeof(ImageHead) == 8, "镜像头必须是 8 字节");

constexpr uint16_t IMAGE_OK = 0x0001;

// =====================================================================================================================
// 2 限值和选项
// =====================================================================================================================

constexpr char LIBRARY_VERSION[] = "1.1.0";                 // 本库的版本（业务头的版本是上面的 VERSION）

constexpr size_t MAX_BODY = 4096;                           // 状态镜像、事件消息体的上限（字节）
constexpr size_t MAX_TEXT = 240;                            // 文本事件的上限（字节）
constexpr size_t MAX_MESSAGE = sizeof(Header) + MAX_BODY;   // 一条报文的上限，也是读取缓冲区的长度

/// 事件的级别。
enum class Level : uint16_t { Info = 1, Warning = 2, Error = 3, Critical = 4 };

/// 状态写入者的选项。默认值就是框架的默认值，一般不用改。
struct WriterOptions {
    bool partial = true;                  ///< false：每次 publish() 都发全量（“只发全量”的 Topic）
    uint32_t full_every_messages = 100;   ///< 每多少条报文至少有一条全量；0 表示不按条数
    uint32_t full_every_ms = 1000;        ///< 每多少毫秒至少有一条全量；0 表示不按时间
};

/// 事件读取者从哪里开始读。
enum class EventStart {
    New,      ///< 只读创建之后的新事件：根据事件采取动作的程序用它（默认）
    History   ///< 先把 Topic 里还保留的旧事件读出来：只做记录的程序用它
};

// =====================================================================================================================
// 内部实现。应用不直接使用。
// =====================================================================================================================
namespace detail {

using Clock = std::chrono::steady_clock;

inline uint32_t ms_since(Clock::time_point since) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - since).count();
    return ms <= 0 ? 0U : (ms > 0xFFFFFFFFLL ? 0xFFFFFFFFU : static_cast<uint32_t>(ms));
}

/// 等待时间换成 MB_DDF 的微秒数：至少 1 ms（MB_DDF 把 0 当作无限等待），至多约 71 分钟。
inline uint32_t wait_us(uint32_t timeout_ms) {
    return timeout_ms == 0 ? 1000U : (timeout_ms > 4294967U ? 4294967000U : timeout_ms * 1000U);
}

/// 同一类日志一秒内最多写一次：日志只在状态变化时写，不能每个周期都写。
class Throttle {
public:
    bool pass() {
        const Clock::time_point now = Clock::now();
        if (armed_ && now - last_ < std::chrono::seconds(1)) {
            return false;
        }
        armed_ = true;
        last_ = now;
        return true;
    }

private:
    Clock::time_point last_{};
    bool armed_ = false;
};

/// 框架 1.4 的命名规则：<域>://<路径>，只用小写字母、数字、下划线，路径里可以用 '/' 分段，总长不超过 63 字节。
inline bool topic_name_ok(std::string_view name) {
    const auto plain = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; };
    const size_t separator = name.find("://");
    if (name.size() > 63 || separator == std::string_view::npos || separator == 0) {
        return false;
    }
    for (size_t i = 0; i < separator; ++i) {
        if (!plain(name[i])) {
            return false;
        }
    }
    const std::string_view path = name.substr(separator + 3);
    if (path.empty() || path.front() == '/' || path.back() == '/') {
        return false;
    }
    for (size_t i = 0; i < path.size(); ++i) {
        if (path[i] == '/' ? path[i - 1] == '/' : !plain(path[i])) {
            return false;
        }
    }
    return true;
}

/// 构造时的共同检查。通过时返回 true。
inline bool check_endpoint(const char* what, const std::string& topic, unsigned source) {
    if (!topic_name_ok(topic)) {
        LOG_ERROR << "bus: " << what << ": invalid topic name \"" << topic
                  << "\" (expected domain://path of a-z, 0-9, _ and /, at most 63 bytes)";
        return false;
    }
    if (source > 254) {
        LOG_ERROR << "bus: " << what << " " << topic << ": source " << source << " is reserved (use 1..254)";
        return false;
    }
    return true;
}

inline void put_header(uint8_t* out, uint8_t kind, uint8_t flags, uint8_t source, uint8_t schema, uint32_t seq,
                       uint16_t a, uint16_t b) {
    const Header header{MAGIC, VERSION, kind, flags, source, 0, schema, seq, a, b};
    std::memcpy(out, &header, sizeof header);
}

/// 一条报文在 MB_DDF 环形缓冲区里占用的字节数（框架 3.6）。
inline size_t ring_frame(size_t message) {
    return (sizeof(MB_DDF::DDS::MessageHeader) + message + 7) / 8 * 8;
}

// ---- 状态报文的编码（框架 3.2、3.3） --------------------------------------------------------------------------------

struct WriterState {
    uint32_t seq = 0;             ///< 下一条报文的计数（W3）
    uint32_t since_full = 0;      ///< 上一条全量之后已经发了多少条
    bool full_requested = true;   ///< 下一条必须是全量：首条报文（W1）、发布失败之后（W4）
};

constexpr size_t NOT_SHORTER = static_cast<size_t>(-1);

/// 全量：业务头后面就是镜像。sent 记下“读取者此刻应有的镜像”。
inline size_t encode_full(const uint8_t* image, uint8_t* sent, size_t total, uint8_t source, uint8_t schema,
                          WriterState& state, uint8_t* out) {
    put_header(out, KIND_STATE, FLAG_FULL, source, schema, state.seq++, static_cast<uint16_t>(total), 0);
    std::memcpy(out + sizeof(Header), image, total);
    std::memcpy(sent, image, total);
    state.since_full = 0;
    state.full_requested = false;
    return sizeof(Header) + total;
}

/// 增量：把 image 与 sent 按 8 字节一组比较，不同的连续几组合成一个区段。按自然对齐排布的结构体里，任何字段都不会
/// 跨过 8 字节的边界，所以区段总是落在字段边界上；一次调用里的全部变化在同一条报文里（W6）。
/// 返回报文长度；没有变化时返回 0；不比全量短时返回 NOT_SHORTER（W5），这两种情况下状态不变。
inline size_t encode_partial(const uint8_t* image, uint8_t* sent, size_t total, uint8_t source, uint8_t schema,
                             WriterState& state, uint8_t* out) {
    const size_t limit = sizeof(Header) + total;
    size_t pos = sizeof(Header);
    uint16_t count = 0;
    size_t begin = 0;
    while (begin < total) {
        const size_t step = std::min<size_t>(8, total - begin);
        if (std::memcmp(image + begin, sent + begin, step) == 0) {
            begin += step;
            continue;
        }
        size_t end = begin + step;
        while (end < total) {
            const size_t next = std::min<size_t>(8, total - end);
            if (std::memcmp(image + end, sent + end, next) == 0) {
                break;
            }
            end += next;
        }
        const Range range{static_cast<uint16_t>(begin), static_cast<uint16_t>(end - begin)};
        if (pos + sizeof range + range.len >= limit) {
            return NOT_SHORTER;
        }
        std::memcpy(out + pos, &range, sizeof range);
        std::memcpy(out + pos + sizeof range, image + begin, range.len);
        pos += sizeof range + range.len;
        ++count;
        begin = end;
    }
    if (count == 0) {
        return 0;
    }
    put_header(out, KIND_STATE, 0, source, schema, state.seq++, static_cast<uint16_t>(total), count);
    std::memcpy(sent, image, total);
    ++state.since_full;
    return pos;
}

// ---- 状态报文的解码（框架 2.4、3.4、3.7） ---------------------------------------------------------------------------

enum class Taken : uint8_t {
    Full,          ///< 采用了一条全量
    Partial,       ///< 采用了一条增量或“无变化”
    Rejected,      ///< 没有通过检查
    WithoutFull,   ///< 还没有全量时收到的增量
    Gap            ///< 计数不连续，或写入者换了
};

struct ReaderState {
    uint32_t expect = 0;   ///< 期望的下一个计数
    uint8_t source = 0;    ///< 所采用的全量的发送方
    bool valid = false;    ///< 副本是否有效
};

/// 逐个区段检查；image 不为空时同时写入副本（只写副本认识的前 image_size 字节）。
inline bool walk_ranges(const uint8_t* bytes, size_t size, size_t count, size_t total, uint8_t* image,
                        size_t image_size) {
    size_t pos = sizeof(Header);
    for (size_t i = 0; i < count; ++i) {
        Range range;
        if (size - pos < sizeof range) {
            return false;
        }
        std::memcpy(&range, bytes + pos, sizeof range);
        pos += sizeof range;
        if (range.len == 0 || size_t{range.offset} + range.len > total || range.len > size - pos) {
            return false;
        }
        if (image != nullptr && range.offset < image_size) {
            std::memcpy(image + range.offset, bytes + pos, std::min<size_t>(range.len, image_size - range.offset));
        }
        pos += range.len;
    }
    return pos == size;
}

/// 处理从状态 Topic 读到的一条报文。没有被采用时副本变为无效。
inline Taken decode_state(const uint8_t* bytes, size_t size, uint8_t schema, uint8_t* image, size_t image_size,
                          ReaderState& state) {
    const auto fail = [&state](Taken why) {
        state.valid = false;
        return why;
    };
    Header header;
    if (size < sizeof header) {
        return fail(Taken::Rejected);
    }
    std::memcpy(&header, bytes, sizeof header);
    const size_t total = header.a;
    if (header.magic != MAGIC || header.version != VERSION || header.kind != KIND_STATE ||
        (header.flags & ~FLAG_FULL) != 0 || header.schema != schema || total < image_size || total > MAX_BODY ||
        size > sizeof header + total) {
        return fail(Taken::Rejected);
    }
    if ((header.flags & FLAG_FULL) != 0) {
        if (header.b != 0 || size != sizeof header + total) {
            return fail(Taken::Rejected);
        }
        std::memcpy(image, bytes + sizeof header, image_size);
        state.valid = true;
        state.source = header.source;
        state.expect = header.seq + 1;
        return Taken::Full;
    }
    if (!walk_ranges(bytes, size, header.b, total, nullptr, 0)) {   // 先全部检查，再全部写入
        return fail(Taken::Rejected);
    }
    if (!state.valid) {
        return Taken::WithoutFull;
    }
    if (header.source != state.source || header.seq != state.expect) {
        return fail(Taken::Gap);
    }
    walk_ranges(bytes, size, header.b, total, image, image_size);
    state.expect = header.seq + 1;
    return Taken::Partial;
}

// ---- 镜像类型 -------------------------------------------------------------------------------------------------------

/// 镜像的 schema：结构体里写了 static constexpr uint8_t SCHEMA = n; 就用 n，否则是 1。
template <typename Image, typename = void>
struct SchemaOf {
    static constexpr unsigned value = 1;
};
template <typename Image>
struct SchemaOf<Image, std::void_t<decltype(Image::SCHEMA)>> {
    static constexpr unsigned value = Image::SCHEMA;
};

/// 镜像是否带标准镜像头：有一个类型为 bus::ImageHead、名为 head 的成员。
template <typename Image, typename = void>
struct HasHead : std::false_type {};
template <typename Image>
struct HasHead<Image, std::void_t<decltype(std::declval<Image&>().head)>>
    : std::is_same<decltype(std::declval<Image&>().head), ImageHead> {};

/// 对镜像类型的要求。不满足时在这里给出编译错误。
template <typename Image>
struct ImageCheck {
    static_assert(std::is_trivially_copyable<Image>::value && std::is_standard_layout<Image>::value,
                  "状态镜像必须是可按字节复制的标准布局结构体：只含整数、浮点数和它们的定长数组");
    static_assert(sizeof(Image) <= MAX_BODY, "状态镜像不能超过 4096 字节");
    static_assert(alignof(Image) <= 8, "状态镜像不能使用超过 8 字节的对齐");
    static_assert(SchemaOf<Image>::value >= 1 && SchemaOf<Image>::value <= 255, "SCHEMA 的取值是 1 到 255");
    static constexpr bool ok = true;
};

/// 把镜像置为初始值：先全部清零（包括结构体里的填充字节），再按结构体自己的默认值初始化。
template <typename Image>
void reset_image(Image& image) {
    std::memset(static_cast<void*>(&image), 0, sizeof(Image));
    ::new (static_cast<void*>(&image)) Image{};
}

/// 按顺序取下一条报文，没有时返回 0。
/// 读取者落后太多、报文被环覆盖之后，或者刚订阅时，MB_DDF 1.2.1 及以前的 poll() 可能只跳过几条已被覆盖的报文就返回 0，后面其实还有没读的。
/// 这时它跳过的条数会增加：再取一次。emptied 不为空时，确实读空了才置为 true。
inline size_t next_message(MB_DDF::DDS::Subscriber& subscriber, uint8_t* message, bool* emptied = nullptr) {
    for (int i = 0; i < 16; ++i) {
        const uint64_t skipped = subscriber.skipped_messages();
        const size_t size = subscriber.poll(message, MAX_MESSAGE, false);   // 按顺序，不跳过
        if (size != 0) {
            return size;
        }
        if (subscriber.skipped_messages() == skipped) {
            if (emptied != nullptr) {
                *emptied = true;
            }
            return 0;
        }
    }
    return 0;
}

/// 一个写入者的镜像副本。从 Topic 读到的它的每一条报文都交给 take()。
template <typename Image>
struct StateCopy {
    StateCopy() { reset_image(image); }

    static constexpr uint8_t schema() { return static_cast<uint8_t>(SchemaOf<Image>::value); }

    /// 返回 true：这一条被采用，副本可用。返回 false：没有采用，副本不可用。
    bool take(const std::string& topic, const uint8_t* message, size_t size) {
        const bool was_valid = state.valid;
        const Taken taken = decode_state(message, size, schema(), reinterpret_cast<uint8_t*>(&image), sizeof(Image), state);
        switch (taken) {
            case Taken::Full:
                ++fulls;
                break;
            case Taken::Partial:
                ++partials;
                break;
            case Taken::Rejected:
                ++rejected;
                break;
            case Taken::WithoutFull:
                ++without_full;
                break;
            case Taken::Gap:
                ++gaps;
                break;
        }
        if (state.valid) {
            reported = false;
        } else if ((was_valid || (taken == Taken::Rejected && !reported)) && log.pass()) {
            reported = true;   // 同一种拒收只记一次，直到副本重新可用
            report(topic, taken, message, size);
        }
        return state.valid;
    }

    void report(const std::string& topic, Taken taken, const uint8_t* message, size_t size) const {
        Header header{};
        std::memcpy(&header, message, std::min(size, sizeof header));
        if (taken == Taken::Rejected) {
            LOG_WARN << "bus: state reader " << topic << ": message rejected (" << size << " bytes, source "
                     << unsigned{header.source} << ", kind " << unsigned{header.kind} << ", schema "
                     << unsigned{header.schema} << ", image " << header.a << " bytes; this reader: schema "
                     << unsigned{schema()} << ", image " << sizeof(Image) << " bytes); waiting for a whole image";
        } else {
            LOG_WARN << "bus: state reader " << topic << ": messages missing (source " << unsigned{header.source}
                     << ", seq " << header.seq << "); waiting for a whole image";
        }
    }

    Image image;
    ReaderState state;
    Throttle log;
    bool reported = false;
    uint64_t fulls = 0;
    uint64_t partials = 0;
    uint64_t rejected = 0;
    uint64_t gaps = 0;
    uint64_t without_full = 0;
};

/// 一次 read() 最多处理的报文条数：远大于环里能保留的条数。
constexpr size_t DRAIN_LIMIT = 65536;

inline std::shared_ptr<MB_DDF::DDS::Subscriber> open_reader(const std::string& topic, bool history) {
    auto& core = MB_DDF::DDS::DDSCore::instance();
    return history ? core.create_subscriber(topic) : core.create_reader_after_current_sequence(topic);
}

}  // namespace detail

// =====================================================================================================================
// 3 状态 Topic
// =====================================================================================================================

/**
 * 状态 Topic 的写入者：保存一份完整的镜像并发送它。
 *
 * 一个状态 Topic 通常只有一个写入者。主备时可以有多个：每个写入者用自己的发送方编号，发送自己的完整镜像，读取者用
 * MultiStateReader。几个模块各写一部分字段时不能共用一个 Topic：后发的整个镜像会盖掉别人的字段，要拆成几个 Topic。
 *
 * Image 是状态镜像的结构体类型：可按字节复制、不超过 4096 字节。结构体里可以写
 * static constexpr uint8_t SCHEMA = n; 指明布局版本（不写就是 1）。第一个成员是 bus::ImageHead head; 时，
 * head.cycle 由库维护：内容每改变一次加 1。
 */
template <typename Image>
class StateWriter {
    static_assert(detail::ImageCheck<Image>::ok, "");

public:
    /// @param topic  Topic 名称，如 "local://device1/state"
    /// @param source 本程序的发送方编号，1–254
    StateWriter(const std::string& topic, uint8_t source, const WriterOptions& options = WriterOptions())
        : topic_(topic), source_(source), options_(options) {
        detail::reset_image(image_);
        std::memset(sent_, 0, sizeof sent_);
        if (!detail::check_endpoint("state writer", topic_, source_)) {
            return;
        }
        publisher_ = MB_DDF::DDS::DDSCore::instance().create_publisher(topic_);
        if (!publisher_) {
            LOG_ERROR << "bus: state writer " << topic_ << ": MB_DDF could not open the topic";
            return;
        }
        last_full_ = detail::Clock::now();
        warn_if_interval_too_long();
    }

    StateWriter(const StateWriter&) = delete;
    StateWriter& operator=(const StateWriter&) = delete;

    /// Topic 是否已经打开。false 时 publish() 什么也不做并返回 false。
    bool ok() const { return publisher_ != nullptr; }

    /// 状态镜像。直接修改它，改完调用 publish()。构造后是结构体的默认值（没有写默认值的字段为 0）。
    Image& image() { return image_; }
    const Image& image() const { return image_; }
    Image* operator->() { return &image_; }
    Image& operator*() { return image_; }

    /**
     * 把镜像交给读取者。库比较镜像与上次发出的内容，只发改变了的部分；首次、到了全量间隔、或变化太多时发整个镜像。
     * 一次调用里的全部改动在同一条报文里，读取者不会看到只改了一半的镜像。没有改动时不发报文（到了按时间的全量间隔
     * 除外），所以每个周期调用一次即可。
     * @return 已交给 MB_DDF 或无需发送时为 true；MB_DDF 发布失败时为 false（下一次自动发全量）。
     */
    bool publish() {
        if (!ok()) {
            return false;
        }
        const auto* image = reinterpret_cast<const uint8_t*>(&image_);
        const bool changed = std::memcmp(image, sent_, sizeof(Image)) != 0;
        if (changed) {
            bump_cycle(image_);
        }
        bool full = state_.full_requested || !options_.partial ||
                    (options_.full_every_messages != 0 && state_.since_full + 1 >= options_.full_every_messages) ||
                    (options_.full_every_ms != 0 && detail::ms_since(last_full_) >= options_.full_every_ms);
        size_t size = 0;
        if (!full) {
            if (!changed) {
                ++unchanged_;
                return true;
            }
            size = detail::encode_partial(image, sent_, sizeof(Image), source_, schema(), state_, message_);
            full = size == detail::NOT_SHORTER;
        }
        if (full) {
            size = detail::encode_full(image, sent_, sizeof(Image), source_, schema(), state_, message_);
            last_full_ = detail::Clock::now();
        }
        if (publisher_->publish(message_, size)) {
            ++(full ? fulls_ : partials_);
            return true;
        }
        ++failures_;
        state_.full_requested = true;   // 这一条没有发出去，读取者会看到计数不连续：下一条直接发全量
        if (failure_log_.pass()) {
            LOG_WARN << "bus: state writer " << topic_ << ": publish failed (" << failures_ << " in all)";
        }
        return false;
    }

    /// 让下一次 publish() 发整个镜像。
    void request_full() { state_.full_requested = true; }

    uint64_t fulls() const { return fulls_; }           ///< 发出的全量条数
    uint64_t partials() const { return partials_; }     ///< 发出的增量条数
    uint64_t unchanged() const { return unchanged_; }   ///< 没有改动、因而没有发报文的 publish() 次数
    uint64_t failures() const { return failures_; }     ///< MB_DDF 发布失败的次数

private:
    static constexpr uint8_t schema() { return static_cast<uint8_t>(detail::SchemaOf<Image>::value); }

    /// 带标准镜像头的镜像：内容变了，cycle 就是上次发出的值加 1。
    template <typename T>
    void bump_cycle(T& image, std::enable_if_t<detail::HasHead<T>::value, int> = 0) {
        static_assert(offsetof(T, head) == 0, "bus::ImageHead head 必须是镜像的第一个成员");
        ImageHead sent;
        std::memcpy(&sent, sent_, sizeof sent);
        image.head.cycle = sent.cycle + 1;
    }
    template <typename T>
    void bump_cycle(T&, std::enable_if_t<!detail::HasHead<T>::value, int> = 0) {}

    /// 框架 3.6：一个全量周期的报文不应超过环数据容量的一半，否则晚启动的读取者可能要等下一条全量。
    /// 只算本写入者自己的报文：同一个 Topic 上还有别的写入者时，由项目按 3.6 合起来算。
    void warn_if_interval_too_long() const {
        const auto config = MB_DDF::DDS::DDSCore::instance().configuration();
        const size_t metadata = MB_DDF::DDS::RingBuffer::metadata_size_bytes();
        if (!config || options_.full_every_messages == 0 || config->default_topic_ring_size <= metadata) {
            return;
        }
        const size_t half = (config->default_topic_ring_size - metadata) / 2;
        const size_t worst = size_t{options_.full_every_messages} * detail::ring_frame(sizeof(Header) + sizeof(Image));
        if (worst > half) {
            LOG_WARN << "bus: state writer " << topic_ << ": " << options_.full_every_messages
                     << " messages between whole images may not fit into half of the topic ring (" << half
                     << " bytes); late readers may have to wait for the next whole image";
        }
    }

    std::string topic_;
    uint8_t source_;
    WriterOptions options_;
    std::shared_ptr<MB_DDF::DDS::Publisher> publisher_;
    detail::WriterState state_;
    detail::Clock::time_point last_full_{};
    detail::Throttle failure_log_;
    uint64_t fulls_ = 0;
    uint64_t partials_ = 0;
    uint64_t unchanged_ = 0;
    uint64_t failures_ = 0;
    Image image_;
    uint8_t sent_[sizeof(Image)];
    uint8_t message_[sizeof(Header) + sizeof(Image)];
};

/**
 * 状态 Topic 的读取者：保存镜像的一份副本，并知道这份副本能不能用。用于只有一个写入者的 Topic。
 *
 * Image 与写入者用同一个结构体定义。写入者的结构体在末尾增加了字段（SCHEMA 不变）时，旧的读取者照常工作。
 */
template <typename Image>
class StateReader {
    static_assert(detail::ImageCheck<Image>::ok, "");

public:
    explicit StateReader(const std::string& topic) : topic_(topic) {
        last_taken_ = detail::Clock::now();
        if (!detail::check_endpoint("state reader", topic_, 0)) {
            return;
        }
        subscriber_ = detail::open_reader(topic_, true);   // 先读 Topic 里保留的报文：其中有全量就立即可用
        if (!subscriber_) {
            LOG_ERROR << "bus: state reader " << topic_ << ": MB_DDF could not open the topic";
        }
    }

    StateReader(const StateReader&) = delete;
    StateReader& operator=(const StateReader&) = delete;

    /// Topic 是否已经打开。false 时 read() 始终返回 nullptr。
    bool ok() const { return subscriber_ != nullptr; }

    /**
     * 把已经到达的报文按顺序全部读完。副本可用时返回它，否则返回 nullptr：还没有收到完整的镜像，或者中间缺了报文，
     * 正在等写入者下一次发来整个镜像。每个周期调用一次；返回 nullptr 时不要使用旧数据做决定。
     */
    const Image* read() {
        changed_ = false;
        if (ok()) {
            for (size_t i = 0; i < detail::DRAIN_LIMIT; ++i) {
                const size_t size = detail::next_message(*subscriber_, message_);
                if (size == 0) {
                    break;
                }
                take(size);
            }
        }
        return usable();
    }

    /// 与 read() 相同，但没有新报文时最多等待 timeout_ms 毫秒（至少 1）。
    const Image* wait(uint32_t timeout_ms) {
        read();
        if (!changed_ && ok()) {
            const int32_t size = subscriber_->read_blocking(message_, sizeof message_, detail::wait_us(timeout_ms), false);
            if (size > 0) {
                take(static_cast<size_t>(size));
                const bool changed = changed_;
                read();
                changed_ = changed_ || changed;
            }
        }
        return usable();
    }

    /// 副本此刻是否可用（与最近一次 read() 的返回值是否为空相同）。
    bool valid() const { return copy_.state.valid; }

    /// 最近一次 read() / wait() 是否收到了新的报文。
    bool changed() const { return changed_; }

    /// 距离上一次收到可采用的报文已经过去多少毫秒（从未收到时从构造算起）。写入者按间隔重发全量，
    /// 所以这个值持续增长说明写入者已经停止。
    uint32_t silent_ms() const { return detail::ms_since(last_taken_); }

    /// 最近的副本，不论它当前是否可用。只用于显示和记录。
    const Image& last() const { return copy_.image; }

    uint64_t fulls() const { return copy_.fulls; }                 ///< 采用的全量条数
    uint64_t partials() const { return copy_.partials; }           ///< 采用的增量条数
    uint64_t rejected() const { return copy_.rejected; }           ///< 格式、版本或长度不符的报文条数
    uint64_t gaps() const { return copy_.gaps; }                   ///< 发现缺报文的次数
    uint64_t without_full() const { return copy_.without_full; }   ///< 等待全量期间略过的增量条数
    uint64_t source_changes() const { return source_changes_; }    ///< 副本换成另一个发送方的次数：持续增长说明有多个写入者

private:
    const Image* usable() const { return copy_.state.valid ? &copy_.image : nullptr; }

    void take(size_t size) {
        const bool had_image = copy_.fulls != 0;
        const uint8_t before = copy_.state.source;
        if (!copy_.take(topic_, message_, size)) {
            return;
        }
        changed_ = true;
        last_taken_ = detail::Clock::now();
        if (had_image && copy_.state.source != before) {
            ++source_changes_;
            if (log_.pass()) {
                LOG_WARN << "bus: state reader " << topic_ << ": the image now comes from source "
                         << unsigned{copy_.state.source} << ", before from " << unsigned{before}
                         << "; a topic with several writers needs bus::MultiStateReader";
            }
        }
    }

    std::string topic_;
    std::shared_ptr<MB_DDF::DDS::Subscriber> subscriber_;
    detail::StateCopy<Image> copy_;
    detail::Clock::time_point last_taken_{};
    detail::Throttle log_;
    bool changed_ = false;
    uint64_t source_changes_ = 0;
    uint8_t message_[MAX_MESSAGE];
};

/**
 * 有多个写入者的状态 Topic（主备）的读取者：为名单里的每个写入者各保存一份副本，互不影响。用哪一份由应用决定。
 *
 *     bus::MultiStateReader<DeviceState> device("local://device1/state", {5, 6});   // 5 主，6 备
 *     device.read();                                       // 每个周期调用一次，处理全部写入者的报文
 *     const DeviceState* s = device.get(5, 300);
 *     if (s == nullptr) s = device.get(6, 300);
 *
 * 写入者停止之后，它的副本仍然是完整的，只是不再更新。所以 get() 必须给出静默限值，超过这么久没有收到它的报文就返回
 * nullptr。限值要大于写入者的发送间隔加上 read() 的周期，建议不小于发送间隔的 3 倍。写入者在状态不变时只按
 * WriterOptions::full_every_ms（默认 1000 ms）发送：要更快发现它停止，把这个间隔改小。
 */
template <typename Image>
class MultiStateReader {
    static_assert(detail::ImageCheck<Image>::ok, "");

public:
    /// @param topic   Topic 名称
    /// @param sources 要读的写入者的发送方编号，不能重复。其他写入者的报文被忽略，只计数。
    MultiStateReader(const std::string& topic, const std::vector<int>& sources) : topic_(topic), slots_(sources.size()) {
        if (!detail::check_endpoint("state reader", topic_, 0)) {
            return;
        }
        for (size_t i = 0; i < sources.size(); ++i) {
            if (sources[i] < 0 || sources[i] > 254 || find(sources[i]) != nullptr) {
                LOG_ERROR << "bus: state reader " << topic_ << ": source " << sources[i]
                          << " is listed twice or is not allowed (use 1..254)";
                return;
            }
            slots_[i].source = sources[i];
        }
        if (slots_.empty()) {
            LOG_ERROR << "bus: state reader " << topic_ << ": the list of sources is empty";
            return;
        }
        subscriber_ = detail::open_reader(topic_, true);
        if (!subscriber_) {
            LOG_ERROR << "bus: state reader " << topic_ << ": MB_DDF could not open the topic";
        }
    }

    MultiStateReader(const MultiStateReader&) = delete;
    MultiStateReader& operator=(const MultiStateReader&) = delete;

    /// Topic 是否已经打开、名单是否合规。false 时 get() 始终返回 nullptr。
    bool ok() const { return subscriber_ != nullptr; }

    /// 把已经到达的报文按顺序全部读完，更新各个写入者的副本。每个周期调用一次。
    void read() {
        for (Slot& slot : slots_) {
            slot.changed = false;
        }
        drain();
    }

    /// 与 read() 相同，但没有新报文时最多等待 timeout_ms 毫秒（至少 1）。任何一个写入者的报文到达都会返回。
    void wait(uint32_t timeout_ms) {
        read();
        if (!ok() || std::any_of(slots_.begin(), slots_.end(), [](const Slot& slot) { return slot.changed; })) {
            return;
        }
        const int32_t size = subscriber_->read_blocking(message_, sizeof message_, detail::wait_us(timeout_ms), false);
        if (size > 0) {
            take(static_cast<size_t>(size));
            drain();
        }
    }

    /**
     * 写入者 source 的副本。副本可用，而且它在最近 max_silent_ms 毫秒之内确实发过报文时返回，否则返回 nullptr。
     * max_silent_ms 为 0xFFFFFFFF 表示不管它是否还在发送，只用于显示和记录。source 必须在名单里。
     */
    const Image* get(int source, uint32_t max_silent_ms) {
        const Slot* slot = find(source);
        if (slot == nullptr) {
            if (log_.pass()) {
                LOG_ERROR << "bus: state reader " << topic_ << ": source " << source << " is not in the list of this reader";
            }
            return nullptr;
        }
        return slot->copy.state.valid && silence(*slot) <= max_silent_ms ? &slot->copy.image : nullptr;
    }

    /// 最近一次 read() / wait() 是否收到了写入者 source 的新报文。
    bool changed(int source) const {
        const Slot* slot = find(source);
        return slot != nullptr && slot->changed;
    }

    /**
     * 写入者 source 最多已经静默了多少毫秒。报文什么时候发出是不知道的，只知道它在上一次 read() 之后到达，所以从那时算起：
     * 宁可多算一个周期，也不把停读期间积压的旧报文当成刚发出的。还没有收到过，或者只收到过创建本对象之前留在 Topic 里的
     * 报文时，返回 0xFFFFFFFF。
     */
    uint32_t silent_ms(int source) const {
        const Slot* slot = find(source);
        return slot == nullptr ? NEVER : silence(*slot);
    }

    /// 发现写入者 source 缺报文的次数。
    uint64_t gaps(int source) const {
        const Slot* slot = find(source);
        return slot == nullptr ? 0 : slot->copy.gaps;
    }

    /// 格式、版本或长度不符的报文条数。
    uint64_t rejected() const {
        uint64_t sum = unknown_;
        for (const Slot& slot : slots_) {
            sum += slot.copy.rejected;
        }
        return sum;
    }

    uint64_t others() const { return others_; }   ///< 名单之外的发送方的报文条数

private:
    static constexpr uint32_t NEVER = 0xFFFFFFFFU;

    struct Slot {
        int source = -1;
        bool changed = false;
        bool heard = false;                     ///< 本对象工作期间收到过它的报文
        detail::Clock::time_point heard_at{};   ///< 最近一条报文不早于这个时刻
        detail::StateCopy<Image> copy;
    };

    const Slot* find(int source) const {
        for (const Slot& slot : slots_) {
            if (slot.source == source && source >= 0) {
                return &slot;
            }
        }
        return nullptr;
    }
    Slot* find(int source) { return const_cast<Slot*>(static_cast<const MultiStateReader*>(this)->find(source)); }

    static uint32_t silence(const Slot& slot) { return slot.heard ? detail::ms_since(slot.heard_at) : NEVER; }

    void drain() {
        if (!ok()) {
            return;
        }
        const detail::Clock::time_point begin = detail::Clock::now();
        bool emptied = false;
        for (size_t i = 0; i < detail::DRAIN_LIMIT; ++i) {
            const size_t size = detail::next_message(*subscriber_, message_, &emptied);
            if (size == 0) {
                break;
            }
            take(size);
        }
        if (emptied) {
            emptied_ = true;   // 以后读到的报文都在 begin 之后到达
            emptied_at_ = begin;
        }
    }

    /// 框架 3.8：按发送方编号把报文交给它的副本。
    void take(size_t size) {
        Header header{};
        std::memcpy(&header, message_, std::min(size, sizeof header));
        if (size < sizeof header || header.magic != MAGIC || header.version != VERSION) {
            ++unknown_;   // 看不出是谁发的，哪一份副本都可能缺了这一条：全部等下一次整个镜像
            for (Slot& slot : slots_) {
                slot.copy.state.valid = false;
            }
            if (log_.pass()) {
                LOG_WARN << "bus: state reader " << topic_ << ": message of " << size
                         << " bytes without a valid header; waiting for a whole image of every writer";
            }
            return;
        }
        Slot* slot = find(header.source);
        if (slot == nullptr) {
            if (others_++ == 0) {
                LOG_WARN << "bus: state reader " << topic_ << ": messages of source " << unsigned{header.source}
                         << ", which is not in the list of this reader, are ignored";
            }
            return;
        }
        if (slot->copy.take(topic_, message_, size)) {
            slot->changed = true;
            if (emptied_) {
                slot->heard = true;
                slot->heard_at = emptied_at_;
            }
        }
    }

    std::string topic_;
    std::vector<Slot> slots_;   // 构造时分配，以后不变
    std::shared_ptr<MB_DDF::DDS::Subscriber> subscriber_;
    bool emptied_ = false;                     ///< 是否已经把积压的报文读空过一次
    detail::Clock::time_point emptied_at_{};   ///< 最近一次读空开始的时刻
    detail::Throttle log_;
    uint64_t unknown_ = 0;
    uint64_t others_ = 0;
    uint8_t message_[MAX_MESSAGE];
};

// =====================================================================================================================
// 4 事件 Topic
// =====================================================================================================================

/// 事件 Topic 的发送方。一个事件 Topic 可以有多个发送方，每个 EventWriter 对象各用一个发送方编号：同一个程序的两个线程
/// 各有一个对象时也要用两个编号，否则读取者把两份计数混在一起，误报丢失。
class EventWriter {
public:
    /// @param topic  Topic 名称，如 "local://device1/event"
    /// @param source 本程序的发送方编号，1–254
    EventWriter(const std::string& topic, uint8_t source) : topic_(topic), source_(source) {
        if (!detail::check_endpoint("event writer", topic_, source_)) {
            return;
        }
        publisher_ = MB_DDF::DDS::DDSCore::instance().create_publisher(topic_);
        if (!publisher_) {
            LOG_ERROR << "bus: event writer " << topic_ << ": MB_DDF could not open the topic";
        }
    }

    EventWriter(const EventWriter&) = delete;
    EventWriter& operator=(const EventWriter&) = delete;

    /// Topic 是否已经打开。false 时 send()、text() 什么也不做并返回 false。
    bool ok() const { return publisher_ != nullptr; }

    /// 发一条没有参数的事件。number 是项目分配的事件号，256–65535。
    bool send(uint16_t number, Level level) { return send_bytes(number, level, 0, 1, nullptr, 0); }

    /// 发一条带参数的事件。body 是该事件号自己的结构体：可按字节复制，不超过 4096 字节。
    template <typename Body>
    bool send(uint16_t number, Level level, const Body& body, uint8_t schema = 1) {
        static_assert(std::is_trivially_copyable<Body>::value && std::is_standard_layout<Body>::value,
                      "事件的消息体必须是可按字节复制的标准布局结构体");
        static_assert(sizeof(Body) <= MAX_BODY, "事件的消息体不能超过 4096 字节");
        return send_bytes(number, level, 0, schema, &body, sizeof(Body));
    }

    /// 发一条文本事件：一行可打印的 ASCII 文本，最长 240 字节。超长的部分截掉，其他字符换成 '?'。
    bool text(Level level, std::string_view line) {
        char clean[MAX_TEXT];
        const size_t size = std::min(line.size(), sizeof clean);
        for (size_t i = 0; i < size; ++i) {
            clean[i] = (line[i] >= 0x20 && line[i] <= 0x7E) ? line[i] : '?';
        }
        return send_bytes(0, level, FLAG_TEXT, 1, clean, size);
    }

private:
    bool send_bytes(uint16_t number, Level level, uint8_t flags, uint8_t schema, const void* body, size_t size) {
        if (!ok()) {
            return false;
        }
        const unsigned rank = static_cast<unsigned>(level);
        if (((flags & FLAG_TEXT) == 0 && number < 256) || rank < 1 || rank > 4) {
            if (log_.pass()) {
                LOG_ERROR << "bus: event writer " << topic_ << ": event number " << number << " with level " << rank
                          << " is not allowed (numbers 256..65535, levels 1..4)";
            }
            return false;
        }
        uint8_t message[MAX_MESSAGE];
        detail::put_header(message, KIND_EVENT, flags, source_, schema == 0 ? uint8_t{1} : schema, seq_++, number,
                           static_cast<uint16_t>(level));
        if (size != 0) {
            std::memcpy(message + sizeof(Header), body, size);
        }
        if (publisher_->publish(message, sizeof(Header) + size)) {
            return true;
        }
        if (log_.pass()) {
            LOG_WARN << "bus: event writer " << topic_ << ": publish failed";
        }
        return false;
    }

    std::string topic_;
    uint8_t source_;
    std::shared_ptr<MB_DDF::DDS::Publisher> publisher_;
    detail::Throttle log_;
    uint32_t seq_ = 0;
};

/// 读到的一条事件。
struct Event {
    uint8_t source = 0;          ///< 发送方编号
    uint8_t schema = 0;          ///< 消息体格式版本
    uint16_t number = 0;         ///< 事件号；文本事件为 0
    Level level = Level::Info;   ///< 级别
    uint32_t seq = 0;            ///< 发送方在该 Topic 上的计数
    uint32_t lost_before = 0;    ///< 同一个发送方在这一条之前丢失了多少条
    bool is_text = false;        ///< 消息体是不是一行文本
    size_t size = 0;             ///< 消息体的字节数
    uint8_t body[MAX_BODY];      ///< 消息体

    /// 文本事件的那一行文字；不是文本事件时为空。
    std::string_view text() const {
        return is_text ? std::string_view(reinterpret_cast<const char*>(body), size) : std::string_view();
    }

    /// 把消息体取成结构体。消息体比结构体短（或者是文本）时返回 false；比结构体长时只取前面的部分。
    template <typename Body>
    bool get(Body& out) const {
        static_assert(std::is_trivially_copyable<Body>::value, "事件的消息体必须是可按字节复制的结构体");
        if (is_text || size < sizeof(Body)) {
            return false;
        }
        std::memcpy(static_cast<void*>(&out), body, sizeof(Body));
        return true;
    }
};

/// 事件 Topic 的读取者。
class EventReader {
public:
    explicit EventReader(const std::string& topic, EventStart start = EventStart::New) : topic_(topic) {
        if (!detail::check_endpoint("event reader", topic_, 0)) {
            return;
        }
        subscriber_ = detail::open_reader(topic_, start == EventStart::History);
        if (!subscriber_) {
            LOG_ERROR << "bus: event reader " << topic_ << ": MB_DDF could not open the topic";
        }
    }

    EventReader(const EventReader&) = delete;
    EventReader& operator=(const EventReader&) = delete;

    /// Topic 是否已经打开。false 时 next() 始终返回 false。
    bool ok() const { return subscriber_ != nullptr; }

    /// 按顺序取下一条事件。没有更多事件时返回 false。
    bool next(Event& event) {
        if (!ok()) {
            return false;
        }
        for (;;) {
            const size_t size = detail::next_message(*subscriber_, message_);
            if (size == 0) {
                return false;
            }
            if (take(size, event)) {
                return true;
            }
        }
    }

    /// 与 next() 相同，但没有事件时最多等待 timeout_ms 毫秒（至少 1）。
    bool wait(Event& event, uint32_t timeout_ms) {
        if (next(event)) {
            return true;
        }
        if (!ok()) {
            return false;
        }
        const int32_t size = subscriber_->read_blocking(message_, sizeof message_, detail::wait_us(timeout_ms), false);
        return (size > 0 && take(static_cast<size_t>(size), event)) || next(event);
    }

    uint64_t lost() const { return lost_; }           ///< 从各发送方的计数看出丢失的事件条数
    uint64_t rejected() const { return rejected_; }   ///< 格式不符而丢弃的报文条数

private:
    /// 框架 2.4 和第 4 章的检查。通过时填好 event。
    bool take(size_t size, Event& event) {
        Header header{};
        std::memcpy(&header, message_, std::min(size, sizeof header));
        const size_t body = size - std::min(size, sizeof header);
        bool good = size >= sizeof header && header.magic == MAGIC && header.version == VERSION &&
                    header.kind == KIND_EVENT && (header.flags & ~FLAG_TEXT) == 0 && body <= MAX_BODY &&
                    header.b >= 1 && header.b <= 4;
        const bool is_text = good && (header.flags & FLAG_TEXT) != 0;
        if (is_text) {
            good = body <= MAX_TEXT;
            for (size_t i = 0; good && i < body; ++i) {
                const uint8_t c = message_[sizeof header + i];
                good = c >= 0x20 && c <= 0x7E;
            }
        }
        if (!good) {
            ++rejected_;
            if (log_.pass()) {
                LOG_WARN << "bus: event reader " << topic_ << ": message of " << size << " bytes rejected ("
                         << rejected_ << " in all)";
            }
            return false;
        }
        event.source = header.source;
        event.schema = header.schema;
        event.number = header.a;
        event.level = static_cast<Level>(header.b);
        event.seq = header.seq;
        event.is_text = is_text;
        event.size = body;
        if (body != 0) {
            std::memcpy(event.body, message_ + sizeof header, body);
        }
        // 同一个发送方的计数向前跳了几条，就是丢了几条；计数变小说明该发送方重新启动了。
        Sender& sender = senders_[header.source];
        const int32_t jump = sender.seen ? static_cast<int32_t>(header.seq - sender.expect) : 0;
        event.lost_before = jump > 0 ? static_cast<uint32_t>(jump) : 0;
        lost_ += event.lost_before;
        sender.seen = true;
        sender.expect = header.seq + 1;
        return true;
    }

    struct Sender {
        uint32_t expect = 0;
        bool seen = false;
    };

    std::string topic_;
    std::shared_ptr<MB_DDF::DDS::Subscriber> subscriber_;
    detail::Throttle log_;
    uint64_t lost_ = 0;
    uint64_t rejected_ = 0;
    Sender senders_[256];
    uint8_t message_[MAX_MESSAGE];
};

}  // namespace bus
