#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace MB_DDF::DDS {

/// 单个 DDS 域网关的运行配置。
struct DomainGatewayConfig {
    uint32_t domain_id{0};                          ///< 启动网关时必须指定非零本地域 ID。
    uint64_t gateway_id{0};                         ///< 0 表示启动时自动生成。
    uint32_t topic_scan_period_ms{100};             ///< 扫描新增 Topic 的周期。
    uint8_t default_ttl{16};                        ///< 0 表示跳过本地消息外发。
    std::string internal_topic_prefix{"gateway://"}; ///< 匹配的 Topic 仅在本地域使用。
};

/// 一个 DDS 运行期使用的配置，容量在内存中统一以字节表示。
struct DDSConfig {
    static constexpr char DEFAULT_PATH[] = "/etc/mb_ddf/dds.ini";

    size_t shared_memory_size{128U * 1024U * 1024U};
    size_t default_topic_ring_size{1024U * 1024U};
    DomainGatewayConfig gateway;

    /// 文件缺失时使用默认值。显式传入的共享内存大小优先，配置错误时返回空并记录原因。
    static std::optional<DDSConfig> load(const std::string& path = DEFAULT_PATH,
                                         std::optional<size_t> shared_memory_override = std::nullopt);
};

} // namespace MB_DDF::DDS
