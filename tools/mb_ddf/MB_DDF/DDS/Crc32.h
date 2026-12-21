/**
 * @file Crc32.h
 * @brief 消息校验和使用的 CRC-32 的实现选择
 * @date 2026-12-07
 *
 * 消息校验和是标准反向 CRC-32（IEEE 802.3，多项式 0xEDB88320，初值 0xFFFFFFFF，结果取反）。
 * 默认使用 ARMv8 的 CRC32 指令（RK3588 的 A55、A76 均支持），比原来的逐字节查表快一个数量级以上；
 * 原来的查表实现保留为可选方式。两种实现的结果逐位相同，消息格式不变，
 * 使用不同实现的进程可以共用同一段共享内存、互相校验对方的消息。
 *
 * 选择方式（整个进程生效）：
 *  - 默认：CPU 支持时用指令，否则用查表；
 *  - 环境变量 MB_DDF_CRC32=table（或 hardware）：在进程第一次计算校验和时读取；
 *  - 程序中调用 set_crc32_implementation()。
 */

#pragma once

#include <cstddef>
#include <cstdint>

namespace MB_DDF {
namespace DDS {

/// 反向 CRC-32 的实现方式。
enum class Crc32Implementation : uint8_t {
    Hardware = 0,  ///< ARMv8 CRC32 指令（CPU 支持时的默认方式）
    Table = 1,     ///< 原来的逐字节查表实现（可选方式）
};

/// 当前 CPU 是否提供 CRC32 指令（AArch64 且内核报告 HWCAP_CRC32）。
bool crc32_hardware_available() noexcept;

/// 当前进程使用的实现。第一次调用时按环境变量 MB_DDF_CRC32 与 CPU 能力确定。
Crc32Implementation crc32_implementation() noexcept;

/// 切换当前进程使用的实现。请求 Hardware 而 CPU 不支持时返回 false，实现保持不变。
bool set_crc32_implementation(Crc32Implementation implementation) noexcept;

/// 实现的名称："hardware" 或 "table"。
const char* crc32_implementation_name(Crc32Implementation implementation) noexcept;

/// 按当前实现计算反向 CRC-32。data 为空或 size 为 0 时返回 0，与原实现一致。
uint32_t crc32_reflected(const void* data, size_t size) noexcept;

/// 用指定实现计算，供测试与比对使用。CPU 不支持指令时 Hardware 退回查表。
uint32_t crc32_reflected_with(Crc32Implementation implementation, const void* data, size_t size) noexcept;

} // namespace DDS
} // namespace MB_DDF
