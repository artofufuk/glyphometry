#pragma once

#include <glyphometry/gap_verifier.hpp>
#include <boost/json.hpp>

namespace clearance_change {
inline boost::json::array bounds(const glyphometry::GapInterval& gap) {
    return {gap.lower.str(), gap.upper.str()};
}

inline boost::json::object compare(const glyphometry::verification::VerifiedClearance& before,
                                   const glyphometry::verification::VerifiedClearance& after) {
    if (before.body.units_per_em != after.body.units_per_em)
        return {{"status", "rejected"}, {"reason", "different comparison units per em"}};
    if (before.body.frame != after.body.frame)
        return {{"status", "rejected"}, {"reason", "different comparison frames"}};
    const bool identical = before.body.contours == after.body.contours && before.mark.contours == after.mark.contours;
    const auto& a = before.signed_bounds;
    const auto& b = after.signed_bounds;
    if (identical && (a.upper < b.lower || b.upper < a.lower))
        return {{"status", "rejected"}, {"reason", "inconsistent bounds for identical effective outlines"}};
    glyphometry::GapInterval delta{0, 0};
    if (!identical) delta = {b.lower - a.upper, b.upper - a.lower};
    const char* direction = "indeterminate";
    if (delta.lower > 0) direction = "increased";
    else if (delta.upper < 0) direction = "decreased";
    else if (delta.lower == 0 && delta.upper == 0) direction = "unchanged";
    return {{"status", "verified"}, {"before", bounds(a)}, {"after", bounds(b)},
            {"delta", bounds(delta)}, {"direction", direction},
            {"basis", identical ? "identical-effective-outlines" : "intervals"},
            {"comparison_upm", before.body.units_per_em}, {"frame", before.body.frame}};
}
}
