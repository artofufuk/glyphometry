#include "internal.hpp"
#include <glyphometry/area.hpp>
#include <glyphometry/editor.h>
#include <glyphometry/fast_math.hpp>
#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/ink.hpp>
#include <glyphometry/joins.hpp>
#include <glyphometry/shape.hpp>
#include <glyphometry/sweep.hpp>
#include <glyphometry/variable.hpp>
#include <glyphometry/variation_join.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <limits>
#include <stdexcept>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

struct gm_font {
    glyphometry::Font font;
    explicit gm_font(glyphometry::Font f) : font(std::move(f)) {}

    // Keep static queries independent of the variation tables. The first
    // variable query shares the original font data and prepares the axes.
    const glyphometry::VariableFont &variable() const {
        std::call_once(initialized, [this] { model.emplace(font); });
        return *model;
    }

private:
    mutable std::once_flag initialized;
    mutable std::optional<glyphometry::VariableFont> model;
};

struct gm_fast_outline {
    glyphometry::FastOutline fast;
    explicit gm_fast_outline(glyphometry::Outline o) : fast(std::move(o)) {}
};

using glyphometry::binding::finite_value;
using glyphometry::binding::invoke;
using glyphometry::binding::last_error;
using glyphometry::binding::outward;
using glyphometry::binding::set_error;

namespace {

std::vector<glyphometry::Rational> normalized(const glyphometry::VariableFont &model,
                                             const double *coordinates, size_t count) {
    if (!coordinates || count != model.space().axes().size())
        throw std::invalid_argument("expected one user coordinate per axis");
    std::vector<glyphometry::Rational> values;
    values.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (!std::isfinite(coordinates[i]))
            throw std::invalid_argument("nonfinite axis coordinate");
        values.emplace_back(coordinates[i]);
    }
    return model.space().normalize(values);
}

template <typename T>
bool overlaps(const T *a, std::size_t n, const gm_interval_t *b, std::size_t count) noexcept {
    // Compute one-past pointers in the respective arrays. std::less
    // supplies a total order even when the two allocations are distinct.
    constexpr std::less<const void *> less{};
    return a && b && less(a, b + count) && less(b, a + n);
}

const char *join_diagnostic(glyphometry::StopReason reason) noexcept {
    using glyphometry::StopReason;
    switch (reason) {
    case StopReason::cancelled: return "variation join check cancelled";
    case StopReason::invalid_outline: return "invalid contour, seam or glyph outline";
    case StopReason::work_limit: return "variation join work or vertex budget exceeded";
    case StopReason::contour_limit:
    case StopReason::segment_limit: return "variation join geometry budget exceeded";
    case StopReason::coordinate_bits:
    case StopReason::intermediate_bits: return "variation join arithmetic budget exceeded";
    default: return "variation join check inconclusive";
    }
}

std::vector<gm_interval_t> user_witness(const glyphometry::AxisSpace &space,
                                        std::span<const glyphometry::MeasureInterval> user_box,
                                        std::span<const glyphometry::Rational> location) {
    if (location.size() != user_box.size())
        throw std::logic_error("variation join witness axis count mismatch");
    std::vector<gm_interval_t> out;
    out.reserve(location.size());
    for (std::size_t i = 0; i < location.size(); ++i) {
        const auto pre = space.preimage(i, location[i]);
        const auto lo = std::max(pre.lower, user_box[i].lower);
        const auto hi = std::min(pre.upper, user_box[i].upper);
        if (lo > hi)
            throw std::logic_error("variation join witness outside requested box");
        out.push_back({outward(lo, false), outward(hi, true)});
    }
    return out;
}

template <class Interval> void write_interval(const Interval &bounds, double *lower, double *upper) {
    const double lo = outward(bounds.lower, false);
    const double hi = outward(bounds.upper, true);
    if (lower)
        *lower = lo;
    if (upper)
        *upper = hi;
}

gm_interval_t interval(const glyphometry::MeasureInterval &m) {
    return {outward(m.lower, false), outward(m.upper, true)};
}

glyphometry::DesignCell design_cell(const gm_outline_t *p00, const gm_outline_t *p10,
                                     const gm_outline_t *p01, const gm_outline_t *p11) {
    for (const auto *master : {p00, p10, p01, p11})
        if (!master || master->open_contour)
            throw std::invalid_argument("expected four closed outlines");
    return {p00->outline, p10->outline, p01->outline, p11->outline};
}

gm_join_fault_t join_fault(glyphometry::JoinFault fault) {
    using glyphometry::JoinFault;
    switch (fault) {
    case JoinFault::stationary_incoming: return GM_JOIN_STATIONARY_INCOMING;
    case JoinFault::stationary_outgoing: return GM_JOIN_STATIONARY_OUTGOING;
    case JoinFault::nonacute: return GM_JOIN_NONACUTE;
    case JoinFault::kink: return GM_JOIN_KINK;
    }
    throw std::logic_error("unknown join fault");
}

glyphometry::AreaSurface area_surface(const gm_outline_t *p00, const gm_outline_t *p10,
                                      const gm_outline_t *p01, const gm_outline_t *p11, size_t contour) {
    const auto cell = design_cell(p00, p10, p01, p11);
    if (contour != SIZE_MAX && contour >= p00->outline.contours.size())
        throw std::invalid_argument("contour index outside outline");
    auto result = glyphometry::area_model(cell);
    if (!result.model)
        throw std::invalid_argument("incompatible area masters or work limit reached");
    return std::move(contour == SIZE_MAX ? result.model->total : result.model->contours[contour]);
}

bool finite_point(double x, double y) {
    return std::isfinite(x) && std::isfinite(y);
}

glyphometry::Rational positive_tol(double tol, glyphometry::Rational fallback) {
    if (!std::isfinite(tol) || tol <= 0.0)
        return fallback;
    return glyphometry::Rational(tol);
}

glyphometry::Direction to_dir(gm_direction_t d) {
    if (d == GM_DIRECTION_TRUETYPE)
        return glyphometry::Direction::truetype;
    if (d == GM_DIRECTION_POSTSCRIPT)
        return glyphometry::Direction::postscript;
    throw std::invalid_argument("invalid contour direction");
}

glyphometry::BooleanOp to_op(gm_boolean_op_t op) {
    switch (op) {
    case GM_BOOL_UNITE:
        return glyphometry::BooleanOp::unite;
    case GM_BOOL_INTERSECT:
        return glyphometry::BooleanOp::intersect;
    case GM_BOOL_SUBTRACT:
        return glyphometry::BooleanOp::subtract;
    case GM_BOOL_EXCLUSIVE:
        return glyphometry::BooleanOp::exclusive;
    }
    throw std::invalid_argument("invalid boolean operation");
}

glyphometry::OffsetJoin to_join(gm_offset_join_t j) {
    switch (j) {
    case GM_JOIN_ROUND:
        return glyphometry::OffsetJoin::round;
    case GM_JOIN_MITER:
        return glyphometry::OffsetJoin::miter;
    case GM_JOIN_BEVEL:
        return glyphometry::OffsetJoin::bevel;
    }
    throw std::invalid_argument("invalid offset join");
}

} // namespace

extern "C" {

const char *gm_last_error(void) {
    return last_error;
}

gm_font_t *gm_font_open(const char *path) {
    return invoke<gm_font_t *>([&]() -> gm_font_t * {
        if (!path)
            return set_error<gm_font_t *>("null font path", nullptr);
        return new gm_font(glyphometry::Font{std::filesystem::path(path)});
    });
}

gm_font_t *gm_font_open_bytes(const uint8_t *data, size_t size) {
    return invoke<gm_font_t *>([&]() -> gm_font_t * {
        if (!data || size == 0)
            return set_error<gm_font_t *>("empty font buffer", nullptr);
        return new gm_font(glyphometry::Font{std::span<const std::uint8_t>(data, size)});
    });
}

void gm_font_free(gm_font_t *font) {
    delete font;
}

unsigned gm_font_units_per_em(const gm_font_t *font) {
    return font ? font->font.units_per_em() : 0;
}

size_t gm_font_glyph_count(const gm_font_t *font) {
    return font ? font->font.glyph_count() : 0;
}

int gm_font_lookup(const gm_font_t *font, uint32_t codepoint, uint32_t *out_gid) {
    return invoke<int>([&]() -> int {
        if (!font || !out_gid)
            return set_error("null argument to gm_font_lookup", 0);
        const auto id = font->font.glyph_id(codepoint);
        if (!id)
            return 0;
        *out_gid = *id;
        return 1;
    });
}

gm_outline_t *gm_font_outline(const gm_font_t *font, uint32_t gid) {
    return invoke<gm_outline_t *>([&]() -> gm_outline_t * {
        if (!font)
            return set_error<gm_outline_t *>("null font", nullptr);
        if (gid >= font->font.glyph_count())
            return set_error<gm_outline_t *>("glyph ID outside font inventory", nullptr);
        return new gm_outline(font->font.outline(static_cast<glyphometry::GlyphId>(gid)));
    });
}

size_t gm_font_axis_count(const gm_font_t *font) {
    return invoke<size_t>([&]() -> size_t {
        if (!font)
            return set_error<size_t>("null font", 0);
        return font->font.is_variable() ? font->variable().space().axes().size() : 0;
    });
}

int gm_font_axis(const gm_font_t *font, size_t index, gm_axis_t *out) {
    return invoke<int>([&] {
        if (!font || !out)
            return set_error("null argument to gm_font_axis", 0);
        const auto &axes = font->variable().space().axes();
        if (index >= axes.size())
            return set_error("axis index outside font inventory", 0);
        const auto &axis = axes[index];
        if (axis.tag.size() != 4)
            return set_error("invalid axis tag length", 0);
        gm_axis_t result{};
        std::copy(axis.tag.begin(), axis.tag.end(), result.tag);
        result.minimum = finite_value(axis.minimum);
        result.default_value = finite_value(axis.default_value);
        result.maximum = finite_value(axis.maximum);
        result.name_id = axis.name_id;
        result.hidden = axis.hidden;
        *out = result;
        return 1;
    });
}

int gm_font_normalize(const gm_font_t *font, const double *coordinates, size_t count, double *out) {
    return invoke<int>([&] {
        if (!font || !out)
            return set_error("null argument to gm_font_normalize", 0);
        const auto location = normalized(font->variable(), coordinates, count);
        std::vector<double> result(location.size());
        std::transform(location.begin(), location.end(), result.begin(), finite_value);
        std::copy(result.begin(), result.end(), out);
        return 1;
    });
}

gm_outline_t *gm_font_outline_at(const gm_font_t *font, uint32_t gid, const double *coordinates, size_t count) {
    return invoke<gm_outline_t *>([&]() -> gm_outline_t * {
        if (!font)
            return set_error<gm_outline_t *>("null font", nullptr);
        if (gid >= font->font.glyph_count())
            return set_error<gm_outline_t *>("glyph ID outside font inventory", nullptr);
        const auto &model = font->variable();
        const auto location = normalized(model, coordinates, count);
        return new gm_outline(model.glyph(static_cast<glyphometry::GlyphId>(gid)).at(location));
    });
}

int gm_font_advance_at(const gm_font_t *font, uint32_t gid, const double *coordinates,
                       size_t count, double *out) {
    return invoke<int>([&] {
        if (!font || !out)
            return set_error("null argument to gm_font_advance_at", 0);
        if (gid >= font->font.glyph_count())
            return set_error("glyph ID outside font inventory", 0);
        const auto &model = font->variable();
        const auto location = normalized(model, coordinates, count);
        *out = finite_value(model.advance_at(static_cast<glyphometry::GlyphId>(gid), location));
        return 1;
    });
}

int gm_font_check_join(const gm_font_t *font, uint32_t gid, size_t contour, size_t seam,
                       const gm_interval_t *box, size_t count, size_t max_vertices,
                       const gm_cancel_t *cancel, gm_variation_join_t *out,
                       gm_interval_t *witness, gm_interval_t *reference) {
    return invoke<int>([&]() -> int {
        using namespace glyphometry;
        if (!font || !box || !out)
            return set_error("null argument to gm_font_check_join", 0);
        if (max_vertices == 0)
            return set_error("vertex budget must be positive", 0);
        if (gid >= font->font.glyph_count())
            return set_error("glyph ID outside font inventory", 0);
        const auto stop = glyphometry::binding::stop_token(cancel);
        if (stop.stop_requested())
            return set_error(join_diagnostic(StopReason::cancelled), 0);
        const auto &model = font->variable();
        const auto &space = model.space();
        const auto &axes = space.axes();
        if (axes.empty() || count != axes.size())
            return set_error("expected one user interval per axis", 0);
        if (!space.independent())
            return set_error("user ranges need axes without cross-axis avar adjustments", 0);
        if (overlaps(out, 1, witness, count) || overlaps(out, 1, reference, count) ||
            overlaps(witness, count, reference, count))
            return set_error("join outputs must be disjoint", 0);

        std::vector<MeasureInterval> user_box;
        std::vector<Rational> lowers, uppers;
        user_box.reserve(count);
        lowers.reserve(count);
        uppers.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            if (!std::isfinite(box[i].lower) || !std::isfinite(box[i].upper))
                return set_error("nonfinite axis interval", 0);
            Rational lo(box[i].lower);
            Rational hi(box[i].upper);
            if (lo > hi)
                return set_error("reversed axis interval", 0);
            if (lo < axes[i].minimum || hi > axes[i].maximum)
                return set_error("axis interval outside font domain", 0);
            user_box.push_back({lo, hi});
            lowers.push_back(std::move(lo));
            uppers.push_back(std::move(hi));
        }

        auto norm_lo = space.normalize(lowers);
        auto norm_hi = space.normalize(uppers);
        std::vector<MeasureInterval> norm_box;
        norm_box.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            norm_box.push_back({std::move(norm_lo[i]), std::move(norm_hi[i])});

        const auto glyph = model.glyph(static_cast<GlyphId>(gid));
        const ComparisonLimits limits{.max_coordinate_bits = 2048};
        const auto result = variation_join(glyph, norm_box, contour, seam, max_vertices, limits, stop);
        if (result.stop_reason != StopReason::none)
            return set_error(join_diagnostic(result.stop_reason), 0);

        gm_variation_join_t answer{};
        answer.vertices = result.vertices;
        answer.checked = result.checked;
        std::vector<gm_interval_t> staged_witness, staged_reference;
        switch (result.decision) {
        case JoinDecision::mergeable:
            if (!result.parameter)
                return set_error("missing merge parameter", 0);
            answer.decision = GM_JOIN_MERGEABLE;
            answer.parameter = {outward(*result.parameter, false), outward(*result.parameter, true)};
            break;
        case JoinDecision::not_subdivision:
            answer.decision = GM_JOIN_NOT_SUBDIVISION;
            break;
        case JoinDecision::parameter_mismatch:
            answer.decision = GM_JOIN_PARAMETER_MISMATCH;
            if (reference)
                staged_reference = user_witness(space, user_box, result.reference);
            break;
        case JoinDecision::inconclusive:
            return set_error("variation join check inconclusive", 0);
        }

        if (witness && result.decision != JoinDecision::mergeable)
            staged_witness = user_witness(space, user_box, result.witness);
        if (stop.stop_requested())
            return set_error(join_diagnostic(StopReason::cancelled), 0);
        if (!staged_witness.empty())
            std::copy(staged_witness.begin(), staged_witness.end(), witness);
        if (!staged_reference.empty())
            std::copy(staged_reference.begin(), staged_reference.end(), reference);
        *out = answer;
        return 1;
    });
}

gm_outline_t *gm_outline_new(unsigned units_per_em) {
    return invoke<gm_outline_t *>([&]() -> gm_outline_t * {
        glyphometry::Outline o;
        o.units_per_em = units_per_em ? units_per_em : 1000;
        return new gm_outline(std::move(o));
    });
}

gm_outline_t *gm_outline_clone(const gm_outline_t *outline) {
    return invoke<gm_outline_t *>([&]() -> gm_outline_t * {
        if (!outline)
            return set_error<gm_outline_t *>("null outline", nullptr);
        return new gm_outline(*outline);
    });
}

void gm_outline_free(gm_outline_t *outline) {
    delete outline;
}

size_t gm_outline_contour_count(const gm_outline_t *outline) {
    return outline ? outline->outline.contours.size() : 0;
}

unsigned gm_outline_units_per_em(const gm_outline_t *outline) {
    return outline ? outline->outline.units_per_em : 0;
}

int gm_outline_move_to(gm_outline_t *outline, double x, double y) {
    return invoke<int>([&]() -> int {
        if (!outline || !finite_point(x, y))
            return set_error("invalid move_to argument", 0);
        glyphometry::Point start{glyphometry::Rational(x), glyphometry::Rational(y)};
        if (outline->open_contour && !gm_outline_close(outline))
            return 0;
        outline->start = std::move(start);
        outline->building.clear();
        outline->open_contour = true;
        return 1;
    });
}

int gm_outline_line_to(gm_outline_t *outline, double x, double y) {
    return invoke<int>([&]() -> int {
        if (!outline || !outline->open_contour || !finite_point(x, y))
            return set_error("invalid line_to argument or no open contour", 0);
        const glyphometry::Point next{glyphometry::Rational(x), glyphometry::Rational(y)};
        if (next != outline->current()) {
            outline->building.push_back({outline->current(), next});
        }
        return 1;
    });
}

int gm_outline_quad_to(gm_outline_t *outline, double cx, double cy, double x, double y) {
    return invoke<int>([&]() -> int {
        if (!outline || !outline->open_contour || !finite_point(cx, cy) || !finite_point(x, y))
            return set_error("invalid quad_to argument or no open contour", 0);
        const glyphometry::Point c{glyphometry::Rational(cx), glyphometry::Rational(cy)};
        const glyphometry::Point next{glyphometry::Rational(x), glyphometry::Rational(y)};
        outline->building.push_back({outline->current(), c, next});
        return 1;
    });
}

int gm_outline_cubic_to(gm_outline_t *outline, double c1x, double c1y, double c2x, double c2y, double x,
                        double y) {
    return invoke<int>([&]() -> int {
        if (!outline || !outline->open_contour || !finite_point(c1x, c1y) || !finite_point(c2x, c2y) ||
            !finite_point(x, y))
            return set_error("invalid cubic_to argument or no open contour", 0);
        const glyphometry::Point c1{glyphometry::Rational(c1x), glyphometry::Rational(c1y)};
        const glyphometry::Point c2{glyphometry::Rational(c2x), glyphometry::Rational(c2y)};
        const glyphometry::Point next{glyphometry::Rational(x), glyphometry::Rational(y)};
        outline->building.push_back({outline->current(), c1, c2, next});
        return 1;
    });
}

int gm_outline_close(gm_outline_t *outline) {
    return invoke<int>([&]() -> int {
        if (!outline || !outline->open_contour)
            return set_error("no open contour to close", 0);
        if (!outline->building.empty()) {
            auto &contours = outline->outline.contours;
            // Grow the destination first. A failed allocation leaves the open
            // path intact, so a caller can retry close without a duplicate edge.
            contours.emplace_back();
            try {
                if (outline->current() != outline->start)
                    outline->building.push_back({outline->current(), outline->start});
            } catch (...) {
                contours.pop_back();
                throw;
            }
            contours.back().swap(outline->building);
        }
        outline->open_contour = false;
        return 1;
    });
}

int gm_outline_visit(const gm_outline_t *outline, const gm_path_sink_t *sink, void *user_data) {
    return invoke<int>([&]() -> int {
        if (!outline || !sink)
            return set_error("null argument to gm_outline_visit", 0);
        for (const auto &c : outline->outline.contours) {
            if (c.empty())
                continue;
            if (sink->move_to)
                sink->move_to(finite_value(c.front().front().x), finite_value(c.front().front().y), user_data);
            for (const auto &s : c) {
                if (s.size() == 2 && sink->line_to) {
                    sink->line_to(finite_value(s[1].x), finite_value(s[1].y), user_data);
                } else if (s.size() == 3 && sink->quad_to) {
                    sink->quad_to(finite_value(s[1].x), finite_value(s[1].y), finite_value(s[2].x),
                                  finite_value(s[2].y), user_data);
                } else if (s.size() == 4 && sink->cubic_to) {
                    sink->cubic_to(finite_value(s[1].x), finite_value(s[1].y), finite_value(s[2].x),
                                   finite_value(s[2].y), finite_value(s[3].x), finite_value(s[3].y), user_data);
                }
            }
            if (sink->close_path)
                sink->close_path(user_data);
        }
        return 1;
    });
}

int gm_outline_bounds(const gm_outline_t *outline, double *xmin, double *ymin, double *xmax, double *ymax) {
    return invoke<int>([&]() -> int {
        if (!outline)
            return set_error("null outline", 0);
        const auto b = glyphometry::bounds(outline->outline);
        if (!b)
            return set_error("outline has no bounds", 0);
        const double x0 = outward(b->xmin, false), y0 = outward(b->ymin, false);
        const double x1 = outward(b->xmax, true), y1 = outward(b->ymax, true);
        if (xmin)
            *xmin = x0;
        if (ymin)
            *ymin = y0;
        if (xmax)
            *xmax = x1;
        if (ymax)
            *ymax = y1;
        return 1;
    });
}

int gm_outline_area(const gm_outline_t *outline, double *out_area) {
    return invoke<int>([&]() -> int {
        if (!outline || !out_area)
            return set_error("null argument to gm_outline_area", 0);
        const auto m = glyphometry::mass_properties(outline->outline);
        if (!m)
            return set_error("empty or unresolved fill", 0);
        *out_area = finite_value(m->area);
        return 1;
    });
}

int gm_area_level(const gm_outline_t *p00, const gm_outline_t *p10, const gm_outline_t *p01,
                  const gm_outline_t *p11, size_t contour, double level, unsigned bits, gm_area_level_t *out) {
    return invoke<int>([&]() {
        using namespace glyphometry;
        if (!out || !std::isfinite(level) || bits > 64)
            return set_error("invalid area level, refinement or output", 0);
        const auto surface = area_surface(p00, p10, p01, p11, contour);
        const auto hit = surface.locate(Rational(level), bits);
        gm_area_level_t answer{};
        switch (hit.relation) {
        case AreaRelation::below: answer.relation = GM_AREA_BELOW; break;
        case AreaRelation::touches_from_below: answer.relation = GM_AREA_TOUCHES_FROM_BELOW; break;
        case AreaRelation::equal: answer.relation = GM_AREA_EQUAL; break;
        case AreaRelation::crosses: answer.relation = GM_AREA_CROSSES; break;
        case AreaRelation::touches_from_above: answer.relation = GM_AREA_TOUCHES_FROM_ABOVE; break;
        case AreaRelation::above: answer.relation = GM_AREA_ABOVE; break;
        }
        if (hit.location) {
            answer.attained = 1;
            answer.u = interval(hit.location->u);
            answer.v = interval(hit.location->v);
        }
        *out = answer;
        return 1;
    });
}

int gm_area_extrema(const gm_outline_t *p00, const gm_outline_t *p10, const gm_outline_t *p01,
                    const gm_outline_t *p11, size_t contour, unsigned bits, gm_area_extrema_t *out) {
    return invoke<int>([&] {
        if (!out || bits > 64)
            return set_error("invalid area refinement or output", 0);
        const auto range = area_surface(p00, p10, p01, p11, contour).extrema(bits);
        *out = {interval(range.minimum), interval(range.maximum)};
        return 1;
    });
}

int gm_audit_joins(const gm_outline_t *p00, const gm_outline_t *p10, const gm_outline_t *p01,
                   const gm_outline_t *p11, double max_tangent, unsigned bits, gm_join_summary_t *out,
                   gm_join_finding_t *findings, size_t capacity) {
    return invoke<int>([&] {
        using namespace glyphometry;
        if (!out || (!findings && capacity) || !std::isfinite(max_tangent) || max_tangent < 0 || bits > 64)
            return set_error("invalid join threshold, refinement or output", 0);
        const auto result = audit_joins(design_cell(p00, p10, p01, p11), {Rational(max_tangent), bits});
        if (!result.audit)
            return set_error("incompatible join masters or work limit reached", 0);
        const auto &audit = *result.audit;
        if (findings) {
            if (capacity < audit.findings.size())
                return set_error("too few slots for join findings", 0);
            // Outward rounding can fail. Finish all conversions before
            // touching the caller's buffer.
            std::vector<gm_join_finding_t> staged;
            staged.reserve(audit.findings.size());
            for (const auto &issue : audit.findings)
                staged.push_back({issue.contour, issue.segment, join_fault(issue.fault),
                                  interval(issue.location.u), interval(issue.location.v),
                                  issue.peak_tangent ? interval(*issue.peak_tangent) : gm_interval_t{}});
            std::copy(staged.begin(), staged.end(), findings);
        }
        *out = {audit.stationary_corners, audit.outside_corners, audit.within, audit.findings.size()};
        return 1;
    });
}

int gm_outline_perimeter(const gm_outline_t *outline, double tolerance, double *out_lower, double *out_upper) {
    return invoke<int>([&]() -> int {
        if (!outline)
            return set_error("null outline", 0);
        const auto l =
            glyphometry::arc_length(outline->outline, positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        write_interval(l, out_lower, out_upper);
        return 1;
    });
}

gm_outline_t *gm_outline_transform(const gm_outline_t *outline, double xx, double xy, double yx, double yy,
                                   double dx, double dy) {
    return invoke<gm_outline_t *>([&]() -> gm_outline_t * {
        if (!outline || !finite_point(xx, xy) || !finite_point(yx, yy) || !finite_point(dx, dy))
            return set_error<gm_outline_t *>("invalid transform argument", nullptr);
        const glyphometry::Affine a{glyphometry::Rational(xx), glyphometry::Rational(xy),
                                    glyphometry::Rational(yx), glyphometry::Rational(yy),
                                    glyphometry::Rational(dx), glyphometry::Rational(dy)};
        return new gm_outline(glyphometry::transformed(outline->outline, a));
    });
}

gm_outline_t *gm_outline_with_direction(const gm_outline_t *outline, gm_direction_t direction) {
    return invoke<gm_outline_t *>([&]() -> gm_outline_t * {
        if (!outline)
            return set_error<gm_outline_t *>("null outline", nullptr);
        auto r = glyphometry::with_direction(outline->outline, to_dir(direction));
        if (!r)
            return set_error<gm_outline_t *>("outline operation could not be completed", nullptr);
        return new gm_outline(std::move(*r));
    });
}

gm_outline_t *gm_outline_remove_overlaps(const gm_outline_t *outline, gm_direction_t direction, double tolerance) {
    return invoke<gm_outline_t *>([&]() -> gm_outline_t * {
        if (!outline)
            return set_error<gm_outline_t *>("null outline", nullptr);
        auto r = glyphometry::remove_overlaps(outline->outline, to_dir(direction),
                                              positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        if (!r)
            return set_error<gm_outline_t *>("outline operation could not be completed", nullptr);
        return new gm_outline(std::move(*r));
    });
}

gm_outline_t *gm_outline_combine(const gm_outline_t *a, const gm_outline_t *b, gm_boolean_op_t op,
                                 gm_direction_t direction, double tolerance) {
    return invoke<gm_outline_t *>([&]() -> gm_outline_t * {
        if (!a || !b)
            return set_error<gm_outline_t *>("null outline", nullptr);
        auto r = glyphometry::combine(a->outline, b->outline, to_op(op), to_dir(direction),
                                      positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        if (!r)
            return set_error<gm_outline_t *>("outline operation could not be completed", nullptr);
        return new gm_outline(std::move(*r));
    });
}

gm_outline_t *gm_outline_offset(const gm_outline_t *outline, double distance, gm_offset_join_t join,
                                gm_direction_t direction, double tolerance, double miter_limit) {
    return invoke<gm_outline_t *>([&]() -> gm_outline_t * {
        if (!outline || !std::isfinite(distance))
            return set_error<gm_outline_t *>("invalid offset argument", nullptr);
        const glyphometry::Rational ml = (!std::isfinite(miter_limit) || miter_limit < 1.0)
                                             ? glyphometry::Rational(4)
                                             : glyphometry::Rational(miter_limit);
        auto r = glyphometry::offset_outline(outline->outline, glyphometry::Rational(distance), to_join(join),
                                             to_dir(direction),
                                             positive_tol(tolerance, glyphometry::Rational(1, 64)), ml);
        if (!r)
            return set_error<gm_outline_t *>("outline operation could not be completed", nullptr);
        return new gm_outline(std::move(*r));
    });
}

gm_outline_t *gm_outline_to_quadratics(const gm_outline_t *outline, double tolerance, int preserve_tangents) {
    return invoke<gm_outline_t *>([&]() -> gm_outline_t * {
        if (!outline)
            return set_error<gm_outline_t *>("null outline", nullptr);
        const auto tol = positive_tol(tolerance, glyphometry::Rational(1, 2));
        auto r = preserve_tangents ? glyphometry::to_smooth_quadratics(outline->outline, tol)
                                   : glyphometry::to_quadratics(outline->outline, tol);
        if (!r)
            return set_error<gm_outline_t *>("outline operation could not be completed", nullptr);
        return new gm_outline(std::move(*r));
    });
}

int gm_outline_shape_key(const gm_outline_t *outline, gm_shape_key_t *out) {
    return invoke<int>([&]() {
        if (!outline || outline->open_contour || !out)
            return set_error("expected a closed outline and an output", 0);
        const auto result = glyphometry::shape_key(outline->outline);
        if (!result.key || result.key->sha256.size() != 64)
            return set_error("shape key unavailable", 0);
        gm_shape_key_t value{};
        std::copy(result.key->sha256.begin(), result.key->sha256.end(), value.sha256);
        value.primitives = result.key->primitives;
        value.symmetries = result.key->symmetries;
        *out = value;
        return 1;
    });
}

int gm_match_shapes(const gm_outline_t *left, const gm_outline_t *right, gm_shape_match_t *out) {
    return invoke<int>([&]() {
        if (!left || !right || left->open_contour || right->open_contour || !out)
            return set_error("expected two closed outlines and an output", 0);
        const auto result = glyphometry::match_shapes(left->outline, right->outline);
        if (result.status != glyphometry::ShapeStatus::complete)
            return set_error("shape comparison unresolved", 0);
        gm_shape_match_t match{};
        if (!result.matches.empty()) {
            const auto &m = result.matches.front().transform;
            auto bounds = [](const glyphometry::Rational &v) {
                return gm_interval_t{outward(v, false), outward(v, true)};
            };
            match = {result.matches.size(), bounds(m.xx), bounds(m.xy), bounds(m.yx),
                     bounds(m.yy), bounds(m.dx), bounds(m.dy)};
        }
        *out = match;
        return 1;
    });
}

int gm_sweep_clearance(const gm_outline_t *left_start, const gm_outline_t *left_end,
                       const gm_outline_t *right_start, const gm_outline_t *right_end,
                       double tolerance, gm_sweep_result_t *out) {
    return invoke<int>([&]() {
        using namespace glyphometry;
        if (!out || !std::isfinite(tolerance) || tolerance < 0)
            return set_error("expected an output and a nonnegative finite tolerance", 0);
        for (const auto *outline : {left_start, left_end, right_start, right_end})
            if (!outline || outline->open_contour)
                return set_error("expected four closed outlines", 0);

        const auto result = sweep_clearance({left_start->outline, left_end->outline},
                                            {right_start->outline, right_end->outline},
                                            {Rational(tolerance)});
        if (!result.certificate)
            return set_error("invalid masters or sweep limit reached", 0);
        const auto &proof = *result.certificate;
        const auto distance = proof.distance(64);
        const auto &axis = proof.witness.axis;
        *out = {{outward(distance.lower, false), outward(distance.upper, true)},
                {outward(proof.distance2.lower, false), outward(proof.distance2.upper, true)},
                {outward(axis, false), outward(axis, true)}, result.target_met};
        return 1;
    });
}

int gm_first_contact(const gm_outline_t *left_start, const gm_outline_t *left_end,
                     const gm_outline_t *right_start, const gm_outline_t *right_end,
                     double clearance, double axis_tolerance, gm_contact_result_t *out) {
    return invoke<int>([&]() {
        using namespace glyphometry;
        if (!out || !std::isfinite(clearance) || clearance < 0 || !std::isfinite(axis_tolerance) ||
            axis_tolerance < 0 || axis_tolerance > 1)
            return set_error("invalid clearance, axis tolerance or output", 0);
        for (const auto *outline : {left_start, left_end, right_start, right_end})
            if (!outline || outline->open_contour)
                return set_error("expected four closed outlines", 0);

        const auto result = first_contact({left_start->outline, left_end->outline},
                                          {right_start->outline, right_end->outline},
                                          Rational(clearance), {Rational(axis_tolerance)});
        if (!result.certificate)
            return set_error("invalid masters or contact limit reached", 0);
        const auto &proof = *result.certificate;
        gm_contact_result_t value{};
        value.target_met = result.target_met;
        value.safe_before = outward(proof.safe_before, false);
        if (const auto time = proof.first_axis()) {
            value.decision = GM_CONTACT_WITHIN;
            value.first_axis = {value.safe_before, outward(time->upper, true)};
        } else {
            value.decision = proof.decision == SweepDecision::clear ? GM_CONTACT_CLEAR : GM_CONTACT_UNDECIDED;
        }
        *out = value;
        return 1;
    });
}

int gm_compare_ink(const gm_outline_t *a, const gm_outline_t *b, const gm_ink_window_t *window,
                   double max_area_width, gm_ink_result_t *out) {
    return invoke<int>([&]() {
        using namespace glyphometry;
        if (!a || !b || !out || a->open_contour || b->open_contour)
            return set_error("expected two closed outlines and an output", 0);
        if (!std::isfinite(max_area_width) || max_area_width < 0)
            return set_error("invalid area tolerance", 0);
        InkOptions options;
        options.max_area_width = Rational(max_area_width);
        if (window) {
            const auto &[x, y, r, t] = *window;
            if (!finite_point(x, y) || !finite_point(r, t) || x >= r || y >= t)
                return set_error("invalid ink window", 0);
            options.window = InkWindow{Rational(x), Rational(y), Rational(r), Rational(t)};
        }
        const auto result = compare_ink(a->outline, b->outline, options);
        if (!result.certificate)
            return set_error(result.status == InkStatus::limit ? "ink query limit" : "invalid ink query", 0);
        const auto &proof = *result.certificate;
        const gm_ink_result_t values{
            interval(proof.area(RegionOp::left)), interval(proof.area(RegionOp::right)),
            interval(proof.area(RegionOp::intersection)), interval(proof.area(RegionOp::set_union)),
            interval(proof.area(RegionOp::added)), interval(proof.area(RegionOp::removed)),
            interval(proof.area(RegionOp::symmetric_difference)), interval(proof.iou()), interval(proof.dice()),
            result.target_met ? 1 : 0};
        *out = values;
        return 1;
    });
}

int gm_curve_distance(const gm_outline_t *a, const gm_outline_t *b, double tolerance, double *out_lower,
                      double *out_upper) {
    return invoke<int>([&]() -> int {
        if (!a || !b)
            return set_error("null outline", 0);
        const auto d = glyphometry::curve_distance(a->outline, b->outline,
                                                   positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        if (!d)
            return set_error("distance is undefined for these outlines", 0);
        write_interval(*d, out_lower, out_upper);
        return 1;
    });
}

int gm_fill_distance(const gm_outline_t *a, const gm_outline_t *b, double tolerance, double *out_lower,
                     double *out_upper, int *out_overlapping) {
    return invoke<int>([&]() -> int {
        if (!a || !b)
            return set_error("null outline", 0);
        const auto d = glyphometry::fill_distance(a->outline, b->outline,
                                                  positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        if (!d)
            return set_error("distance is undefined for these outlines", 0);
        write_interval(*d, out_lower, out_upper);
        if (out_overlapping)
            *out_overlapping = d->overlapping ? 1 : 0;
        return 1;
    });
}

int gm_horizontal_distance(const gm_outline_t *left, const gm_outline_t *right, double tolerance,
                           double *out_lower, double *out_upper, double *out_y) {
    return invoke<int>([&]() -> int {
        if (!left || !right)
            return set_error("null outline", 0);
        const auto d = glyphometry::horizontal_distance(left->outline, right->outline,
                                                        positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        if (!d)
            return set_error("distance is undefined for these outlines", 0);
        const double y = finite_value(d->y);
        write_interval(*d, out_lower, out_upper);
        if (out_y)
            *out_y = y;
        return 1;
    });
}

int gm_hausdorff_distance(const gm_outline_t *a, const gm_outline_t *b, double tolerance, double *out_lower,
                          double *out_upper) {
    return invoke<int>([&]() -> int {
        if (!a || !b)
            return set_error("null outline", 0);
        const auto d = glyphometry::hausdorff_distance(a->outline, b->outline,
                                                       positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        if (!d)
            return set_error("distance is undefined for these outlines", 0);
        write_interval(*d, out_lower, out_upper);
        return 1;
    });
}

gm_fast_outline_t *gm_fast_outline_new(const gm_outline_t *outline) {
    return invoke<gm_fast_outline_t *>([&]() -> gm_fast_outline_t * {
        if (!outline)
            return set_error<gm_fast_outline_t *>("null outline", nullptr);
        return new gm_fast_outline(outline->outline);
    });
}

void gm_fast_outline_free(gm_fast_outline_t *fast) {
    delete fast;
}

int gm_fast_contains(const gm_fast_outline_t *fast, double x, double y) {
    return invoke<int>([&]() -> int {
        if (!fast || !finite_point(x, y))
            return set_error("invalid containment query", 0);
        return fast->fast.contains(x, y) ? 1 : 0;
    });
}

int gm_fast_nearest(const gm_fast_outline_t *fast, double x, double y, double *out_dist, double *out_x,
                    double *out_y) {
    return invoke<int>([&]() -> int {
        if (!fast || !finite_point(x, y))
            return set_error("invalid nearest point query", 0);
        const auto n = fast->fast.nearest(x, y);
        if (!n)
            return set_error("nearest point unavailable", 0);
        if (out_dist)
            *out_dist = n->distance;
        if (out_x)
            *out_x = n->point.x;
        if (out_y)
            *out_y = n->point.y;
        return 1;
    });
}

int gm_fast_signed_distance(const gm_fast_outline_t *fast, double x, double y, double *out_sd) {
    return invoke<int>([&]() -> int {
        if (!fast || !out_sd || !finite_point(x, y))
            return set_error("invalid argument to gm_fast_signed_distance", 0);
        const auto sd = fast->fast.signed_distance(x, y);
        if (!sd)
            return set_error("signed distance unavailable", 0);
        *out_sd = *sd;
        return 1;
    });
}

int gm_fast_render_sdf(const gm_fast_outline_t *fast, double xmin, double ymin, double xmax, double ymax,
                       int width, int height, float *out_pixels) {
    return gm_fast_render_sdf_into(fast, xmin, ymin, xmax, ymax, width, height, out_pixels,
                                   std::numeric_limits<size_t>::max());
}

int gm_fast_render_sdf_into(const gm_fast_outline_t *fast, double xmin, double ymin, double xmax, double ymax,
                            int width, int height, float *out_pixels, size_t capacity) {
    return invoke<int>([&]() -> int {
        if (!fast || !out_pixels || width <= 0 || height <= 0)
            return set_error("invalid SDF render arguments", 0);
        if (static_cast<size_t>(width) > capacity / static_cast<size_t>(height))
            return set_error("SDF output buffer too small", 0);
        const auto pixels = fast->fast.render_sdf(xmin, ymin, xmax, ymax, width, height);
        if (pixels.empty())
            return set_error("invalid SDF render arguments or empty outline", 0);
        std::copy(pixels.begin(), pixels.end(), out_pixels);
        return 1;
    });
}

} // extern "C"
