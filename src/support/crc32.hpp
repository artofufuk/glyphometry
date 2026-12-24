#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace glyphometry::detail {

// The CRC-32 of ZIP and PNG. Pass the result for the first bytes of a message
// to continue with the rest.
constexpr std::uint32_t crc32(std::span<const std::uint8_t> bytes, std::uint32_t crc = 0) {
    constexpr auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < t.size(); ++i) {
            t[i] = i;
            for (int bit = 0; bit < 8; ++bit)
                t[i] = (t[i] >> 1) ^ (t[i] & 1 ? 0xEDB88320 : 0);
        }
        return t;
    }();
    crc = ~crc;
    for (const auto byte : bytes)
        crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

} // namespace glyphometry::detail
