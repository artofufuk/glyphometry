#include <glyphometry/measure.hpp>

#include <stdexcept>
#include <vector>

namespace glyphometry {
namespace {

using Polynomial = std::vector<Rational>; // power basis in t

Polynomial multiply(const Polynomial &a, const Polynomial &b) {
    Polynomial c(a.size() + b.size() - 1);
    for (std::size_t i = 0; i < a.size(); ++i)
        for (std::size_t j = 0; j < b.size(); ++j)
            c[i + j] += a[i] * b[j];
    return c;
}

Polynomial derivative(const Polynomial &a) {
    Polynomial d(a.size() > 1 ? a.size() - 1 : 1);
    for (std::size_t i = 1; i < a.size(); ++i)
        d[i - 1] = a[i] * static_cast<int>(i);
    return d;
}

Rational integral01(const Polynomial &a) {
    Rational sum = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        sum += a[i] / static_cast<int>(i + 1);
    return sum;
}

// c_k = C(n,k) sum_i (-1)^(k-i) C(k,i) P_i for a degree n Bezier.
Polynomial power_basis(const Segment &s, Rational Point::*axis) {
    static constexpr int binomial[4][4] = {{1, 0, 0, 0}, {1, 1, 0, 0}, {1, 2, 1, 0}, {1, 3, 3, 1}};
    const std::size_t n = s.size() - 1;
    Polynomial c(n + 1);
    for (std::size_t k = 0; k <= n; ++k) {
        Rational sum = 0;
        for (std::size_t i = 0; i <= k; ++i) {
            const Rational term = s[i].*axis * binomial[k][i];
            if ((k - i) % 2) sum -= term;
            else sum += term;
        }
        c[k] = sum * binomial[n][k];
    }
    return c;
}

} // namespace

// Green's theorem with Q dy - P dx forms whose curl is the requested integrand:
//   area = 1/2 (x dy - y dx),  x = x^2/2 dy,  y = -y^2/2 dx,
//   x^2 = x^3/3 dy,  x y = x^2 y/2 dy,  y^2 = -y^3/3 dx.
WindingMoments winding_moments(const Outline &outline) {
    WindingMoments m;
    Rational area2 = 0, x2 = 0, y2 = 0, xx3 = 0, xy2 = 0, yy3 = 0;
    for (const auto &contour : outline.contours) {
        if (contour.empty())
            continue;
        for (std::size_t i = 0; i < contour.size(); ++i) {
            const auto &s = contour[i];
            if (s.size() < 2 || s.size() > 4)
                throw std::invalid_argument("Winding moments require line, quadratic or cubic segments");
            const auto &next = contour[(i + 1) % contour.size()];
            if (next.empty() || s.back() != next.front())
                throw std::invalid_argument("Winding moments require closed contours");
            const auto x = power_basis(s, &Point::x), y = power_basis(s, &Point::y);
            const auto dx = derivative(x), dy = derivative(y);
            const auto xsq = multiply(x, x);
            area2 += integral01(multiply(x, dy)) - integral01(multiply(y, dx));
            x2 += integral01(multiply(xsq, dy));
            const auto ysq = multiply(y, y);
            y2 -= integral01(multiply(ysq, dx));
            xx3 += integral01(multiply(multiply(xsq, x), dy));
            xy2 += integral01(multiply(multiply(xsq, y), dy));
            yy3 -= integral01(multiply(multiply(ysq, y), dx));
        }
    }
    m.area = area2 / 2;
    m.moment_x = x2 / 2;
    m.moment_y = y2 / 2;
    m.moment_xx = xx3 / 3;
    m.moment_xy = xy2 / 2;
    m.moment_yy = yy3 / 3;
    return m;
}

} // namespace glyphometry
