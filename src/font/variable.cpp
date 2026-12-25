#include <glyphometry/variable.hpp>
#include "advance_fit.hpp"
#include "axes.hpp"
#include "cff.hpp"
#include "comparison_limits.hpp"
#include "grid.hpp"
#include "hvar.hpp"
#include "variable_program.hpp"
#include "variable_tables.hpp"

#include <algorithm>
#include <cfenv>
#include <cmath>
#include <iterator>
#include <limits>
#include <type_traits>
#include <utility>

namespace glyphometry {
namespace {

using sfnt::Domain;
using sfnt::Program;
using sfnt::invalid;
using sfnt::tuple_budget;

template <class Output> struct Compiler {
    const sfnt::VariableTables &tables;
    const sfnt::Gvar &gvar;
    static constexpr bool grid = std::is_same_v<Output, sfnt::GridProgram>;
    std::vector<GlyphId> ancestors{};
    std::size_t visits{}, points{}, remaining = tuple_budget;

    Output compile(GlyphId id) {
        if (id >= tables.bearings.size())
            invalid("variable component glyph id");
        if (++visits > 4096 || ancestors.size() > 32)
            throw Unsupported("Expanded glyph exceeds component budget");
        if (std::find(ancestors.begin(), ancestors.end(), id) != ancestors.end())
            invalid("cyclic component");

        const auto pos = tables.offsets[id];
        const auto glyph = tables.glyf.slice(pos, tables.offsets[id + 1] - pos);
        Output program;
        program.hvar = tables.hvar.has_value();
        if (glyph.size())
            glyph.require(0, 10);
        const int count = glyph.size() ? glyph.i16(0) : 0;
        program.origin_shift = tables.bearings[id] - (glyph.size() ? glyph.i16(2) : 0);
        if (count >= 0) {
            auto &simple = program.simple;
            if constexpr (grid) {
                simple = sfnt::read_grid(glyph, static_cast<unsigned>(count), points);
                program.tuples = gvar.decode_grid(id, simple.points.size(), simple.ends, false, remaining);
            } else {
                simple = sfnt::read_simple(glyph, static_cast<unsigned>(count), points);
                program.tuples = gvar.decode(id, simple.points, simple.ends, false, remaining);
            }
            return program;
        }
        if (count != -1)
            invalid("unknown variable glyph contour count");

        sfnt::Cursor cursor{glyph, 10};
        ancestors.push_back(id);
        bool instructions = false;
        std::vector<Point> offsets;
        do {
            if constexpr (grid) {
                program.components.push_back(sfnt::read_grid_component(cursor));
            } else {
                program.components.push_back(sfnt::read_component(cursor));
                offsets.push_back(program.components.back().encoded_offset);
            }
            const auto &part = program.components.back();
            instructions |= (part.flags & 0x100) != 0;
            program.children.push_back(compile(part.id));
        } while (program.components.back().flags & 0x20);
        if (instructions)
            cursor.skip(cursor.u16());
        ancestors.pop_back();
        if constexpr (grid) {
            program.tuples = gvar.decode_grid(id, program.components.size(), {}, true, remaining);
        } else {
            program.tuples = gvar.decode(id, offsets, {}, true, remaining);
        }
        return program;
    }
};

template <class F>
void for_tuples(const Program &program, const F &visit) {
    for (const auto &tuple : program.tuples)
        visit(tuple.support);
    for (const auto &child : program.children)
        for_tuples(child, visit);
}

void check_precision(const Point &point) {
    if (detail::bit_size(point.x) > 16384 || detail::bit_size(point.y) > 16384)
        throw Unsupported("Variation arithmetic exceeds precision budget");
}

Rational binary32(const Rational &x) {
    const float value = x.convert_to<float>();
    if (!std::isfinite(value))
        throw Unsupported("Outline exceeds binary32 range");
    return Rational(value);
}

Point placed(const Affine &t, const Point &p, OutlineSampling sampling) {
    const auto precision = sampling.precision;
    if (precision == OutlinePrecision::exact)
        return t.apply(p);
    if (precision == OutlinePrecision::binary32) {
        // The y product rounds separately, followed by a fused x
        // multiply-add and then the translation in drawing coordinates.
        const auto row = [&](const Rational &x, const Rational &y, const Rational &offset) {
            const auto transformed = binary32(x * p.x + binary32(y * p.y));
            return binary32(transformed + offset);
        };
        return {row(t.xx, t.yx, t.dx), row(t.xy, t.yy, t.dy)};
    }
    const auto product = [scale = 64 * sampling.ppem_scale](const Rational &a, const Rational &x) -> Rational {
        const Rational v = a * x;
        return v < 0 ? -sfnt::on_grid(-v, scale) : sfnt::on_grid(v, scale);
    };
    return {product(t.xx, p.x) + product(t.yx, p.y) + t.dx,
            product(t.xy, p.x) + product(t.yy, p.y) + t.dy};
}

// Sparse tuples interpolate in the original frame. When a private
// point list is present, following dense tuples accumulate in the same
// displacement buffer until the next sparse tuple. With only shared
// dense data each tuple updates the drawing directly.
Rational vary_binary(const Program &program, std::span<const Rational> location, std::vector<Point> &varied) {
    const auto count = varied.size();
    for (std::size_t i = 0; i < program.components.size(); ++i)
        varied[i] = program.components[i].encoded_offset;
    Rational left = -program.origin_shift;
    std::vector<Point> pending, scaled;
    const auto add = [](Rational &value, const Rational &delta) {
        if (delta != 0)
            value = binary32(value + delta);
    };
    const auto apply = [&](std::span<const Point> deltas) {
        for (std::size_t i = 0; i < count; ++i) {
            add(varied[i].x, deltas[i].x);
            add(varied[i].y, deltas[i].y);
        }
        add(left, deltas[count].x);
    };
    std::optional<bool> buffered;
    for (auto it = program.tuples.begin(); it != program.tuples.end(); ++it) {
        const auto &tuple = *it;
        const auto scalar = sfnt::sampled_scalar(tuple.support, location, OutlinePrecision::binary32);
        if (scalar == 0)
            continue;
        if (!buffered.has_value())
            buffered = std::any_of(it, program.tuples.end(), [](const auto &t) { return t.private_points; });
        sfnt::sampled_deltas(tuple, scalar, program.simple.points, program.simple.ends,
                             OutlinePrecision::binary32, scaled);
        if (!*buffered) {
            apply(scaled);
        } else if (pending.empty() || !tuple.references.empty()) {
            if (!pending.empty())
                apply(pending);
            pending.swap(scaled);
        } else {
            for (std::size_t i = 0; i <= count; ++i) {
                add(pending[i].x, scaled[i].x);
                add(pending[i].y, scaled[i].y);
            }
        }
    }
    if (!pending.empty())
        apply(pending);
    return -left;
}

// The fixed-point model accumulates before rounding a stored point or
// component. The two use different grids even at the same size.
Rational vary(const Program &program, std::span<const Rational> location, OutlinePrecision precision,
              std::vector<Point> &varied) {
    const auto &base = program.simple;
    const bool composite = !program.components.empty();
    const auto count = varied.size();
    Rational left{};
    std::vector<Point> scaled;
    for (const auto &tuple : program.tuples) {
        const auto scalar = sfnt::sampled_scalar(tuple.support, location, precision);
        if (scalar == 0)
            continue;
        if (precision != OutlinePrecision::exact)
            sfnt::sampled_deltas(tuple, scalar, base.points, base.ends, precision, scaled);
        const auto add = [&](Rational &value, std::size_t i, Rational Point::*axis) {
            if (precision == OutlinePrecision::exact) {
                const auto &delta = tuple.deltas[i].*axis;
                if (delta != 0)
                    value += scalar * delta;
            } else if (scaled[i].*axis != 0) {
                value += scaled[i].*axis;
            }
        };
        add(left, count, &Point::x);
        if (detail::bit_size(left) > 16384)
            throw Unsupported("Variation origin exceeds precision budget");
        for (std::size_t i = 0; i < count; ++i) {
            add(varied[i].x, i, &Point::x);
            add(varied[i].y, i, &Point::y);
            check_precision(varied[i]);
        }
    }
    if (precision == OutlinePrecision::fixed_26_6) {
        const unsigned scale = composite ? 1 : 64;
        for (auto &p : varied)
            p = {sfnt::on_grid(p.x, scale), sfnt::on_grid(p.y, scale)};
        // With HVAR the reference loader suppresses horizontal phantom deltas.
        left = program.hvar ? Rational(0) : sfnt::on_grid(left, scale);
    }
    return program.origin_shift - left;
}

// Accumulate in the stored frame. Components never inherit their child's
// origin translation unless USE_MY_METRICS explicitly selects it.
Rational expand(const Program &program, std::span<const Rational> location, sfnt::SimpleGlyph &out,
                OutlineSampling sampling) {
    const auto precision = sampling.precision;
    const auto first = out.points.size();
    const auto &base = program.simple;
    const bool composite = !program.components.empty();
    std::vector<Point> varied = composite ? std::vector<Point>(program.components.size()) : base.points;
    auto shift = precision == OutlinePrecision::binary32 ? vary_binary(program, location, varied)
                                                        : vary(program, location, precision, varied);
    if (!composite) {
        out.points.insert(out.points.end(), std::make_move_iterator(varied.begin()), std::make_move_iterator(varied.end()));
        out.flags.insert(out.flags.end(), base.flags.begin(), base.flags.end());
        for (auto end : base.ends)
            out.ends.push_back(static_cast<unsigned>(first) + end);
        return shift;
    }

    for (std::size_t i = 0; i < varied.size(); ++i) {
        const auto &part = program.components[i];
        const auto start = out.points.size();
        const auto child_shift = expand(program.children[i], location, out, sampling);
        if (part.flags & 0x200)
            shift = child_shift;
        Affine t;
        if (part.flags & 2) {
            if (precision == OutlinePrecision::binary32) {
                t = part.transform;
                if (part.flags & 0x0800) {
                    for (std::size_t p = start; p < out.points.size(); ++p) {
                        out.points[p].x = binary32(out.points[p].x + varied[i].x);
                        out.points[p].y = binary32(out.points[p].y + varied[i].y);
                    }
                } else {
                    t.dx = varied[i].x;
                    t.dy = varied[i].y;
                }
            } else {
                t = part.placed(varied[i]);
            }
            if (precision == OutlinePrecision::fixed_26_6 && (part.flags & 0x0800)) {
                if (t.xy != 0 || t.yx != 0 || t.xx < 0 || t.yy < 0)
                    throw Unsupported("Scaled component offsets require a nonnegative diagonal transform");
                t.dx = t.dx < 0 ? -sfnt::on_grid(-t.dx, 1) : sfnt::on_grid(t.dx, 1);
                t.dy = t.dy < 0 ? -sfnt::on_grid(-t.dy, 1) : sfnt::on_grid(t.dy, 1);
            }
        } else {
            // With point attachment the component delta is ignored. Match
            // the transformed child point to an earlier point in this parent.
            if (part.parent_point >= start - first || part.child_point >= out.points.size() - start)
                throw Unsupported("Point attachment outside stored outline points");
            t = part.transform;
            const auto &parent = out.points[first + part.parent_point];
            const auto child = placed(t, out.points[start + part.child_point], sampling);
            t.dx = parent.x - child.x;
            t.dy = parent.y - child.y;
        }
        for (std::size_t p = start; p < out.points.size(); ++p) {
            out.points[p] = placed(t, out.points[p], sampling);
            check_precision(out.points[p]);
        }
    }
    return shift;
}

} // namespace

struct VariableFont::Impl {
    struct TrueType {
        sfnt::VariableTables tables;
        sfnt::Gvar gvar;
    };
    Font source;
    AxisSpace space;
    std::optional<TrueType> truetype;
    std::optional<detail::Cff2> cff2;
    std::optional<sfnt::Hvar> advances;
    std::vector<Domain> domains;

    static AxisSpace read_space(const Font &font) {
        const auto fvar = sfnt::VariableReader::table(font, "fvar");
        if (!font.is_variable() || !fvar)
            throw Unsupported("Expected a variable font with fvar, and gvar or CFF2");
        return sfnt::read_axes(*fvar, sfnt::VariableReader::table(font, "avar"));
    }

    explicit Impl(const Font &font) : source(font), space(read_space(source)) {
        const auto axes = static_cast<unsigned>(space.axes().size());
        const auto glyphs = source.glyph_count();
        const auto outlines = sfnt::VariableReader::table(source, "CFF2");
        if (outlines && !sfnt::VariableReader::table(source, "glyf")) {
            cff2.emplace(outlines->data, source.units_per_em(), glyphs, axes);
        } else {
            const auto tables = sfnt::VariableReader::open(source);
            truetype.emplace(TrueType{tables, sfnt::Gvar(tables.gvar, axes, static_cast<unsigned>(glyphs))});
        }
        if (const auto hvar = sfnt::VariableReader::table(source, "HVAR"))
            advances.emplace(*hvar, axes);
        domains.reserve(space.axes().size());
        // Cross-axis deltas can move an axis beyond the side of its user range.
        for (const auto &a : space.axes())
            domains.push_back(!space.independent() ? Domain{-1, 1}
                                                   : Domain{a.minimum < a.default_value ? -1 : 0,
                                                            a.default_value < a.maximum ? 1 : 0});
    }

    void check_id(GlyphId id) const {
        if (id >= source.glyph_count())
            throw std::out_of_range("Glyph ID is outside the font inventory");
    }

    void check_outline(GlyphId id) const {
        if (source.has_color(id))
            throw Unsupported("Glyph is drawn by a color table; use outline_at for its outline");
    }

    // Tuple programs exist for gvar alone; CFF2 blends operands instead.
    const TrueType &programs() const {
        if (!truetype)
            throw Unsupported("Variation programs of glyphs need TrueType outlines");
        return *truetype;
    }
};

VariableFont::VariableFont(const std::filesystem::path &path) : VariableFont(Font(path)) {}
VariableFont::VariableFont(std::span<const std::uint8_t> bytes) : VariableFont(Font(bytes)) {}
VariableFont::VariableFont(const Font &font) : impl_(std::make_shared<Impl>(font)) {}

VariableFont VariableFont::adopt(std::vector<std::uint8_t> &&bytes) {
    return VariableFont(Font(FontFace::adopt(std::move(bytes))));
}

VariableFont VariableFont::borrow(std::span<const std::uint8_t> bytes) {
    return VariableFont(Font(FontFace::borrow(bytes)));
}

VariableFont VariableFont::map_immutable(const std::filesystem::path &path) {
    return VariableFont(Font(FontFace::map_immutable(path)));
}

const Font &VariableFont::font() const noexcept { return impl_->source; }
const AxisSpace &VariableFont::space() const noexcept { return impl_->space; }

VariableGlyph VariableFont::glyph(GlyphId id) const {
    impl_->check_outline(id);
    return compile(id);
}

VariableGlyph VariableFont::compile(GlyphId id) const {
    impl_->check_id(id);
    const auto &source = impl_->programs();
    Compiler<Program> compiler{source.tables, source.gvar};
    auto result = std::make_shared<VariableGlyph::Impl>();
    result->id = id;
    result->upem = font().units_per_em();
    result->domains = impl_->domains;
    result->root = compiler.compile(id);
    result->point_count = compiler.points;
    result->work = compiler.visits + compiler.points + (tuple_budget - compiler.remaining);
    return VariableGlyph(std::move(result));
}

namespace {
void check_grid_request(const sfnt::VariableTables &tables, unsigned upem, GlyphId id, unsigned ppem_scale) {
    if (id >= tables.bearings.size())
        throw std::out_of_range("Glyph ID is outside the font inventory");
    if (tables.has_color(id))
        throw Unsupported("Glyph is drawn by a color table");
    if (!ppem_scale || ppem_scale > 65535u / upem)
        throw std::invalid_argument("Invalid ppem scale for units per em");
}

sfnt::GridGlyph compile_grid(const sfnt::VariableTables &tables, const sfnt::Gvar &gvar,
                             const std::vector<Domain> &domains, unsigned upem, GlyphId id, unsigned ppem_scale) {
    check_grid_request(tables, upem, id, ppem_scale);
    Compiler<sfnt::GridProgram> compiler{tables, gvar};
    return {id, upem, domains, compiler.compile(id)};
}
} // namespace

FixedGlyph VariableFont::fixed_glyph(GlyphId id, unsigned ppem_scale) const {
    const auto &source = impl_->programs();
    return FixedGlyph(compile_grid(source.tables, source.gvar, impl_->domains, font().units_per_em(), id, ppem_scale),
                      ppem_scale);
}

struct FixedFont::Impl {
    FontFace source;
    sfnt::VariableTables tables;
    sfnt::AxisRecords records;
    sfnt::Gvar gvar;
    std::vector<Domain> domains;

    sfnt::GridLocation location(std::span<const std::int16_t> ticks, unsigned multiplier) const {
        if (ticks.size() != domains.size())
            throw std::invalid_argument("Expected one tick per axis");
        if (!multiplier || multiplier > 65535u / source.units_per_em())
            throw std::invalid_argument("Invalid ppem scale for units per em");
        for (std::size_t i = 0; i < ticks.size(); ++i) {
            const auto &d = domains[i];
            if (ticks[i] < d.lo * 16384 || ticks[i] > d.hi * 16384)
                throw std::invalid_argument("Coordinate outside the normalized axis range");
        }
        return {tables, &gvar, ticks, multiplier};
    }

    explicit Impl(FontFace face)
        : source(std::move(face)), tables(sfnt::VariableReader::open(source)), records(tables.fvar, tables.avar),
          gvar(tables.gvar, static_cast<unsigned>(records.axes.size()), source.glyph_count()) {
        // The presence of HVAR determines horizontal phantom handling.
        if (tables.hvar)
            (void)sfnt::Hvar(*tables.hvar, static_cast<unsigned>(records.axes.size()));
        domains.reserve(records.axes.size());
        for (const auto &entry : records.axes) {
            const auto &a = entry.axis;
            domains.push_back(records.cross_axis ? Domain{-1, 1}
                                                 : Domain{a.minimum < a.default_value ? -1 : 0,
                                                          a.default_value < a.maximum ? 1 : 0});
        }
    }
};

FixedFont::FixedFont(const std::filesystem::path &path) : FixedFont(FontFace(path)) {}
FixedFont::FixedFont(std::span<const std::uint8_t> bytes) : FixedFont(FontFace(bytes)) {}
FixedFont::FixedFont(FontFace face) : impl_(std::make_shared<Impl>(std::move(face))) {}
FixedFont FixedFont::borrow(std::span<const std::uint8_t> bytes) { return FixedFont(FontFace::borrow(bytes)); }
const FontFace &FixedFont::face() const noexcept { return impl_->source; }
std::size_t FixedFont::axis_count() const noexcept { return impl_->records.axes.size(); }
const FixedAxis &FixedFont::axis(std::size_t index) const { return impl_->records.axes.at(index).axis; }

std::int16_t FixedFont::normalize(std::size_t index, std::int32_t user) const {
    const auto &axis = impl_->records.axes.at(index);
    if (impl_->records.cross_axis)
        throw Unsupported("Cross-axis avar adjustments need the position of every axis");
    return axis.normalize(user);
}

std::vector<std::int16_t> FixedFont::normalize(std::span<const std::int32_t> user) const {
    const auto &records = impl_->records;
    if (user.size() != records.axes.size())
        throw std::invalid_argument("Expected one user coordinate per variation axis");
    std::vector<std::int16_t> ticks;
    ticks.reserve(user.size());
    for (std::size_t i = 0; i < user.size(); ++i)
        ticks.push_back(records.axes[i].normalize(user[i]));
    if (!records.cross_axis)
        return ticks;
    std::vector<Rational> mapped;
    mapped.reserve(ticks.size());
    for (const auto tick : ticks)
        mapped.emplace_back(tick, 16384);
    const auto moved = records.cross_axis->apply(mapped, true);
    for (std::size_t i = 0; i < ticks.size(); ++i)
        ticks[i] = Rational(moved[i] * 16384).convert_to<std::int16_t>();
    return ticks;
}

std::optional<FixedRange> FixedFont::preimage(std::size_t index, std::int16_t first, std::int16_t last) const {
    if (first > last || first < -16384 || last > 16384)
        throw std::invalid_argument("Invalid inclusive tick interval");
    const auto &item = impl_->records.axes.at(index);
    if (impl_->records.cross_axis)
        throw Unsupported("Cross-axis avar adjustments have no inverse for a single axis");
    // Monotonicity survives both rounding stages and flat avar pieces.
    // The one-past-end sentinel can be INT32_MAX + 1. Never evaluate it.
    const auto lower = [&](int tick) {
        std::int64_t lo = item.axis.minimum, hi = std::int64_t(item.axis.maximum) + 1;
        while (lo < hi) {
            const auto mid = lo + (hi - lo) / 2;
            if (item.normalize(static_cast<std::int32_t>(mid)) < tick)
                lo = mid + 1;
            else
                hi = mid;
        }
        return lo;
    };
    const auto begin = lower(first), end = lower(int(last) + 1);
    if (begin == end)
        return std::nullopt;
    return FixedRange{static_cast<std::int32_t>(begin), static_cast<std::int32_t>(end - 1)};
}

FixedGlyph FixedFont::fixed_glyph(GlyphId id, unsigned ppem_scale) const {
    return FixedGlyph(compile_grid(impl_->tables, impl_->gvar, impl_->domains, face().units_per_em(), id, ppem_scale),
                      ppem_scale);
}

FixedDrawing FixedFont::default_drawing(GlyphId id, unsigned ppem_scale) const {
    check_grid_request(impl_->tables, face().units_per_em(), id, ppem_scale);
    return sfnt::draw_grid({impl_->tables, nullptr, {}, ppem_scale}, id);
}

FixedDrawing FixedFont::draw(GlyphId id, std::span<const std::int16_t> ticks, unsigned ppem_scale) const {
    return sfnt::draw_grid(impl_->location(ticks, ppem_scale), id);
}

void FixedFont::control_boxes(std::span<const GlyphId> ids, std::span<const std::int16_t> ticks,
                              std::span<std::optional<GridBox>> output, unsigned ppem_scale) const {
    sfnt::measure_grid(impl_->location(ticks, ppem_scale), ids, output, false);
}

void FixedFont::trace_boxes(std::span<const GlyphId> ids, std::span<const std::int16_t> ticks,
                            std::span<std::optional<GridBox>> output, unsigned ppem_scale) const {
    sfnt::measure_grid(impl_->location(ticks, ppem_scale), ids, output, true);
}

Outline VariableFont::outline(GlyphId id, const std::map<std::string, Rational> &coordinates) const {
    impl_->check_outline(id);
    return outline_at(id, space().normalize_tags(coordinates));
}

VariableGlyph::VariableGlyph(std::shared_ptr<const Impl> impl) : impl_(std::move(impl)) {}
GlyphId VariableGlyph::glyph_id() const noexcept { return impl_->id; }
std::size_t VariableGlyph::axis_count() const noexcept { return impl_->domains.size(); }

std::size_t VariableGlyph::evaluation_work() const noexcept { return impl_->work; }

namespace {

void check_location(std::span<const Domain> domains, std::span<const Rational> normalized) {
    if (normalized.size() != domains.size())
        throw std::invalid_argument("Expected one normalized coordinate per variation axis");
    std::size_t bits = 0;
    for (std::size_t i = 0; i < normalized.size(); ++i) {
        const auto size = detail::bit_size(normalized[i]);
        if (size > 512 || (bits += size) > 8192)
            throw Unsupported("Normalized coordinates exceed precision budget");
        domains[i].validate(normalized[i]);
    }
}

// Only one chain of USE_MY_METRICS components can supply the advance.
// Phantom deltas are independent of interpolation on the real points.
struct MetricsSource {
    GlyphId id;
    const Program *program;
};

MetricsSource metrics_source(GlyphId id, const Program &program) {
    for (std::size_t i = program.components.size(); i > 0; --i) {
        const auto &part = program.components[i - 1];
        if (part.flags & 0x200)
            return metrics_source(part.id, program.children[i - 1]);
    }
    return {id, &program};
}

template <class Visitor>
Rational phantom_advance(const Font &font, GlyphId id, const Program &program, const Visitor &visit) {
    const auto source = metrics_source(id, program);
    for (const auto &tuple : source.program->tuples) {
        const auto left = tuple.deltas.size() - 4;
        visit(tuple.support, tuple.deltas[left + 1].x - tuple.deltas[left].x);
    }
    return font.default_advance(source.id);
}

} // namespace

Outline VariableFont::outline_at(GlyphId id, std::span<const Rational> normalized) const {
    if (!impl_->cff2)
        return compile(id).at(normalized);
    impl_->check_id(id);
    check_location(impl_->domains, normalized);
    return impl_->cff2->outline(id, normalized);
}

Rational VariableFont::advance(GlyphId id, const std::map<std::string, Rational> &coordinates) const {
    return advance_at(id, space().normalize_tags(coordinates));
}

Rational VariableFont::advance_at(GlyphId id, std::span<const Rational> normalized) const {
    check_location(impl_->domains, normalized);
    if (impl_->advances)
        return font().default_advance(id) + impl_->advances->advance_delta(id, normalized);
    if (impl_->cff2) // without phantom points only HVAR can vary an advance
        return font().default_advance(id);
    Rational delta = 0;
    const auto base = phantom_advance(font(), id, compile(id).impl_->root, [&](const auto &support, const Rational &d) {
        delta += sfnt::tuple_scalar(support, normalized) * d;
        if (detail::bit_size(delta) > 16384)
            throw Unsupported("Variation advance exceeds precision budget");
    });
    return base + delta;
}

std::array<Point, 4> VariableFont::phantom_deltas(GlyphId id, std::span<const Rational> normalized) const {
    check_location(impl_->domains, normalized);
    impl_->check_id(id);
    std::array<Point, 4> sums{};
    if (impl_->cff2)
        return sums;
    const auto compiled = compile(id);
    for (const auto &tuple : metrics_source(id, compiled.impl_->root).program->tuples) {
        const auto scalar = sfnt::tuple_scalar(tuple.support, normalized);
        if (scalar == 0)
            continue;
        const auto first = tuple.deltas.size() - 4;
        for (std::size_t i = 0; i < sums.size(); ++i) {
            sums[i].x += scalar * tuple.deltas[first + i].x;
            sums[i].y += scalar * tuple.deltas[first + i].y;
            check_precision(sums[i]);
        }
    }
    return sums;
}

AdvanceFitResult VariableFont::fit_advances(std::span<const GlyphId> run, const AdvanceFitOptions &options,
                                            const ComparisonLimits &limits, std::stop_token stop) const {
    AdvanceFitResult result;
    const detail::ComparisonBudget budget{limits, stop, result.stats};
    try {
        budget.visit();
        sfnt::AdvanceSweep sweep(space(), options, budget);
        std::map<GlyphId, std::size_t> counts;
        for (const auto id : run) {
            budget.visit();
            if (id >= font().glyph_count())
                throw std::out_of_range("Glyph ID outside the font inventory");
            ++counts[id];
        }
        for (const auto &[id, count] : counts) {
            budget.visit();
            const auto add = [&](std::span<const sfnt::TupleAxis> support, const Rational &delta) {
                sweep.delta(support, delta * count);
            };
            if (impl_->advances || impl_->cff2) {
                sweep.baseline(Rational(font().default_advance(id)) * count);
                if (impl_->advances)
                    impl_->advances->visit_deltas(id, add);
            } else {
                const auto compiled = compile(id);
                budget.visit(compiled.evaluation_work());
                sweep.baseline(phantom_advance(font(), id, compiled.impl_->root, add) * count);
            }
        }
        auto fit = sweep.solve();
        budget.visit();
        result.stats.certificate_pieces = fit.profile.size();
        result.fit = std::move(fit);
    } catch (StopReason reason) {
        result.stop_reason = reason;
    }
    return result;
}

Outline VariableGlyph::at(std::span<const Rational> normalized) const {
    return sample(normalized, {OutlinePrecision::exact});
}

Outline VariableGlyph::sample(std::span<const Rational> normalized, OutlineSampling sampling) const {
    const auto precision = sampling.precision;
    if (!sampling.ppem_scale || sampling.ppem_scale > 65535u / impl_->upem ||
        (sampling.ppem_scale != 1 && precision != OutlinePrecision::fixed_26_6))
        throw std::invalid_argument("Invalid ppem scale for outline precision or units per em");
    if (precision != OutlinePrecision::exact && precision != OutlinePrecision::fixed_26_6 &&
        precision != OutlinePrecision::binary32)
        throw std::invalid_argument("Unknown outline precision");
    if (precision == OutlinePrecision::binary32 &&
        (!std::numeric_limits<float>::is_iec559 || std::numeric_limits<float>::digits != 24 ||
         std::fegetround() != FE_TONEAREST))
        throw Unsupported("binary32 requires IEEE single precision with round-to-nearest");
    check_location(impl_->domains, normalized);
    sfnt::SimpleGlyph drawing;
    drawing.points.reserve(impl_->point_count);
    drawing.flags.reserve(impl_->point_count);
    const auto shift = expand(impl_->root, normalized, drawing, sampling);
    if (shift != 0) {
        for (auto &point : drawing.points) {
            point.x += shift;
            if (precision == OutlinePrecision::binary32)
                point.x = binary32(point.x);
        }
    }
    Outline result;
    result.units_per_em = impl_->upem;
    sfnt::append_contours(drawing, result.contours, true);
    if (precision == OutlinePrecision::binary32) {
        // Drawing callbacks also receive implied midpoints as floats.
        for (auto &contour : result.contours) {
            for (std::size_t i = 0; i < contour.size(); ++i) {
                auto &p = contour[i].front();
                p = {binary32(p.x), binary32(p.y)};
                contour[i ? i - 1 : contour.size() - 1].back() = p;
            }
        }
    }
    return result;
}

std::vector<Rational> VariableGlyph::breaks(std::size_t axis) const {
    const auto domain = impl_->domains.at(axis);
    std::vector<Rational> result{domain.lo, 0, domain.hi};
    for_tuples(impl_->root, [&](const auto &support) {
        const auto &a = support[axis];
        if (!a.peak)
            return;
        for (const auto *value : {&a.start, &a.peak, &a.end})
            if (*value > domain.lo && *value < domain.hi)
                result.push_back(*value);
    });
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

std::vector<std::vector<Rational>> VariableGlyph::partition(std::span<const MeasureInterval> box) const {
    if (box.size() != axis_count())
        throw std::invalid_argument("Expected one interval per variation axis");
    std::vector<std::vector<Rational>> knots(axis_count());
    for (std::size_t i = 0; i < axis_count(); ++i) {
        const auto &[lo, hi] = box[i];
        impl_->domains[i].validate(lo);
        impl_->domains[i].validate(hi);
        if (lo > hi)
            throw std::invalid_argument("Reversed axis interval");
        knots[i].push_back(lo);
        if (lo < 0 && hi > 0)
            knots[i].push_back(0);
        if (lo < hi)
            knots[i].push_back(hi);
    }
    for_tuples(impl_->root, [&](const auto &support) {
        // A tuple whose weight vanishes on even one axis has no effect
        // anywhere on this slice, including at the other axes' jumps.
        for (std::size_t i = 0; i < box.size(); ++i) {
            const auto &a = support[i];
            const auto &[lo, hi] = box[i];
            if (a.peak != 0 && ((hi <= a.start && hi != a.peak) || (lo >= a.end && lo != a.peak)))
                return;
        }
        for (std::size_t i = 0; i < box.size(); ++i) {
            const auto &a = support[i];
            const auto &[lo, hi] = box[i];
            if (a.peak == 0 || lo == hi)
                continue;
            if ((a.start == a.peak && lo < a.peak && a.peak <= hi) ||
                (a.end == a.peak && lo <= a.peak && a.peak < hi))
                throw Unsupported("A one-sided variation support is discontinuous on the requested range");
            for (const auto *value : {&a.start, &a.peak, &a.end})
                if (lo < *value && *value < hi)
                    knots[i].push_back(*value);
        }
    });
    for (auto &axis : knots) {
        std::sort(axis.begin(), axis.end());
        axis.erase(std::unique(axis.begin(), axis.end()), axis.end());
    }
    return knots;
}

bool VariableGlyph::continuous(std::size_t axis, const Rational &lower, const Rational &upper) const {
    const auto domain = impl_->domains.at(axis);
    domain.validate(lower);
    domain.validate(upper);
    if (lower > upper)
        throw std::invalid_argument("Reversed axis interval");
    bool continuous = true;
    for_tuples(impl_->root, [&](const auto &support) {
        const auto &a = support[axis];
        if (!a.peak)
            return;
        if (a.start == a.peak && lower < a.peak && a.peak <= upper)
            continuous = false;
        if (a.peak == a.end && lower <= a.peak && a.peak < upper)
            continuous = false;
    });
    return continuous;
}

} // namespace glyphometry
