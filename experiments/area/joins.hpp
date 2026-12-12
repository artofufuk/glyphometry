#pragma once

#include <glyphometry/glyph_math.hpp>
#include <glyphometry/joins.hpp>

#include <iostream>
#include <stdexcept>
#include <optional>

namespace glyphometry::experiments {

class JoinInventory {
    const JoinOptions options{Rational(1, 100), 20};
    std::size_t glyphs{}, within{}, outside{}, stationary{}, kinks{}, other{}, replayed{}, missed{};

    struct Derivatives {
        Point a, b;

        std::optional<Rational> turn() const {
            const Rational dot = a.x * b.x + a.y * b.y;
            if (dot <= 0)
                return std::nullopt;
            return abs(a.x * b.y - a.y * b.x) / dot;
        }
    };

    static Derivatives derivatives(const Outline &shape, const JoinFinding &issue) {
        const auto &path = shape.contours.at(issue.contour);
        const auto i = issue.segment;
        return {tangent(path.at(i ? i - 1 : path.size() - 1), 1), tangent(path.at(i), 0)};
    }

    // Rebuild the outline without using any Bernstein surface or sign classifier.
    static Outline blend(DesignCell cell, const Rational &u, const Rational &v) {
        const auto low = interpolate(cell.p00, cell.p10, u).value();
        const auto high = interpolate(cell.p01, cell.p11, u).value();
        return interpolate(low, high, v).value();
    }

public:
    template <class Probe>
    void add(DesignCell cell, unsigned gid, const Probe &probe) {
        const auto result = audit_joins(cell, options);
        if (!result.audit)
            throw std::runtime_error("Join audit stopped at glyph " + std::to_string(gid));
        const auto &audit = *result.audit;
        within += audit.within;
        outside += audit.outside_corners;
        stationary += audit.stationary_corners;
        glyphs += !audit.findings.empty();
        for (const auto &issue : audit.findings) {
            const bool kink = issue.fault == JoinFault::kink;
            kinks += kink;
            other += !kink;
            const auto &[u, v] = issue.location;
            if (u.lower != u.upper || v.lower != v.upper)
                continue;
            const auto pair = derivatives(blend(cell, u.lower, v.lower), issue);
            if (replayed < 8)
                std::cout << "gid=" << gid << " contour=" << issue.contour << " segment=" << issue.segment
                          << " u=" << u.lower << " v=" << v.lower;
            if (kink) {
                const auto observed = pair.turn().value();
                const auto center = derivatives(blend(cell, Rational(1, 2), Rational(1, 2)), issue).turn().value();
                const auto &peak = issue.peak_tangent.value();
                if (observed <= options.max_tangent || observed > peak.upper || center > peak.upper)
                    throw std::runtime_error("Join replay failed at glyph " + std::to_string(gid));
                missed += center <= options.max_tangent;
                if (replayed < 8) {
                    std::cout << " tangent=" << observed << " center=" << center
                              << " peak=[" << peak.lower << ',' << peak.upper << ']';
                    const auto instance = probe(gid, u.lower, v.lower);
                    if (instance && compatibility(cell.p00, *instance).compatible) {
                        if (const auto sampled = derivatives(*instance, issue).turn())
                            std::cout << " freetype_tangent=" << *sampled;
                    }
                }
            } else {
                const bool incoming = issue.fault == JoinFault::stationary_incoming;
                const bool nonacute = issue.fault == JoinFault::nonacute;
                const bool valid = nonacute ? !pair.turn() : (incoming ? pair.a : pair.b) == Point{};
                if (!valid)
                    throw std::runtime_error("Derivative replay failed at glyph " + std::to_string(gid));
                if (replayed < 8) {
                    const auto *stop = incoming ? "stationary_incoming" : "stationary_outgoing";
                    std::cout << " fault=" << (nonacute ? "nonacute" : stop);
                }
            }
            if (replayed < 8)
                std::cout << '\n';
            ++replayed;
        }
    }

    void print() const {
        std::cout << "max_tangent=" << options.max_tangent << " within=" << within
                  << " stationary_corners=" << stationary << " outside_corners=" << outside
                  << " affected_glyphs=" << glyphs << " kinks=" << kinks << " other_faults=" << other
                  << " replayed_findings=" << replayed << " kinks_missed_at_center=" << missed << '\n';
    }
};

} // namespace glyphometry::experiments
