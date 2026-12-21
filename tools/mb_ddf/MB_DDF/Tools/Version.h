#pragma once

#include <string_view>

namespace MB_DDF {

// 返回所链接库的语义版本，无需初始化；视图在库保持加载期间有效。
[[nodiscard]] std::string_view get_version() noexcept;

} // namespace MB_DDF
