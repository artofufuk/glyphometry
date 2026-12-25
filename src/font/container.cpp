#include "container.hpp"

#include "data_fork.hpp"
#include "woff.hpp"
#include "woff2.hpp"

namespace glyphometry::sfnt {

bool is_wrapped(std::span<const std::uint8_t> bytes) noexcept {
    return is_woff2(bytes) || is_woff(bytes) || is_data_fork(bytes);
}

std::vector<std::uint8_t> unwrap(std::span<const std::uint8_t> file) {
    if (is_woff2(file))
        return decode_woff2(file);
    return is_woff(file) ? decode_woff(file) : decode_data_fork(file);
}

} // namespace glyphometry::sfnt
