#include <glyphometry/fixed_font.hpp>
#include "variable_program.hpp"

#include <algorithm>
#include <limits>
#include <optional>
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

template <class Visit>
void visit_gaps(std::span<const unsigned> refs, std::span<const unsigned> ends, Visit visit) {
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
std::optional<Integer> anchor_delta(Integer x, Integer a, Integer b, Integer da, Integer db) {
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
        for (const auto &part : node.components) {
            if ((part.flags & 2) && (part.flags & 0x800) && (part.xy || part.yx || part.xx < 0 || part.yy < 0))
                throw Unsupported("Scaled component offsets require a nonnegative diagonal transform");
        }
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

Integer interpolate(Integer x, Integer a, Integer b, Integer da, Integer db) {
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
Integer checked(Integer value) {
    constexpr Integer bound = Integer{1} << 45;
    if (value < -bound || value > bound)
        throw Unsupported("Component coordinate exceeds the fixed evaluator range");
    return value;
}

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
template <class T>
Integer simple(std::span<const FixedPoint> base, const std::vector<T> &tuples, std::span<const unsigned> ends,
               Integer shift, bool hvar, Location ticks, std::span<FixedPoint> out, Integer multiplier, bool root) {
    constexpr bool direct = std::is_same_v<T, sfnt::GridTuple>;
    bool initialized = false;
    std::span<const FixedPoint> pending;
    Integer factor = 0;
    Integer left = 0;
    const auto start = [&](std::span<const FixedPoint> d, Integer scalar) {
        for (std::size_t i = 0; i < out.size(); ++i) {
            if constexpr (direct)
                check_range(base[i]);
            out[i] = {base[i].x * one + scalar * d[i].x, base[i].y * one + scalar * d[i].y};
        }
        initialized = true;
    };
    for (const auto &tuple : tuples) {
        const auto scalar = support(tuple.axes, ticks);
        if (!scalar)
            continue;
        const auto &d = tuple.deltas;
        if constexpr (direct)
            for (const auto &delta : d)
                check_range(delta);
        left += d[out.size()].x * scalar;
        if constexpr (!direct) {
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
        if constexpr (direct) {
            if (!tuple.references.empty())
                visit_gaps(tuple.references, ends, add);
        } else {
            for (const auto &gap : tuple.gaps)
                add(gap);
        }
    }
    const auto dx = (64 * shift - (hvar ? 0 : ((left + 512) >> 10))) * multiplier;
    if (!pending.empty()) {
        draw_unit(base, pending, factor, root ? dx : 0, out);
    } else if (!initialized) {
        const auto scale = 64 * multiplier;
        for (std::size_t i = 0; i < out.size(); ++i) {
            if constexpr (direct)
                check_range(base[i]);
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
        return simple(node.base, node.tuples, {}, node.shift, node.hvar, ticks, out, multiplier, false);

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

void evaluate_grid(const Node &root, Location ticks, std::span<FixedPoint> output, unsigned multiplier) {
    if (root.components.empty()) {
        simple(root.base, root.tuples, {}, root.shift, root.hvar, ticks, output, multiplier, true);
        return;
    }
    const auto shift = expand(root, ticks, output, multiplier);
    for (auto &p : output)
        p = {checked(p.x + shift), checked(p.y)};
}

} // namespace

FixedDrawing sfnt::draw_grid(GridProgram &program, Location ticks, unsigned ppem_scale) {
    if (program.components.empty()) {
        auto &shape = program.simple;
        if (program.tuples.empty()) {
            // No displacement contributes at this location. Use the
            // decoded storage directly, including isolated points.
            const auto scale = Integer{64} * ppem_scale;
            for (auto &p : shape.points) {
                check_range(p);
                p = {checked((p.x + program.origin_shift) * scale), checked(p.y * scale)};
            }
            return {std::move(shape.points), std::move(shape.ends), std::move(shape.flags), 64 * ppem_scale};
        }
        FixedDrawing result{{}, std::move(shape.ends), std::move(shape.flags), 64 * ppem_scale};
        result.points.resize(shape.points.size());
        simple(shape.points, program.tuples, result.ends, program.origin_shift, program.hvar, ticks, result.points,
               ppem_scale, true);
        return result;
    }
    Layout layout;
    const auto root = layout.compile(program);
    FixedDrawing result{{}, std::move(layout.ends), std::move(layout.flags), 64 * ppem_scale};
    result.points.resize(root.count);
    evaluate_grid(root, ticks, result.points, ppem_scale);
    return result;
}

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
