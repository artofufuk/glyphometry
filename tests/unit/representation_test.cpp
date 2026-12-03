#include <glyphometry/representation.hpp>
#ifdef GLYPHOMETRY_TEST_VERIFY
#include <glyphometry/verifier.hpp>
#endif
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace glyphometry;
void check(bool ok, std::string_view message) {
    if (!ok) throw std::runtime_error(std::string(message));
}
Outline shape(Contour contour) {
    Outline result;
    result.contours.push_back(std::move(contour));
    return result;
}
RepresentationProof proved(const Outline& a, const Outline& b) {
    auto r = compare_representation(a,b);
    check(r.decision == Decision::proved_equal && r.proof, "missing representation proof");
    check(r.verification == VerificationStatus::not_run, "producer self certification");
#ifdef GLYPHOMETRY_TEST_VERIFY
    verification::Inputs inputs;
    inputs.left.raw = a;
    inputs.right.raw = b;
    inputs.comparison_upm = a.units_per_em;
    inputs.mapping = "representation-fixture";
    auto verdict = verification::verify_serialized(verification::encode_inputs(inputs),
                                                  verification::encode_representation(inputs,*r.proof));
    check(verdict.accepted, verdict.reason);
#endif
    return std::move(*r.proof);
}
Point at(const Rational& t) { return {12*t, 24*t*(1-t)}; }
// Analytic restriction of B(t) = (12t,24t(1-t)), using its left tangent.
Segment arc(const Rational& a, const Rational& b) {
    Point start = at(a), end = at(b);
    return {start, {start.x + 6*(b-a), start.y + 12*(1-2*a)*(b-a)}, end};
}
Segment elevate(const Segment& segment) {
    Segment elevated{segment.front()};
    for (std::size_t i = 1; i < segment.size(); ++i) {
        const Rational w(i,segment.size());
        elevated.push_back({w*segment[i-1].x + (1-w)*segment[i].x,
                            w*segment[i-1].y + (1-w)*segment[i].y});
    }
    elevated.push_back(segment.back());
    return elevated;
}
Contour reversed(Contour contour) {
    std::reverse(contour.begin(), contour.end());
    for (auto& s : contour) std::reverse(s.begin(), s.end());
    return contour;
}
Outline arch(std::vector<Rational> knots, bool elevated = false) {
    Contour contour;
    for (std::size_t i = 1; i < knots.size(); ++i) {
        auto segment = arc(knots[i - 1], knots[i]);
        contour.push_back(elevated ? elevate(segment) : segment);
    }
    contour.push_back({at(1), at(0)});
    return shape(std::move(contour));
}
void rational_transformations() {
    const auto historic = shape({{{0,0},{5,10},{10,0}}, {{10,0},{0,0}}});
    const auto historic_split = shape({{{0,0},{Rational(5,2),5},{5,5}},
                                       {{5,5},{Rational(15,2),5},{10,0}}, {{10,0},{0,0}}});
    proved(historic,historic_split);
    const auto a = arch({0,1});
    const Rational one_third(1,3), five_sevenths(5,7);
    for (const Rational& cut : {Rational(1,2), one_third, five_sevenths, Rational(14,31)}) {
        auto b = arch({0,cut,1}, true);
        auto proof = proved(a,b);
        check(!proof.reversed && proof.contours[0].pieces.size() == 3 &&
              proof.contours[0].pieces[0].left.end == cut, "cut value");
        proved(b,a);
    }
    const auto left = arch({0,one_third,1});
    auto right = arch({0,five_sevenths,1},true);
    std::rotate(right.contours[0].begin(), right.contours[0].begin()+1, right.contours[0].end());
    right.contours[0] = reversed(right.contours[0]);
    auto proof = proved(left,right);
    check(proof.reversed && proof.contours[0].pieces.size() == 4, "cross-cut cyclic alignment");
    auto shifted = right;
    for (auto& segment : shifted.contours[0])
        if (segment.size() == 4) { segment[1].y += Rational(1,65537); break; }
    check(!compare_representation(left,shifted).proof, "perturbation accepted");
    check(compare_region(left,shifted).decision != Decision::proved_equal, "perturbed region reported equal");
}
void stationary_knots() {
    const Rational u(2,5);
    auto a = shape({{{0,0},{0,0},{0,0},{1,0}}, {{1,0},{0,0}}});
    auto b = shape({{{0,0},{0,0},{0,0},{u*u*u,0}},
                    {{u*u*u,0},{u*u,0},{u,0},{1,0}}, {{1,0},{0,0}}});
    proved(a,b);
    a = shape({{{0,0},{0,0},{1,0}}, {{1,0},{0,0}}});
    b = shape({{{0,0},{0,0},{u*u,0}}, {{u*u,0},{u,0},{1,0}}, {{1,0},{0,0}}});
    proved(a,b);
    const auto retrace = shape({{{0,0},{3,0},{1,0}}, {{1,0},{0,0}}});
    const auto line = shape({{{0,0},{1,0}}, {{1,0},{0,0}}});
    check(!compare_representation(retrace,line).proof, "collinear retrace collapsed to line");
}
void constant_subdivisions() {
    const Point p{0,0};
    const Segment hold{p,p,p};
    auto a = arch({0,1});
    a.contours[0].insert(a.contours[0].begin(), hold);
    auto b = arch({0,Rational(1,2),1});
    auto& segments = b.contours[0];
    segments.insert(segments.begin(), {Segment{p,p}, hold, Segment{p,p,p,p}});
    const auto proof = proved(a,b);
    const auto& pieces = proof.contours.front().pieces;
    check(pieces.size() == 6, "constant and nonconstant splits must cover six pieces");
    check(pieces[0].left.end == Rational(1,3) && pieces[1].left.end == Rational(2,3),
          "constant interval did not tile the original record");
    check(compare_region(a,b).proof.has_value(), "fill comparison missed constant-run proof");
    proved(b,a);
    std::rotate(segments.begin(), segments.begin()+1, segments.end());
    segments = reversed(segments);
    check(proved(a,b).reversed, "reversed constant run crossing the cyclic seam");

    const auto short_run = shape({hold, hold});
    const auto long_run = shape({hold, hold, hold, hold, hold});
    check(proved(short_run,long_run).contours.front().pieces.size() == 5,
          "all-constant contour needs only one piece per longer-side record");
    ComparisonLimits limits;
    limits.max_certificate_pieces = 4;
    check(compare_representation(short_run,long_run,limits).stop_reason == StopReason::certificate_limit,
          "constant-run pieces ignored the certificate budget");
    check(!compare_representation(a,arch({0,1})).proof, "unpaired hold omitted from traversal");
    auto loop = long_run;
    loop.contours[0][1] = {p,{1,2},{2,1},p};
    check(!compare_representation(short_run,loop).proof, "closed cubic mistaken for a constant");
}
void fill_scope() {
    const Contour outer = {{{0,0},{10,0}},{{10,0},{10,10}},{{10,10},{0,10}},{{0,10},{0,0}}};
    const Contour inner = {{{2,2},{2,3}},{{2,3},{3,3}},{{3,3},{3,2}},{{3,2},{2,2}}};
    Outline a;
    a.contours = {outer,inner};
    Outline b;
    b.contours = {reversed(inner),reversed(outer)};
    check(proved(a,b).reversed, "global reversal with reordered contours");
    b.contours[0] = inner;
    check(!compare_representation(a,b).proof, "reversing a single nested contour");
    auto r = compare_region(a,b);
    check(r.decision == Decision::proved_different && r.detail.witness && r.detail.winding, "nested winding");
    Outline empty;
    check(proved(empty,empty).contours.empty(), "empty proof");
    auto point = shape({{{1,1},{1,1}}});
    auto cubic_point = shape({{{1,1},{1,1},{1,1},{1,1}}});
    proved(point,cubic_point);
    check(!compare_representation(point,empty).proof, "missing degenerate segment coverage");
}
void result_contract() {
    const auto a = arch({0,1}), b = arch({0,Rational(1,3),1},true);
    ComparisonLimits limits;
    limits.max_certificate_pieces = 2;
    check(compare_representation(a,b,limits).stop_reason == StopReason::certificate_limit, "certificate budget");
    limits = {};
    limits.max_work = 1;
    check(compare_region(a,b,limits).stop_reason == StopReason::work_limit, "work budget");
    limits = {};
    limits.max_coordinate_bits = 1;
    check(compare_representation(a,b,limits).stop_reason == StopReason::coordinate_bits, "coordinate budget");
    limits = {};
    limits.max_intermediate_bits = 1;
    check(compare_representation(a,b,limits).stop_reason == StopReason::intermediate_bits, "rational budget");
    limits = {};
    limits.max_segments = 1;
    check(compare_region(a,b,limits).stop_reason == StopReason::segment_limit, "input segments");
    limits = {};
    limits.max_search_segments = 1;
    check(compare_region(a,b,limits).proof.has_value(), "independent representation budget");
    std::stop_source cancel;
    cancel.request_stop();
    check(compare_region(a,b,{},cancel.get_token()).stop_reason == StopReason::cancelled, "cancellation");
    auto invalid = b;
    invalid.contours[0][0].clear();
    check(compare_region(a,invalid).input_status == InputStatus::invalid, "invalid primitive");
    auto incompatible = b;
    incompatible.units_per_em = 2048;
    check(compare_region(a,incompatible).input_status == InputStatus::unsupported, "incompatible units");
    const auto first = compare_representation(a,b), second = compare_representation(a,b);
    check(first.stats.work == second.stats.work && first.stats.certificate_pieces == second.stats.certificate_pieces,
          "nondeterministic fixed-budget work");
}
void spatial_difference() {
    const auto a = arch({0,1});
    auto b = a;
    b.contours[0][0][1].x += Rational(1,32);
    ComparisonLimits legacy;
    legacy.enable_spatial_witness = false;
    const auto previous = compare_region(a,b,legacy);
    check(previous.decision == Decision::inconclusive && previous.stats.spatial_work == 0,
          "controlled change already resolved by old path");
    const auto found = compare_region(a,b);
    check(found.detail.method == "spatial_cell_witness" && found.detail.witness_cell &&
          found.detail.winding && found.detail.witness, "missing spatial witness");
    const auto &cell = *found.detail.witness_cell;
    const auto &p = *found.detail.witness;
    check(cell[0] < p.x && p.x < cell[2] && cell[1] < p.y && p.y < cell[3], "noninterior point");
    for (int i : {1,2,3})
        for (int j : {1,2,3}) {
            Point inside{cell[0] + (cell[2]-cell[0])*i/4, cell[1] + (cell[3]-cell[1])*j/4};
            check(winding_at(a, inside) == (*found.detail.winding)[0] &&
                  winding_at(b, inside) == (*found.detail.winding)[1], "wrong open-cell winding");
        }
    check(found.stats.spatial_work > 0 && found.stats.spatial_queries == 1 &&
          found.stats.spatial_work == found.stats.work - previous.stats.work, "unaccounted search");
    const auto duplicate = compare_region(a,b);
    check(duplicate.detail.witness_cell == found.detail.witness_cell &&
          duplicate.stats.work == found.stats.work, "unstable deterministic search");
    check(compare(a,b).witness == found.detail.witness, "scan entry point missed search");
#ifdef GLYPHOMETRY_TEST_VERIFY
    verification::Inputs inputs;
    inputs.left.raw = a;
    inputs.right.raw = b;
    inputs.comparison_upm = a.units_per_em;
    const auto evidence = verification::encode_difference(inputs, p, *found.detail.winding);
    const auto verdict = verification::verify_serialized(verification::encode_inputs(inputs), evidence);
    check(verdict.accepted, verdict.reason);
#endif
    ComparisonLimits limited;
    limited.max_work = previous.stats.work + 5;
    const auto stopped = compare_region(a,b,limited);
    check(stopped.decision == Decision::inconclusive && stopped.stop_reason == StopReason::work_limit &&
          stopped.stats.spatial_work == 5 && !stopped.detail.witness, "shared work ceiling");
    limited = {};
    limited.max_spatial_rows = 0;
    check(compare_region(a,b,limited).detail.reason.ends_with("spatial_row_limit"), "row limit");
    limited = {};
    limited.max_spatial_cells = 0;
    check(compare_region(a,b,limited).detail.reason.ends_with("spatial_cell_limit"), "cell limit");
    // Doubling winding magnitude changes the primitive multiset but preserves nonzero fill.
    b = a;
    b.contours.push_back(a.contours[0]);
    const auto doubled = compare_region(a,b);
    check(doubled.decision == Decision::inconclusive && !doubled.detail.witness &&
          doubled.stats.spatial_cells > 0, "search invented a proof for doubled winding");
    b = a;
    b.contours[0][0][1].x += Rational(1,boost::multiprecision::cpp_int(1)<<80);
    check(compare_region(a,b).decision == Decision::inconclusive, "subresolution difference treated as equal");
}
} // namespace
int main() {
    try {
        rational_transformations();
        stationary_knots();
        constant_subdivisions();
        fill_scope();
        result_contract();
        spatial_difference();
    } catch(const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
