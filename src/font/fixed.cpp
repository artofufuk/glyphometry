#include <glyphometry/variable.hpp>
#include "variable_program.hpp"

#include <algorithm>
#include <limits>
#include <type_traits>
#include <utility>

namespace glyphometry {
namespace {

using Integer = std::int64_t;
using Location = std::span<const std::int16_t>;
constexpr Integer one = 65536;
constexpr int axis_scale = 16384;

std::int32_t integral(const Rational &x) {
    const auto n = numerator(x);
    if (denominator(x) != 1 || n < std::numeric_limits<std::int32_t>::min() ||
        n > std::numeric_limits<std::int32_t>::max())
        throw Unsupported("Stored coordinate or delta exceeds the fixed evaluator range");
    return n.convert_to<std::int32_t>();
}

int tick(const Rational &x) { return integral(x * axis_scale); }

FixedPoint stored(const Point &p) { return {integral(p.x), integral(p.y)}; }

// Signed division with ties away from zero for slopes and transforms.
// Stored points instead round ties up, including negative half steps.
Integer nearest(Integer value, Integer divisor) {
    return (value + (value < 0 ? -divisor / 2 : divisor / 2)) / divisor;
}

using Region = sfnt::GridRegion;

struct Gap {
    unsigned point, left, right;
};

struct Tuple {
    std::vector<Region> axes;
    std::vector<FixedPoint> deltas;
    std::vector<Gap> gaps;

    Integer scalar(Location ticks) const {
        Integer value = one;
        for (const auto &[axis, start, peak, end] : axes) {
            const int x = ticks[axis];
            if (x == peak)
                continue;
            if (x <= start || x >= end)
                return 0;
            value = x < peak ? nearest(value * (x - start), peak - start)
                             : nearest(value * (end - x), end - peak);
        }
        return value;
    }
};

void check_range(const FixedPoint &point) {
    if (!std::in_range<std::int32_t>(point.x) || !std::in_range<std::int32_t>(point.y))
        throw Unsupported("Stored coordinate or delta exceeds the fixed evaluator range");
}

Tuple explicit_deltas(sfnt::GridTuple &source) {
    for (const auto &d : source.deltas)
        check_range(d);
    return {std::move(source.axes), std::move(source.deltas), {}};
}

Tuple explicit_deltas(const sfnt::VariationTuple &source) {
    Tuple tuple;
    for (unsigned i = 0; i < source.support.size(); ++i) {
        const auto &axis = source.support[i];
        if (!axis.inactive())
            tuple.axes.push_back({i, tick(axis.start), tick(axis.peak), tick(axis.end)});
    }
    const auto &refs = source.references;
    tuple.deltas.resize(source.deltas.size());
    if (refs.empty()) {
        std::transform(source.deltas.begin(), source.deltas.end(), tuple.deltas.begin(), stored);
        return tuple;
    }

    // Keep only explicit displacements. Rounding the displaced slope
    // depends on the scalar, so interpolating once at the peak is unsound.
    for (auto i : refs)
        tuple.deltas[i] = stored(source.deltas[i]);
    return tuple;
}

template <class Source>
Tuple compile_tuple(Source &source, std::span<const unsigned> ends) {
    auto tuple = explicit_deltas(source);
    const auto &refs = source.references;
    if (refs.empty())
        return tuple;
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
                    tuple.gaps.push_back({i, *(right == first ? past - 1 : right - 1), *(right == past ? first : right)});
            }
        }
        first = past;
        begin = end + 1;
    }
    return tuple;
}

struct Component {
    unsigned flags, parent, child;
    FixedPoint offset;
    int xx, xy, yx, yy;
};

struct Node {
    Integer shift;
    bool hvar;
    std::size_t count;
    std::vector<FixedPoint> base;
    std::vector<Tuple> tuples;
    std::vector<Component> components;
    std::vector<Node> children;
};

struct Layout {
    std::vector<unsigned> ends;
    std::vector<std::uint8_t> flags;
    std::size_t work{};

    template <class Source> Node compile(Source &source) {
        Node node{};
        node.shift = source.origin_shift;
        node.hvar = source.hvar;
        const auto start = flags.size();
        auto &simple = source.simple;
        for (auto end : simple.ends)
            ends.push_back(static_cast<unsigned>(start) + end);
        flags.insert(flags.end(), simple.flags.begin(), simple.flags.end());
        if constexpr (std::is_same_v<Source, sfnt::GridProgram>) {
            for (const auto &point : simple.points)
                check_range(point);
            node.base = std::move(simple.points);
        } else {
            node.base.reserve(simple.points.size());
            for (const auto &p : simple.points)
                node.base.push_back(stored(p));
        }
        node.components.reserve(source.components.size());
        node.children.reserve(source.children.size());
        node.tuples.reserve(source.tuples.size());
        for (const auto &part : source.components) {
            const auto &t = part.transform;
            if ((part.flags & 2) && (part.flags & 0x800) && (t.xy != 0 || t.yx != 0 || t.xx < 0 || t.yy < 0))
                throw Unsupported("Scaled component offsets require a nonnegative diagonal transform");
            node.components.push_back({part.flags, part.parent_point, part.child_point, stored(part.encoded_offset),
                                       tick(t.xx), tick(t.xy), tick(t.yx), tick(t.yy)});
        }
        for (auto &child : source.children)
            node.children.push_back(compile(child));
        node.count = flags.size() - start;
        work += 1 + node.count;
        for (auto &tuple : source.tuples) {
            auto compiled = compile_tuple(tuple, simple.ends);
            work += (1 + compiled.axes.size()) * (1 + node.components.size()) + compiled.deltas.size() +
                    compiled.gaps.size();
            node.tuples.push_back(std::move(compiled));
        }
        return node;
    }
};

Integer interpolate(Integer x, Integer a, Integer b, Integer da, Integer db) {
    if (da == db)
        return da;
    if (a == b)
        return 0;
    if (a > b) {
        std::swap(a, b);
        std::swap(da, db);
    }
    if (x <= a)
        return da;
    if (x >= b)
        return db;
    const auto slope = nearest((b - a) * one + db - da, b - a);
    return da + (x - a) * (slope - one);
}

// Each explicit 32-bit displacement is scaled by at most 2^16. An
// interpolated one stays between its anchors up to half a slope unit
// per coordinate step. At most 4095 tuples contribute to one sum.
Integer simple(const Node &node, Location ticks, std::span<FixedPoint> out, Integer multiplier) {
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = {node.base[i].x * one, node.base[i].y * one};
    Integer left = 0;
    for (const auto &tuple : node.tuples) {
        const auto scalar = tuple.scalar(ticks);
        if (!scalar)
            continue;
        const auto &d = tuple.deltas;
        left += d[out.size()].x * scalar;
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i].x += scalar * d[i].x;
            out[i].y += scalar * d[i].y;
        }
        for (auto [i, a, b] : tuple.gaps) {
            const auto &p = node.base;
            out[i].x += interpolate(p[i].x, p[a].x, p[b].x, scalar * d[a].x, scalar * d[b].x);
            out[i].y += interpolate(p[i].y, p[a].y, p[b].y, scalar * d[a].y, scalar * d[b].y);
        }
    }
    for (auto &p : out)
        p = {((p.x + 512) >> 10) * multiplier, ((p.y + 512) >> 10) * multiplier};
    return (64 * node.shift - (node.hvar ? 0 : ((left + 512) >> 10))) * multiplier;
}

// Keep headroom for two signed F2DOT14 products, their sum and attachment.
Integer checked(Integer value) {
    constexpr Integer bound = Integer{1} << 45;
    if (value < -bound || value > bound)
        throw Unsupported("Component coordinate exceeds the fixed evaluator range");
    return value;
}

FixedPoint offset(const Node &node, std::size_t index, Location ticks, Integer scale) {
    FixedPoint delta{};
    for (const auto &tuple : node.tuples) {
        const auto scalar = tuple.scalar(ticks);
        delta.x += scalar * tuple.deltas[index].x;
        delta.y += scalar * tuple.deltas[index].y;
    }
    const auto &part = node.components[index];
    auto x = part.offset.x + ((delta.x + 32768) >> 16);
    auto y = part.offset.y + ((delta.y + 32768) >> 16);
    if (part.flags & 0x800) {
        x = nearest(x * part.xx, axis_scale);
        y = nearest(y * part.yy, axis_scale);
    }
    return {x * scale, y * scale};
}

Integer expand(const Node &node, Location ticks, std::span<FixedPoint> out, Integer multiplier) {
    if (node.components.empty())
        return simple(node, ticks, out, multiplier);

    const auto scale = 64 * multiplier;
    Integer left = 0;
    if (!node.hvar)
        for (const auto &tuple : node.tuples)
            left += tuple.scalar(ticks) * tuple.deltas[node.components.size()].x;
    auto shift = scale * (node.shift - ((left + 32768) >> 16));
    std::size_t start = 0;
    for (std::size_t i = 0; i < node.components.size(); ++i) {
        const auto &part = node.components[i];
        auto child = out.subspan(start, node.children[i].count);
        const auto child_shift = expand(node.children[i], ticks, child, multiplier);
        if (part.flags & 0x200)
            shift = child_shift;
        for (auto &p : child) {
            const auto x = checked(p.x), y = checked(p.y);
            p = {nearest(part.xx * x, axis_scale) + nearest(part.yx * y, axis_scale),
                 nearest(part.xy * x, axis_scale) + nearest(part.yy * y, axis_scale)};
        }
        FixedPoint move{};
        if (part.flags & 2) {
            move = offset(node, i, ticks, scale);
        } else {
            if (part.parent >= start || part.child >= child.size())
                throw Unsupported("Point attachment outside stored outline points");
            move = {out[part.parent].x - child[part.child].x, out[part.parent].y - child[part.child].y};
        }
        for (auto &p : child)
            p = {checked(p.x + move.x), checked(p.y + move.y)};
        start += child.size();
    }
    return shift;
}

} // namespace

struct FixedGlyph::Impl {
    GlyphId id;
    unsigned upem, multiplier;
    std::vector<sfnt::Domain> domains;
    Layout layout;
    Node root;
};

FixedGlyph::FixedGlyph(sfnt::GridGlyph &&source, unsigned ppem_scale) {
    auto result = std::make_shared<Impl>();
    result->id = source.id;
    result->upem = source.upem;
    result->multiplier = ppem_scale;
    result->domains = std::move(source.domains);
    result->root = result->layout.compile(source.root);
    impl_ = std::move(result);
}

FixedGlyph::FixedGlyph(const VariableGlyph &glyph, unsigned ppem_scale) {
    const auto &source = *glyph.impl_;
    if (!ppem_scale || ppem_scale > 65535u / source.upem)
        throw std::invalid_argument("Invalid ppem scale for units per em");
    auto result = std::make_shared<Impl>();
    result->id = source.id;
    result->upem = source.upem;
    result->multiplier = ppem_scale;
    result->domains = source.domains;
    result->root = result->layout.compile(source.root);
    impl_ = std::move(result);
}

GlyphId FixedGlyph::glyph_id() const noexcept { return impl_->id; }
unsigned FixedGlyph::units_per_em() const noexcept { return impl_->upem; }
unsigned FixedGlyph::scale() const noexcept { return 64 * impl_->multiplier; }
std::size_t FixedGlyph::axis_count() const noexcept { return impl_->domains.size(); }
std::size_t FixedGlyph::point_count() const noexcept { return impl_->root.count; }
std::size_t FixedGlyph::evaluation_work() const noexcept { return impl_->layout.work + axis_count(); }
std::span<const unsigned> FixedGlyph::ends() const noexcept { return impl_->layout.ends; }
std::span<const std::uint8_t> FixedGlyph::flags() const noexcept { return impl_->layout.flags; }

void FixedGlyph::evaluate(Location ticks, std::span<FixedPoint> output) const {
    if (ticks.size() != axis_count() || output.size() != point_count())
        throw std::invalid_argument("Expected one tick per axis and one output per stored point");
    for (std::size_t i = 0; i < ticks.size(); ++i) {
        const auto domain = impl_->domains[i];
        if (ticks[i] < domain.lo * axis_scale || ticks[i] > domain.hi * axis_scale)
            throw std::invalid_argument("Coordinate outside the normalized axis range");
    }
    const auto shift = expand(impl_->root, ticks, output, impl_->multiplier);
    for (auto &p : output)
        p = {checked(p.x + shift), checked(p.y)};
}

} // namespace glyphometry
