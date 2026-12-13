#pragma once

#include <glyphometry/c_api.h>
#include <glyphometry/geometry.hpp>

#include <cmath>
#include <exception>
#include <limits>
#include <stdexcept>
#include <stop_token>
#include <utility>

struct gm_cancel {
    std::stop_source source;
};

struct gm_outline {
    glyphometry::Outline outline;
    bool open_contour = false;
    glyphometry::Point start{};
    const glyphometry::Point &current() const { return building.empty() ? start : building.back().back(); }
    glyphometry::Contour building;

    explicit gm_outline(glyphometry::Outline o) : outline(std::move(o)) {}
};

namespace glyphometry::binding {

inline std::stop_token stop_token(const gm_cancel *cancel) noexcept {
    return cancel ? cancel->source.get_token() : std::stop_token{};
}

// Reporting allocation failures must not require another allocation.
inline thread_local char last_error[512]{};

template <class T> T set_error(const char *msg, T fallback) noexcept {
    if (!msg || !*msg)
        msg = "unknown error";
    std::size_t i = 0;
    for (; i + 1 < sizeof last_error && msg[i]; ++i)
        last_error[i] = msg[i];
    last_error[i] = '\0';
    return fallback;
}

template <class T, class F> T invoke(F &&operation) noexcept {
    last_error[0] = '\0';
    try {
        return operation();
    } catch (const std::exception &e) {
        return set_error(e.what(), T{});
    } catch (...) {
        return set_error("unhandled exception in glyphometry call", T{});
    }
}

inline double finite_value(const glyphometry::Rational &value) {
    const double v = value.convert_to<double>();
    if (!std::isfinite(v))
        throw std::range_error("measurement exceeds binary64 range");
    return v;
}

// A nearest binary64 value can point into a rational enclosure. Move one
// representable step only when necessary, then check the conversion.
inline double outward(const glyphometry::Rational &value, bool upper) {
    double v = finite_value(value);
    const auto inward = [&] {
        return upper ? glyphometry::Rational(v) < value : glyphometry::Rational(v) > value;
    };
    if (inward())
        v = std::nextafter(v, upper ? std::numeric_limits<double>::infinity()
                                    : -std::numeric_limits<double>::infinity());
    if (!std::isfinite(v) || inward())
        throw std::range_error("cannot enclose measurement in binary64");
    return v;
}


} // namespace glyphometry::binding
