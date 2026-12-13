#include "glyf.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <type_traits>
#if defined(__aarch64__) && defined(__ARM_NEON) && defined(__AARCH64EL__)
#include <arm_neon.h>
#endif

namespace glyphometry::sfnt {
namespace {

Point middle(const Point &a, const Point &b) { return {(a.x + b.x) / 2, (a.y + b.y) / 2}; }

// Insert implied on-curve points after the stored points have been varied.
// Preserve zero-length lines between distinct indices for a variable glyph.
// Removing those lines at just one location would change segment numbering.
Contour quadratic_contour(std::span<const Point> points, std::span<const std::uint8_t> flags,
                          bool keep_zero_lines) {
    const bool first_on = (flags.front() & 1) != 0, last_on = (flags.back() & 1) != 0;
    const Point initial = first_on ? points.front() : last_on ? points.back() : middle(points.back(), points.front());
    Point current = initial;
    const Point *pending = nullptr;
    Contour segments;
    for (std::size_t i = first_on ? 1 : 0; i < points.size(); ++i) {
        const auto &p = points[i];
        if (flags[i] & 1) {
            if (pending)
                segments.push_back({current, *pending, p});
            else if (keep_zero_lines || current != p)
                segments.push_back({current, p});
            current = p;
            pending = nullptr;
        } else {
            if (pending) {
                auto implied = middle(*pending, p);
                segments.push_back({current, *pending, implied});
                current = std::move(implied);
            }
            pending = &p;
        }
    }
    if (pending)
        segments.push_back({current, *pending, initial});
    else if (current != initial || (keep_zero_lines && first_on && points.size() > 1))
        segments.push_back({current, initial});
    return segments;
}

// A flag selects a big-endian word, a signed magnitude byte or no bytes.
// The coefficients retain the used octets and zero any preceding bytes.
struct Encoding {
    std::uint8_t bytes;
    std::int8_t low;
    std::int16_t high;
};

constexpr Encoding encoding(unsigned flag, unsigned short_bit, unsigned same_bit) {
    const bool same = (flag & same_bit) != 0;
    if (flag & short_bit)
        return {1, static_cast<std::int8_t>(same ? 1 : -1), 0};
    return same ? Encoding{} : Encoding{2, 1, 256};
}

struct PointEncoding {
    Encoding x, y;
};

constexpr auto encodings = [] {
    std::array<PointEncoding, 128> result{};
    for (unsigned flag = 0; flag < result.size(); ++flag)
        result[flag] = {encoding(flag, 2, 16), encoding(flag, 4, 32)};
    return result;
}();

// Pack the two byte counts into separate 32-bit lanes. Each sum is at
// most 65536 * 2, so a repeated flag cannot carry into the other lane.
constexpr auto widths = [] {
    std::array<std::uint64_t, 128> result{};
    for (unsigned i = 0; i < result.size(); ++i)
        result[i] = encodings[i].x.bytes + (std::uint64_t{encodings[i].y.bytes} << 32);
    return result;
}();

int delta(const std::uint8_t *&next, Encoding code) {
    // The window ends at the last consumed byte. The header and flags
    // precede it even when both coordinate streams are empty.
    next += code.bytes;
    return static_cast<std::int16_t>(next[-2] * code.high + next[-1] * code.low);
}

#if defined(__aarch64__) && defined(__ARM_NEON) && defined(__AARCH64EL__)
// Accumulate two pairs of signed deltas in 32-bit lanes. Carry the last
// pair to the next group and widen when writing the stored points.
void add_pair(int32x4_t d, int32x4_t &origin, FixedPoint *out) {
    const auto both = vaddq_s32(origin, vaddq_s32(d, vextq_s32(vdupq_n_s32(0), d, 2)));
    origin = vcombine_s32(vget_high_s32(both), vget_high_s32(both));
    out[0] = {vgetq_lane_s32(both, 0), vgetq_lane_s32(both, 1)};
    out[1] = {vgetq_lane_s32(both, 2), vgetq_lane_s32(both, 3)};
}

void read_eight(const std::uint8_t *flags, const std::uint8_t *&xs, const std::uint8_t *&ys,
                int32x4_t &origin, FixedPoint *out) {
    // Put x and y fields in even and odd bytes with matching bit positions.
    const auto f = vmovl_u8(vld1_u8(flags));
    const auto fields = vreinterpretq_u8_u16(vorrq_u16(f, vshlq_n_u16(f, 7)));
    const auto one = vdupq_n_u8(1), two = vdupq_n_u8(2), zero = vdupq_n_u8(0);
    const auto byte = vtstq_u8(fields, two);
    const auto same = vtstq_u8(fields, vdupq_n_u8(16));
    const auto width = vbslq_u8(byte, one, vbicq_u8(two, same));
    // Parallel prefix sums within the interleaved x and y streams.
    auto end = vaddq_u8(width, vextq_u8(zero, width, 14));
    end = vaddq_u8(end, vextq_u8(zero, end, 12));
    end = vaddq_u8(end, vextq_u8(zero, end, 8));
    const uint8x16x2_t table{{vld1q_u8(xs), vld1q_u8(ys)}};
    xs += vgetq_lane_u8(end, 14);
    ys += vgetq_lane_u8(end, 15);
    // X offsets start at zero and Y offsets at byte 16.
    // A lookup beyond the 32-byte table gives zero for absent octets.
    const auto index = vaddq_u8(end, vreinterpretq_u8_u16(vdupq_n_u16(0x1000)));
    const auto lo = vqtbl2q_u8(table, vorrq_u8(vsubq_u8(index, one), vceqq_u8(width, zero)));
    const auto hi = vqtbl2q_u8(table, vorrq_u8(vsubq_u8(index, two), vorrq_u8(byte, same)));
    const auto neg = vreinterpretq_s8_u8(vbicq_u8(byte, same));
    const auto signed_step = [](uint8x16_t raw, int8x8_t negative) {
        const auto mask = vmovl_s8(negative);
        return vsubq_s16(veorq_s16(vreinterpretq_s16_u8(raw), mask), mask);
    };
    const auto first = signed_step(vzip1q_u8(lo, hi), vget_low_s8(neg));
    const auto last = signed_step(vzip2q_u8(lo, hi), vget_high_s8(neg));
    add_pair(vmovl_s16(vget_low_s16(first)), origin, out);
    add_pair(vmovl_high_s16(first), origin, out + 2);
    add_pair(vmovl_s16(vget_low_s16(last)), origin, out + 4);
    add_pair(vmovl_high_s16(last), origin, out + 6);
}
#endif

struct StreamSizes {
    unsigned x, y;
};

StreamSizes read_flags(Cursor &cursor, std::span<std::uint8_t> flags) {
    std::uint64_t sizes = 0;
    for (std::size_t pos = 0; pos < flags.size();) {
        // Copy four ordinary flags together if none has a run or cubic bit.
        if (flags.size() - pos >= 4 && cursor.bytes.size() - cursor.pos >= 4) {
            std::uint32_t word;
            const auto *p = cursor.bytes.data.data() + cursor.pos;
            std::memcpy(&word, p, 4);
            if (!(word & 0x88888888u)) {
                sizes += widths[p[0]] + widths[p[1]] + widths[p[2]] + widths[p[3]];
                std::memcpy(flags.data() + pos, &word, 4);
                pos += 4;
                cursor.pos += 4;
                continue;
            }
        }
        const auto value = cursor.u8();
        if (value & 0x80)
            throw Unsupported("Cubic glyf flag is unsupported");
        flags[pos++] = value;
        sizes += widths[value];
        if (value & 8) {
            const auto extra = cursor.u8();
            if (extra > flags.size() - pos)
                invalid("oversized point flag run");
            std::fill_n(flags.data() + pos, extra, value);
            pos += extra;
            sizes += extra * widths[value];
        }
    }
    return {static_cast<std::uint32_t>(sizes), static_cast<std::uint32_t>(sizes >> 32)};
}

template <typename Shape>
void read_shape(Bytes glyph, unsigned count, std::size_t &expanded_points, Shape &shape) {
    if (!count) {
        shape.ends.clear();
        shape.flags.clear();
        shape.points.clear();
        return;
    }
    Cursor cursor{glyph, 10};
    shape.ends.resize(count);
    for (unsigned i = 0; i < count; ++i) {
        shape.ends[i] = cursor.u16();
        if (i && shape.ends[i] <= shape.ends[i - 1])
            invalid("invalid contour endpoints");
    }
    const auto n = shape.ends.back() + 1;
    expanded_points += n;
    if (expanded_points > 200000)
        throw Unsupported("Expanded glyph exceeds point budget");
    cursor.skip(cursor.u16());
    shape.flags.resize(n);
    const auto [x_bytes, y_bytes] = read_flags(cursor, shape.flags);
    glyph.require(cursor.pos, x_bytes + y_bytes);
    auto *xs = glyph.data.data() + cursor.pos;
    auto *ys = xs + x_bytes;
    shape.points.resize(n);
    // Even 65536 consecutive -32768 deltas fit a signed 32-bit sum.
    std::int32_t x = 0, y = 0;
    unsigned i = 0;
#if defined(__aarch64__) && defined(__ARM_NEON) && defined(__AARCH64EL__)
    if constexpr (std::is_same_v<Shape, GridOutline>) {
        auto origin = vdupq_n_s32(0);
        const auto *end = ys + y_bytes;
        // X never advances past Y. Both loads stay inside the verified bytes.
        while (n - i >= 8 && end - ys >= 16) {
            read_eight(shape.flags.data() + i, xs, ys, origin, shape.points.data() + i);
            i += 8;
        }
        x = vgetq_lane_s32(origin, 0);
        y = vgetq_lane_s32(origin, 1);
    }
#endif
    for (; i < n; ++i) {
        const auto code = encodings[shape.flags[i]];
        x += delta(xs, code.x);
        y += delta(ys, code.y);
        shape.points[i] = {x, y};
    }
}

} // namespace

SimpleGlyph read_simple(Bytes glyph, unsigned count, std::size_t &expanded_points) {
    SimpleGlyph shape;
    read_shape(glyph, count, expanded_points, shape);
    return shape;
}

GridOutline read_grid(Bytes glyph, unsigned count, std::size_t &expanded_points) {
    GridOutline shape;
    read_grid_into(glyph, count, expanded_points, shape);
    return shape;
}

void read_grid_into(Bytes glyph, unsigned count, std::size_t &expanded_points, GridOutline &out) {
    read_shape(glyph, count, expanded_points, out);
}

void append_contours(const SimpleGlyph &glyph, std::vector<Contour> &out, bool keep_zero_lines) {
    std::size_t first = 0;
    for (const auto last : glyph.ends) {
        const auto n = last + 1 - first;
        auto path = quadratic_contour(std::span(glyph.points).subspan(first, n),
                                      std::span(glyph.flags).subspan(first, n), keep_zero_lines);
        if (!path.empty())
            out.push_back(std::move(path));
        first = last + 1;
    }
}

GridComponent read_grid_component(Cursor &cursor) {
    GridComponent part;
    const auto flags = part.flags = cursor.u16();
    part.id = cursor.u16();
    const bool words = (flags & 1) != 0;
    if (flags & 2) {
        part.offset.x = words ? cursor.i16() : cursor.i8();
        part.offset.y = words ? cursor.i16() : cursor.i8();
    } else {
        part.parent = words ? cursor.u16() : cursor.u8();
        part.child = words ? cursor.u16() : cursor.u8();
    }
    const int modes = ((flags & 8) != 0) + ((flags & 0x40) != 0) + ((flags & 0x80) != 0);
    if (modes > 1 || (flags & 0x1800) == 0x1800)
        invalid("component transform flags");
    if (flags & 8) {
        part.xx = part.yy = cursor.i16();
    } else if (flags & 0x40) {
        part.xx = cursor.i16();
        part.yy = cursor.i16();
    } else if (flags & 0x80) {
        part.xx = cursor.i16();
        part.xy = cursor.i16();
        part.yx = cursor.i16();
        part.yy = cursor.i16();
    }
    if ((flags & 0x200) && (part.xy != 0 || part.yx != 0 || part.xx <= 0 || part.yy <= 0))
        throw Unsupported("Inherited metrics with rotation, shear, reflection or collapse");
    return part;
}

Component read_component(Cursor &cursor) {
    const auto raw = read_grid_component(cursor);
    Component part{};
    part.id = raw.id;
    part.flags = raw.flags;
    part.parent_point = raw.parent;
    part.child_point = raw.child;
    part.encoded_offset = {raw.offset.x, raw.offset.y};
    auto &t = part.transform;
    t.xx = Rational(raw.xx, 16384);
    t.xy = Rational(raw.xy, 16384);
    t.yx = Rational(raw.yx, 16384);
    t.yy = Rational(raw.yy, 16384);
    return part;
}

Affine Component::placed(const Point &delta) const {
    Affine t = transform;
    Point offset{encoded_offset.x + delta.x, encoded_offset.y + delta.y};
    if (flags & 0x0800)
        offset = t.apply(offset);
    t.dx = std::move(offset.x);
    t.dy = std::move(offset.y);
    return t;
}

} // namespace glyphometry::sfnt
