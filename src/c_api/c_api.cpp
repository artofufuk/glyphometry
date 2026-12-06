#include <glyphometry/c_api.h>
#include <glyphometry/fast_math.hpp>
#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>

#include <cmath>
#include <exception>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <utility>

struct gm_font {
    glyphometry::Font font;
    explicit gm_font(glyphometry::Font f) : font(std::move(f)) {}
};

struct gm_outline {
    glyphometry::Outline outline;
    bool open_contour = false;
    glyphometry::Point start{};
    glyphometry::Point current{};
    glyphometry::Contour building;

    explicit gm_outline(glyphometry::Outline o) : outline(std::move(o)) {}
};

struct gm_fast_outline {
    glyphometry::FastOutline fast;
    explicit gm_fast_outline(glyphometry::Outline o) : fast(std::move(o)) {}
};

namespace {

thread_local std::string g_last_error;

void clear_error() { g_last_error.clear(); }

template <class T> T set_error(const char *msg, T fallback) {
    g_last_error = msg ? msg : "unknown error";
    return fallback;
}

template <class T> T catch_error(const std::exception &e, T fallback) {
    g_last_error = e.what();
    return fallback;
}

bool finite_point(double x, double y) { return std::isfinite(x) && std::isfinite(y); }

glyphometry::Rational positive_tol(double tol, glyphometry::Rational fallback) {
    if (!std::isfinite(tol) || tol <= 0.0)
        return fallback;
    return glyphometry::Rational(tol);
}

glyphometry::Direction to_dir(gm_direction_t d) {
    return d == GM_DIRECTION_POSTSCRIPT ? glyphometry::Direction::postscript : glyphometry::Direction::truetype;
}

glyphometry::BooleanOp to_op(gm_boolean_op_t op) {
    switch (op) {
    case GM_BOOL_UNITE: return glyphometry::BooleanOp::unite;
    case GM_BOOL_INTERSECT: return glyphometry::BooleanOp::intersect;
    case GM_BOOL_SUBTRACT: return glyphometry::BooleanOp::subtract;
    case GM_BOOL_EXCLUSIVE: return glyphometry::BooleanOp::exclusive;
    }
    return glyphometry::BooleanOp::unite;
}

glyphometry::OffsetJoin to_join(gm_offset_join_t j) {
    switch (j) {
    case GM_JOIN_ROUND: return glyphometry::OffsetJoin::round;
    case GM_JOIN_MITER: return glyphometry::OffsetJoin::miter;
    case GM_JOIN_BEVEL: return glyphometry::OffsetJoin::bevel;
    }
    return glyphometry::OffsetJoin::round;
}

} // namespace

extern "C" {

const char *gm_last_error(void) { return g_last_error.c_str(); }

gm_font_t *gm_font_open(const char *path) {
    clear_error();
    if (!path)
        return set_error<gm_font_t *>("null font path", nullptr);
    try {
        return new gm_font(glyphometry::Font{std::filesystem::path(path)});
    } catch (const std::exception &e) {
        return catch_error<gm_font_t *>(e, nullptr);
    }
}

gm_font_t *gm_font_open_bytes(const uint8_t *data, size_t size) {
    clear_error();
    if (!data || size == 0)
        return set_error<gm_font_t *>("empty font buffer", nullptr);
    try {
        return new gm_font(glyphometry::Font{std::span<const std::uint8_t>(data, size)});
    } catch (const std::exception &e) {
        return catch_error<gm_font_t *>(e, nullptr);
    }
}

void gm_font_free(gm_font_t *font) { delete font; }

unsigned gm_font_units_per_em(const gm_font_t *font) { return font ? font->font.units_per_em() : 0; }

size_t gm_font_glyph_count(const gm_font_t *font) { return font ? font->font.glyph_count() : 0; }

int gm_font_lookup(const gm_font_t *font, uint32_t codepoint, uint32_t *out_gid) {
    clear_error();
    if (!font || !out_gid)
        return set_error("null argument to gm_font_lookup", 0);
    const auto &maps = font->font.mappings();
    const auto it = maps.find(glyphometry::Mapping{codepoint});
    if (it == maps.end())
        return 0;
    *out_gid = static_cast<uint32_t>(it->second);
    return 1;
}

gm_outline_t *gm_font_outline(const gm_font_t *font, uint32_t gid) {
    clear_error();
    if (!font)
        return set_error<gm_outline_t *>("null font", nullptr);
    try {
        return new gm_outline(font->font.outline(static_cast<glyphometry::GlyphId>(gid)));
    } catch (const std::exception &e) {
        return catch_error<gm_outline_t *>(e, nullptr);
    }
}

gm_outline_t *gm_outline_new(unsigned units_per_em) {
    clear_error();
    glyphometry::Outline o;
    o.units_per_em = units_per_em ? units_per_em : 1000;
    return new gm_outline(std::move(o));
}

gm_outline_t *gm_outline_clone(const gm_outline_t *outline) {
    clear_error();
    if (!outline)
        return set_error<gm_outline_t *>("null outline", nullptr);
    return new gm_outline(outline->outline);
}

void gm_outline_free(gm_outline_t *outline) { delete outline; }

size_t gm_outline_contour_count(const gm_outline_t *outline) {
    return outline ? outline->outline.contours.size() : 0;
}

unsigned gm_outline_units_per_em(const gm_outline_t *outline) {
    return outline ? outline->outline.units_per_em : 0;
}

int gm_outline_move_to(gm_outline_t *outline, double x, double y) {
    clear_error();
    if (!outline || !finite_point(x, y))
        return set_error("invalid move_to argument", 0);
    if (outline->open_contour)
        gm_outline_close(outline);
    outline->start = {glyphometry::Rational(x), glyphometry::Rational(y)};
    outline->current = outline->start;
    outline->building.clear();
    outline->open_contour = true;
    return 1;
}

int gm_outline_line_to(gm_outline_t *outline, double x, double y) {
    clear_error();
    if (!outline || !outline->open_contour || !finite_point(x, y))
        return set_error("invalid line_to argument or no open contour", 0);
    const glyphometry::Point next{glyphometry::Rational(x), glyphometry::Rational(y)};
    if (next != outline->current) {
        outline->building.push_back({outline->current, next});
        outline->current = next;
    }
    return 1;
}

int gm_outline_quad_to(gm_outline_t *outline, double cx, double cy, double x, double y) {
    clear_error();
    if (!outline || !outline->open_contour || !finite_point(cx, cy) || !finite_point(x, y))
        return set_error("invalid quad_to argument or no open contour", 0);
    const glyphometry::Point c{glyphometry::Rational(cx), glyphometry::Rational(cy)};
    const glyphometry::Point next{glyphometry::Rational(x), glyphometry::Rational(y)};
    outline->building.push_back({outline->current, c, next});
    outline->current = next;
    return 1;
}

int gm_outline_cubic_to(gm_outline_t *outline, double c1x, double c1y, double c2x, double c2y, double x, double y) {
    clear_error();
    if (!outline || !outline->open_contour || !finite_point(c1x, c1y) || !finite_point(c2x, c2y) || !finite_point(x, y))
        return set_error("invalid cubic_to argument or no open contour", 0);
    const glyphometry::Point c1{glyphometry::Rational(c1x), glyphometry::Rational(c1y)};
    const glyphometry::Point c2{glyphometry::Rational(c2x), glyphometry::Rational(c2y)};
    const glyphometry::Point next{glyphometry::Rational(x), glyphometry::Rational(y)};
    outline->building.push_back({outline->current, c1, c2, next});
    outline->current = next;
    return 1;
}

int gm_outline_close(gm_outline_t *outline) {
    clear_error();
    if (!outline || !outline->open_contour)
        return set_error("no open contour to close", 0);
    if (outline->current != outline->start)
        outline->building.push_back({outline->current, outline->start});
    if (!outline->building.empty())
        outline->outline.contours.push_back(std::move(outline->building));
    outline->building.clear();
    outline->open_contour = false;
    return 1;
}

int gm_outline_visit(const gm_outline_t *outline, const gm_path_sink_t *sink, void *user_data) {
    clear_error();
    if (!outline || !sink)
        return set_error("null argument to gm_outline_visit", 0);
    for (const auto &c : outline->outline.contours) {
        if (c.empty())
            continue;
        if (sink->move_to)
            sink->move_to(c.front().front().x.convert_to<double>(), c.front().front().y.convert_to<double>(), user_data);
        for (const auto &s : c) {
            if (s.size() == 2 && sink->line_to) {
                sink->line_to(s[1].x.convert_to<double>(), s[1].y.convert_to<double>(), user_data);
            } else if (s.size() == 3 && sink->quad_to) {
                sink->quad_to(s[1].x.convert_to<double>(), s[1].y.convert_to<double>(),
                              s[2].x.convert_to<double>(), s[2].y.convert_to<double>(), user_data);
            } else if (s.size() == 4 && sink->cubic_to) {
                sink->cubic_to(s[1].x.convert_to<double>(), s[1].y.convert_to<double>(),
                               s[2].x.convert_to<double>(), s[2].y.convert_to<double>(),
                               s[3].x.convert_to<double>(), s[3].y.convert_to<double>(), user_data);
            }
        }
        if (sink->close_path)
            sink->close_path(user_data);
    }
    return 1;
}

int gm_outline_bounds(const gm_outline_t *outline, double *xmin, double *ymin, double *xmax, double *ymax) {
    clear_error();
    if (!outline)
        return set_error("null outline", 0);
    try {
        const auto b = glyphometry::bounds(outline->outline);
        if (!b)
            return 0;
        if (xmin) *xmin = b->xmin.convert_to<double>();
        if (ymin) *ymin = b->ymin.convert_to<double>();
        if (xmax) *xmax = b->xmax.convert_to<double>();
        if (ymax) *ymax = b->ymax.convert_to<double>();
        return 1;
    } catch (const std::exception &e) {
        return catch_error(e, 0);
    }
}

int gm_outline_area(const gm_outline_t *outline, double *out_area) {
    clear_error();
    if (!outline || !out_area)
        return set_error("null argument to gm_outline_area", 0);
    try {
        const auto m = glyphometry::mass_properties(outline->outline);
        if (!m)
            return 0;
        *out_area = m->area.convert_to<double>();
        return 1;
    } catch (const std::exception &e) {
        return catch_error(e, 0);
    }
}

int gm_outline_perimeter(const gm_outline_t *outline, double tolerance, double *out_lower, double *out_upper) {
    clear_error();
    if (!outline)
        return set_error("null outline", 0);
    try {
        const auto l = glyphometry::arc_length(outline->outline, positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        if (out_lower) *out_lower = l.lower.convert_to<double>();
        if (out_upper) *out_upper = l.upper.convert_to<double>();
        return 1;
    } catch (const std::exception &e) {
        return catch_error(e, 0);
    }
}

gm_outline_t *gm_outline_transform(const gm_outline_t *outline, double xx, double xy, double yx, double yy,
                                   double dx, double dy) {
    clear_error();
    if (!outline || !finite_point(xx, xy) || !finite_point(yx, yy) || !finite_point(dx, dy))
        return set_error<gm_outline_t *>("invalid transform argument", nullptr);
    try {
        const glyphometry::Affine a{glyphometry::Rational(xx), glyphometry::Rational(xy),
                                    glyphometry::Rational(yx), glyphometry::Rational(yy),
                                    glyphometry::Rational(dx), glyphometry::Rational(dy)};
        return new gm_outline(glyphometry::transformed(outline->outline, a));
    } catch (const std::exception &e) {
        return catch_error<gm_outline_t *>(e, nullptr);
    }
}

gm_outline_t *gm_outline_with_direction(const gm_outline_t *outline, gm_direction_t direction) {
    clear_error();
    if (!outline)
        return set_error<gm_outline_t *>("null outline", nullptr);
    try {
        auto r = glyphometry::with_direction(outline->outline, to_dir(direction));
        return r ? new gm_outline(std::move(*r)) : nullptr;
    } catch (const std::exception &e) {
        return catch_error<gm_outline_t *>(e, nullptr);
    }
}

gm_outline_t *gm_outline_remove_overlaps(const gm_outline_t *outline, gm_direction_t direction, double tolerance) {
    clear_error();
    if (!outline)
        return set_error<gm_outline_t *>("null outline", nullptr);
    try {
        auto r = glyphometry::remove_overlaps(outline->outline, to_dir(direction),
                                              positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        return r ? new gm_outline(std::move(*r)) : nullptr;
    } catch (const std::exception &e) {
        return catch_error<gm_outline_t *>(e, nullptr);
    }
}

gm_outline_t *gm_outline_combine(const gm_outline_t *a, const gm_outline_t *b, gm_boolean_op_t op,
                                 gm_direction_t direction, double tolerance) {
    clear_error();
    if (!a || !b)
        return set_error<gm_outline_t *>("null outline", nullptr);
    try {
        auto r = glyphometry::combine(a->outline, b->outline, to_op(op), to_dir(direction),
                                      positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        return r ? new gm_outline(std::move(*r)) : nullptr;
    } catch (const std::exception &e) {
        return catch_error<gm_outline_t *>(e, nullptr);
    }
}

gm_outline_t *gm_outline_offset(const gm_outline_t *outline, double distance, gm_offset_join_t join,
                                gm_direction_t direction, double tolerance, double miter_limit) {
    clear_error();
    if (!outline || !std::isfinite(distance))
        return set_error<gm_outline_t *>("invalid offset argument", nullptr);
    try {
        const glyphometry::Rational ml = (!std::isfinite(miter_limit) || miter_limit < 1.0)
                                             ? glyphometry::Rational(4)
                                             : glyphometry::Rational(miter_limit);
        auto r = glyphometry::offset_outline(outline->outline, glyphometry::Rational(distance), to_join(join),
                                             to_dir(direction), positive_tol(tolerance, glyphometry::Rational(1, 64)),
                                             ml);
        return r ? new gm_outline(std::move(*r)) : nullptr;
    } catch (const std::exception &e) {
        return catch_error<gm_outline_t *>(e, nullptr);
    }
}

gm_outline_t *gm_outline_to_quadratics(const gm_outline_t *outline, double tolerance, int preserve_tangents) {
    clear_error();
    if (!outline)
        return set_error<gm_outline_t *>("null outline", nullptr);
    try {
        const auto tol = positive_tol(tolerance, glyphometry::Rational(1, 2));
        auto r = preserve_tangents ? glyphometry::to_smooth_quadratics(outline->outline, tol)
                                   : glyphometry::to_quadratics(outline->outline, tol);
        return r ? new gm_outline(std::move(*r)) : nullptr;
    } catch (const std::exception &e) {
        return catch_error<gm_outline_t *>(e, nullptr);
    }
}

int gm_curve_distance(const gm_outline_t *a, const gm_outline_t *b, double tolerance,
                      double *out_lower, double *out_upper) {
    clear_error();
    if (!a || !b)
        return set_error("null outline", 0);
    try {
        const auto d = glyphometry::curve_distance(a->outline, b->outline,
                                                   positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        if (!d)
            return 0;
        if (out_lower) *out_lower = d->lower.convert_to<double>();
        if (out_upper) *out_upper = d->upper.convert_to<double>();
        return 1;
    } catch (const std::exception &e) {
        return catch_error(e, 0);
    }
}

int gm_fill_distance(const gm_outline_t *a, const gm_outline_t *b, double tolerance,
                     double *out_lower, double *out_upper, int *out_overlapping) {
    clear_error();
    if (!a || !b)
        return set_error("null outline", 0);
    try {
        const auto d = glyphometry::fill_distance(a->outline, b->outline,
                                                  positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        if (!d)
            return 0;
        if (out_lower) *out_lower = d->lower.convert_to<double>();
        if (out_upper) *out_upper = d->upper.convert_to<double>();
        if (out_overlapping) *out_overlapping = d->overlapping ? 1 : 0;
        return 1;
    } catch (const std::exception &e) {
        return catch_error(e, 0);
    }
}

int gm_horizontal_distance(const gm_outline_t *left, const gm_outline_t *right, double tolerance,
                           double *out_lower, double *out_upper, double *out_y) {
    clear_error();
    if (!left || !right)
        return set_error("null outline", 0);
    try {
        const auto d = glyphometry::horizontal_distance(left->outline, right->outline,
                                                        positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        if (!d)
            return 0;
        if (out_lower) *out_lower = d->lower.convert_to<double>();
        if (out_upper) *out_upper = d->upper.convert_to<double>();
        if (out_y) *out_y = d->y.convert_to<double>();
        return 1;
    } catch (const std::exception &e) {
        return catch_error(e, 0);
    }
}

int gm_hausdorff_distance(const gm_outline_t *a, const gm_outline_t *b, double tolerance,
                          double *out_lower, double *out_upper) {
    clear_error();
    if (!a || !b)
        return set_error("null outline", 0);
    try {
        const auto d = glyphometry::hausdorff_distance(a->outline, b->outline,
                                                       positive_tol(tolerance, glyphometry::Rational(1, 1024)));
        if (!d)
            return 0;
        if (out_lower) *out_lower = d->lower.convert_to<double>();
        if (out_upper) *out_upper = d->upper.convert_to<double>();
        return 1;
    } catch (const std::exception &e) {
        return catch_error(e, 0);
    }
}

gm_fast_outline_t *gm_fast_outline_new(const gm_outline_t *outline) {
    clear_error();
    if (!outline)
        return set_error<gm_fast_outline_t *>("null outline", nullptr);
    try {
        return new gm_fast_outline(outline->outline);
    } catch (const std::exception &e) {
        return catch_error<gm_fast_outline_t *>(e, nullptr);
    }
}

void gm_fast_outline_free(gm_fast_outline_t *fast) { delete fast; }

int gm_fast_contains(const gm_fast_outline_t *fast, double x, double y) {
    return fast && fast->fast.contains(x, y) ? 1 : 0;
}

int gm_fast_nearest(const gm_fast_outline_t *fast, double x, double y,
                    double *out_dist, double *out_x, double *out_y) {
    clear_error();
    if (!fast)
        return set_error("null fast outline", 0);
    const auto n = fast->fast.nearest(x, y);
    if (!n)
        return 0;
    if (out_dist) *out_dist = n->distance;
    if (out_x) *out_x = n->point.x;
    if (out_y) *out_y = n->point.y;
    return 1;
}

int gm_fast_signed_distance(const gm_fast_outline_t *fast, double x, double y, double *out_sd) {
    clear_error();
    if (!fast || !out_sd)
        return set_error("null argument to gm_fast_signed_distance", 0);
    const auto sd = fast->fast.signed_distance(x, y);
    if (!sd)
        return 0;
    *out_sd = *sd;
    return 1;
}

int gm_fast_render_sdf(const gm_fast_outline_t *fast, double xmin, double ymin, double xmax, double ymax,
                       int width, int height, float *out_pixels) {
    clear_error();
    if (!fast || !out_pixels || width <= 0 || height <= 0 ||
        !finite_point(xmin, ymin) || !finite_point(xmax, ymax) || xmax <= xmin || ymax <= ymin)
        return set_error("invalid SDF render arguments", 0);
    const double dx = (xmax - xmin) / static_cast<double>(width);
    const double dy = (ymax - ymin) / static_cast<double>(height);
    for (int row = 0; row < height; ++row) {
        const double y = ymax - (static_cast<double>(row) + 0.5) * dy;
        for (int col = 0; col < width; ++col) {
            const double x = xmin + (static_cast<double>(col) + 0.5) * dx;
            const auto sd = fast->fast.signed_distance(x, y);
            if (!sd)
                return set_error("empty outline in gm_fast_render_sdf", 0);
            out_pixels[static_cast<std::size_t>(row) * static_cast<std::size_t>(width) +
                       static_cast<std::size_t>(col)] = static_cast<float>(*sd);
        }
    }
    return 1;
}

} // extern "C"
