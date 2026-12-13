#pragma once

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#if defined(__aarch64__) && defined(__ARM_NEON) && defined(__AARCH64EL__)
#include <arm_neon.h>
#endif

namespace glyphometry::sfnt {

[[noreturn]] inline void invalid(const std::string& why) {
    throw std::runtime_error("Invalid OpenType font: " + why);
}

struct Bytes {
    std::span<const std::uint8_t> data;
    std::size_t size() const { return data.size(); }

    void require(std::size_t offset, std::size_t length) const {
        if (offset > size() || length > size() - offset) invalid("truncated table");
    }
    Bytes slice(std::size_t offset, std::size_t length) const {
        require(offset, length);
        return {data.subspan(offset, length)};
    }
    Bytes tail(std::size_t offset) const {
        require(offset, 0);
        return {data.subspan(offset)};
    }
    std::uint8_t u8(std::size_t p) const {
        require(p, 1);
        return data[p];
    }
    std::uint16_t u16(std::size_t p) const {
        require(p, 2);
        return static_cast<std::uint16_t>((data[p] << 8) | data[p + 1]);
    }
    std::int16_t i16(std::size_t p) const { return static_cast<std::int16_t>(u16(p)); }
    std::uint32_t u24(std::size_t p) const {
        return (std::uint32_t(u16(p)) << 8) | u8(p + 2);
    }
    std::uint32_t u32(std::size_t p) const {
        return (std::uint32_t(u16(p)) << 16) | u16(p + 2);
    }
    std::string string(std::size_t p, std::size_t n) const {
        require(p, n);
        return {reinterpret_cast<const char*>(data.data() + p), n};
    }
};

// loca and gvar both use monotone offset arrays. Short entries are
// 16-bit word counts. Validate once and retain the packed array.
class GlyphOffsets {
public:
    GlyphOffsets() = default;
    GlyphOffsets(Bytes table, std::size_t count, bool wide, std::size_t limit)
        : wide_(wide) {
        const auto width = wide ? 4u : 2u;
        if (count > table.size() / width)
            invalid("truncated table");
        bytes_ = table.slice(0, count * width);
        if (wide)
            validate<4>(count, limit);
        else
            validate<2>(count, limit);
    }

    std::size_t size() const { return bytes_.size() / (wide_ ? 4 : 2); }
    std::uint32_t operator[](std::size_t i) const {
        return wide_ ? bytes_.u32(4 * i) : 2u * bytes_.u16(2 * i);
    }

private:
    Bytes bytes_{};
    bool wide_{};

    template <unsigned Width> void validate(std::size_t count, std::size_t limit) const {
        // The constructor checked the whole array. Compare adjacent
        // entries independently so a vector pass can detect descents.
        const auto at = [p = bytes_.data.data()](std::size_t i) {
            const auto *v = p + i * Width;
            if constexpr (Width == 2)
                return 2u * (std::uint32_t(v[0]) << 8 | v[1]);
            else
                return (std::uint32_t(v[0]) << 24) | (std::uint32_t(v[1]) << 16) |
                       (std::uint32_t(v[2]) << 8) | v[3];
        };
        unsigned descending = 0;
        std::size_t checked = 0;
#if defined(__aarch64__) && defined(__ARM_NEON) && defined(__AARCH64EL__)
        // Shift the last offset of each block into the next comparison.
        // Keep the encoded scale throughout. Doubling every 16-bit offset
        // leaves its ordering unchanged. The initial zero cannot exceed
        // the first unsigned entry, including a nonzero initial offset.
        const auto *begin = bytes_.data.data();
        if constexpr (Width == 2) {
            auto previous = vdupq_n_u16(0);
            auto descents = vdupq_n_u16(0);
#if defined(__clang__)
#pragma clang loop unroll_count(4)
#endif
            for (; checked + 8 <= count; checked += 8) {
                const auto next = vreinterpretq_u16_u8(vrev16q_u8(vld1q_u8(begin + checked * 2)));
                descents = vorrq_u16(descents, vcgtq_u16(vextq_u16(previous, next, 7), next));
                previous = next;
            }
            descending = vmaxvq_u16(descents);
        } else {
            auto previous = vdupq_n_u32(0);
            auto descents = vdupq_n_u32(0);
#if defined(__clang__)
#pragma clang loop unroll_count(4)
#endif
            for (; checked + 4 <= count; checked += 4) {
                const auto next = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(begin + checked * 4)));
                descents = vorrq_u32(descents, vcgtq_u32(vextq_u32(previous, next, 3), next));
                previous = next;
            }
            descending = vmaxvq_u32(descents);
        }
#endif
        // The first tail comparison also checks the block boundary.
        for (std::size_t i = checked ? checked : 1; i < count; ++i)
            descending |= at(i - 1) > at(i);
        if (!count || descending || at(count - 1) > limit)
            invalid("invalid glyph offsets");
    }
};

struct Cursor {
    Bytes bytes;
    std::size_t pos = 0;
    std::uint8_t u8() { const auto v = bytes.u8(pos); ++pos; return v; }
    std::int8_t i8() { return static_cast<std::int8_t>(u8()); }
    std::uint16_t u16() { const auto v = bytes.u16(pos); pos += 2; return v; }
    std::int16_t i16() { return static_cast<std::int16_t>(u16()); }
    void skip(std::size_t n) { bytes.require(pos, n); pos += n; }
};
}
