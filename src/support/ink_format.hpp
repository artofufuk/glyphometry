#pragma once

#include <string_view>

namespace glyphometry::detail {
inline constexpr std::string_view ink_prefix = R"({"schema":"glyphometry-ink-v1","depths":")";
inline constexpr std::string_view ink_digits = "0123456789abcdef";
} // namespace glyphometry::detail
