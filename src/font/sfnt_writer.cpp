#include "sfnt_writer.hpp"
#include "pair_positioning.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace glyphometry::detail {
namespace {

constexpr std::size_t kMaxGlyphs = 4096;
constexpr std::size_t kMaxTotalPoints = 262144;
constexpr std::size_t kMaxPointsPerGlyph = 32767;
constexpr std::size_t kMaxContoursPerGlyph = 32767;
constexpr std::size_t kMaxFamilyBytes = 120;
constexpr std::size_t kMaxPostScriptBytes = 63;

// 2025-01-01T00:00:00Z in OpenType LONGDATETIME (seconds since 1904-01-01T00:00:00Z).
constexpr std::int64_t kFixedTimestamp = 3818534400LL;

constexpr std::uint32_t kSfntTrueTypeVersion = 0x00010000u;
constexpr std::uint32_t kHeadMagicNumber = 0x5F0F3CF5u;
constexpr std::uint32_t kCheckSumMagic = 0xB1B0AFBAu;

class Buffer {
public:
    void reserve(std::size_t n) { data_.reserve(n); }
    [[nodiscard]] std::size_t size() const noexcept { return data_.size(); }
    [[nodiscard]] std::vector<std::uint8_t> take() noexcept { return std::move(data_); }
    [[nodiscard]] std::span<const std::uint8_t> view() const noexcept { return data_; }

    void u8(std::uint64_t v) {
        if (v > 0xFFu)
            throw std::invalid_argument("uint8 field overflow");
        data_.push_back(static_cast<std::uint8_t>(v));
    }

    void u16(std::uint64_t v) {
        if (v > 0xFFFFu)
            throw std::invalid_argument("uint16 field overflow");
        data_.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
        data_.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    }

    void u32(std::uint64_t v) {
        if (v > 0xFFFFFFFFu)
            throw std::invalid_argument("uint32 field overflow");
        data_.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
        data_.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
        data_.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
        data_.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    }

    void i16(std::int64_t v) {
        if (v < -32768 || v > 32767)
            throw std::invalid_argument("int16 field overflow");
        const auto bits = static_cast<std::uint16_t>(static_cast<std::int16_t>(v));
        u16(bits);
    }

    void i32(std::int64_t v) {
        if (v < -2147483648LL || v > 2147483647LL)
            throw std::invalid_argument("int32 field overflow");
        const auto bits = static_cast<std::uint32_t>(static_cast<std::int32_t>(v));
        u32(bits);
    }

    void i64(std::int64_t v) {
        const auto bits = static_cast<std::uint64_t>(v);
        u32((bits >> 32) & 0xFFFFFFFFu);
        u32(bits & 0xFFFFFFFFu);
    }

    void tag(std::string_view t) {
        if (t.size() != 4u)
            throw std::invalid_argument("table tag must be 4 bytes");
        for (char c : t)
            data_.push_back(static_cast<std::uint8_t>(c));
    }

    void bytes(std::span<const std::uint8_t> src) {
        data_.insert(data_.end(), src.begin(), src.end());
    }

    void pad4() {
        while ((data_.size() & 3u) != 0u)
            data_.push_back(0u);
    }

private:
    std::vector<std::uint8_t> data_;
};

std::uint32_t compute_checksum(std::span<const std::uint8_t> data) noexcept {
    std::uint32_t sum = 0;
    std::size_t i = 0;
    for (; i + 4u <= data.size(); i += 4u) {
        const std::uint32_t word =
            (static_cast<std::uint32_t>(data[i]) << 24) |
            (static_cast<std::uint32_t>(data[i + 1u]) << 16) |
            (static_cast<std::uint32_t>(data[i + 2u]) << 8) |
            static_cast<std::uint32_t>(data[i + 3u]);
        sum += word;
    }
    if (i < data.size()) {
        std::uint32_t word = 0;
        for (std::size_t j = 0; i + j < data.size(); ++j)
            word |= static_cast<std::uint32_t>(data[i + j]) << (24u - 8u * j);
        sum += word;
    }
    return sum;
}

void write_u32_at(std::vector<std::uint8_t> &buf, std::size_t offset, std::uint32_t v) {
    if (offset + 4u > buf.size())
        throw std::invalid_argument("patch offset out of bounds");
    buf[offset] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
    buf[offset + 1u] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    buf[offset + 2u] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    buf[offset + 3u] = static_cast<std::uint8_t>(v & 0xFFu);
}

std::vector<std::uint8_t> utf8_to_utf16be(std::string_view input, bool reject_controls) {
    std::vector<std::uint8_t> out;
    out.reserve(input.size() * 2u);

    auto append_u16 = [&out](std::uint16_t unit) {
        out.push_back(static_cast<std::uint8_t>((unit >> 8) & 0xFFu));
        out.push_back(static_cast<std::uint8_t>(unit & 0xFFu));
    };

    std::size_t i = 0;
    const std::size_t n = input.size();
    while (i < n) {
        const auto b0 = static_cast<std::uint8_t>(input[i]);
        std::uint32_t cp = 0;
        if (b0 < 0x80u) {
            cp = b0;
            i += 1u;
        } else if (b0 >= 0xC2u && b0 <= 0xDFu) {
            if (i + 1u >= n)
                throw std::invalid_argument("truncated UTF-8 sequence");
            const auto b1 = static_cast<std::uint8_t>(input[i + 1u]);
            if ((b1 & 0xC0u) != 0x80u)
                throw std::invalid_argument("invalid UTF-8 continuation byte");
            cp = (static_cast<std::uint32_t>(b0 & 0x1Fu) << 6) |
                 static_cast<std::uint32_t>(b1 & 0x3Fu);
            i += 2u;
        } else if (b0 >= 0xE0u && b0 <= 0xEFu) {
            if (i + 2u >= n)
                throw std::invalid_argument("truncated UTF-8 sequence");
            const auto b1 = static_cast<std::uint8_t>(input[i + 1u]);
            const auto b2 = static_cast<std::uint8_t>(input[i + 2u]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u)
                throw std::invalid_argument("invalid UTF-8 continuation byte");
            if (b0 == 0xE0u && b1 < 0xA0u)
                throw std::invalid_argument("overlong UTF-8 sequence");
            if (b0 == 0xEDu && b1 >= 0xA0u)
                throw std::invalid_argument("UTF-8 surrogate code point");
            cp = (static_cast<std::uint32_t>(b0 & 0x0Fu) << 12) |
                 (static_cast<std::uint32_t>(b1 & 0x3Fu) << 6) |
                 static_cast<std::uint32_t>(b2 & 0x3Fu);
            i += 3u;
        } else if (b0 >= 0xF0u && b0 <= 0xF4u) {
            if (i + 3u >= n)
                throw std::invalid_argument("truncated UTF-8 sequence");
            const auto b1 = static_cast<std::uint8_t>(input[i + 1u]);
            const auto b2 = static_cast<std::uint8_t>(input[i + 2u]);
            const auto b3 = static_cast<std::uint8_t>(input[i + 3u]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u)
                throw std::invalid_argument("invalid UTF-8 continuation byte");
            if (b0 == 0xF0u && b1 < 0x90u)
                throw std::invalid_argument("overlong UTF-8 sequence");
            if (b0 == 0xF4u && b1 >= 0x90u)
                throw std::invalid_argument("UTF-8 code point exceeds U+10FFFF");
            cp = (static_cast<std::uint32_t>(b0 & 0x07u) << 18) |
                 (static_cast<std::uint32_t>(b1 & 0x3Fu) << 12) |
                 (static_cast<std::uint32_t>(b2 & 0x3Fu) << 6) |
                 static_cast<std::uint32_t>(b3 & 0x3Fu);
            i += 4u;
        } else {
            throw std::invalid_argument("invalid UTF-8 lead byte");
        }

        if (reject_controls && (cp <= 0x1Fu || (cp >= 0x7Fu && cp <= 0x9Fu)))
            throw std::invalid_argument("family name contains control character");

        if (cp <= 0xFFFFu) {
            append_u16(static_cast<std::uint16_t>(cp));
        } else {
            const std::uint32_t v = cp - 0x10000u;
            append_u16(static_cast<std::uint16_t>(0xD800u + (v >> 10)));
            append_u16(static_cast<std::uint16_t>(0xDC00u + (v & 0x3FFu)));
        }
    }
    return out;
}

void validate_postscript(std::string_view ps) {
    if (ps.empty())
        throw std::invalid_argument("PostScript name must not be empty");
    if (ps.size() > kMaxPostScriptBytes)
        throw std::length_error("PostScript name exceeds 63 bytes");
    for (char c : ps) {
        const auto uc = static_cast<unsigned char>(c);
        const bool ok = (uc >= 'A' && uc <= 'Z') ||
                        (uc >= 'a' && uc <= 'z') ||
                        (uc >= '0' && uc <= '9') ||
                        uc == '-';
        if (!ok)
            throw std::invalid_argument("PostScript name allows only ASCII alphanumerics and hyphen");
    }
}

std::int16_t checked_coord(const Rational &r) {
    if (boost::multiprecision::denominator(r) != 1)
        throw std::invalid_argument("glyph coordinate must be integral");
    const auto &num = boost::multiprecision::numerator(r);
    if (num < -32768 || num > 32767)
        throw std::invalid_argument("glyph coordinate out of int16 range");
    return static_cast<std::int16_t>(num.convert_to<int>());
}

struct SnappedPoint {
    std::int16_t x{};
    std::int16_t y{};
    bool on_curve{};
};

struct EncodedGlyph {
    std::uint16_t advance{};
    std::int16_t lsb{};
    bool has_contours{};
    std::int16_t x_min{};
    std::int16_t y_min{};
    std::int16_t x_max{};
    std::int16_t y_max{};
    std::uint16_t num_contours{};
    std::uint16_t num_points{};
    std::vector<std::uint8_t> glyf_bytes;
};

EncodedGlyph encode_simple_glyph(std::uint16_t advance,
                                 const std::vector<std::vector<SnappedPoint>> &contours) {
    EncodedGlyph g;
    g.advance = advance;
    if (contours.empty()) {
        g.lsb = 0;
        g.has_contours = false;
        return g;
    }

    if (contours.size() > kMaxContoursPerGlyph)
        throw std::length_error("glyph exceeds 32767 contours");

    g.has_contours = true;
    g.num_contours = static_cast<std::uint16_t>(contours.size());

    std::int16_t x_min = std::numeric_limits<std::int16_t>::max();
    std::int16_t y_min = std::numeric_limits<std::int16_t>::max();
    std::int16_t x_max = std::numeric_limits<std::int16_t>::min();
    std::int16_t y_max = std::numeric_limits<std::int16_t>::min();

    std::size_t point_count = 0;
    std::vector<std::uint16_t> end_pts;
    end_pts.reserve(contours.size());
    for (const auto &contour : contours) {
        if (contour.empty())
            throw std::invalid_argument("contour must not be empty");
        if (contour.size() > kMaxPointsPerGlyph - point_count)
            throw std::length_error("glyph exceeds 32767 points");
        point_count += contour.size();
        end_pts.push_back(static_cast<std::uint16_t>(point_count - 1u));
        for (const auto &pt : contour) {
            x_min = std::min(x_min, pt.x);
            y_min = std::min(y_min, pt.y);
            x_max = std::max(x_max, pt.x);
            y_max = std::max(y_max, pt.y);
        }
    }

    g.x_min = x_min;
    g.y_min = y_min;
    g.x_max = x_max;
    g.y_max = y_max;
    g.lsb = x_min;
    g.num_points = static_cast<std::uint16_t>(point_count);

    std::vector<std::uint8_t> flags;
    flags.reserve(point_count);
    Buffer x_coords;
    Buffer y_coords;
    x_coords.reserve(point_count * 2u);
    y_coords.reserve(point_count * 2u);

    std::int32_t prev_x = 0;
    std::int32_t prev_y = 0;
    for (const auto &contour : contours) {
        for (const auto &pt : contour) {
            const std::int32_t dx = static_cast<std::int32_t>(pt.x) - prev_x;
            const std::int32_t dy = static_cast<std::int32_t>(pt.y) - prev_y;
            if (dx < -32768 || dx > 32767 || dy < -32768 || dy > 32767)
                throw std::invalid_argument("glyf coordinate delta overflows int16");
            prev_x = pt.x;
            prev_y = pt.y;

            std::uint8_t flag = pt.on_curve ? 0x01u : 0x00u;

            if (dx == 0) {
                flag |= 0x10u;
            } else if (dx >= -255 && dx <= 255) {
                flag |= 0x02u;
                if (dx > 0) {
                    flag |= 0x10u;
                    x_coords.u8(static_cast<std::uint64_t>(dx));
                } else {
                    x_coords.u8(static_cast<std::uint64_t>(-dx));
                }
            } else {
                x_coords.i16(dx);
            }

            if (dy == 0) {
                flag |= 0x20u;
            } else if (dy >= -255 && dy <= 255) {
                flag |= 0x04u;
                if (dy > 0) {
                    flag |= 0x20u;
                    y_coords.u8(static_cast<std::uint64_t>(dy));
                } else {
                    y_coords.u8(static_cast<std::uint64_t>(-dy));
                }
            } else {
                y_coords.i16(dy);
            }

            flags.push_back(flag);
        }
    }

    Buffer out;
    out.reserve(12u + end_pts.size() * 2u + flags.size() + x_coords.size() + y_coords.size() + 4u);
    out.i16(g.num_contours);
    out.i16(g.x_min);
    out.i16(g.y_min);
    out.i16(g.x_max);
    out.i16(g.y_max);
    for (std::uint16_t ep : end_pts)
        out.u16(ep);
    out.u16(0u); // instructionLength (unhinted)

    std::size_t i = 0;
    while (i < flags.size()) {
        const std::uint8_t f = flags[i];
        std::size_t run = 1;
        while (i + run < flags.size() && flags[i + run] == f && run < 256u)
            ++run;
        if (run >= 3u) {
            out.u8(static_cast<std::uint8_t>(f | 0x08u));
            out.u8(static_cast<std::uint8_t>(run - 1u));
        } else {
            for (std::size_t k = 0; k < run; ++k)
                out.u8(f);
        }
        i += run;
    }

    out.bytes(x_coords.view());
    out.bytes(y_coords.view());
    out.pad4();
    g.glyf_bytes = out.take();
    return g;
}

EncodedGlyph make_notdef(unsigned upem, int ascent) {
    const auto advance = static_cast<std::uint16_t>(std::max<unsigned>(1u, (upem * 3u + 2u) / 5u));
    const auto x0 = static_cast<std::int16_t>(std::max<int>(1, static_cast<int>(advance) / 10));
    const auto x1 = static_cast<std::int16_t>(static_cast<int>(advance) - static_cast<int>(x0));
    const auto y0 = static_cast<std::int16_t>(0);
    const auto y1 = static_cast<std::int16_t>(
        std::min<int>(ascent, std::max<int>(1, static_cast<int>((upem * 7u + 5u) / 10u))));

    // Clockwise outer contour in glyph frame (x right, y up).
    const std::vector<std::vector<SnappedPoint>> contours = {{
        SnappedPoint{x0, y0, true},
        SnappedPoint{x0, y1, true},
        SnappedPoint{x1, y1, true},
        SnappedPoint{x1, y0, true},
    }};
    return encode_simple_glyph(advance, contours);
}

std::vector<std::uint8_t> build_cmap(std::span<const GridLetter> letters) {
    struct Format4Seg {
        std::uint16_t start_code{};
        std::uint16_t end_code{};
        std::uint16_t start_gid{};
    };
    struct Format12Group {
        std::uint32_t start_code{};
        std::uint32_t end_code{};
        std::uint32_t start_gid{};
    };

    std::vector<Format4Seg> f4_segs;
    std::vector<Format12Group> f12_groups;

    for (std::size_t i = 0; i < letters.size(); ++i) {
        const std::uint32_t cp = letters[i].scalar;
        const std::uint32_t gid = static_cast<std::uint32_t>(i + 1u);

        if (cp <= 0xFFFFu) {
            const auto cp16 = static_cast<std::uint16_t>(cp);
            if (!f4_segs.empty() &&
                static_cast<std::uint32_t>(f4_segs.back().end_code) + 1u == cp) {
                f4_segs.back().end_code = cp16;
            } else {
                f4_segs.push_back(Format4Seg{cp16, cp16, static_cast<std::uint16_t>(gid)});
            }
        }

        if (!f12_groups.empty() && f12_groups.back().end_code + 1u == cp) {
            f12_groups.back().end_code = cp;
        } else {
            f12_groups.push_back(Format12Group{cp, cp, gid});
        }
    }

    // Mandatory format 4 sentinel segment.
    f4_segs.push_back(Format4Seg{0xFFFFu, 0xFFFFu, 0u});

    const std::uint32_t seg_count = static_cast<std::uint32_t>(f4_segs.size());
    const std::uint32_t seg_count_x2 = seg_count * 2u;
    const std::uint32_t entry_selector = static_cast<std::uint32_t>(std::bit_width(seg_count) - 1);
    const std::uint32_t search_range = (1u << entry_selector) * 2u;
    const std::uint32_t range_shift = seg_count_x2 - search_range;
    const std::uint32_t f4_length = 16u + 8u * seg_count;

    Buffer fmt4;
    fmt4.reserve(f4_length);
    fmt4.u16(4u);
    fmt4.u16(f4_length);
    fmt4.u16(0u); // language
    fmt4.u16(seg_count_x2);
    fmt4.u16(search_range);
    fmt4.u16(entry_selector);
    fmt4.u16(range_shift);
    for (const auto &s : f4_segs)
        fmt4.u16(s.end_code);
    fmt4.u16(0u); // reservedPad
    for (const auto &s : f4_segs)
        fmt4.u16(s.start_code);
    for (const auto &s : f4_segs) {
        if (s.start_code == 0xFFFFu) {
            fmt4.i16(1);
        } else {
            const std::uint16_t delta =
                static_cast<std::uint16_t>((static_cast<std::uint32_t>(s.start_gid) - s.start_code) & 0xFFFFu);
            fmt4.u16(delta);
        }
    }
    for (std::size_t i = 0; i < f4_segs.size(); ++i)
        fmt4.u16(0u); // idRangeOffset

    Buffer cmap;
    const bool emit_format12 = !f12_groups.empty();
    const std::uint16_t num_records = emit_format12 ? 4u : 2u;
    const std::uint32_t f4_offset = 4u + 8u * num_records;
    const std::uint32_t f12_offset = f4_offset + static_cast<std::uint32_t>(fmt4.size());

    cmap.u16(0u); // version
    cmap.u16(num_records);

    // Records sorted by (platformID, encodingID).
    cmap.u16(0u);
    cmap.u16(3u);
    cmap.u32(f4_offset);
    if (emit_format12) {
        cmap.u16(0u);
        cmap.u16(4u);
        cmap.u32(f12_offset);
    }
    cmap.u16(3u);
    cmap.u16(1u);
    cmap.u32(f4_offset);
    if (emit_format12) {
        cmap.u16(3u);
        cmap.u16(10u);
        cmap.u32(f12_offset);
    }

    cmap.bytes(fmt4.view());

    if (emit_format12) {
        const std::uint32_t f12_length = 16u + 12u * static_cast<std::uint32_t>(f12_groups.size());
        cmap.u16(12u);
        cmap.u16(0u); // reserved
        cmap.u32(f12_length);
        cmap.u32(0u); // language
        cmap.u32(f12_groups.size());
        for (const auto &g : f12_groups) {
            cmap.u32(g.start_code);
            cmap.u32(g.end_code);
            cmap.u32(g.start_gid);
        }
    }

    return cmap.take();
}

std::vector<std::uint8_t> build_name(const std::vector<std::uint8_t> &family_utf16,
                                     std::string_view postscript) {
    struct Entry {
        std::uint16_t id{};
        std::vector<std::uint8_t> data;
    };

    const std::string unique_id = "1.000;NONE;" + std::string(postscript);
    std::array<Entry, 6> entries = {{
        {1u, family_utf16},
        {2u, utf8_to_utf16be("Regular", false)},
        {3u, utf8_to_utf16be(unique_id, false)},
        {4u, family_utf16},
        {5u, utf8_to_utf16be("Version 1.000", false)},
        {6u, utf8_to_utf16be(postscript, false)},
    }};

    const std::uint16_t count = static_cast<std::uint16_t>(entries.size());
    const std::uint16_t storage_offset = static_cast<std::uint16_t>(6u + 12u * count);

    Buffer out;
    out.u16(0u); // version
    out.u16(count);
    out.u16(storage_offset);

    std::size_t str_offset = 0;
    for (const auto &e : entries) {
        out.u16(3u);      // Windows
        out.u16(1u);      // Unicode BMP
        out.u16(0x0409u); // English (US)
        out.u16(e.id);
        out.u16(e.data.size());
        out.u16(str_offset);
        str_offset += e.data.size();
    }
    for (const auto &e : entries)
        out.bytes(e.data);

    return out.take();
}

void set_unicode_range_bits(std::array<std::uint32_t, 4> &ranges,
                            std::uint32_t cp) noexcept {
    auto set_bit = [&ranges](unsigned bit) {
        ranges[bit / 32u] |= (1u << (bit % 32u));
    };

    if (cp <= 0x007Fu) {
        set_bit(0u);
    } else if (cp <= 0x00FFu) {
        set_bit(1u);
    } else if (cp <= 0x017Fu) {
        set_bit(2u);
    } else if (cp <= 0x024Fu) {
        set_bit(3u);
    } else if (cp >= 0x0250u && cp <= 0x02AFu) {
        set_bit(4u);
    } else if (cp >= 0x02B0u && cp <= 0x02FFu) {
        set_bit(5u);
    } else if (cp >= 0x0300u && cp <= 0x036Fu) {
        set_bit(6u);
    } else if (cp >= 0x0370u && cp <= 0x03FFu) {
        set_bit(7u);
    } else if (cp >= 0x0400u && cp <= 0x04FFu) {
        set_bit(9u);
    } else if (cp >= 0x0530u && cp <= 0x058Fu) {
        set_bit(10u);
    } else if (cp >= 0x0590u && cp <= 0x05FFu) {
        set_bit(11u);
    } else if (cp >= 0x0600u && cp <= 0x06FFu) {
        set_bit(13u);
    } else if (cp >= 0x1E00u && cp <= 0x1EFFu) {
        set_bit(29u);
    } else if (cp >= 0x1F00u && cp <= 0x1FFFu) {
        set_bit(30u);
    } else if (cp >= 0x2000u && cp <= 0x206Fu) {
        set_bit(31u);
    } else if (cp >= 0x20A0u && cp <= 0x20CFu) {
        set_bit(33u);
    } else if (cp >= 0x2100u && cp <= 0x214Fu) {
        set_bit(35u);
    } else if (cp >= 0x2190u && cp <= 0x21FFu) {
        set_bit(37u);
    } else if (cp >= 0x2200u && cp <= 0x22FFu) {
        set_bit(38u);
    } else if (cp >= 0x25A0u && cp <= 0x25FFu) {
        set_bit(45u);
    } else if (cp >= 0x2600u && cp <= 0x26FFu) {
        set_bit(46u);
    } else if (cp >= 0x4E00u && cp <= 0x9FFFu) {
        set_bit(59u);
    } else if (cp >= 0x10000u) {
        set_bit(57u); // Non-Plane 0
    }
}

struct TableEntry {
    std::string_view tag;
    std::vector<std::uint8_t> data;
    std::uint32_t checksum{};
    std::uint32_t offset{};
};

} // namespace

std::vector<std::uint8_t> write_truetype(const std::string &family, const std::string &postscript,
                                         unsigned upem, int ascent, int descent,
                                         std::span<const GridLetter> letters, std::span<const KerningPair> pairs) {
    if (family.empty())
        throw std::invalid_argument("family name must not be empty");
    if (family.size() > kMaxFamilyBytes)
        throw std::length_error("family name exceeds 120 UTF-8 bytes");
    const std::vector<std::uint8_t> family_utf16 = utf8_to_utf16be(family, true);

    validate_postscript(postscript);

    if (upem < 16u || upem > 16384u)
        throw std::invalid_argument("unitsPerEm must be in 16..16384");
    if (ascent <= 0 || ascent > 32767)
        throw std::invalid_argument("ascent must be in 1..32767");
    if (descent > 0 || descent < -32768)
        throw std::invalid_argument("descent must be in -32768..0");

    if (letters.size() > kMaxGlyphs)
        throw std::length_error("glyph count exceeds 4096");

    // Pre-validate scalars, advances, contour counts, and point budgets ahead of allocations.
    std::size_t total_points = 0; // Only caller-supplied points count toward the budget.
    for (std::size_t i = 0; i < letters.size(); ++i) {
        const auto &letter = letters[i];
        const std::uint32_t s = letter.scalar;
        if (s < 0x20u || s > 0x10FFFFu || (s >= 0xD800u && s <= 0xDFFFu) || s == 0xFFFFu)
            throw std::invalid_argument("invalid Unicode scalar");
        if (i > 0u && s <= letters[i - 1u].scalar)
            throw std::invalid_argument("scalars must be strictly sorted and unique");
        if (letter.advance > 0xFFFFu)
            throw std::invalid_argument("advance width exceeds uint16 range");
        if (letter.contours.size() > kMaxContoursPerGlyph)
            throw std::length_error("glyph exceeds 32767 contours");

        std::size_t glyph_points = 0;
        for (const auto &contour : letter.contours) {
            if (contour.empty())
                throw std::invalid_argument("contour must not be empty");
            if (contour.size() > kMaxPointsPerGlyph - glyph_points)
                throw std::length_error("glyph exceeds 32767 points");
            glyph_points += contour.size();
            if (contour.size() > kMaxTotalPoints - total_points)
                throw std::length_error("font exceeds 262144 total points");
            total_points += contour.size();
        }
    }

    const std::size_t num_glyphs = letters.size() + 1u;
    std::vector<EncodedGlyph> glyphs;
    glyphs.reserve(num_glyphs);
    glyphs.push_back(make_notdef(upem, ascent));

    std::int16_t measured_x_height = 0;
    std::int16_t measured_cap_height = 0;
    std::array<std::uint32_t, 4> unicode_ranges{};

    for (const auto &letter : letters) {
        set_unicode_range_bits(unicode_ranges, letter.scalar);
        std::vector<std::vector<SnappedPoint>> snapped;
        snapped.reserve(letter.contours.size());
        for (const auto &contour : letter.contours) {
            std::vector<SnappedPoint> sc;
            sc.reserve(contour.size());
            for (const auto &op : contour) {
                sc.push_back(SnappedPoint{
                    checked_coord(op.point.x),
                    checked_coord(op.point.y),
                    op.on_curve,
                });
            }
            snapped.push_back(std::move(sc));
        }

        glyphs.push_back(encode_simple_glyph(static_cast<std::uint16_t>(letter.advance), snapped));
        const auto &encoded = glyphs.back();
        if (encoded.has_contours) {
            if (letter.scalar == static_cast<std::uint32_t>('x') && encoded.y_max > 0)
                measured_x_height = encoded.y_max;
            if (letter.scalar == static_cast<std::uint32_t>('H') && encoded.y_max > 0)
                measured_cap_height = encoded.y_max;
        }
    }

    // Compute font-wide bboxes, extrema, and metrics.
    std::int16_t font_x_min = std::numeric_limits<std::int16_t>::max();
    std::int16_t font_y_min = std::numeric_limits<std::int16_t>::max();
    std::int16_t font_x_max = std::numeric_limits<std::int16_t>::min();
    std::int16_t font_y_max = std::numeric_limits<std::int16_t>::min();

    std::uint16_t advance_width_max = 0;
    std::int64_t min_lsb = std::numeric_limits<std::int64_t>::max();
    std::int64_t min_rsb = std::numeric_limits<std::int64_t>::max();
    std::int64_t max_x_extent = std::numeric_limits<std::int64_t>::min();
    std::uint16_t max_points = 0;
    std::uint16_t max_contours = 0;

    std::uint64_t nonzero_adv_sum = 0;
    std::uint64_t nonzero_adv_count = 0;
    bool fixed_pitch = true;
    const std::uint16_t first_advance = glyphs[0].advance;

    for (const auto &g : glyphs) {
        advance_width_max = std::max(advance_width_max, g.advance);
        if (g.advance != first_advance)
            fixed_pitch = false;
        if (g.advance > 0u) {
            nonzero_adv_sum += g.advance;
            ++nonzero_adv_count;
        }
        if (g.has_contours) {
            font_x_min = std::min(font_x_min, g.x_min);
            font_y_min = std::min(font_y_min, g.y_min);
            font_x_max = std::max(font_x_max, g.x_max);
            font_y_max = std::max(font_y_max, g.y_max);
            max_points = std::max(max_points, g.num_points);
            max_contours = std::max(max_contours, g.num_contours);

            const std::int64_t lsb = g.lsb;
            const std::int64_t extent = lsb + (static_cast<std::int64_t>(g.x_max) - g.x_min);
            const std::int64_t rsb = static_cast<std::int64_t>(g.advance) - extent;
            min_lsb = std::min(min_lsb, lsb);
            min_rsb = std::min(min_rsb, rsb);
            max_x_extent = std::max(max_x_extent, extent);
        }
    }

    const std::uint64_t avg_char_width_u64 =
        nonzero_adv_count ? (nonzero_adv_sum + nonzero_adv_count / 2u) / nonzero_adv_count : 0u;
    if (avg_char_width_u64 > 32767u)
        throw std::invalid_argument("OS/2 xAvgCharWidth overflows int16");
    const auto avg_char_width = static_cast<std::int64_t>(avg_char_width_u64);

    // Build glyf and loca (long format 1).
    Buffer glyf;
    Buffer loca;
    loca.reserve((num_glyphs + 1u) * 4u);
    for (const auto &g : glyphs) {
        loca.u32(glyf.size());
        glyf.bytes(g.glyf_bytes);
    }
    loca.u32(glyf.size());

    // Build hmtx (full).
    Buffer hmtx;
    hmtx.reserve(num_glyphs * 4u);
    for (const auto &g : glyphs) {
        hmtx.u16(g.advance);
        hmtx.i16(g.lsb);
    }

    // Build head (54 bytes).
    Buffer head;
    head.reserve(54u);
    head.u16(1u); // majorVersion
    head.u16(0u); // minorVersion
    head.u32(0x00010000u); // fontRevision 1.0
    head.u32(0u); // checkSumAdjustment placeholder
    head.u32(kHeadMagicNumber);
    head.u16(0x000Bu); // baseline y=0, lsb x=0, integer ppem
    head.u16(upem);
    head.i64(kFixedTimestamp);
    head.i64(kFixedTimestamp);
    head.i16(font_x_min);
    head.i16(font_y_min);
    head.i16(font_x_max);
    head.i16(font_y_max);
    head.u16(0u); // macStyle regular upright
    head.u16(8u); // lowestRecPPEM
    head.i16(2);  // fontDirectionHint
    head.i16(1);  // indexToLocFormat (long)
    head.i16(0);  // glyphDataFormat

    // Build hhea (36 bytes).
    Buffer hhea;
    hhea.reserve(36u);
    hhea.u16(1u); // majorVersion
    hhea.u16(0u); // minorVersion
    hhea.i16(ascent);
    hhea.i16(descent);
    hhea.i16(0); // lineGap
    hhea.u16(advance_width_max);
    hhea.i16(min_lsb);
    hhea.i16(min_rsb);
    hhea.i16(max_x_extent);
    hhea.i16(1); // caretSlopeRise (upright)
    hhea.i16(0); // caretSlopeRun
    hhea.i16(0); // caretOffset
    hhea.i16(0); // reserved 0
    hhea.i16(0); // reserved 1
    hhea.i16(0); // reserved 2
    hhea.i16(0); // reserved 3
    hhea.i16(0); // metricDataFormat
    hhea.u16(num_glyphs);

    // Build maxp version 1.0 (32 bytes).
    Buffer maxp;
    maxp.reserve(32u);
    maxp.u32(0x00010000u);
    maxp.u16(num_glyphs);
    maxp.u16(max_points);
    maxp.u16(max_contours);
    maxp.u16(0u); // maxCompositePoints
    maxp.u16(0u); // maxCompositeContours
    maxp.u16(1u); // maxZones
    maxp.u16(0u); // maxTwilightPoints
    maxp.u16(0u); // maxStorage
    maxp.u16(0u); // maxFunctionDefs
    maxp.u16(0u); // maxInstructionDefs
    maxp.u16(0u); // maxStackElements
    maxp.u16(0u); // maxSizeOfInstructions
    maxp.u16(0u); // maxComponentElements
    maxp.u16(0u); // maxComponentDepth

    // Build post version 3.0 (32 bytes).
    const int underline_thickness = std::max<int>(1, static_cast<int>(upem / 20u));
    const int underline_position = -std::max<int>(1, static_cast<int>(upem / 10u));
    Buffer post;
    post.reserve(32u);
    post.u32(0x00030000u); // version 3.0
    post.i32(0);           // italicAngle (upright)
    post.i16(underline_position);
    post.i16(underline_thickness);
    post.u32(fixed_pitch ? 1u : 0u);
    post.u32(0u); // minMemType42
    post.u32(0u); // maxMemType42
    post.u32(0u); // minMemType1
    post.u32(0u); // maxMemType1

    // Build OS/2 version 4 (96 bytes).
    const auto win_ascent = static_cast<std::uint64_t>(
        std::max<std::int64_t>({static_cast<std::int64_t>(ascent), static_cast<std::int64_t>(font_y_max), 0}));
    const auto win_descent = static_cast<std::uint64_t>(
        std::max<std::int64_t>({-static_cast<std::int64_t>(descent), -static_cast<std::int64_t>(font_y_min), 0}));
    const std::uint16_t first_char =
        letters.empty() ? 0u : static_cast<std::uint16_t>(std::min<std::uint32_t>(letters.front().scalar, 0xFFFFu));
    const std::uint16_t last_char =
        letters.empty() ? 0u : static_cast<std::uint16_t>(std::min<std::uint32_t>(letters.back().scalar, 0xFFFFu));

    const int sub_x_size = std::max<int>(1, static_cast<int>((upem * 65u + 50u) / 100u));
    const int sub_y_size = std::max<int>(1, static_cast<int>((upem * 60u + 50u) / 100u));
    const int sub_y_off = static_cast<int>((upem * 75u + 500u) / 1000u);
    const int sup_y_off = static_cast<int>((upem * 35u + 50u) / 100u);
    const int strike_size = std::max<int>(1, static_cast<int>((upem * 5u + 50u) / 100u));
    const int strike_pos = std::clamp<int>(static_cast<int>((static_cast<std::int64_t>(ascent) * 3 + 5) / 10), 0, ascent);
    const int x_height = measured_x_height > 0
                             ? static_cast<int>(measured_x_height)
                             : std::clamp<int>(static_cast<int>((upem + 1u) / 2u), 1, ascent);
    const int cap_height = measured_cap_height > 0
                               ? static_cast<int>(measured_cap_height)
                               : std::clamp<int>(static_cast<int>((upem * 7u + 5u) / 10u), 1, ascent);

    Buffer os2;
    os2.reserve(96u);
    os2.u16(4u); // version 4
    os2.i16(avg_char_width);
    os2.u16(400u); // usWeightClass (Regular)
    os2.u16(5u);   // usWidthClass (Medium)
    os2.u16(0u);   // fsType (installable)
    os2.i16(sub_x_size);
    os2.i16(sub_y_size);
    os2.i16(0); // ySubscriptXOffset
    os2.i16(sub_y_off);
    os2.i16(sub_x_size);
    os2.i16(sub_y_size);
    os2.i16(0); // ySuperscriptXOffset
    os2.i16(sup_y_off);
    os2.i16(strike_size);
    os2.i16(strike_pos);
    os2.i16(0); // sFamilyClass
    for (int p = 0; p < 10; ++p)
        os2.u8(0u); // panose
    for (std::uint32_t r : unicode_ranges)
        os2.u32(r);
    os2.tag("NONE"); // achVendID
    os2.u16(0x00C0u); // fsSelection: REGULAR | USE_TYPO_METRICS
    os2.u16(first_char);
    os2.u16(last_char);
    os2.i16(ascent);
    os2.i16(descent);
    os2.i16(0); // sTypoLineGap
    os2.u16(win_ascent);
    os2.u16(win_descent);
    os2.u32(0u); // A few mapped scalars cannot establish code page coverage.
    os2.u32(0u); // ulCodePageRange2
    os2.i16(x_height);
    os2.i16(cap_height);
    os2.u16(0u);      // usDefaultChar (.notdef)
    os2.u16(0x0020u); // usBreakChar (space)
    os2.u16(pairs.empty() ? 0u : 2u); // usMaxContext

    std::vector<TableEntry> tables;
    tables.reserve(pairs.empty() ? 10u : 11u);
    if (!pairs.empty())
        tables.push_back(TableEntry{"GPOS", pair_positioning(letters, pairs), 0u, 0u});
    tables.push_back(TableEntry{"OS/2", os2.take(), 0u, 0u});
    tables.push_back(TableEntry{"cmap", build_cmap(letters), 0u, 0u});
    tables.push_back(TableEntry{"glyf", glyf.take(), 0u, 0u});
    tables.push_back(TableEntry{"head", head.take(), 0u, 0u});
    tables.push_back(TableEntry{"hhea", hhea.take(), 0u, 0u});
    tables.push_back(TableEntry{"hmtx", hmtx.take(), 0u, 0u});
    tables.push_back(TableEntry{"loca", loca.take(), 0u, 0u});
    tables.push_back(TableEntry{"maxp", maxp.take(), 0u, 0u});
    tables.push_back(TableEntry{"name", build_name(family_utf16, postscript), 0u, 0u});
    tables.push_back(TableEntry{"post", post.take(), 0u, 0u});

    std::sort(tables.begin(), tables.end(),
              [](const TableEntry &a, const TableEntry &b) { return a.tag < b.tag; });

    const std::uint32_t num_tables = static_cast<std::uint32_t>(tables.size());
    const std::uint32_t entry_selector = static_cast<std::uint32_t>(std::bit_width(num_tables) - 1);
    const std::uint32_t search_range = (1u << entry_selector) * 16u;
    const std::uint32_t range_shift = num_tables * 16u - search_range;

    std::size_t current_offset = 12u + 16u * tables.size();
    std::size_t head_offset = 0;
    for (auto &t : tables) {
        if (current_offset > 0xFFFFFFFFu || t.data.size() > 0xFFFFFFFFu)
            throw std::length_error("SFNT file exceeds 32-bit offset limit");
        t.offset = static_cast<std::uint32_t>(current_offset);
        t.checksum = compute_checksum(t.data);
        if (t.tag == "head")
            head_offset = current_offset;
        const std::size_t padded = (t.data.size() + 3u) & ~std::size_t{3u};
        if (padded > 0xFFFFFFFFu - current_offset)
            throw std::length_error("SFNT file exceeds 32-bit offset limit");
        current_offset += padded;
    }

    Buffer file;
    file.reserve(current_offset);
    file.u32(kSfntTrueTypeVersion);
    file.u16(num_tables);
    file.u16(search_range);
    file.u16(entry_selector);
    file.u16(range_shift);

    for (const auto &t : tables) {
        file.tag(t.tag);
        file.u32(t.checksum);
        file.u32(t.offset);
        file.u32(t.data.size());
    }

    for (const auto &t : tables) {
        file.bytes(t.data);
        file.pad4();
    }

    std::vector<std::uint8_t> bytes = file.take();
    const std::uint32_t whole_sum = compute_checksum(bytes);
    const std::uint32_t adjustment = kCheckSumMagic - whole_sum;
    write_u32_at(bytes, head_offset + 8u, adjustment);
    return bytes;
}

} // namespace glyphometry::detail
