#include "patch.hpp"
#include <glyphometry/tyq.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace glyphometry::tyq {
namespace {

constexpr std::uint32_t kSfntVersion = 0x00010000u;
constexpr std::uint32_t kHeadMagic = 0x5F0F3CF5u;
constexpr std::uint32_t kCheckSumMagic = 0xB1B0AFBAu;
constexpr std::array<std::string_view, 11> kTags = {
    "GPOS", "OS/2", "cmap", "glyf", "head", "hhea", "hmtx", "loca", "maxp", "name", "post",
};

constexpr std::uint16_t read_u16(std::span<const std::uint8_t> b, std::size_t off) noexcept {
    return static_cast<std::uint16_t>((static_cast<unsigned>(b[off]) << 8u) | b[off + 1u]);
}
constexpr std::uint32_t read_u32(std::span<const std::uint8_t> b, std::size_t off) noexcept {
    return (static_cast<std::uint32_t>(b[off]) << 24u) |
           (static_cast<std::uint32_t>(b[off + 1u]) << 16u) |
           (static_cast<std::uint32_t>(b[off + 2u]) << 8u) | b[off + 3u];
}
void write_u32(std::vector<std::uint8_t> &b, std::size_t off, std::uint32_t v) noexcept {
    b[off] = static_cast<std::uint8_t>((v >> 24u) & 0xFFu);
    b[off + 1u] = static_cast<std::uint8_t>((v >> 16u) & 0xFFu);
    b[off + 2u] = static_cast<std::uint8_t>((v >> 8u) & 0xFFu);
    b[off + 3u] = static_cast<std::uint8_t>(v & 0xFFu);
}

std::uint32_t compute_checksum(std::span<const std::uint8_t> data) noexcept {
    std::uint32_t sum = 0u;
    const std::size_t full = data.size() & ~std::size_t{3u};
    for (std::size_t i = 0u; i < full; i += 4u)
        sum += read_u32(data, i);
    if (full < data.size()) {
        std::uint32_t tail = 0u;
        for (std::size_t j = 0u; full + j < data.size(); ++j)
            tail |= static_cast<std::uint32_t>(data[full + j]) << static_cast<unsigned>(24u - 8u * j);
        sum += tail;
    }
    return sum;
}

bool tag_equals(std::span<const std::uint8_t> b, std::size_t off, std::string_view tag) noexcept {
    return b[off] == static_cast<std::uint8_t>(tag[0]) &&
           b[off + 1u] == static_cast<std::uint8_t>(tag[1]) &&
           b[off + 2u] == static_cast<std::uint8_t>(tag[2]) &&
           b[off + 3u] == static_cast<std::uint8_t>(tag[3]);
}

} // namespace

PairTemplate::PairTemplate(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {
    const View sfnt = bytes_;
    if (sfnt.size() > max_font_bytes)
        throw std::length_error("SFNT exceeds 16 MiB limit");

    constexpr std::size_t kDirEnd = 12u + kTags.size() * 16u;
    if (sfnt.size() < kDirEnd)
        throw std::invalid_argument("truncated SFNT header or directory");

    if (read_u32(sfnt, 0u) != kSfntVersion || read_u16(sfnt, 4u) != std::uint16_t{11} ||
        read_u16(sfnt, 6u) != std::uint16_t{128} || read_u16(sfnt, 8u) != std::uint16_t{3} ||
        read_u16(sfnt, 10u) != std::uint16_t{48}) {
        throw std::invalid_argument("invalid SFNT offset table");
    }

    std::size_t cur_off = kDirEnd;
    auto total = compute_checksum(sfnt.first(kDirEnd));

    for (std::size_t i = 0u; i < kTags.size(); ++i) {
        const std::size_t rec = 12u + i * 16u;
        if (!tag_equals(sfnt, rec, kTags[i]))
            throw std::invalid_argument("unexpected, duplicate, or unsorted SFNT table tag");

        const std::uint32_t checksum = read_u32(sfnt, rec + 4u);
        const std::size_t offset = read_u32(sfnt, rec + 8u);
        const std::size_t len = read_u32(sfnt, rec + 12u);

        if (offset != cur_off || len > sfnt.size() - cur_off)
            throw std::invalid_argument("invalid SFNT table offset or length");

        const std::size_t pad = (4u - (len & 3u)) & 3u;
        if (pad > sfnt.size() - cur_off - len)
            throw std::invalid_argument("truncated SFNT table padding");
        for (std::size_t p = 0u; p < pad; ++p) {
            if (sfnt[cur_off + len + p] != std::uint8_t{0})
                throw std::invalid_argument("nonzero SFNT table padding");
        }

        std::uint32_t actual = compute_checksum(sfnt.subspan(cur_off, len));
        total += actual; // Includes the stored checkSumAdjustment. Padding is zero.
        if (i == 0u) {
            if (len == 0u)
                throw std::invalid_argument("empty GPOS table");
            gpos_ = cur_off;
            length_ = len;
        } else if (i == 4u) {
            if (len != 54u || read_u32(sfnt, cur_off + 12u) != kHeadMagic)
                throw std::invalid_argument("invalid head table length or magic");
            adjustment_ = cur_off + 8u;
            actual -= read_u32(sfnt, adjustment_);
        }
        if (actual != checksum)
            throw std::invalid_argument("SFNT table checksum mismatch");

        cur_off += len + pad;
    }

    if (cur_off != sfnt.size())
        throw std::invalid_argument("trailing bytes after SFNT tables");
    if (total != kCheckSumMagic)
        throw std::invalid_argument("SFNT global checksum mismatch");
}

void PairTemplate::expect_pairs(View expected) const {
    if (!std::ranges::equal(pairs(), expected))
        throw std::invalid_argument("GPOS bytes do not match expected");
}

std::vector<std::uint8_t> PairTemplate::replace(View replacement) const {
    if (replacement.size() != length_)
        throw std::invalid_argument("Invalid replacement GPOS length");
    const auto sum = compute_checksum(replacement);
    const std::uint32_t delta = sum - read_u32(bytes_, 16u);
    auto out = bytes_;
    std::copy(replacement.begin(), replacement.end(), out.begin() + static_cast<std::ptrdiff_t>(gpos_));
    // Each difference contributes twice modulo 2^32, once in GPOS and
    // once in its directory record. The head table checksum excludes this field.
    write_u32(out, 16u, sum);
    write_u32(out, adjustment_, read_u32(bytes_, adjustment_) - 2u * delta);
    return out;
}

} // namespace glyphometry::tyq
