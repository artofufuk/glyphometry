#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace glyphometry::detail {

constexpr bool is_surrogate(std::uint32_t c) { return c >= 0xD800 && c <= 0xDFFF; }
constexpr bool is_scalar(std::uint32_t c) { return c <= 0x10FFFF && !is_surrogate(c); }

// Characters that a design may map to a glyph. The C0 controls have no
// drawing and U+FFFF ends a format 4 cmap.
constexpr bool is_mappable(std::uint32_t c) { return c >= 0x20 && c != 0xFFFF && is_scalar(c); }

struct Decoded {
    std::uint32_t scalar = 0;
    const char *error = nullptr; // why the sequence is not UTF-8
};

// Reads one character of well-formed UTF-8 at a position inside the text and
// moves past it. Overlong forms and surrogates are errors.
constexpr Decoded decode_utf8(std::string_view text, std::size_t &at) {
    const auto lead = static_cast<unsigned char>(text[at]);
    if (lead < 0x80) {
        ++at;
        return {lead};
    }
    const std::size_t length = lead < 0xC2 || lead > 0xF4 ? 0 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    if (!length)
        return {0, "invalid UTF-8 lead byte"};
    if (length > text.size() - at)
        return {0, "truncated UTF-8 sequence"};
    std::uint32_t c = lead & (0x7Fu >> length);
    for (std::size_t k = 1; k < length; ++k) {
        const auto next = static_cast<unsigned char>(text[at + k]);
        if ((next & 0xC0) != 0x80)
            return {0, "invalid UTF-8 continuation byte"};
        c = (c << 6) | (next & 0x3F);
    }
    if ((length == 3 && c < 0x800) || (length == 4 && c < 0x10000))
        return {0, "overlong UTF-8 sequence"};
    if (is_surrogate(c))
        return {0, "UTF-8 surrogate code point"};
    if (c > 0x10FFFF)
        return {0, "UTF-8 code point exceeds U+10FFFF"};
    at += length;
    return {c};
}

inline void append_utf8(std::string &out, std::uint32_t c) {
    const auto put = [&](std::uint32_t byte) { out.push_back(static_cast<char>(byte)); };
    if (c < 0x80) {
        put(c);
        return;
    }
    const int following = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    constexpr std::uint32_t lead[] = {0, 0xC0, 0xE0, 0xF0};
    put(lead[following] | c >> (6 * following));
    for (int k = following; k-- > 0;)
        put(0x80 | ((c >> (6 * k)) & 0x3F));
}

} // namespace glyphometry::detail
