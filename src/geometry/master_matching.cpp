#include <glyphometry/glyph_math.hpp>

#include "segment_math.hpp"

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace glyphometry {

using namespace detail;

namespace {

// Pairing and interpolation both operate directly on design coordinates.
const char *master_coordinate_error(const Outline &a, const Outline &b) {
    if (!a.units_per_em || !b.units_per_em)
        return "units per em must be positive";
    if (a.units_per_em != b.units_per_em)
        return "different units per em";
    if (a.frame.empty() || b.frame.empty())
        return "empty coordinate frame";
    if (a.frame != b.frame)
        return "different coordinate frames";
    return nullptr;
}

Point node_mean(const Contour &c) {
    Point m;
    for (const auto &seg : c) {
        m.x += seg.front().x;
        m.y += seg.front().y;
    }
    const Rational n(static_cast<long long>(c.size()));
    return {m.x / n, m.y / n};
}

std::size_t control_count(const Contour &c) {
    std::size_t n = 0;
    for (const auto &seg : c)
        n += seg.size() - 1;
    return n;
}

struct ContourFit {
    Contour contour;
    Rational cost{};
    std::size_t shift = 0;
    bool flipped = false;
};

// Best rotation, and reversal on an orientation mismatch, of b onto a.
std::optional<ContourFit> fit_contour(const Contour &a, const Contour &b) {
    if (a.size() != b.size() || a.empty())
        return std::nullopt;
    const int oa = orientation(a), ob = orientation(b);
    const bool flip = oa != 0 && ob != 0 && oa != ob;
    const Contour base = flip ? reversed(b) : b;
    const Point ma = node_mean(a), mb = node_mean(base);
    std::optional<ContourFit> best;
    for (std::size_t k = 0; k < base.size(); ++k) {
        bool same = true;
        for (std::size_t j = 0; j < a.size() && same; ++j)
            same = a[j].size() == base[(j + k) % base.size()].size();
        if (!same)
            continue;
        Rational cost = 0;
        for (std::size_t j = 0; j < a.size(); ++j) {
            const auto &sa = a[j], &sb = base[(j + k) % base.size()];
            // The end of a segment is the start of the next, so skip it.
            for (std::size_t q = 0; q + 1 < sa.size(); ++q) {
                const Rational dx = (sa[q].x - ma.x) - (sb[q].x - mb.x);
                const Rational dy = (sa[q].y - ma.y) - (sb[q].y - mb.y);
                cost += dx * dx + dy * dy;
            }
        }
        if (!best || cost < best->cost)
            best = ContourFit{{}, cost, k, flip};
    }
    if (best) {
        best->contour.assign(base.begin() + static_cast<std::ptrdiff_t>(best->shift), base.end());
        best->contour.insert(best->contour.end(), base.begin(),
                             base.begin() + static_cast<std::ptrdiff_t>(best->shift));
    }
    return best;
}

Point outline_mean(const Outline &o) {
    Point m;
    std::size_t n = 0;
    for (const auto &c : o.contours)
        for (const auto &seg : c) {
            require_segment(seg);
            m.x += seg.front().x;
            m.y += seg.front().y;
            ++n;
        }
    if (n == 0)
        return m;
    const Rational d(static_cast<long long>(n));
    return {m.x / d, m.y / d};
}

// Exact minimum cost perfect assignment (Hungarian method, O(n^3)). cost[i][j]
// is empty for forbidden pairs. Returns the column of each row, or nothing
// when every perfect assignment uses a forbidden pair.
std::optional<std::vector<std::size_t>> assign(const std::vector<std::vector<std::optional<Rational>>> &cost) {
    const std::size_t n = cost.size();
    // A forbidden pair costs more than any assignment of allowed pairs.
    Rational big = 1;
    for (const auto &row : cost)
        for (const auto &c : row)
            if (c)
                big += *c;
    const auto at = [&](std::size_t i, std::size_t j) { return cost[i][j] ? *cost[i][j] : big; };
    std::vector<Rational> u(n + 1), v(n + 1);
    std::vector<std::size_t> p(n + 1, 0), way(n + 1, 0);
    for (std::size_t i = 1; i <= n; ++i) {
        p[0] = i;
        std::size_t j0 = 0;
        std::vector<std::optional<Rational>> minv(n + 1);
        std::vector<bool> used(n + 1, false);
        do {
            used[j0] = true;
            const std::size_t i0 = p[j0];
            std::optional<Rational> delta;
            std::size_t j1 = 0;
            for (std::size_t j = 1; j <= n; ++j)
                if (!used[j]) {
                    const Rational cur = at(i0 - 1, j - 1) - u[i0] - v[j];
                    if (!minv[j] || cur < *minv[j]) {
                        minv[j] = cur;
                        way[j] = j0;
                    }
                    if (!delta || *minv[j] < *delta) {
                        delta = minv[j];
                        j1 = j;
                    }
                }
            for (std::size_t j = 0; j <= n; ++j)
                if (used[j]) {
                    u[p[j]] += *delta;
                    v[j] -= *delta;
                } else {
                    *minv[j] -= *delta;
                }
            j0 = j1;
        } while (p[j0] != 0);
        do {
            const std::size_t j1 = way[j0];
            p[j0] = p[j1];
            j0 = j1;
        } while (j0 != 0);
    }
    std::vector<std::size_t> column(n);
    for (std::size_t j = 1; j <= n; ++j)
        column[p[j] - 1] = j - 1;
    for (std::size_t i = 0; i < n; ++i)
        if (!cost[i][column[i]])
            return std::nullopt;
    return column;
}

} // namespace

Compatibility compatibility(const Outline &a, const Outline &b) {
    Compatibility r;
    const auto fail = [&](std::string why) {
        r.compatible = false;
        r.problem = std::move(why);
        return r;
    };
    if (const auto *error = master_coordinate_error(a, b))
        return fail(error);
    if (a.contours.size() != b.contours.size())
        return fail("contour count " + std::to_string(a.contours.size()) + " and " + std::to_string(b.contours.size()));
    for (std::size_t i = 0; i < a.contours.size(); ++i) {
        const auto &ca = a.contours[i], &cb = b.contours[i];
        if (ca.size() != cb.size())
            return fail("contour " + std::to_string(i) + " has " + std::to_string(ca.size()) + " and " +
                        std::to_string(cb.size()) + " segments");
        for (std::size_t j = 0; j < ca.size(); ++j) {
            if (ca[j].size() < 2 || ca[j].size() > 4 || cb[j].size() < 2 || cb[j].size() > 4)
                return fail("invalid segment at contour " + std::to_string(i) + " segment " + std::to_string(j));
            if (ca[j].size() != cb[j].size())
                return fail("contour " + std::to_string(i) + " segment " + std::to_string(j) +
                            " has degree " + std::to_string(ca[j].size() - 1) + " and " +
                            std::to_string(cb[j].size() - 1));
        }
        if (orientation(ca) != orientation(cb))
            r.direction_flips.push_back(i);
    }
    return r;
}

std::optional<MasterMatch> match_masters(const Outline &a, const Outline &b) {
    const std::size_t n = a.contours.size();
    if (master_coordinate_error(a, b) || n != b.contours.size())
        return std::nullopt;
    const Point ga = outline_mean(a), gb = outline_mean(b);
    std::vector<std::vector<std::optional<ContourFit>>> fits(n, std::vector<std::optional<ContourFit>>(n));
    std::vector<std::vector<std::optional<Rational>>> cost(n, std::vector<std::optional<Rational>>(n));
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = 0; j < n; ++j) {
            const auto &ca = a.contours[i], &cb = b.contours[j];
            if (ca.empty() || cb.empty()) {
                if (ca.empty() && cb.empty())
                    cost[i][j] = Rational(0);
                continue;
            }
            fits[i][j] = fit_contour(ca, cb);
            if (!fits[i][j])
                continue;
            const Point pa = node_mean(ca), pb = node_mean(cb);
            const Rational dx = (pa.x - ga.x) - (pb.x - gb.x), dy = (pa.y - ga.y) - (pb.y - gb.y);
            const Rational weight(static_cast<long long>(control_count(ca)));
            cost[i][j] = fits[i][j]->cost + weight * (dx * dx + dy * dy);
        }
    // Prefer the original order on ties: check whether it is already optimal.
    std::optional<std::vector<std::size_t>> column;
    bool identity_ok = true;
    Rational identity_cost = 0;
    for (std::size_t i = 0; i < n && identity_ok; ++i) {
        identity_ok = cost[i][i].has_value();
        if (identity_ok)
            identity_cost += *cost[i][i];
    }
    column = assign(cost);
    if (!column)
        return std::nullopt;
    if (identity_ok) {
        Rational best = 0;
        for (std::size_t i = 0; i < n; ++i)
            best += *cost[i][(*column)[i]];
        if (identity_cost <= best)
            for (std::size_t i = 0; i < n; ++i)
                (*column)[i] = i;
    }
    MasterMatch r;
    r.outline.units_per_em = b.units_per_em;
    r.outline.frame = b.frame;
    r.order = *column;
    for (std::size_t i = 0; i < n; ++i) {
        const auto &fit = fits[i][r.order[i]];
        if (!fit) { // both contours empty
            r.outline.contours.push_back(b.contours[r.order[i]]);
            continue;
        }
        if (fit->flipped)
            r.reversed.push_back(i);
        if (fit->shift != 0)
            r.rotated.push_back(i);
        r.outline.contours.push_back(fit->contour);
    }
    return r;
}

std::optional<Outline> interpolate(const Outline &a, const Outline &b, const Rational &t) {
    if (!compatibility(a, b).compatible)
        return std::nullopt;
    Outline r = a;
    for (std::size_t i = 0; i < r.contours.size(); ++i)
        for (std::size_t j = 0; j < r.contours[i].size(); ++j)
            for (std::size_t k = 0; k < r.contours[i][j].size(); ++k) {
                auto &p = r.contours[i][j][k];
                const auto &q = b.contours[i][j][k];
                p = {p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
            }
    return r;
}

std::vector<Rational> unsafe_instances(const Outline &a, const Outline &b, unsigned steps) {
    if (steps == 0)
        throw std::invalid_argument("Expected at least one interpolation step");
    std::vector<Rational> bad;
    for (unsigned k = 0;; ++k) {
        const Rational t(k, steps);
        const auto o = interpolate(a, b, t);
        if (!o)
            throw std::invalid_argument("Masters are not compatible");
        if (fill_moments(*o).stop != FillStop::complete)
            bad.push_back(t);
        if (k == steps)
            break; // The last sample can be UINT_MAX.
    }
    return bad;
}

} // namespace glyphometry
