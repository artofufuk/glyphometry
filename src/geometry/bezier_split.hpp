#pragma once

#include <glyphometry/geometry.hpp>
#include <algorithm>
#include <utility>

namespace glyphometry::detail {

// Both exact subcurves share the point at parameter 1/2. Each de Casteljau
// level contributes one control to each child.
inline std::pair<Segment, Segment> halves(Segment row) {
    Segment left{row.front()}, right{row.back()};
    while (row.size() > 1) {
        for (std::size_t i = 1; i < row.size(); ++i)
            row[i-1] = {(row[i-1].x + row[i].x)/2, (row[i-1].y + row[i].y)/2};
        row.pop_back();
        left.push_back(row.front());
        right.push_back(row.back());
    }
    std::reverse(right.begin(), right.end());
    return {std::move(left), std::move(right)};
}

} // namespace glyphometry::detail
