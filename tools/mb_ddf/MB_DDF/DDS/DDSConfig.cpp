#include "MB_DDF/DDS/DDSConfig.h"

#include "MB_DDF/DDS/RingBuffer.h"
#include "MB_DDF/DDS/TopicRegistry.h"
#include "MB_DDF/Debug/Logger.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <fstream>
#include <limits>
#include <set>
#include <string_view>
#include <sys/types.h>

namespace MB_DDF::DDS {
namespace {

constexpr size_t KiB = 1024;
constexpr size_t MiB = 1024 * KiB;
constexpr uint64_t max_segment_bytes = std::min<uint64_t>(
    std::numeric_limits<off_t>::max(), std::numeric_limits<size_t>::max());

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r");
    if (first == text.npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
}

template<typename T>
std::string assign_number(std::string_view value, T& target, uint64_t minimum = 0,
                          uint64_t maximum = std::numeric_limits<T>::max(), uint64_t unit = 1) {
    if (value.empty()) {
        return "expected an unsigned decimal integer";
    }
    uint64_t number{};
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, number);
    if (result.ec == std::errc::invalid_argument || result.ptr != end) {
        return "expected an unsigned decimal integer";
    }
    if (result.ec == std::errc::result_out_of_range || number < minimum || number > maximum) {
        return "expected a value in " + std::to_string(minimum) + ".." + std::to_string(maximum);
    }
    target = static_cast<T>(number * unit);
    return {};
}

std::string apply_setting(DDSConfig& config, std::string_view section,
                          std::string_view key, std::string_view value) {
    if (section == "dds") {
        if (key == "shared_memory_mib") {
            return assign_number(value, config.shared_memory_size, 1, max_segment_bytes / MiB, MiB);
        }
        if (key == "default_topic_ring_kib") {
            constexpr size_t minimum = RingBuffer::metadata_size_bytes() + sizeof(MessageHeader) + 1;
            return assign_number(value, config.default_topic_ring_size,
                                 (minimum + KiB - 1) / KiB, max_segment_bytes / KiB, KiB);
        }
    } else {
        auto& gateway = config.gateway;
        if (key == "domain_id") return assign_number(value, gateway.domain_id);
        if (key == "gateway_id") return assign_number(value, gateway.gateway_id);
        if (key == "topic_scan_period_ms") return assign_number(value, gateway.topic_scan_period_ms, 1);
        if (key == "default_ttl") return assign_number(value, gateway.default_ttl);
        if (key == "internal_topic_prefix") {
            gateway.internal_topic_prefix = value;
            return {};
        }
    }
    return "unknown key";
}

bool read_settings(const std::string& path, DDSConfig& config, size_t& ring_size_line) {
    errno = 0;
    std::ifstream input(path);
    if (!input.is_open()) {
        const int error = errno;
        if (error == ENOENT) {
            LOG_INFO << "DDS config " << path << " is absent, using defaults";
            return true;
        }
        LOG_ERROR << "Cannot open DDS config " << path << ": " << std::strerror(error);
        return false;
    }

    std::string section;
    std::set<std::pair<std::string, std::string>> assigned;
    std::string line;
    size_t line_number = 0;
    errno = 0;
    while (std::getline(input, line)) {
        ++line_number;
        std::string_view text = line;
        if (line_number == 1 && text.starts_with("\xEF\xBB\xBF")) {
            text.remove_prefix(3);
        }
        if (text.find('\0') != text.npos) {
            LOG_ERROR << path << ':' << line_number << ": unexpected NUL byte";
            return false;
        }
        text = trim(text);
        if (text.empty() || text.front() == '#' || text.front() == ';') {
            continue;
        }
        if (text.front() == '[') {
            if (text != "[dds]" && text != "[gateway]") {
                LOG_ERROR << path << ':' << line_number << ": unknown section " << text;
                return false;
            }
            section = text.substr(1, text.size() - 2);
            continue;
        }

        const auto equal = text.find('=');
        if (section.empty() || equal == text.npos) {
            LOG_ERROR << path << ':' << line_number << ": expected key=value inside [dds] or [gateway]";
            return false;
        }
        const auto key = trim(text.substr(0, equal));
        const auto value = trim(text.substr(equal + 1));
        if (!assigned.emplace(section, key).second) {
            LOG_ERROR << path << ':' << line_number << ": duplicate key [" << section << "] " << key;
            return false;
        }
        const auto error = apply_setting(config, section, key, value);
        if (!error.empty()) {
            LOG_ERROR << path << ':' << line_number << ": [" << section << "] "
                      << key << '=' << value << ": " << error;
            return false;
        }
        if (key == "default_topic_ring_kib") {
            ring_size_line = line_number;
        }
    }
    if (input.bad() || !input.eof()) {
        const int error = errno;
        LOG_ERROR << "Cannot read DDS config " << path << " after line " << line_number
                  << ": " << (error ? std::strerror(error) : "I/O error");
        return false;
    }
    return true;
}

} // namespace

std::optional<DDSConfig> DDSConfig::load(const std::string& path,
                                         std::optional<size_t> shared_memory_override) {
    if (path.empty() || path.find('\0') != path.npos) {
        LOG_ERROR << "Invalid DDS config path: " << path;
        return std::nullopt;
    }
    DDSConfig config;
    size_t ring_size_line = 0;
    if (!read_settings(path, config, ring_size_line)) {
        return std::nullopt;
    }
    if (shared_memory_override) {
        config.shared_memory_size = *shared_memory_override;
    }
    if (config.shared_memory_size < MiB || config.shared_memory_size > max_segment_bytes) {
        LOG_ERROR << path << ": invalid shared memory size in bytes: " << config.shared_memory_size;
        return std::nullopt;
    }
    if (ring_size_line && config.default_topic_ring_size >
            config.shared_memory_size - TopicRegistry::metadata_size_bytes()) {
        LOG_ERROR << path << ':' << ring_size_line
                  << ": [dds] default_topic_ring_kib exceeds the space available after the Topic registry";
        return std::nullopt;
    }
    return config;
}

} // namespace MB_DDF::DDS
