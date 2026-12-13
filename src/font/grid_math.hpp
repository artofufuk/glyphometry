#pragma once

#include "glyf.hpp"

#include <algorithm>
#include <optional>
#include <utility>

namespace glyphometry::sfnt::grid {

using Integer = std::int64_t;
using Location = std::span<const std::int16_t>;
constexpr Integer one = 65536;
constexpr int axis_scale = 16384;

// Signed division with ties away from zero for slopes and transforms.
// Stored points instead round ties up, including negative half steps.
inline Integer nearest(Integer value, Integer divisor) {
    return (value + (value < 0 ? -divisor / 2 : divisor / 2)) / divisor;
}

struct Gap {
    unsigned point, left, right;
};

inline void check_range(const FixedPoint &point) {
    if (!std::in_range<std::int32_t>(point.x) || !std::in_range<std::int32_t>(point.y))
        throw Unsupported("Stored coordinate or delta exceeds the fixed evaluator range");
}

template <class Visit>
inline void visit_gaps(std::span<const unsigned> refs, std::span<const unsigned> ends, Visit visit) {
    auto first = refs.begin();
    unsigned begin = 0;
    for (auto end : ends) {
        auto past = first;
        while (past != refs.end() && *past <= end)
            ++past;
        if (first != past) {
            auto right = first;
            for (auto i = begin; i <= end; ++i) {
                while (right != past && *right < i)
                    ++right;
                if (right == past || *right != i)
                    visit(Gap{i, *(right == first ? past - 1 : right - 1), *(right == past ? first : right)});
            }
        }
        first = past;
        begin = end + 1;
    }
}

// Outside the reference interval a gap copies a displaced anchor.
// Coincident reference points move only for equal displacements. Both
// rules commute with every nonnegative scalar, including zero.
inline std::optional<Integer> anchor_delta(Integer x, Integer a, Integer b, Integer da, Integer db) {
    if (da == db)
        return da;
    if (a == b)
        return 0;
    if (x <= std::min(a, b))
        return a < b ? da : db;
    if (x >= std::max(a, b))
        return a > b ? da : db;
    return std::nullopt;
}

inline Integer interpolate(Integer x, Integer a, Integer b, Integer da, Integer db) {
    if (const auto delta = anchor_delta(x, a, b, da, db))
        return *delta;
    if (a > b) {
        std::swap(a, b);
        std::swap(da, db);
    }
    const auto slope = nearest((b - a) * one + db - da, b - a);
    return da + (x - a) * (slope - one);
}

// Keep headroom for two signed F2DOT14 products, their sum and attachment.
inline Integer checked(Integer value) {
    constexpr Integer bound = Integer{1} << 45;
    if (value < -bound || value > bound)
        throw Unsupported("Component coordinate exceeds the fixed evaluator range");
    return value;
}

inline void check_transform(const GridComponent &part) {
    if ((part.flags & 2) && (part.flags & 0x800) && (part.xy || part.yx || part.xx < 0 || part.yy < 0))
        throw Unsupported("Scaled component offsets require a nonnegative diagonal transform");
}

inline FixedPoint offset(const GridComponent &part, FixedPoint delta, Integer scale) {
    auto x = part.offset.x + ((delta.x + 32768) >> 16);
    auto y = part.offset.y + ((delta.y + 32768) >> 16);
    if (part.flags & 0x800) {
        x = nearest(x * part.xx, axis_scale);
        y = nearest(y * part.yy, axis_scale);
    }
    return {x * scale, y * scale};
}

inline void place(const GridComponent &part, std::span<FixedPoint> child, std::span<const FixedPoint> parent,
                  FixedPoint delta, Integer scale) {
    if (part.xx != axis_scale || part.yy != axis_scale || part.xy || part.yx) {
        for (auto &p : child) {
            const auto x = checked(p.x), y = checked(p.y);
            p = {nearest(part.xx * x, axis_scale) + nearest(part.yx * y, axis_scale),
                 nearest(part.xy * x, axis_scale) + nearest(part.yy * y, axis_scale)};
        }
    } else {
        for (const auto &p : child) {
            checked(p.x);
            checked(p.y);
        }
    }
    FixedPoint move{};
    if (part.flags & 2) {
        move = offset(part, delta, scale);
    } else {
        if (part.parent >= parent.size() || part.child >= child.size())
            throw Unsupported("Point attachment outside stored outline points");
        move = {parent[part.parent].x - child[part.child].x, parent[part.parent].y - child[part.child].y};
    }
    for (auto &p : child)
        p = {checked(p.x + move.x), checked(p.y + move.y)};
}

} // namespace glyphometry::sfnt::grid
