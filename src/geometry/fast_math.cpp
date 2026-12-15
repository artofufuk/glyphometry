#include <glyphometry/fast_math.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace glyphometry {
namespace {

// Polynomials of degree at most 5 in fixed storage, constant first.
struct Poly {
    std::array<double, 6> c{};
    int degree = 0;
};

double value(const Poly &p, double t) {
    double v = 0;
    for (int i = p.degree; i >= 0; --i)
        v = v * t + p.c[static_cast<std::size_t>(i)];
    return v;
}

Poly derivative(const Poly &p) {
    Poly d;
    d.degree = std::max(p.degree - 1, 0);
    for (int i = 1; i <= p.degree; ++i)
        d.c[static_cast<std::size_t>(i - 1)] = p.c[static_cast<std::size_t>(i)] * i;
    return d;
}

// Roots in [0,1]. The roots of the derivative cut [0,1] into monotone pieces
// and bisection finds the root of each piece with a sign change. Returns the
// count written to out, sorted.
int roots(Poly p, double *out) {
    while (p.degree > 0 && p.c[static_cast<std::size_t>(p.degree)] == 0)
        --p.degree;
    if (p.degree == 0)
        return 0;
    std::array<double, 8> cuts{};
    int n = 0;
    cuts[static_cast<std::size_t>(n++)] = 0;
    if (p.degree > 1) {
        std::array<double, 6> critical{};
        const int k = roots(derivative(p), critical.data());
        for (int i = 0; i < k; ++i)
            cuts[static_cast<std::size_t>(n++)] = critical[static_cast<std::size_t>(i)];
    }
    cuts[static_cast<std::size_t>(n++)] = 1;
    int found = 0;
    for (int i = 0; i + 1 < n; ++i) {
        double lo = cuts[static_cast<std::size_t>(i)], hi = cuts[static_cast<std::size_t>(i + 1)];
        const double flo = value(p, lo), fhi = value(p, hi);
        double r;
        if (flo == 0)
            r = lo;
        else if (fhi == 0 && i + 2 == n)
            r = hi;
        else if ((flo < 0) == (fhi < 0))
            continue;
        else {
            for (int k = 0; k < 64; ++k) {
                const double mid = 0.5 * (lo + hi), f = value(p, mid);
                if (f == 0) {
                    lo = hi = mid;
                    break;
                }
                ((f < 0) == (flo < 0) ? lo : hi) = mid;
            }
            r = 0.5 * (lo + hi);
        }
        if (found == 0 || out[found - 1] != r)
            out[found++] = r;
    }
    return found;
}

Poly from(const std::array<double, 4> &c, unsigned degree) {
    // Stored segments are lines, quadratics or cubics. A larger degree would
    // read past the four power coefficients.
    if (degree == 0 || degree > 3)
        throw std::logic_error("Expected a fast segment of degree 1 to 3");
    Poly p;
    p.degree = static_cast<int>(degree);
    for (unsigned i = 0; i <= degree; ++i)
        p.c[i] = c[i];
    return p;
}

Poly multiply(const Poly &a, const Poly &b) {
    Poly c;
    c.degree = a.degree + b.degree;
    for (int i = 0; i <= a.degree; ++i)
        for (int j = 0; j <= b.degree; ++j)
            c.c[static_cast<std::size_t>(i + j)] += a.c[static_cast<std::size_t>(i)] * b.c[static_cast<std::size_t>(j)];
    return c;
}

Poly add(Poly a, const Poly &b) {
    for (int i = 0; i <= b.degree; ++i)
        a.c[static_cast<std::size_t>(i)] += b.c[static_cast<std::size_t>(i)];
    a.degree = std::max(a.degree, b.degree);
    return a;
}

std::array<double, 4> power(const std::array<FastPoint, 4> &p, unsigned n, double FastPoint::*axis) {
    const double a = p[0].*axis, b = p[1].*axis;
    if (n == 1)
        return {a, b - a, 0, 0};
    const double c = p[2].*axis;
    if (n == 2)
        return {a, 2 * (b - a), a - 2 * b + c, 0};
    const double d = p[3].*axis;
    return {a, 3 * (b - a), 3 * (a - 2 * b + c), d - a + 3 * (b - c)};
}

// The winding filter uses only averages and comparisons. A box on the
// right contributes the net height change, even at a multiple root.
std::optional<int> filtered_winding(std::array<FastPoint, 4> row, unsigned degree,
                                    double x, double y, double margin, unsigned depth) {
    double xmin = row[0].x, xmax = xmin, ymin = row[0].y, ymax = ymin;
    for (unsigned i = 1; i <= degree; ++i) {
        xmin = std::min(xmin, row[i].x);
        xmax = std::max(xmax, row[i].x);
        ymin = std::min(ymin, row[i].y);
        ymax = std::max(ymax, row[i].y);
    }
    if (x > xmax + margin || y > ymax + margin || y < ymin - margin)
        return 0;
    if (x < xmin - margin) {
        if (std::abs(row[0].y - y) <= margin || std::abs(row[degree].y - y) <= margin)
            return std::nullopt;
        return (row[degree].y > y) - (row[0].y > y);
    }
    if (!depth)
        return std::nullopt;

    std::array<FastPoint, 4> left{}, right{};
    left[0] = row[0];
    right[degree] = row[degree];
    for (unsigned k = 1; k <= degree; ++k) {
        for (unsigned j = 0; j <= degree - k; ++j)
            row[j] = {(row[j].x + row[j+1].x) * 0.5, (row[j].y + row[j+1].y) * 0.5};
        left[k] = row[0];
        right[degree-k] = row[degree-k];
    }
    const auto a = filtered_winding(left, degree, x, y, margin, depth - 1);
    if (!a) return std::nullopt;
    const auto b = filtered_winding(right, degree, x, y, margin, depth - 1);
    if (!b) return std::nullopt;
    return *a + *b;
}

double fast_coordinate(const Rational &q) {
    const double v = q.convert_to<double>();
    // Leave room for cubic power coefficients and products of derivatives.
    if (!std::isfinite(v) || std::abs(v) > 1e150 ||
        Rational(std::nextafter(v, -std::numeric_limits<double>::infinity())) > q ||
        Rational(std::nextafter(v, std::numeric_limits<double>::infinity())) < q)
        throw std::range_error("Coordinate outside fast outline range");
    return v;
}

} // namespace

FastOutline::FastOutline(Outline outline) : exact_(std::move(outline)) {
    if (!exact_.units_per_em || exact_.frame.empty())
        throw std::invalid_argument("Invalid outline frame");
    double extent = 0;
    for (const auto &c : exact_.contours) {
        if (c.empty())
            throw std::invalid_argument("Empty contour");
        std::vector<Piece> pieces;
        pieces.reserve(c.size());
        for (const auto &s : c) {
            if (s.size() < 2 || s.size() > 4)
                throw std::invalid_argument("Expected a line, quadratic or cubic segment");
            if (!pieces.empty() && c[pieces.size() - 1].back() != s.front())
                throw std::invalid_argument("Discontinuous contour");
            Piece p{};
            p.degree = static_cast<unsigned>(s.size() - 1);
            for (std::size_t i = 0; i < s.size(); ++i) {
                p.p[i] = {fast_coordinate(s[i].x), fast_coordinate(s[i].y)};
                extent = std::max({extent, std::abs(p.p[i].x), std::abs(p.p[i].y)});
            }
            p.x = power(p.p, p.degree, &FastPoint::x);
            p.y = power(p.p, p.degree, &FastPoint::y);
            p.xmin = p.xmax = p.p[0].x;
            p.ymin = p.ymax = p.p[0].y;
            for (unsigned i = 1; i <= p.degree; ++i) {
                p.xmin = std::min(p.xmin, p.p[i].x);
                p.xmax = std::max(p.xmax, p.p[i].x);
                p.ymin = std::min(p.ymin, p.p[i].y);
                p.ymax = std::max(p.ymax, p.p[i].y);
            }
            if (!has_box_) {
                xmin_ = p.xmin;
                ymin_ = p.ymin;
                xmax_ = p.xmax;
                ymax_ = p.ymax;
                has_box_ = true;
            } else {
                xmin_ = std::min(xmin_, p.xmin);
                ymin_ = std::min(ymin_, p.ymin);
                xmax_ = std::max(xmax_, p.xmax);
                ymax_ = std::max(ymax_, p.ymax);
            }
            pieces.push_back(p);
        }
        if (c.back().back() != c.front().front())
            throw std::invalid_argument("Open contour");
        contours_.push_back(std::move(pieces));
    }
    scale_ = std::max(extent, 1.0);
}

std::optional<std::array<double, 4>> FastOutline::bounds() const {
    std::optional<std::array<double, 4>> b;
    const auto include = [&](double x, double y) {
        if (!b)
            b = std::array<double, 4>{x, y, x, y};
        (*b)[0] = std::min((*b)[0], x);
        (*b)[1] = std::min((*b)[1], y);
        (*b)[2] = std::max((*b)[2], x);
        (*b)[3] = std::max((*b)[3], y);
    };
    for (const auto &c : contours_)
        for (const auto &s : c) {
            const auto X = from(s.x, s.degree), Y = from(s.y, s.degree);
            include(s.p[0].x, s.p[0].y);
            include(s.p[s.degree].x, s.p[s.degree].y);
            std::array<double, 6> ts{};
            for (const auto *axis : {&X, &Y}) {
                const int k = roots(derivative(*axis), ts.data());
                for (int i = 0; i < k; ++i)
                    include(value(X, ts[static_cast<std::size_t>(i)]), value(Y, ts[static_cast<std::size_t>(i)]));
            }
        }
    return b;
}

std::vector<double> FastOutline::crossings(double y) const {
    std::vector<double> xs;
    if (!has_box_ || !std::isfinite(y) || y < ymin_ || y > ymax_)
        return xs;
    for (const auto &c : contours_)
        for (const auto &s : c) {
            if (y < s.ymin || y > s.ymax)
                continue;
            auto Y = from(s.y, s.degree);
            Y.c[0] -= y;
            const auto X = from(s.x, s.degree);
            std::array<double, 6> ts{};
            const int k = roots(Y, ts.data());
            for (int i = 0; i < k; ++i)
                if (ts[static_cast<std::size_t>(i)] < 1) // a node belongs to the segment it starts
                    xs.push_back(value(X, ts[static_cast<std::size_t>(i)]));
        }
    std::sort(xs.begin(), xs.end());
    return xs;
}

std::optional<bool> FastOutline::membership(double x, double y) const {
    if (!has_box_ || !std::isfinite(x) || !std::isfinite(y))
        return false;
    // At most 16 cubic splits, each with three rounded averages. Averaging
    // cannot amplify the preceding absolute error. Allow two ulps per
    // average plus the initial conversion and the box comparisons.
    constexpr unsigned depth = 16;
    const double margin = 256 * std::numeric_limits<double>::epsilon() * scale_;
    if (x < xmin_ - margin || x > xmax_ + margin || y < ymin_ - margin || y > ymax_ + margin)
        return false;
    std::int64_t winding = 0;
    for (const auto &c : contours_) {
        for (const auto &s : c) {
            if (y < s.ymin - margin || y > s.ymax + margin || x > s.xmax + margin)
                continue;
            const auto delta = filtered_winding(s.p, s.degree, x, y, margin, depth);
            if (!delta) {
                fallbacks_.value.fetch_add(1, std::memory_order_relaxed);
                const auto w = winding_at(exact_, {Rational(x), Rational(y)});
                if (!w) return std::nullopt;
                return *w != 0;
            }
            winding += *delta;
        }
    }
    return winding != 0;
}

bool FastOutline::contains(double x, double y) const {
    return membership(x, y).value_or(false);
}

std::optional<FastNearest> FastOutline::nearest(double x, double y) const {
    if (!has_box_ || !std::isfinite(x) || !std::isfinite(y))
        return std::nullopt;
    std::optional<FastNearest> best;
    const auto offer = [&](std::size_t ci, std::size_t si, double t, double px, double py) {
        const double d = std::hypot(px - x, py - y);
        if (!best || d < best->distance)
            best = FastNearest{ci, si, t, d, {px, py}};
    };
    for (std::size_t ci = 0; ci < contours_.size(); ++ci)
        for (std::size_t si = 0; si < contours_[ci].size(); ++si) {
            const auto &s = contours_[ci][si];
            if (best) {
                // The control box bounds the segment; skip it when it is farther.
                const double dx = std::max({s.xmin - x, 0.0, x - s.xmax});
                const double dy = std::max({s.ymin - y, 0.0, y - s.ymax});
                if (std::hypot(dx, dy) > best->distance)
                    continue;
            }
            offer(ci, si, 0, s.p[0].x, s.p[0].y);
            offer(ci, si, 1, s.p[s.degree].x, s.p[s.degree].y);
            // d/dt |B - q|^2 / 2 = (X - x) X' + (Y - y) Y'.
            const auto X0 = from(s.x, s.degree), Y0 = from(s.y, s.degree);
            auto X = X0, Y = Y0;
            X.c[0] -= x;
            Y.c[0] -= y;
            const auto g = add(multiply(X, derivative(X)), multiply(Y, derivative(Y)));
            std::array<double, 6> ts{};
            const int k = roots(g, ts.data());
            for (int i = 0; i < k; ++i) {
                const double t = ts[static_cast<std::size_t>(i)];
                // Evaluate in the original frame. Adding the query back
                // after subtraction loses small coordinates far from it.
                offer(ci, si, t, value(X0, t), value(Y0, t));
            }
        }
    if (best && !std::isfinite(best->distance))
        return std::nullopt;
    return best;
}

std::optional<double> FastOutline::signed_distance(double x, double y) const {
    const auto n = nearest(x, y);
    if (!n)
        return std::nullopt;
    const auto inside = membership(x, y);
    if (!inside)
        return 0.0;
    return *inside ? -n->distance : n->distance;
}

std::vector<float> FastOutline::render_sdf(double xmin, double ymin, double xmax, double ymax,
                                           int width, int height) const {
    if (!has_box_ || width <= 0 || height <= 0 || !std::isfinite(xmin) || !std::isfinite(ymin) ||
        !std::isfinite(xmax) || !std::isfinite(ymax) || xmax <= xmin || ymax <= ymin)
        return {};
    constexpr std::size_t max_pixels = 1u << 24;
    if (static_cast<std::size_t>(width) > max_pixels / static_cast<std::size_t>(height))
        return {};
    std::vector<float> out(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (int row = 0; row < height; ++row) {
        const double y = std::lerp(ymax, ymin, (row + 0.5) / height);
        for (int col = 0; col < width; ++col) {
            const double x = std::lerp(xmin, xmax, (col + 0.5) / width);
            const auto sd = signed_distance(x, y);
            if (!sd || !std::isfinite(*sd) || std::abs(*sd) > std::numeric_limits<float>::max())
                return {};
            out[static_cast<std::size_t>(row) * static_cast<std::size_t>(width) +
                static_cast<std::size_t>(col)] = static_cast<float>(*sd);
        }
    }
    return out;
}

} // namespace glyphometry
