#include "internal.hpp"
#include <algorithm>
#include <array>
#include <optional>

namespace glyphometry::verification::internal {
namespace {
struct Span { std::size_t segment; Rational start, end; };

Span span(const json::value& v, std::size_t count, bool backwards, Budget& budget) {
    const auto& values = array(v,3);
    Span s{index(values[0],count-1),rational(values[1],budget),rational(values[2],budget)};
    need(s.start >= 0 && s.start <= 1 && s.end >= 0 && s.end <= 1 &&
         (backwards ? s.start > s.end : s.start < s.end), "invalid parameter interval");
    return s;
}
// Successive intervals must tile a directed contour and make exactly one
// circuit. This test needs no common original segment start across the pair.
struct Circuit {
    std::size_t count;
    bool reverse;
    std::optional<Span> first{}, last{};
    std::size_t edges{};
    void join(const Span& a, const Span& b) {
        if (a.end == (reverse ? 0 : 1)) {
            auto next = reverse ? (a.segment+count-1)%count : (a.segment+1)%count;
            need(b.segment == next && b.start == (reverse ? 1 : 0), "missing or repeated segment");
            ++edges;
        } else {
            need(a.segment == b.segment && a.end == b.start, "interval gap or overlap");
        }
    }
    void add(const Span& s) {
        if (last) join(*last,s);
        else first = s;
        last = s;
    }
    void finish() {
        need(first.has_value(), "empty piece sequence");
        join(*last,*first);
        need(edges == count, "incomplete or duplicate contour traversal");
    }
};
Point at(const Segment& s, const Rational& t) {
    if (t == 0) return s.front();
    if (t == 1) return s.back();
    std::array<Point,4> row{};
    std::copy(s.begin(),s.end(),row.begin());
    for (std::size_t n=s.size()-1; n>0; --n)
        for (std::size_t j=0;j<n;++j)
            row[j] = {row[j].x+(row[j+1].x-row[j].x)*t,row[j].y+(row[j+1].y-row[j].y)*t};
    return row[0];
}
void identical(const Segment& a, const Span& p, const Segment& b, const Span& q) {
    // Degree d restrictions agree identically iff their difference has d+1
    // distinct roots. All sample locations and evaluations are rational.
    const auto degree = std::max(a.size(),b.size())-1;
    for (std::size_t k=0;k<=degree;++k) {
        const Rational t = Rational(k)/degree;
        need(at(a,p.start+(p.end-p.start)*t) == at(b,q.start+(q.end-q.start)*t),
             "polynomial restrictions disagree");
    }
}
}

void replay_representation(const std::array<Outline,2>& inputs, const json::value& proof, Budget& budget) {
    const auto& obj = object(proof,{"reversed","contours"});
    const bool reverse = obj.at("reversed").as_bool();
    const auto& matches = obj.at("contours").as_array();
    const auto count = inputs[0].contours.size();
    need(count == inputs[1].contours.size() && count == matches.size(), "incomplete contour pairing");
    std::vector<bool> used_a(count), used_b(count);
    std::size_t total_pieces = 0;
    for (const auto& v : matches) {
        const auto& m = object(v,{"left","right","pieces"});
        auto i = index(m.at("left"),count-1), j = index(m.at("right"),count-1);
        need(!used_a[i] && !used_b[j], "repeated contour");
        used_a[i] = used_b[j] = true;
        const auto& a = inputs[0].contours[i];
        const auto& b = inputs[1].contours[j];
        Circuit ca{a.size(),false}, cb{b.size(),reverse};
        const auto& pieces = m.at("pieces").as_array();
        need(pieces.size() <= budget.limits.pieces-total_pieces, "piece budget");
        total_pieces += pieces.size();
        for (const auto& piece : pieces) {
            budget.poll();
            const auto& pair = array(piece,2);
            const auto p = span(pair[0],a.size(),false,budget), q = span(pair[1],b.size(),reverse,budget);
            ca.add(p);
            cb.add(q);
            identical(a[p.segment],p,b[q.segment],q);
        }
        ca.finish();
        cb.finish();
    }
}
}
