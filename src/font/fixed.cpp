#include <glyphometry/fixed_font.hpp>
#include "variable_program.hpp"
#include "grid_math.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>

namespace glyphometry {
namespace {
using namespace sfnt::grid;

std::int32_t integral(const Rational &x) {
    const auto n = numerator(x);
    if (denominator(x) != 1 || n < std::numeric_limits<std::int32_t>::min() ||
        n > std::numeric_limits<std::int32_t>::max())
        throw Unsupported("Stored coordinate or delta exceeds the fixed evaluator range");
    return n.convert_to<std::int32_t>();
}

int tick(const Rational &x) { return integral(x * axis_scale); }

FixedPoint stored(const Point &p) { return {integral(p.x), integral(p.y)}; }

using Region = sfnt::GridRegion;

Integer support(std::span<const Region> axes, Location ticks) {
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

struct Tuple {
    std::vector<Region> axes;
    std::vector<FixedPoint> deltas;
    std::vector<Gap> gaps;

    Integer scalar(Location ticks) const { return support(axes, ticks); }
};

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
Tuple compile_tuple(Source &source, std::span<const unsigned> ends, std::span<const FixedPoint> base,
                    std::size_t &work) {
    auto tuple = explicit_deltas(source);
    const auto &refs = source.references;
    if (refs.empty())
        return tuple;
    visit_gaps(refs, ends, [&](Gap gap) {
        const auto [i, a, b] = gap;
        auto &d = tuple.deltas;
        ++work; // Keep the work budget independent of gap folding.
        const auto x = anchor_delta(base[i].x, base[a].x, base[b].x, d[a].x, d[b].x);
        const auto y = anchor_delta(base[i].y, base[a].y, base[b].y, d[a].y, d[b].y);
        if (x && y) {
            d[i] = {*x, *y};
        } else {
            if (tuple.gaps.empty() && refs.size() < base.size())
                tuple.gaps.reserve(base.size() - refs.size());
            tuple.gaps.push_back(gap);
        }
    });
    return tuple;
}

struct Node {
    Integer shift;
    bool hvar;
    std::size_t count;
    std::vector<FixedPoint> base;
    std::vector<Tuple> tuples;
    std::vector<sfnt::GridComponent> components;
    std::vector<Node> children;
};

struct Layout {
    std::vector<unsigned> ends;
    std::vector<std::uint8_t> flags;
    std::size_t work{};

    template <class Source> Node compile(Source &source, bool root = true) {
        Node node{};
        node.shift = source.origin_shift;
        node.hvar = source.hvar;
        const auto start = flags.size();
        auto &simple = source.simple;
        const bool take_layout = root && std::is_same_v<Source, sfnt::GridProgram> && source.children.empty();
        if (!take_layout) {
            for (auto end : simple.ends)
                ends.push_back(static_cast<unsigned>(start) + end);
            flags.insert(flags.end(), simple.flags.begin(), simple.flags.end());
        }
        if constexpr (std::is_same_v<Source, sfnt::GridProgram>) {
            for (const auto &point : simple.points)
                check_range(point);
            node.base = std::move(simple.points);
        } else {
            node.base.reserve(simple.points.size());
            for (const auto &p : simple.points)
                node.base.push_back(stored(p));
        }
        node.children.reserve(source.children.size());
        node.tuples.reserve(source.tuples.size());
        if constexpr (std::is_same_v<Source, sfnt::GridProgram>) {
            node.components = std::move(source.components);
        } else {
            node.components.reserve(source.components.size());
            for (const auto &part : source.components) {
                const auto &t = part.transform;
                node.components.push_back({part.id, part.flags, part.parent_point, part.child_point,
                                           stored(part.encoded_offset), tick(t.xx), tick(t.xy), tick(t.yx), tick(t.yy)});
            }
        }
        for (const auto &part : node.components)
            check_transform(part);
        for (auto &child : source.children)
            node.children.push_back(compile(child, false));
        node.count = take_layout ? simple.flags.size() : flags.size() - start;
        work += 1 + node.count;
        for (auto &tuple : source.tuples) {
            auto compiled = compile_tuple(tuple, simple.ends, node.base, work);
            work += (1 + compiled.axes.size()) * (1 + node.components.size()) + compiled.deltas.size();
            node.tuples.push_back(std::move(compiled));
        }
        if constexpr (std::is_same_v<Source, sfnt::GridProgram>) {
            if (take_layout) {
                ends = std::move(simple.ends);
                flags = std::move(simple.flags);
            }
        }
        return node;
    }
};

// With a single compiled tuple and unit multiplier, each result is a
// sum of at most four signed 32-bit inputs scaled by 64 (base, delta,
// origin and phantom). Its magnitude is at most 2^39, below 2^45.
void draw_unit(std::span<const FixedPoint> base, std::span<const FixedPoint> deltas, Integer scalar,
               Integer origin, std::span<FixedPoint> out) {
    for (std::size_t i = 0; i < out.size(); ++i) {
        const Integer x = static_cast<std::int32_t>(deltas[i].x);
        const Integer y = static_cast<std::int32_t>(deltas[i].y);
        out[i] = {64 * base[i].x + ((scalar * x + 512) >> 10) + origin,
                  64 * base[i].y + ((scalar * y + 512) >> 10)};
    }
}

// Each explicit 32-bit displacement is scaled by at most 2^16. An
// interpolated one stays between its anchors up to half a slope unit
// per coordinate step. At most 4095 tuples contribute to one sum.
Integer simple(std::span<const FixedPoint> base, const std::vector<Tuple> &tuples,
               Integer shift, bool hvar, Location ticks, std::span<FixedPoint> out, Integer multiplier, bool root) {
    bool initialized = false;
    std::span<const FixedPoint> pending;
    Integer factor = 0;
    Integer left = 0;
    const auto start = [&](std::span<const FixedPoint> d, Integer scalar) {
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i] = {base[i].x * one + scalar * d[i].x, base[i].y * one + scalar * d[i].y};
        }
        initialized = true;
    };
    for (const auto &tuple : tuples) {
        const auto scalar = support(tuple.axes, ticks);
        if (!scalar)
            continue;
        const auto &d = tuple.deltas;
        left += d[out.size()].x * scalar;
        // A single active dense tuple can go straight to the final
        // grid. Materialize its accumulator only if another is active.
        if (!pending.empty()) {
            start(pending, factor);
            pending = {};
        } else if (!initialized && multiplier == 1 && tuple.gaps.empty()) {
            pending = d;
            factor = scalar;
            continue;
        }
        if (!initialized) {
            start(d, scalar);
        } else {
            for (std::size_t i = 0; i < out.size(); ++i) {
                out[i].x += scalar * d[i].x;
                out[i].y += scalar * d[i].y;
            }
        }
        const auto add = [&](Gap gap) {
            const auto [i, a, b] = gap;
            out[i].x += interpolate(base[i].x, base[a].x, base[b].x, scalar * d[a].x, scalar * d[b].x);
            out[i].y += interpolate(base[i].y, base[a].y, base[b].y, scalar * d[a].y, scalar * d[b].y);
        };
        for (const auto &gap : tuple.gaps)
            add(gap);
    }
    const auto dx = (64 * shift - (hvar ? 0 : ((left + 512) >> 10))) * multiplier;
    if (!pending.empty()) {
        draw_unit(base, pending, factor, root ? dx : 0, out);
    } else if (!initialized) {
        const auto scale = 64 * multiplier;
        for (std::size_t i = 0; i < out.size(); ++i) {
            const FixedPoint point{base[i].x * scale, base[i].y * scale};
            out[i] = root ? FixedPoint{checked(point.x + dx), checked(point.y)} : point;
        }
    } else if (root) {
        for (auto &p : out)
            p = {checked(((p.x + 512) >> 10) * multiplier + dx), checked(((p.y + 512) >> 10) * multiplier)};
    } else {
        for (auto &p : out)
            p = {((p.x + 512) >> 10) * multiplier, ((p.y + 512) >> 10) * multiplier};
    }
    return dx;
}

FixedPoint displacement(const Node &node, std::size_t index, Location ticks) {
    FixedPoint delta{};
    for (const auto &tuple : node.tuples) {
        const auto scalar = tuple.scalar(ticks);
        delta.x += scalar * tuple.deltas[index].x;
        delta.y += scalar * tuple.deltas[index].y;
    }
    return delta;
}

Integer expand(const Node &node, Location ticks, std::span<FixedPoint> out, Integer multiplier) {
    if (node.components.empty())
        return simple(node.base, node.tuples, node.shift, node.hvar, ticks, out, multiplier, false);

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
        const auto delta = (part.flags & 2) ? displacement(node, i, ticks) : FixedPoint{};
        place(part, child, out.first(start), delta, scale);
        start += child.size();
    }
    return shift;
}

void evaluate_grid(const Node &root, Location ticks, std::span<FixedPoint> output, unsigned multiplier) {
    if (root.components.empty()) {
        simple(root.base, root.tuples, root.shift, root.hvar, ticks, output, multiplier, true);
        return;
    }
    const auto shift = expand(root, ticks, output, multiplier);
    for (auto &p : output)
        p = {checked(p.x + shift), checked(p.y)};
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
    evaluate_grid(impl_->root, ticks, output, impl_->multiplier);
}

} // namespace glyphometry
