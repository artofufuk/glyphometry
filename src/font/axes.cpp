#include "axes.hpp"
#include "grid.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

using sfnt::on_grid;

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
    auto result = normalize_dense(axes_, coordinates, false);
    return cross_axis_ ? cross_axis_->apply(result, false) : result;
}

std::vector<Rational> AxisSpace::normalize_f2dot14(std::span<const Rational> coordinates) const {
    auto result = normalize_dense(axes_, coordinates, true);
    return cross_axis_ ? cross_axis_->apply(result, true) : result;
}

MeasureInterval AxisSpace::preimage(std::size_t axis, const Rational &normalized) const {
    if (axis >= axes_.size())
        throw std::invalid_argument("Invalid variation axis index");
    if (!independent())
        throw Unsupported("Cross-axis avar adjustments have no inverse for a single axis");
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
    return cross_axis_ ? cross_axis_->apply(result, false) : result;
}

namespace sfnt {
namespace {

// Bound expansion into multiprecision coordinates independently of the
// byte limit on the source font.
constexpr std::size_t max_axes = 256;
constexpr std::size_t max_instance_values = 262144;
constexpr std::size_t max_map_points = 262144;

template <int Scale = 65536> Rational fixed_value(std::int32_t value) {
    if (value % Scale == 0)
        return value / Scale;
    return {value, Scale};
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

FixedAxis read_axis(Bytes record) {
    FixedAxis axis;
    axis.tag = record.string(0, 4);
    if (!valid_tag(axis.tag))
        invalid("fvar axis tag");
    axis.minimum = static_cast<std::int32_t>(record.u32(4));
    axis.default_value = static_cast<std::int32_t>(record.u32(8));
    axis.maximum = static_cast<std::int32_t>(record.u32(12));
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

void check_instance(Bytes record, const std::vector<EncodedAxis> &axes) {
    const auto id = record.u16(0);
    if (id != 2 && id != 17 && !font_specific(id))
        invalid("fvar instance name ID");
    if (record.u16(2))
        invalid("fvar instance flags");
    for (std::size_t i = 0; i < axes.size(); ++i) {
        const auto value = static_cast<std::int32_t>(record.u32(4 + i * 4));
        if (value < axes[i].axis.minimum || value > axes[i].axis.maximum)
            invalid("fvar instance outside axis range");
    }
    const auto postscript = 4 + 4 * axes.size();
    if (record.size() > postscript) {
        const auto name = record.u16(postscript);
        if (name != 0xffff && name != 6 && !font_specific(name))
            invalid("fvar PostScript name ID");
    }
}

void read_map(Cursor &cursor, EncodedAxis &axis, std::size_t &remaining) {
    const unsigned count = cursor.u16();
    if (!count)
        return;
    if (count > 32769)
        invalid("avar map exceeds the number of distinct 2.14 inputs");
    cursor.bytes.require(cursor.pos, 4 * count);
    if (count > remaining)
        throw Unsupported("Axis maps exceed the point budget");
    remaining -= count;
    axis.map = cursor.bytes.slice(cursor.pos, 4 * count);
    bool zero = false;
    int previous_from = -16385, previous_to = -16384;
    for (unsigned i = 0; i < count; ++i) {
        const int from = cursor.i16(), to = cursor.i16();
        if (from <= previous_from || from > 16384 || to < previous_to || to > 16384)
            invalid("avar axis coordinates must be normalized and ordered");
        if (from == 0 && to == 0)
            zero = true;
        previous_from = from;
        previous_to = to;
    }
    if (!zero || axis.map.i16(0) != -16384 || axis.map.i16(2) != -16384 ||
        previous_from != 16384 || previous_to != 16384)
        invalid("missing avar identity anchor");
}

// Returns where the segment maps end.
std::size_t read_maps(Bytes avar, std::vector<EncodedAxis> &axes) {
    const auto major = avar.u16(0);
    if ((major != 1 && major != 2) || avar.u16(2) != 0)
        throw Unsupported("Unsupported avar version");
    if (avar.u16(4) || avar.u16(6) != axes.size())
        invalid("avar header or axis count");
    std::size_t remaining = max_map_points;
    Cursor cursor{avar, 8};
    for (auto &axis : axes)
        read_map(cursor, axis, remaining);
    return cursor.pos;
}

} // namespace

CrossAxisMap::CrossAxisMap(Bytes avar, std::size_t tail, unsigned axes) : bytes_(avar.data.begin(), avar.data.end()) {
    const Bytes own{bytes_};
    const std::size_t map = own.u32(tail), store = own.u32(tail + 4);
    if ((map && map < tail + 8) || store < tail + 8)
        invalid("avar offsets overlap its header");
    if (map)
        map_.emplace(own.tail(map), "avar");
    store_.emplace(own.tail(store), axes, "avar");
}

std::vector<Rational> CrossAxisMap::apply(std::span<const Rational> mapped, bool fixed) const {
    std::vector<Rational> result;
    result.reserve(mapped.size());
    for (std::size_t i = 0; i < mapped.size(); ++i) {
        const auto index = map_ ? map_->at(i) : DeltaIndex{0, static_cast<unsigned>(i)};
        // Axes beyond the store keep their position.
        const Rational delta = store_->contains(index) ? store_->delta(index, mapped) / 16384 : Rational(0);
        const Rational moved = mapped[i] + delta;
        result.push_back(std::clamp<Rational>(fixed ? on_grid(moved, 16384) : moved, -1, 1));
    }
    return result;
}

AxisRecords::AxisRecords(Bytes fvar, std::optional<Bytes> avar) {
    if (fvar.u32(0) != 0x00010000)
        throw Unsupported("Unsupported fvar version");
    const std::size_t offset = fvar.u16(4), n = fvar.u16(8), axis_size = fvar.u16(10);
    const std::size_t count = fvar.u16(12), size = fvar.u16(14);
    if (offset < 16 || fvar.u16(6) != 2 || axis_size != 20)
        invalid("fvar header");
    if (!n)
        throw Unsupported("No variation axes in fvar");
    if (n > max_axes || count > max_instance_values / n)
        throw Unsupported("Variation axes or named instances exceed the coordinate budget");
    if (size != 4 * n + 4 && size != 4 * n + 6)
        invalid("fvar instance record size");
    const auto records = fvar.slice(offset, n * axis_size + count * size);
    axes.reserve(n);
    // At most 256 tags. Keep the common one- and two-axis checks allocation-free.
    std::array<std::uint32_t, max_axes> tags;
    for (std::size_t i = 0; i < n; ++i) {
        const auto record = records.slice(i * axis_size, axis_size);
        const auto tag = record.u32(0);
        if (std::find(tags.begin(), tags.begin() + i, tag) != tags.begin() + i)
            invalid("duplicate fvar axis tag");
        tags[i] = tag;
        axes.push_back({read_axis(record), {}});
    }
    if (avar) {
        const auto tail = read_maps(*avar, axes);
        // Version 2 adds an index map and a variation store, both optional.
        if (avar->u16(0) == 2 && (avar->u32(tail + 4) || avar->u32(tail))) {
            if (!avar->u32(tail + 4))
                invalid("avar index map without a variation store");
            cross_axis = std::make_shared<const CrossAxisMap>(*avar, tail, static_cast<unsigned>(n));
        }
    }
    instances = records.tail(n * axis_size);
    stride = size;
    for (std::size_t i = 0; i < count; ++i)
        check_instance(instances.slice(i * stride, stride), axes);
}

// All divisions have nonnegative operands. The largest product is a
// 32-bit span times 65536. Round the magnitude before restoring its sign,
// then round the avar increment and finally the signed F2DOT14 result.
std::int16_t EncodedAxis::normalize(std::int32_t user) const {
    const std::int64_t value = std::clamp(user, axis.minimum, axis.maximum);
    const std::int64_t origin = axis.default_value;
    if (value == origin)
        return 0;
    const bool negative = value < origin;
    const auto extent = negative ? origin - axis.minimum : axis.maximum - origin;
    const auto magnitude = negative ? origin - value : value - origin;
    std::int64_t x = (magnitude * 65536 + extent / 2) / extent;
    if (negative)
        x = -x;
    if (map.size()) {
        std::size_t lo = 0, hi = map.size() / 4 - 1;
        while (hi - lo > 1) {
            const auto mid = lo + (hi - lo) / 2;
            if (4 * map.i16(4 * mid) <= x)
                lo = mid;
            else
                hi = mid;
        }
        const auto start = 4 * map.i16(4 * lo);
        const auto width = 4 * map.i16(4 * hi) - start;
        const auto base = 4 * map.i16(4 * lo + 2);
        const auto rise = 4 * map.i16(4 * hi + 2) - base;
        x = base + ((x - start) * rise + width / 2) / width;
    }
    return static_cast<std::int16_t>((x + 2) >> 2);
}

struct AxisReader {
    static AxisSpace read(Bytes fvar, std::optional<Bytes> avar) {
        const AxisRecords records(fvar, avar);
        const auto n = records.axes.size();
        AxisSpace space;
        space.cross_axis_ = records.cross_axis;
        auto &axes = space.axes_;
        axes.reserve(n);

        for (const auto &[raw, map] : records.axes) {
            auto &axis = axes.emplace_back();
            axis.tag = raw.tag;
            axis.minimum = fixed_value(raw.minimum);
            axis.default_value = fixed_value(raw.default_value);
            axis.maximum = fixed_value(raw.maximum);
            axis.hidden = raw.hidden;
            axis.name_id = raw.name_id;
            axis.avar.reserve(map.size() / 4);
            for (std::size_t pos = 0; pos < map.size(); pos += 4) {
                const auto from = map.i16(pos), to = map.i16(pos + 2);
                const auto x = fixed_value<16384>(from);
                axis.avar.push_back({x, from == to ? x : fixed_value<16384>(to)});
            }
        }
        auto &instances = space.instances_;
        instances.reserve(records.instances.size() / records.stride + 1);
        bool has_default = false;
        for (std::size_t pos = 0; pos < records.instances.size(); pos += records.stride) {
            const auto record = records.instances.slice(pos, records.stride);
            auto &instance = instances.emplace_back();
            instance.name_id = record.u16(0);
            instance.coordinates.reserve(n);
            bool is_default = true;
            for (std::size_t i = 0; i < n; ++i) {
                const auto value = static_cast<std::int32_t>(record.u32(4 + 4 * i));
                instance.coordinates.push_back(fixed_value(value));
                is_default &= value == records.axes[i].axis.default_value;
            }
            const auto postscript = 4 + 4 * n;
            if (record.size() > postscript && record.u16(postscript) != 0xffff)
                instance.postscript_name_id = record.u16(postscript);
            has_default |= is_default;
        }
        if (!has_default) {
            auto &fallback = instances.emplace_back();
            fallback.name_id = 2;
            fallback.postscript_name_id = 6;
            fallback.implicit = true;
            fallback.coordinates.reserve(n);
            for (const auto &axis : axes)
                fallback.coordinates.push_back(axis.default_value);
        }
        return space;
    }
};

AxisSpace read_axes(Bytes fvar, std::optional<Bytes> avar) {
    return AxisReader::read(fvar, avar);
}

} // namespace sfnt
} // namespace glyphometry
