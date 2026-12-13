#include <glyphometry/fixed_font.hpp>
#include "grid_math.hpp"
#include "variable_program.hpp"
#include "variable_tables.hpp"

#include <array>

namespace glyphometry::sfnt {
namespace {
using namespace grid;

struct ComponentStep {
    GridComponent part;
    FixedPoint delta{};
};

// Each explicit delta is a signed 32-bit value. Only repeated sparse
// references can exceed that range when the decoder adds them together.
struct Accumulator {
    std::span<FixedPoint> points;
    const GridOutline &base;
    std::span<ComponentStep> components;
    Integer left{};

    static void add(void *context, Integer scalar, std::span<const unsigned> refs,
                    std::span<const FixedPoint> deltas) {
        auto &a = *static_cast<Accumulator *>(context);
        if (!refs.empty())
            for (const auto &d : deltas)
                check_range(d);
        if (!scalar)
            return;
        if (!a.components.empty()) {
            a.left += scalar * deltas[a.components.size()].x;
            for (std::size_t i = 0; i < a.components.size(); ++i) {
                a.components[i].delta.x += scalar * deltas[i].x;
                a.components[i].delta.y += scalar * deltas[i].y;
            }
            return;
        }
        // Both operands fit signed 32 bits, including accumulated
        // references checked above. Widen before multiplying them.
        const Integer factor = static_cast<std::int32_t>(scalar);
        const auto out = a.points;
        a.left += scalar * deltas[out.size()].x;
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i].x += factor * static_cast<std::int32_t>(deltas[i].x);
            out[i].y += factor * static_cast<std::int32_t>(deltas[i].y);
        }
        if (refs.empty())
            return;
        const auto &base = a.base.points;
        visit_gaps(refs, a.base.ends, [&](Gap gap) {
            const auto [i, l, r] = gap;
            out[i].x += interpolate(base[i].x, base[l].x, base[r].x, scalar * deltas[l].x, scalar * deltas[r].x);
            out[i].y += interpolate(base[i].y, base[l].y, base[r].y, scalar * deltas[l].y, scalar * deltas[r].y);
        });
    }
};

// Query-local storage. One decoded base and one tuple payload suffice
// even for nested components. Only component records and the resulting
// outline survive a descent. Never hold a view across a recursive call.
class Drawing {
    GridLocation at;
    GridScratch scratch;
    GridOutline base;
    std::vector<ComponentStep> steps;
    std::array<GlyphId, 33> ancestors;
    std::size_t visits{}, expanded{}, remaining{};
    bool topology;

    Integer apply(GlyphId id, std::span<FixedPoint> points, std::span<ComponentStep> parts) {
        if (!at.gvar)
            return 0;
        Accumulator sum{points, base, parts};
        const auto count = parts.empty() ? points.size() : parts.size();
        const auto ends = parts.empty() ? std::span<const unsigned>(base.ends) : std::span<const unsigned>{};
        at.gvar->decode_at(id, count, ends, !parts.empty(), remaining, at.ticks, scratch, &sum, Accumulator::add);
        return at.tables.hvar ? 0 : sum.left;
    }

    Integer simple(GlyphId id, Bytes glyph, unsigned count, int origin, bool root) {
        read_grid_into(glyph, count, expanded, base);
        const auto start = result.points.size();
        if (topology) {
            if (root) {
                // The ends are needed for interpolation until apply returns.
                result.flags.swap(base.flags);
            } else {
                for (auto end : base.ends)
                    result.ends.push_back(static_cast<unsigned>(start) + end);
                result.flags.insert(result.flags.end(), base.flags.begin(), base.flags.end());
            }
        }
        result.points.resize(expanded);
        auto out = std::span(result.points).subspan(start);
        const auto left = apply(id, out, {});
        if (topology && root)
            result.ends.swap(base.ends);
        const auto dx = (Integer{64} * origin - ((left + 512) >> 10)) * at.multiplier;
        if (root && !topology) {
            // A positive scale and monotone rounding preserve both
            // extrema. Round just the four edges of the 16.16 hull.
            for (std::size_t i = 0; i < out.size(); ++i) {
                out[i].x += one * base.points[i].x;
                out[i].y += one * base.points[i].y;
            }
            box = control_bounds(out);
            if (box) {
                const auto snap = [&](Integer v, Integer offset) {
                    return checked(((v + 512) >> 10) * at.multiplier + offset);
                };
                box = GridBox{snap(box->xmin, dx), snap(box->ymin, 0), snap(box->xmax, dx), snap(box->ymax, 0)};
            }
            return dx;
        }
        // Rounding commutes with adding an integral design coordinate.
        // Keep the base outside the accumulator until all tuples contribute.
        for (std::size_t i = 0; i < out.size(); ++i) {
            const auto x = (64 * base.points[i].x + ((out[i].x + 512) >> 10)) * at.multiplier;
            const auto y = (64 * base.points[i].y + ((out[i].y + 512) >> 10)) * at.multiplier;
            out[i] = root ? FixedPoint{checked(x + dx), checked(y)} : FixedPoint{x, y};
        }
        return dx;
    }

    Integer composite(GlyphId id, Bytes glyph, int origin, unsigned depth) {
        if (std::find(ancestors.begin(), ancestors.begin() + depth, id) != ancestors.begin() + depth)
            invalid("cyclic component");
        ancestors[depth] = id;
        const auto first = steps.size();
        Cursor cursor{glyph, 10};
        bool instructions = false;
        do {
            if (steps.size() >= 4095)
                throw Unsupported("Expanded glyph exceeds component budget");
            const auto part = read_grid_component(cursor);
            check_transform(part);
            instructions |= (part.flags & 0x100) != 0;
            steps.push_back({part});
        } while (steps.back().part.flags & 0x20);
        if (instructions)
            cursor.skip(cursor.u16());
        const auto left = apply(id, {}, std::span(steps).subspan(first));
        const Integer scale = 64 * at.multiplier;
        auto shift = scale * (origin - ((left + 32768) >> 16));
        const auto begin = result.points.size();
        for (auto i = first; i < steps.size(); ++i) {
            const auto before = result.points.size();
            const auto child_shift = append(steps[i].part.id, depth + 1);
            const auto &[part, delta] = steps[i];
            if (part.flags & 0x200)
                shift = child_shift;
            auto points = std::span(result.points);
            place(part, points.subspan(before), points.subspan(begin, before - begin), delta, scale);
        }
        steps.resize(first);
        if (!depth)
            for (auto &p : result.points)
                p.x = checked(p.x + shift);
        if (!depth && !topology)
            box = control_bounds(result.points);
        return shift;
    }

    Integer append(GlyphId id, unsigned depth) {
        if (id >= at.tables.bearings.size())
            invalid("variable component glyph id");
        if (++visits > 4096 || depth >= ancestors.size())
            throw Unsupported("Expanded glyph exceeds component budget");
        const auto pos = at.tables.offsets[id];
        const auto glyph = at.tables.glyf.slice(pos, at.tables.offsets[id + 1] - pos);
        if (glyph.size())
            glyph.require(0, 10);
        const int count = glyph.size() ? glyph.i16(0) : 0;
        const int origin = at.tables.bearings[id] - (glyph.size() ? glyph.i16(2) : 0);
        if (count >= 0)
            return simple(id, glyph, static_cast<unsigned>(count), origin, !depth);
        if (count != -1)
            invalid("unknown variable glyph contour count");
        return composite(id, glyph, origin, depth);
    }

public:
    FixedDrawing result;
    std::optional<GridBox> box;

    void reserve() {
        base.points.reserve(128);
        base.flags.reserve(128);
        base.ends.reserve(8);
        scratch.deltas.reserve(132);
        result.points.reserve(128);
    }

    Drawing(GridLocation location, bool keep_topology) : at(location), topology(keep_topology) {
        result.scale = 64 * at.multiplier;
    }

    void draw(GlyphId id) {
        if (id >= at.tables.bearings.size())
            throw std::out_of_range("Glyph ID is outside the font inventory");
        result.points.clear();
        result.flags.clear();
        result.ends.clear();
        visits = expanded = 0;
        remaining = tuple_budget;
        append(id, 0);
    }
};
} // namespace

FixedDrawing draw_grid(GridLocation at, GlyphId id) {
    Drawing drawing(at, true);
    drawing.draw(id);
    return std::move(drawing.result);
}

void measure_grid(GridLocation at, std::span<const GlyphId> ids, std::span<std::optional<GridBox>> output,
                  bool trace) {
    if (ids.size() != output.size())
        throw std::invalid_argument("Expected one output box per glyph ID");
    Drawing drawing(at, trace);
    if (ids.size() > 1)
        drawing.reserve();
    const auto &shape = drawing.result;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        drawing.draw(ids[i]);
        output[i] = trace ? grid_bounds(shape.points, shape.flags, shape.ends) : drawing.box;
    }
}

} // namespace glyphometry::sfnt
