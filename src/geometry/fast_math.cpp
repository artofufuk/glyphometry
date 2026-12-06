#include <glyphometry/fast_math.hpp>

#include <algorithm>
#include <cmath>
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

} // namespace

FastOutline::FastOutline(Outline outline) : exact_(std::move(outline)) {
    double extent = 0;
    for (const auto &c : exact_.contours) {
        std::vector<Piece> pieces;
        for (const auto &s : c) {
            if (s.size() < 2 || s.size() > 4)
                throw std::invalid_argument("Expected a line, quadratic or cubic segment");
            Piece p{};
            p.degree = static_cast<unsigned>(s.size() - 1);
            for (std::size_t i = 0; i < s.size(); ++i) {
                p.p[i] = {s[i].x.convert_to<double>(), s[i].y.convert_to<double>()};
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

bool FastOutline::contains(double x, double y) const {
    if (!has_box_ || !std::isfinite(x) || !std::isfinite(y))
        return false;
    // Winding from crossings of the ray to the right of (x, y). Anything
    // close to a node, a tangency or the point itself goes to exact arithmetic.
    const double margin = 1e-9 * scale_;
    if (x < xmin_ - margin || x > xmax_ + margin || y < ymin_ - margin || y > ymax_ + margin)
        return false;
    int winding = 0;
    for (const auto &c : contours_)
        for (const auto &s : c) {
            if (y < s.ymin - margin || y > s.ymax + margin || s.xmax < x - margin)
                continue;
            if (std::abs(s.p[0].y - y) <= margin || std::abs(s.p[s.degree].y - y) <= margin)
                goto exact;
            auto Y = from(s.y, s.degree);
            Y.c[0] -= y;
            const auto X = from(s.x, s.degree), dY = derivative(Y);
            std::array<double, 6> ts{};
            const int k = roots(Y, ts.data());
            for (int i = 0; i < k; ++i) {
                const double t = ts[static_cast<std::size_t>(i)];
                const double slope = value(dY, t), xt = value(X, t);
                if (std::abs(slope) <= margin || std::abs(xt - x) <= margin)
                    goto exact;
                if (xt > x)
                    winding += slope > 0 ? 1 : -1;
            }
        }
    return winding != 0;
exact:
    ++fallbacks_;
    const auto w = winding_at(exact_, {Rational(x), Rational(y)});
    return w && *w != 0;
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
            auto X = from(s.x, s.degree), Y = from(s.y, s.degree);
            X.c[0] -= x;
            Y.c[0] -= y;
            const auto g = add(multiply(X, derivative(X)), multiply(Y, derivative(Y)));
            std::array<double, 6> ts{};
            const int k = roots(g, ts.data());
            for (int i = 0; i < k; ++i) {
                const double t = ts[static_cast<std::size_t>(i)];
                offer(ci, si, t, value(X, t) + x, value(Y, t) + y);
            }
        }
    return best;
}

std::optional<double> FastOutline::signed_distance(double x, double y) const {
    const auto n = nearest(x, y);
    if (!n)
        return std::nullopt;
    return contains(x, y) ? -n->distance : n->distance;
}

std::vector<float> FastOutline::render_sdf(double xmin, double ymin, double xmax, double ymax,
                                           int width, int height) const {
    if (!has_box_ || width <= 0 || height <= 0 || !std::isfinite(xmin) || !std::isfinite(ymin) ||
        !std::isfinite(xmax) || !std::isfinite(ymax) || xmax <= xmin || ymax <= ymin)
        return {};
    std::vector<float> out(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    const double dx = (xmax - xmin) / static_cast<double>(width);
    const double dy = (ymax - ymin) / static_cast<double>(height);
    for (int row = 0; row < height; ++row) {
        const double y = ymax - (static_cast<double>(row) + 0.5) * dy;
        for (int col = 0; col < width; ++col) {
            const double x = xmin + (static_cast<double>(col) + 0.5) * dx;
            const auto sd = signed_distance(x, y);
            if (!sd)
                return {};
            out[static_cast<std::size_t>(row) * static_cast<std::size_t>(width) +
                static_cast<std::size_t>(col)] = static_cast<float>(*sd);
        }
    }
    return out;
}

} // namespace glyphometry
