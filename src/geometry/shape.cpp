#include <glyphometry/shape.hpp>
#include <glyphometry/glyph_math.hpp>
#include <glyphometry/verifier.hpp>
#include "comparison_budget.hpp"

#include <algorithm>
#include <set>
#include <tuple>
#include <utility>

namespace glyphometry {
namespace {
using detail::ComparisonBudget;
using Paths = std::vector<Contour>;

Point subtract(const Point &a, const Point &b) {
    return {a.x - b.x, a.y - b.y};
}
Rational cross(const Point &a, const Point &b) {
    return a.x * b.y - a.y * b.x;
}

Segment reduce(const Segment &s) {
    if (s.size() == 2)
        return s;
    Point middle = s[1];
    if (s.size() == 4) {
        const Rational x = 3 * s[1].x - s[0].x, y = 3 * s[1].y - s[0].y;
        if (x != 3 * s[2].x - s[3].x || y != 3 * s[2].y - s[3].y)
            return s;
        middle = {x / 2, y / 2};
    }
    if (2 * middle.x == s.front().x + s.back().x && 2 * middle.y == s.front().y + s.back().y)
        return {s.front(), s.back()};
    return {s.front(), middle, s.back()};
}

bool join(Segment &a, const Segment &b, ComparisonBudget &budget) {
    if (a.size() != b.size())
        return false;
    const Point u = subtract(a.back(), a[a.size() - 2]), v = subtract(b[1], b.front());
    if (cross(u, v) != 0)
        return false;
    const bool stationary = u == Point{} && v == Point{};
    if (!stationary && u.x * v.x + u.y * v.y <= 0)
        return false;
    if (a.size() == 2) {
        a.back() = b.back();
        return true;
    }
    if (auto joined = detail::join_polynomial(a, b, budget)) {
        a = std::move(*joined);
        return true;
    }
    return false;
}

Paths maximal_arcs(const Outline &outline, ComparisonBudget &budget) {
    Paths paths;
    for (const auto &contour : outline.contours) {
        auto &path = paths.emplace_back();
        for (const auto &segment : contour) {
            budget.visit();
            auto s = reduce(segment);
            if (path.empty() || !join(path.back(), s, budget))
                path.push_back(std::move(s));
        }
        // Extending a polynomial at one end cannot change whether its
        // other end is a genuine break. Only the cyclic seam remains.
        if (path.size() > 1 && join(path.back(), path.front(), budget))
            path.erase(path.begin());
    }
    return paths;
}

// Booth's two-candidate elimination on a cyclic sequence of segments.
void rotate_minimum(Contour &contour, const ComparisonBudget &budget) {
    const auto size = contour.size();
    std::size_t i = 0, j = 1, offset = 0;
    while (i < size && j < size && offset < size) {
        budget.visit();
        const auto &a = contour[(i + offset) % size];
        const auto &b = contour[(j + offset) % size];
        if (a == b) {
            ++offset;
            continue;
        }
        auto &later = a < b ? j : i;
        later += offset + 1;
        if (i == j)
            ++later;
        offset = 0;
    }
    std::rotate(contour.begin(), contour.begin() + std::min(i, j), contour.end());
}

void order(Paths &paths, const ComparisonBudget &budget) {
    for (auto &contour : paths)
        rotate_minimum(contour, budget);
    std::sort(paths.begin(), paths.end());
}

Affine inverse(const Affine &a, const ComparisonBudget &budget) {
    const Rational d = budget.bounded(a.xx * a.yy - a.xy * a.yx);
    if (d == 0)
        throw ShapeStatus::collinear;
    return {budget.bounded(a.yy / d),
            budget.bounded(-a.xy / d),
            budget.bounded(-a.yx / d),
            budget.bounded(a.xx / d),
            budget.bounded((a.yx * a.dy - a.yy * a.dx) / d),
            budget.bounded((a.xy * a.dx - a.xx * a.dy) / d)};
}

Paths normalize(const Paths &paths, const Affine &basis, const ComparisonBudget &budget) {
    const auto map = inverse(basis, budget);
    Paths direct = paths;
    std::size_t bytes = 0;
    for (auto &contour : direct)
        for (auto &segment : contour)
            for (auto &p : segment) {
                budget.visit();
                p = map.apply(p);
                for (const auto *x : {&p.x, &p.y}) {
                    // Numerator and denominator each need at most one
                    // decimal digit per bit, plus framing and signs.
                    const auto bits = detail::bit_size(*x);
                    if (bits > budget.limits.max_intermediate_bits)
                        throw StopReason::intermediate_bits;
                    bytes += 2 * bits + 32;
                    if (bytes > 16 * 1024 * 1024)
                        throw StopReason::certificate_limit;
                }
            }
    order(direct, budget);
    Paths reverse;
    reverse.reserve(direct.size());
    for (const auto &contour : direct)
        reverse.push_back(reversed(contour));
    order(reverse, budget);
    if (reverse < direct)
        return reverse;
    return direct;
}

struct Scatter {
    Rational xx{}, xy{}, yy{};

    // The adjugate omits a common positive denominator. Under a linear
    // map M this product scales by det(M)^2, so every tie is preserved.
    Rational product(const Point &p, const Point &q) const {
        return (yy * p.x - xy * p.y) * q.x + (xx * p.y - xy * p.x) * q.y;
    }
};

struct Canonical {
    Paths paths;
    std::vector<Affine> frames;
    std::size_t primitives{};
};

Canonical canonicalize(const Outline &outline, ComparisonBudget &budget) {
    if (outline.contours.empty())
        throw ShapeStatus::empty;
    const auto paths = maximal_arcs(outline, budget);
    std::set<Point> unique;
    Canonical best;
    for (const auto &c : paths) {
        best.primitives += c.size();
        for (const auto &s : c)
            unique.insert(s.begin(), s.end());
    }
    if (unique.size() < 3)
        throw ShapeStatus::collinear;
    Point center;
    for (const auto &p : unique) {
        center.x = budget.bounded(center.x + p.x);
        center.y = budget.bounded(center.y + p.y);
    }
    center.x /= unique.size();
    center.y /= unique.size();
    Scatter scatter;
    std::vector<Point> offsets;
    offsets.reserve(unique.size());
    for (const auto &p : unique) {
        const auto v = subtract(p, center);
        scatter.xx = budget.bounded(scatter.xx + v.x * v.x);
        scatter.xy = budget.bounded(scatter.xy + v.x * v.y);
        scatter.yy = budget.bounded(scatter.yy + v.y * v.y);
        offsets.push_back(v);
    }
    if (budget.bounded(scatter.xx * scatter.yy - scatter.xy * scatter.xy) == 0)
        throw ShapeStatus::collinear;

    Rational radius{};
    std::vector<Point> anchors;
    for (const auto &p : offsets) {
        const auto distance = budget.bounded(scatter.product(p, p));
        if (distance > radius) {
            radius = distance;
            anchors.clear();
        }
        if (distance == radius)
            anchors.push_back(p);
    }
    // For each farthest point, maximize the triangle area. Break ties
    // by the scatter product. At most two choices remain (opposite sides).
    for (const auto &p : anchors) {
        std::pair<Rational, Rational> top{};
        std::vector<Point> partners;
        for (const auto &q : offsets) {
            const auto area = budget.bounded(abs(cross(p, q)));
            if (area == 0 || area < top.first)
                continue;
            const std::pair<Rational, Rational> score{area, budget.bounded(scatter.product(p, q))};
            if (score > top) {
                top = score;
                partners.clear();
            }
            if (score == top)
                partners.push_back(q);
        }
        for (const auto &q : partners) {
            Affine basis{p.x, p.y, q.x, q.y, center.x, center.y};
            auto candidate = normalize(paths, basis, budget);
            if (best.frames.empty() || candidate < best.paths) {
                best.paths = std::move(candidate);
                best.frames.clear();
            } else if (candidate != best.paths) {
                continue;
            }
            best.frames.push_back(std::move(basis));
        }
    }
    if (best.frames.empty())
        throw ShapeStatus::unresolved;
    return best;
}

int preference(const Affine &m) {
    if (m.xx == 1 && m.yy == 1 && m.xy == 0 && m.yx == 0)
        return m.dx == 0 && m.dy == 0 ? 0 : 1;
    if (m.xx == m.yy && m.xy == -m.yx)
        return 2;
    if (m.xx == -m.yy && m.xy == m.yx)
        return 3;
    return m.xx * m.yy > m.xy * m.yx ? 4 : 5;
}

std::vector<ShapeMap> recover(const Outline &a, const Outline &b, const Canonical &left, const Canonical &right,
                              ComparisonBudget &budget) {
    if (left.paths != right.paths)
        return {};
    // Fix one source basis. Each image of that basis occurs among the
    // minimizing target frames, even for rotationally symmetric shapes.
    const auto from_left = inverse(left.frames.front(), budget);
    const auto target = rescale_upem(b, a.units_per_em);
    const Rational scale(a.units_per_em, b.units_per_em);
    std::vector<ShapeMap> values;
    std::size_t total = 0;
    for (const auto &frame : right.frames) {
        const auto map = compose({scale, 0, 0, scale, 0, 0}, compose(frame, from_left));
        for (const auto *entry : {&map.xx, &map.xy, &map.yx, &map.yy, &map.dx, &map.dy})
            if (detail::bit_size(*entry) > budget.limits.max_intermediate_bits)
                throw StopReason::intermediate_bits;
        if (total >= budget.limits.max_certificate_pieces ||
            budget.stats.left_segments > budget.limits.max_certificate_pieces - total)
            throw StopReason::certificate_limit;
        budget.visit(budget.stats.left_segments);
        const auto mapped = transformed(a, map);
        budget.stats.certificate_pieces = 0;
        auto proof = detail::find_representation(mapped, target, budget);
        if (!proof)
            throw ShapeStatus::unresolved;
        if (budget.stats.certificate_pieces > budget.limits.max_certificate_pieces - total)
            throw StopReason::certificate_limit;
        total += budget.stats.certificate_pieces;
        values.push_back({map, std::move(*proof)});
    }
    budget.stats.certificate_pieces = total;
    std::sort(values.begin(), values.end(), [](const ShapeMap &x, const ShapeMap &y) {
        const auto &p = x.transform, &q = y.transform;
        if (preference(p) != preference(q))
            return preference(p) < preference(q);
        return std::tie(p.xx, p.xy, p.yx, p.yy, p.dx, p.dy) < std::tie(q.xx, q.xy, q.yx, q.yy, q.dx, q.dy);
    });
    return values;
}

ShapeStatus stopped(StopReason reason) {
    switch (reason) {
    case StopReason::cancelled:
        return ShapeStatus::cancelled;
    case StopReason::invalid_outline:
        return ShapeStatus::invalid_input;
    default:
        return ShapeStatus::limit;
    }
}

} // namespace

ShapeKeyResult shape_key(const Outline &input, const ComparisonLimits &limits, std::stop_token stop) {
    ShapeKeyResult result;
    ComparisonBudget budget{limits, stop, result.stats};
    try {
        result.stats.left_segments = budget.validate_input(input);
        auto form = canonicalize(input, budget);
        const auto digest =
            verification::canonical_outline_hash({1, "glyphometry-shape-v1", std::move(form.paths)});
        budget.visit(0);
        result.key = ShapeKey{digest, form.primitives, form.frames.size()};
        result.status = ShapeStatus::complete;
    } catch (ShapeStatus status) {
        result.status = status;
    } catch (StopReason reason) {
        result.status = stopped(reason);
    }
    return result;
}

ShapeComparison match_shapes(const Outline &a, const Outline &b, const ComparisonLimits &limits,
                             std::stop_token stop) {
    ShapeComparison result;
    ComparisonBudget budget{limits, stop, result.stats};
    try {
        result.stats.left_segments = budget.validate_input(a);
        result.stats.right_segments = budget.validate_input(b);
        if (a.frame != b.frame)
            throw ShapeStatus::incompatible_frame;
        const auto left = canonicalize(a, budget), right = canonicalize(b, budget);
        auto matches = recover(a, b, left, right, budget);
        budget.visit(0);
        result.matches = std::move(matches);
        result.status = ShapeStatus::complete;
    } catch (ShapeStatus status) {
        result.status = status;
    } catch (StopReason reason) {
        result.status = stopped(reason);
    }
    if (result.status != ShapeStatus::complete)
        result.stats.certificate_pieces = 0;
    return result;
}

std::optional<ShapeIndex> index_shapes(const Font &font, const ComparisonLimits &limits, std::stop_token stop) {
    ShapeIndex index;
    index.font_sha256 = font.sha256();
    for (std::size_t i = 0; i < font.glyph_count(); ++i) {
        if (stop.stop_requested())
            return std::nullopt;
        const auto id = static_cast<GlyphId>(i);
        if (!font.limitation().empty()) {
            index.excluded.emplace(id, ShapeStatus::unsupported);
            continue;
        }
        try {
            const auto result = shape_key(font.outline(id), limits, stop);
            if (result.key)
                index.buckets[result.key->sha256].push_back(id);
            else
                index.excluded.emplace(id, result.status);
        } catch (const Unsupported &) {
            index.excluded.emplace(id, ShapeStatus::unsupported);
        }
    }
    if (stop.stop_requested())
        return std::nullopt;
    return index;
}

} // namespace glyphometry
