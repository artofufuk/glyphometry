#include "internal.hpp"
#include <algorithm>

namespace glyphometry::verification::internal {
namespace {
// Horizontal ray to +infinity. If an entire Bezier hull is strictly to the
// right, all internal up/down crossings telescope to the endpoint level change.
int ray(const Segment& curve, const Point& p, unsigned depth, Budget& budget) {
    budget.visit();
    bool left=true, right=true, below=true, above=true;
    for (const Point& q : curve) {
        left &= q.x < p.x;
        right &= q.x > p.x;
        below &= q.y < p.y;
        above &= q.y > p.y;
    }
    if (left || below || above) return 0;
    const Point& a = curve.front();
    const Point& b = curve.back();
    const int direction = int(b.y>p.y) - int(a.y>p.y);
    if (right) return direction;
    need(a != p && b != p, "point on boundary trace");
    if (curve.size()==2) {
        need(a.y != b.y, "point on horizontal trace");
        const Rational hit = a.x+(p.y-a.y)*(b.x-a.x)/(b.y-a.y);
        need(hit != p.x, "point on linear trace");
        return hit>p.x ? direction : 0;
    }
    need(depth<56, "unresolved boundary membership");
    Segment row = curve, low, high;
    while (row.size()>1) {
        low.push_back(row.front());
        high.push_back(row.back());
        for (std::size_t k=0;k+1<row.size();++k)
            row[k] = {(row[k].x+row[k+1].x)/2,(row[k].y+row[k+1].y)/2};
        row.pop_back();
    }
    low.push_back(row.front());
    high.push_back(row.front());
    std::reverse(high.begin(),high.end());
    int l = ray(low,p,depth+1,budget);
    return l + ray(high,p,depth+1,budget);
}
}

void replay_difference(const std::array<Outline,2>& inputs, const json::value& proof, Budget& budget) {
    const auto& obj = object(proof,{"point","winding"});
    const auto p = point(obj.at("point"),budget);
    const auto& signed_counts = array(obj.at("winding"),2);
    int wind[2]{};
    for (unsigned i=0;i<2;++i) {
        for (const auto& c : inputs[i].contours)
            for (const auto& edge : c) wind[i] += ray(edge,p,0,budget);
        need((signed_counts[i].is_int64() || signed_counts[i].is_uint64()) &&
             signed_counts[i].to_number<int>() == wind[i], "signed winding mismatch");
    }
    need((wind[0] == 0) != (wind[1] == 0), "witness has equal fill membership");
}
}
