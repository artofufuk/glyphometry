#include "gvar.hpp"
#include "grid.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace glyphometry::sfnt {
namespace {

constexpr unsigned shared_points = 0x8000;
constexpr unsigned embedded_peak = 0x8000;
constexpr unsigned intermediate = 0x4000;
constexpr unsigned private_points = 0x2000;
constexpr unsigned low_bits = 0x0fff;
constexpr unsigned phantoms = 4;

Bytes take(Cursor &cursor, std::size_t length) {
    const auto part = cursor.bytes.slice(cursor.pos, length);
    cursor.pos += length;
    return part;
}

bool read_support(Cursor &headers, unsigned flags, unsigned axes, Bytes shared,
                  std::span<const std::int16_t> location, std::vector<GridRegion> &result) {
    const std::size_t length = 2 * axes;
    const auto peak = (flags & embedded_peak) ? take(headers, length)
                                               : shared.slice((flags & low_bits) * length, length);
    const bool explicit_extent = (flags & intermediate) != 0;
    const auto start = explicit_extent ? take(headers, length) : Bytes{};
    const auto end = explicit_extent ? take(headers, length) : Bytes{};
    for (unsigned i = 0; i < axes; ++i) {
        const int p = peak.i16(2 * i);
        if (!p)
            continue;
        const int a = explicit_extent ? start.i16(2 * i) : std::min(0, p);
        const int b = explicit_extent ? end.i16(2 * i) : std::max(0, p);
        // A nonzero peak outside the interval or a region straddling
        // zero makes this axis inactive, not the entire tuple.
        if (a > p || p > b || (a < 0 && b > 0))
            continue;
        if (!location.empty()) {
            // Test the peak first: it can coincide with either boundary.
            const int x = location[i];
            if (x == p)
                continue;
            if (x <= a || x >= b)
                return false;
        }
        result.push_back({i, a, p, b});
    }
    return true;
}

// Only the one-byte zero count denotes the full sequence. Other lists
// are nondecreasing, with repeated indices permitted by OpenType.
std::vector<unsigned> read_points(Cursor &data, std::size_t size) {
    unsigned count = data.u8();
    if (!count)
        return {};
    if (count & 0x80)
        count = ((count & 0x7f) << 8) | data.u8();
    if (!count)
        invalid("empty extended gvar point list");

    std::vector<unsigned> result(count);
    unsigned index = 0;
    for (unsigned at = 0; at < count;) {
        const auto control = data.u8();
        const unsigned run = 1 + (control & 0x7f);
        if (run > count - at)
            invalid("oversized gvar point run");
        const auto bytes = take(data, run * ((control & 0x80) ? 2 : 1));
        for (unsigned i = 0; i < run; ++i) {
            index += (control & 0x80) ? bytes.u16(2 * i) : bytes.data[i];
            if (index >= size)
                invalid("gvar point index outside glyph");
            result[at++] = index;
        }
    }
    return result;
}

void read_deltas(Cursor &data, std::span<const unsigned> points, std::span<FixedPoint> deltas, std::int64_t FixedPoint::*axis) {
    const auto count = points.empty() ? deltas.size() : points.size();
    for (std::size_t at = 0; at < count;) {
        const auto control = data.u8();
        const unsigned run = 1 + (control & 0x3f);
        if (run > count - at)
            invalid("oversized gvar delta run");
        const auto mode = control & 0xc0;
        if (mode == 0x80) {
            at += run;
            continue;
        }
        const unsigned width = mode == 0xc0 ? 4 : mode == 0x40 ? 2 : 1;
        const auto bytes = take(data, run * width);
        for (unsigned i = 0; i < run; ++i, ++at) {
            const auto index = points.empty() ? at : points[at];
            // Repeated references accumulate before interpolation. The
            // combined flag pattern is the 32-bit packed-delta extension.
            // A list has at most 32767 entries, so even that many
            // signed 32-bit values at the same index fit in int64_t.
            auto &value = deltas[index].*axis;
            if (mode == 0xc0)
                value += static_cast<std::int32_t>(bytes.u32(4 * i));
            else if (mode == 0x40)
                value += bytes.i16(2 * i);
            else
                value += static_cast<std::int8_t>(bytes.data[i]);
        }
    }
}

Rational inferred(const Rational &x, const Rational &a, const Rational &b, const Rational &da,
                  const Rational &db, OutlinePrecision precision) {
    if (da == db)
        return da;
    if (a == b)
        return 0;
    if (x <= std::min(a, b))
        return a < b ? da : db;
    if (x >= std::max(a, b))
        return a < b ? db : da;
    if (precision == OutlinePrecision::fixed_26_6) {
        // Quantize the slope between displaced positions, with ties
        // away from zero. The lower coordinate is the fixed anchor.
        const Rational slope = 1 + (db - da) / (b - a);
        const auto rounded = on_grid(abs(slope), 65536);
        const Rational change = (slope < 0 ? -rounded : rounded) - 1;
        return a < b ? da + (x - a) * change : db + (x - b) * change;
    }
    if (precision == OutlinePrecision::binary32) {
        const float ratio = (x - a).convert_to<float>() / (b - a).convert_to<float>();
        return Rational(std::fma(ratio, (db - da).convert_to<float>(), da.convert_to<float>()));
    }
    return da + (x - a) * (db - da) / (b - a);
}

// Walk the explicit points in contour order, including the closing gap.
// Only stored outline points participate. Each gap uses the original
// coordinates, never a position adjusted by a previous tuple.
void interpolate_deltas(std::span<const Point> base, std::span<const unsigned> ends,
                        std::span<const unsigned> points, std::span<Point> deltas, OutlinePrecision precision) {
    const auto fill = [&](unsigned left, unsigned right, unsigned begin, unsigned end) {
        for (unsigned i = begin; i < end; ++i) {
            for (auto axis : {&Point::x, &Point::y})
                deltas[i].*axis = inferred(base[i].*axis, base[left].*axis, base[right].*axis,
                                           deltas[left].*axis, deltas[right].*axis, precision);
        }
    };
    std::size_t at = 0;
    unsigned begin = 0;
    for (const auto end : ends) {
        if (at < points.size() && points[at] <= end) {
            const auto first = points[at++];
            auto prev = first;
            while (at < points.size() && points[at] <= end) {
                const auto next = points[at++];
                fill(prev, next, prev + 1, next);
                prev = next;
            }
            fill(prev, first, prev + 1, end + 1);
            fill(prev, first, begin, first);
        }
        begin = end + 1;
    }
}

void check_layout(std::size_t count, std::span<const unsigned> ends, bool composite) {
    if (count > 65536)
        invalid("gvar glyph exceeds point capacity");
    if (composite && !ends.empty())
        invalid("gvar component list has contour ends");
    std::size_t start = 0;
    for (const auto end : ends) {
        if (end < start || end >= count)
            invalid("invalid gvar contour endpoint");
        start = end + 1;
    }
    if (!composite && start != count)
        invalid("gvar contour ends do not cover glyph");
}

} // namespace

Rational tuple_scalar(std::span<const TupleAxis> support, std::span<const Rational> normalized) {
    return sampled_scalar(support, normalized, OutlinePrecision::exact);
}

Rational sampled_scalar(std::span<const TupleAxis> support, std::span<const Rational> normalized,
                        OutlinePrecision precision) {
    if (support.size() != normalized.size())
        throw std::invalid_argument("Expected one normalized coordinate per variation axis");
    Rational scalar = 1;
    for (std::size_t i = 0; i < support.size(); ++i) {
        const auto &axis = support[i];
        const auto &x = normalized[i];
        if (axis.inactive() || x == axis.peak)
            continue;
        if (x <= axis.start || x >= axis.end)
            return 0;
        const Rational factor = x < axis.peak ? (x - axis.start) / (axis.peak - axis.start)
                                              : (axis.end - x) / (axis.end - axis.peak);
        if (precision == OutlinePrecision::binary32)
            scalar = scalar.convert_to<float>() * factor.convert_to<float>();
        else
            scalar *= factor;
        if (precision == OutlinePrecision::fixed_26_6)
            scalar = on_grid(scalar, 65536);
    }
    return scalar;
}

void sampled_deltas(const VariationTuple &tuple, const Rational &scalar, std::span<const Point> base,
                    std::span<const unsigned> ends, OutlinePrecision precision, std::vector<Point> &deltas) {
    const auto scaled = [&](const Rational &d) -> Rational {
        if (d == 0)
            return 0;
        if (precision == OutlinePrecision::binary32)
            return Rational(d.convert_to<float>() * scalar.convert_to<float>());
        return d * scalar;
    };
    deltas.assign(tuple.deltas.size(), {});
    const auto set = [&](std::size_t i) {
        const auto &d = tuple.deltas[i];
        deltas[i] = {scaled(d.x), scaled(d.y)};
    };
    if (tuple.references.empty()) {
        for (std::size_t i = 0; i < tuple.deltas.size(); ++i)
            set(i);
    } else {
        for (const auto i : tuple.references)
            set(i);
        interpolate_deltas(base, ends, tuple.references, deltas, precision);
    }
}

Gvar::Gvar(Bytes table, unsigned axes, unsigned glyph_count) : axes_(axes) {
    if (table.u32(0) != 0x00010000)
        throw Unsupported("Unsupported gvar version");
    if (!axes || axes != table.u16(4) || !glyph_count || glyph_count != table.u16(12))
        invalid("gvar axis or glyph count mismatch");
    const unsigned shared_count = table.u16(6), flags = table.u16(14);
    if (shared_count > 4096 || flags > 1)
        invalid("invalid gvar header");
    const std::size_t first_record = 20 + (glyph_count + 1) * (flags ? 4u : 2u);
    const std::size_t data = table.u32(16);
    if (data < first_record)
        invalid("gvar data overlaps offset array");
    glyphs_ = table.tail(data);
    offsets_ = GlyphOffsets(table.tail(20), glyph_count + 1, flags != 0, glyphs_.size());
    if (shared_count) {
        const std::size_t pos = table.u32(8);
        peaks_ = table.slice(pos, shared_count * 2u * axes);
        if (pos < first_record || (pos < data + offsets_[glyph_count] && pos + peaks_.size() > data + offsets_[0]))
            invalid("overlapping gvar shared tuples");
    }
}

std::vector<VariationTuple> Gvar::decode(unsigned gid, std::span<const Point> base, std::span<const unsigned> ends,
                                         bool composite, std::size_t &remaining) const {
    auto available = remaining;
    auto raw = decode_grid(gid, base.size(), ends, composite, available);
    std::vector<VariationTuple> result;
    result.reserve(raw.size());
    for (auto &entry : raw) {
        std::vector<TupleAxis> support(axes_);
        for (const auto &a : entry.axes)
            support[a.axis] = {Rational(a.start, 16384), Rational(a.peak, 16384), Rational(a.end, 16384)};
        std::vector<Point> deltas(entry.deltas.size());
        for (std::size_t i = 0; i < deltas.size(); ++i)
            deltas[i] = {entry.deltas[i].x, entry.deltas[i].y};
        if (!composite && !entry.references.empty())
            interpolate_deltas(base, ends, entry.references, deltas, OutlinePrecision::exact);
        result.push_back({std::move(support), std::move(deltas), std::move(entry.references), entry.private_points});
    }
    remaining = available;
    return result;
}

std::vector<GridTuple> Gvar::decode_grid(unsigned gid, std::size_t point_count, std::span<const unsigned> ends,
                                         bool composite, std::size_t &remaining,
                                         std::span<const std::int16_t> location) const {
    if (!location.empty() && location.size() != axes_)
        throw std::invalid_argument("Expected one tick per axis");
    if (gid >= offsets_.size() - 1)
        throw std::out_of_range("Glyph ID outside gvar inventory");
    check_layout(point_count, ends, composite);
    const auto glyph = glyphs_.slice(offsets_[gid], offsets_[gid + 1] - offsets_[gid]);
    if (!glyph.size())
        return {};

    const auto packed = glyph.u16(0);
    const unsigned count = packed & low_bits;
    const auto offset = glyph.u16(2);
    if (!count || (packed & 0x7000) || offset < 4 + 4 * count)
        invalid("invalid gvar tuple header");
    Cursor headers{glyph.slice(0, offset), 4}, data{glyph.tail(offset)};
    const auto size = point_count + phantoms;
    const auto cost = size + axes_;
    if (count > remaining / cost)
        throw Unsupported("Expanded glyph exceeds variation budget");
    std::size_t available = remaining - count * cost;
    std::vector<unsigned> shared;
    if (packed & shared_points)
        shared = read_points(data, size);

    std::vector<GridTuple> result;
    if (location.empty())
        result.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        const auto length = headers.u16(), flags = headers.u16();
        if ((flags & 0x1000) || (!(flags & private_points) && !(packed & shared_points)))
            invalid("invalid gvar tuple flags");
        std::vector<GridRegion> support;
        const bool active = read_support(headers, flags, axes_, peaks_, location, support);
        Cursor tuple{take(data, length)};
        if (!active)
            continue;
        std::vector<unsigned> local;
        if (flags & private_points)
            local = read_points(tuple, size);
        const auto &points = (flags & private_points) ? local : shared;
        if (points.size() > size) {
            const auto extra = points.size() - size;
            if (extra > available)
                throw Unsupported("Expanded glyph exceeds variation budget");
            available -= extra;
        }
        std::vector<FixedPoint> deltas(size);
        read_deltas(tuple, points, deltas, &FixedPoint::x);
        read_deltas(tuple, points, deltas, &FixedPoint::y);
        if (tuple.pos != length)
            invalid("unexpected trailing gvar tuple data");
        if (!(flags & private_points))
            local = shared;
        result.push_back({std::move(support), std::move(deltas), std::move(local), (flags & private_points) != 0});
    }
    remaining = available;
    return result;
}

} // namespace glyphometry::sfnt
