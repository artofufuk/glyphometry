#include "axes.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <set>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

// Round ties toward positive infinity, including negative half steps.
// Integer division truncates toward zero, so signed remainders need
// different strictness on the two sides of a tie.
Rational on_grid(const Rational &value, unsigned scale) {
    const auto divisor = denominator(value);
    const boost::multiprecision::cpp_int scaled = numerator(value) * scale;
    boost::multiprecision::cpp_int whole = scaled / divisor;
    const boost::multiprecision::cpp_int twice = 2 * (scaled % divisor);
    if (twice >= divisor)
        ++whole;
    else if (twice < -divisor)
        --whole;
    return {whole, scale};
}

Rational normalize_axis(const VariationAxis &axis, const Rational &value, bool fixed) {
    const auto precision = [fixed](Rational v) { return fixed ? on_grid(v, 65536) : std::move(v); };
    const auto user = precision(std::clamp(value, axis.minimum, axis.maximum));
    if (user == axis.default_value)
        return 0;
    // The selected denominator is positive even for one-sided axes.
    const bool negative = user < axis.default_value;
    const Rational extent = negative ? axis.default_value - axis.minimum : axis.maximum - axis.default_value;
    Rational x = precision(abs(user - axis.default_value) / extent);
    if (negative)
        x = -x;
    const auto &map = axis.avar;
    if (map.empty())
        return x;
    const auto end = std::lower_bound(map.begin(), map.end(), x, [](const AxisMapPoint &p, const Rational &key) {
        return p.from < key;
    });
    // Valid maps include both endpoints and strictly increasing inputs.
    if (end->from == x)
        return end->to;
    const auto &start = *std::prev(end);
    // Round the interpolated increment once, without rounding a slope.
    return start.to + precision((x - start.from) * (end->to - start.to) / (end->from - start.from));
}

MeasureInterval invert_map(const std::vector<AxisMapPoint> &map, const Rational &y) {
    if (map.empty())
        return {y, y};
    const auto first = std::lower_bound(map.begin(), map.end(), y, [](const AxisMapPoint &p, const Rational &key) {
        return p.to < key;
    });
    if (first->to == y) {
        const auto after = std::upper_bound(first, map.end(), y, [](const Rational &key, const AxisMapPoint &p) {
            return key < p.to;
        });
        return {first->from, std::prev(after)->from};
    }
    const auto &prior = *std::prev(first);
    const Rational x = prior.from + (y - prior.to) * (first->from - prior.from) / (first->to - prior.to);
    return {x, x};
}

std::vector<Rational> normalize_dense(const std::vector<VariationAxis> &axes, std::span<const Rational> coordinates,
                                      bool fixed) {
    if (coordinates.size() != axes.size())
        throw std::invalid_argument("Expected one user coordinate per variation axis");
    std::vector<Rational> result;
    result.reserve(axes.size());
    for (std::size_t i = 0; i < axes.size(); ++i) {
        auto value = normalize_axis(axes[i], coordinates[i], fixed);
        result.push_back(fixed ? on_grid(value, 16384) : std::move(value));
    }
    return result;
}

} // namespace

std::vector<Rational> AxisSpace::normalize(std::span<const Rational> coordinates) const {
    return normalize_dense(axes_, coordinates, false);
}

std::vector<Rational> AxisSpace::normalize_f2dot14(std::span<const Rational> coordinates) const {
    return normalize_dense(axes_, coordinates, true);
}

MeasureInterval AxisSpace::preimage(std::size_t axis, const Rational &normalized) const {
    if (axis >= axes_.size())
        throw std::invalid_argument("Invalid variation axis index");
    const auto &a = axes_[axis];
    if (normalized < -1 || normalized > 1 || (normalized < 0 && a.minimum == a.default_value) ||
        (normalized > 0 && a.maximum == a.default_value))
        throw std::invalid_argument("Unreachable normalized axis coordinate");
    const auto user = [&](const Rational &x) -> Rational {
        // A flat interval at zero may extend past a one-sided axis.
        // The zero-length side then maps exactly to its default.
        return a.default_value + x * (x < 0 ? a.default_value - a.minimum : a.maximum - a.default_value);
    };
    const auto [lo, hi] = invert_map(a.avar, normalized);
    return {user(lo), user(hi)};
}

std::vector<Rational> AxisSpace::normalize_tags(const std::map<std::string, Rational> &coordinates) const {
    std::vector<Rational> result(axes_.size());
    std::size_t seen = 0;
    for (std::size_t i = 0; i < axes_.size(); ++i) {
        const auto it = coordinates.find(axes_[i].tag);
        if (it != coordinates.end()) {
            result[i] = normalize_axis(axes_[i], it->second, false);
            ++seen;
        }
    }
    if (seen != coordinates.size())
        throw std::invalid_argument("Unknown variation axis tag");
    return result;
}

namespace sfnt {
namespace {

// Bound expansion into multiprecision coordinates independently of the
// byte limit on the source font.
constexpr std::size_t max_axes = 256;
constexpr std::size_t max_instance_values = 262144;
constexpr std::size_t max_map_points = 262144;

Rational fixed_value(Bytes data, std::size_t offset) {
    return {static_cast<std::int32_t>(data.u32(offset)), 65536};
}

bool valid_tag(const std::string &tag) {
    const auto letter = [](char c) { return ('A' <= c && c <= 'Z') || ('a' <= c && c <= 'z'); };
    if (!letter(tag.front()))
        return false;
    bool padded = false;
    for (char c : tag) {
        if (c == ' ')
            padded = true;
        else if (padded || (!letter(c) && !(c >= '0' && c <= '9')))
            return false;
    }
    return true;
}

bool font_specific(unsigned id) { return 256 <= id && id < 32768; }

VariationAxis read_axis(Bytes record) {
    VariationAxis axis;
    axis.tag = record.string(0, 4);
    if (!valid_tag(axis.tag))
        invalid("fvar axis tag");
    axis.minimum = fixed_value(record, 4);
    axis.default_value = fixed_value(record, 8);
    axis.maximum = fixed_value(record, 12);
    if (axis.minimum > axis.default_value || axis.default_value > axis.maximum)
        invalid("fvar axis range");
    const auto flags = record.u16(16);
    if (flags > 1)
        invalid("fvar axis flags");
    axis.hidden = flags != 0;
    axis.name_id = record.u16(18);
    if (!font_specific(axis.name_id))
        invalid("fvar axis name ID");
    return axis;
}

NamedInstance read_instance(Bytes record, const std::vector<VariationAxis> &axes) {
    NamedInstance instance;
    instance.name_id = record.u16(0);
    if (instance.name_id != 2 && instance.name_id != 17 && !font_specific(instance.name_id))
        invalid("fvar instance name ID");
    if (record.u16(2) != 0)
        invalid("fvar instance flags");
    instance.coordinates.reserve(axes.size());
    for (std::size_t i = 0; i < axes.size(); ++i) {
        auto value = fixed_value(record, 4 + i * 4);
        if (value < axes[i].minimum || value > axes[i].maximum)
            invalid("fvar instance outside axis range");
        instance.coordinates.push_back(std::move(value));
    }
    const auto postscript = 4 + 4 * axes.size();
    if (record.size() > postscript) {
        const auto id = record.u16(postscript);
        if (id != 0xffff) {
            if (id != 6 && !font_specific(id))
                invalid("fvar PostScript name ID");
            instance.postscript_name_id = id;
        }
    }
    return instance;
}

void read_map(Cursor &cursor, VariationAxis &axis, std::size_t &remaining) {
    const unsigned count = cursor.u16();
    if (!count)
        return;
    if (count > 32769)
        invalid("avar map exceeds the number of distinct 2.14 inputs");
    cursor.bytes.require(cursor.pos, 4 * count);
    if (count > remaining)
        throw Unsupported("Axis maps exceed the point budget");
    remaining -= count;
    axis.avar.reserve(count);
    bool zero = false;
    int previous_from = -16385, previous_to = -16384;
    for (unsigned i = 0; i < count; ++i) {
        const int from = cursor.i16(), to = cursor.i16();
        if (from <= previous_from || from > 16384 || to < previous_to || to > 16384)
            invalid("avar axis coordinates must be normalized and ordered");
        if (from == 0 && to == 0)
            zero = true;
        axis.avar.push_back({Rational(from, 16384), Rational(to, 16384)});
        previous_from = from;
        previous_to = to;
    }
    const auto &first = axis.avar.front(), &last = axis.avar.back();
    if (!zero || first.from != -1 || first.to != -1 || last.from != 1 || last.to != 1)
        invalid("missing avar identity anchor");
}

void read_maps(Bytes avar, std::vector<VariationAxis> &axes) {
    const auto major = avar.u16(0);
    if ((major != 1 && major != 2) || avar.u16(2) != 0)
        throw Unsupported("Unsupported avar version");
    if (avar.u16(4) || avar.u16(6) != axes.size())
        invalid("avar header or axis count");
    std::size_t remaining = max_map_points;
    Cursor cursor{avar, 8};
    for (auto &axis : axes)
        read_map(cursor, axis, remaining);
    if (major == 2) {
        avar.require(cursor.pos, 8);
        if (avar.u32(cursor.pos) || avar.u32(cursor.pos + 4))
            throw Unsupported("Cross-axis avar adjustments are unsupported");
    }
}

} // namespace

struct AxisReader {
    static AxisSpace read(Bytes fvar, std::optional<Bytes> avar) {
        if (fvar.u32(0) != 0x00010000)
            throw Unsupported("Unsupported fvar version");
        const std::size_t offset = fvar.u16(4), n = fvar.u16(8), stride = fvar.u16(10);
        const std::size_t count = fvar.u16(12), size = fvar.u16(14);
        if (offset < 16 || fvar.u16(6) != 2 || stride != 20)
            invalid("fvar header");
        if (!n)
            throw Unsupported("No variation axes in fvar");
        if (n > max_axes || count > max_instance_values / n)
            throw Unsupported("Variation axes or named instances exceed the coordinate budget");
        if (size != 4 * n + 4 && size != 4 * n + 6)
            invalid("fvar instance record size");
        const auto records = fvar.slice(offset, n * stride + count * size);
        AxisSpace space;
        auto &axes = space.axes_;
        axes.reserve(n);
        std::set<std::string> tags;
        NamedInstance fallback;
        fallback.name_id = 2;
        fallback.postscript_name_id = 6;
        fallback.implicit = true;
        fallback.coordinates.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            auto axis = read_axis(records.slice(i * stride, stride));
            if (!tags.insert(axis.tag).second)
                invalid("duplicate fvar axis tag");
            fallback.coordinates.push_back(axis.default_value);
            axes.push_back(std::move(axis));
        }
        if (avar)
            read_maps(*avar, axes);
        auto &instances = space.instances_;
        instances.reserve(count + 1);
        bool has_default = false;
        for (std::size_t i = 0; i < count; ++i) {
            auto instance = read_instance(records.slice(n * stride + i * size, size), axes);
            has_default |= instance.coordinates == fallback.coordinates;
            instances.push_back(std::move(instance));
        }
        if (!has_default)
            instances.push_back(std::move(fallback));
        return space;
    }
};

AxisSpace read_axes(Bytes fvar, std::optional<Bytes> avar) {
    return AxisReader::read(fvar, avar);
}

} // namespace sfnt
} // namespace glyphometry
