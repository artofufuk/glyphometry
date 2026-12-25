#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::sfnt {

// True when the first 12 bytes look like the header of a Mac resource file,
// as .dfont suitcases start.
[[nodiscard]] bool is_data_fork(std::span<const std::uint8_t> bytes) noexcept;

// Takes the 'sfnt' resources out of a data fork suitcase. One font comes back
// as it is stored, several as a font collection in resource order. Malformed
// files and files without fonts throw std::runtime_error.
[[nodiscard]] std::vector<std::uint8_t> decode_data_fork(std::span<const std::uint8_t> file);

} // namespace glyphometry::sfnt
