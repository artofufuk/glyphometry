#include "glyf.hpp"
#include <algorithm>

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

template <typename Shape>
Shape read_shape(Bytes glyph, unsigned count, std::size_t &expanded_points) {
    Shape shape;
    if (!count)
        return shape;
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
    unsigned coord_bytes = 0;
    for (unsigned pos = 0; pos < n;) {
        const auto value = cursor.u8();
        if (value & 0x80)
            throw Unsupported("Cubic glyf flag is unsupported");
        const auto run = 1u + ((value & 8) ? cursor.u8() : 0);
        if (run > n - pos)
            invalid("oversized point flag run");
        // At most 65536 points, each with at most four coordinate bytes.
        const unsigned x = (value & 2) ? 1 : (value & 16) ? 0 : 2;
        const unsigned y = (value & 4) ? 1 : (value & 32) ? 0 : 2;
        coord_bytes += run * (x + y);
        if (run == 1)
            shape.flags[pos] = value;
        else
            std::fill_n(shape.flags.data() + pos, run, value);
        pos += run;
    }
    const auto coordinates = glyph.slice(cursor.pos, coord_bytes);
    const auto *next = coordinates.data.data();
    shape.points.resize(n);
    for (unsigned axis = 0; axis < 2; ++axis) {
        const unsigned short_bit = 2u << axis, same_bit = 16u << axis;
        std::int64_t coordinate = 0;
        for (unsigned i = 0; i < n; ++i) {
            const auto flag = shape.flags[i];
            if (flag & short_bit) {
                const int step = *next++;
                coordinate += (flag & same_bit) ? step : -step;
            } else if (!(flag & same_bit)) {
                coordinate += static_cast<std::int16_t>((unsigned(next[0]) << 8) | next[1]);
                next += 2;
            }
            (axis == 0 ? shape.points[i].x : shape.points[i].y) = coordinate;
        }
    }
    return shape;
}

} // namespace

SimpleGlyph read_simple(Bytes glyph, unsigned count, std::size_t &expanded_points) {
    return read_shape<SimpleGlyph>(glyph, count, expanded_points);
}

GridOutline read_grid(Bytes glyph, unsigned count, std::size_t &expanded_points) {
    return read_shape<GridOutline>(glyph, count, expanded_points);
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
