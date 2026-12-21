/**
 * @file Crc32.cpp
 * @brief 反向 CRC-32 的指令实现与实现选择，见 Crc32.h
 * @date 2026-12-07
 */

#include "MB_DDF/DDS/Crc32.h"
#include "MB_DDF/DDS/Message.h"
#include "MB_DDF/Debug/Logger.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <string_view>

#if defined(__aarch64__)
#include <arm_acle.h>
#include <sys/auxv.h>
#ifndef HWCAP_CRC32
#define HWCAP_CRC32 (1UL << 7)
#endif
#endif

namespace MB_DDF {
namespace DDS {

namespace {

#if defined(__aarch64__)
// CRC32B/H/W/X 指令按 IEEE 802.3 多项式累加（反向多项式 0xEDB88320），与查表实现逐位相同。
// 只有这个函数按 +crc 编译，库的其余部分仍是通用 ARMv8-A 代码；调用前已确认 CPU 支持。
__attribute__((target("+crc")))
uint32_t crc32_update_hardware(uint32_t crc, const uint8_t* p, size_t n) noexcept {
    while (n > 0 && (reinterpret_cast<uintptr_t>(p) & 7U) != 0) {
        crc = __crc32b(crc, *p++);
        --n;
    }
    while (n >= 32) {
        uint64_t a, b, c, d;
        std::memcpy(&a, p, 8);
        std::memcpy(&b, p + 8, 8);
        std::memcpy(&c, p + 16, 8);
        std::memcpy(&d, p + 24, 8);
        crc = __crc32d(crc, a);
        crc = __crc32d(crc, b);
        crc = __crc32d(crc, c);
        crc = __crc32d(crc, d);
        p += 32;
        n -= 32;
    }
    while (n >= 8) {
        uint64_t v;
        std::memcpy(&v, p, 8);
        crc = __crc32d(crc, v);
        p += 8;
        n -= 8;
    }
    if (n >= 4) {
        uint32_t v;
        std::memcpy(&v, p, 4);
        crc = __crc32w(crc, v);
        p += 4;
        n -= 4;
    }
    if (n >= 2) {
        uint16_t v;
        std::memcpy(&v, p, 2);
        crc = __crc32h(crc, v);
        p += 2;
        n -= 2;
    }
    if (n > 0) {
        crc = __crc32b(crc, *p);
    }
    return crc;
}
#endif

bool detect_hardware() noexcept {
#if defined(__aarch64__)
    return (getauxval(AT_HWCAP) & HWCAP_CRC32) != 0;
#else
    return false;
#endif
}

Crc32Implementation default_implementation() {
    const bool hardware = crc32_hardware_available();
    const char* env = std::getenv("MB_DDF_CRC32");
    if (env != nullptr && *env != '\0') {
        const std::string_view value(env);
        if (value == "table") {
            return Crc32Implementation::Table;
        }
        if (value == "hardware") {
            if (!hardware) {
                LOG_WARN << "MB_DDF_CRC32=hardware but this CPU has no CRC32 instructions, using the table";
            }
        } else {
            LOG_WARN << "MB_DDF_CRC32 ignored (expected hardware or table): " << value;
        }
    }
    return hardware ? Crc32Implementation::Hardware : Crc32Implementation::Table;
}

// -1：尚未确定；否则为 Crc32Implementation 的取值。
std::atomic<int> g_implementation{-1};

} // namespace

bool crc32_hardware_available() noexcept {
    static const bool available = detect_hardware();
    return available;
}

Crc32Implementation crc32_implementation() noexcept {
    int value = g_implementation.load(std::memory_order_acquire);
    if (value < 0) {
        int expected = -1;
        int chosen = static_cast<int>(Crc32Implementation::Table);
        try {
            chosen = static_cast<int>(default_implementation());
        } catch (...) {
        }
        // set_crc32_implementation() 若已先设置，则保留它的选择。
        g_implementation.compare_exchange_strong(expected, chosen, std::memory_order_acq_rel);
        value = g_implementation.load(std::memory_order_acquire);
    }
    return static_cast<Crc32Implementation>(value);
}

bool set_crc32_implementation(Crc32Implementation implementation) noexcept {
    if (implementation == Crc32Implementation::Hardware && !crc32_hardware_available()) {
        return false;
    }
    g_implementation.store(static_cast<int>(implementation), std::memory_order_release);
    return true;
}

const char* crc32_implementation_name(Crc32Implementation implementation) noexcept {
    return implementation == Crc32Implementation::Hardware ? "hardware" : "table";
}

uint32_t crc32_reflected_with(Crc32Implementation implementation, const void* data, size_t size) noexcept {
    if (data == nullptr || size == 0) {
        return 0;
    }
#if defined(__aarch64__)
    if (implementation == Crc32Implementation::Hardware && crc32_hardware_available()) {
        return ~crc32_update_hardware(0xFFFFFFFFU, static_cast<const uint8_t*>(data), size);
    }
#endif
    (void)implementation;
    return MessageHeader::calculate_crc32_reflected_table(data, size);
}

uint32_t crc32_reflected(const void* data, size_t size) noexcept {
    return crc32_reflected_with(crc32_implementation(), data, size);
}

} // namespace DDS
} // namespace MB_DDF
