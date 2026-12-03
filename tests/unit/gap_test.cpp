#include <algorithm>
#include <boost/json.hpp>
#include <filesystem>
#include <fstream>
#include <glyphometry/gap_verifier.hpp>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
namespace verify = glyphometry::verification;
namespace json = boost::json;
namespace fs = std::filesystem;
void require(bool condition, const char *why) {
  if (!condition)
    throw std::runtime_error(why);
}
Contour polygon(std::vector<Point> p) {
  Contour result;
  for (std::size_t i = 0; i < p.size(); ++i)
    result.push_back({p[i], p[(i + 1) % p.size()]});
  return result;
}
Outline shape(Contour c) {
  Outline result;
  result.contours.push_back(std::move(c));
  return result;
}
Outline rect(Rational x, Rational y, Rational w, Rational h) {
  return shape(polygon({{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}));
}
Outline point(Rational x, Rational y) { return shape({{{x, y}, {x, y}}}); }
verify::Inputs inputs(const Outline &a, const Outline &b) {
  verify::Inputs in;
  in.left.raw = a;
  in.right.raw = b;
  in.comparison_upm = a.units_per_em;
  in.left.glyph = "body";
  in.right.glyph = "mark";
  in.mapping = "clearance-fixture/v1";
  return in;
}
void write(const fs::path &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary);
  file << text << '\n';
  if (!file)
    throw std::runtime_error("cannot write clearance evidence");
}
void replay(const verify::Inputs &in, const std::string &proof) {
  auto result = verify::verify_serialized(verify::encode_inputs(in), proof);
  if (!result.accepted)
    throw std::runtime_error("clearance replay: " + result.reason);
}
void check_exact(const Outline &a, const Outline &b, const Rational &expected) {
  auto r = raw_trace_distance_squared(a, b);
  require(r.status == GapStatus::exact &&
              r.bounds == GapInterval{expected, expected} && r.certificate,
          "raw minimum differs from analytic result");
  auto in = inputs(a, b);
  replay(in, verify::encode_raw_distance(in, *r.certificate));
}
void check_vertical(const Outline &a, const Outline &b,
                    const Rational &expected) {
  auto r = local_vertical_clearance(a, b);
  require(r.status == GapStatus::exact &&
              r.bounds == GapInterval{expected, expected} && r.certificate,
          "vertical infimum differs from analytic result");
  auto in = inputs(a, b);
  replay(in, verify::encode_vertical_gap(in, *r.certificate));
}
void reject(const std::string &in, json::value e) {
  require(!verify::verify_serialized(in, json::serialize(e)).accepted,
          "accepted tampered clearance record");
}
void relations() {
  const auto body = rect(0, 0, 10, 10), inner = rect(2, 2, 1, 1);
  auto tiny = Rational(1) / 100000;
  auto near = rect(2, 10 + tiny, 1, 1), touching = rect(10, 10, 1, 1);
  require(classify_convex_regions(body, inner) ==
              ConvexRelation::body_strictly_contains_mark,
          "strict containment");
  require(classify_convex_regions(inner, body) ==
              ConvexRelation::mark_strictly_contains_body,
          "reverse containment");
  require(classify_convex_regions(body, near) == ConvexRelation::disjoint,
          "near separated regions");
  require(classify_convex_regions(body, touching) == ConvexRelation::touching,
          "point contact");
  require(classify_convex_regions(body, rect(2, 10, 1, 1)) ==
              ConvexRelation::touching,
          "edge contact");
  require(classify_convex_regions(body, rect(9, 9, 2, 2)) ==
              ConvexRelation::interiors_overlap,
          "overlap");
  require(classify_convex_regions(body, body) == ConvexRelation::equal,
          "equal filled polygon");
  check_exact(body, inner, 4);
  check_exact(body, near, tiny * tiny);
  check_exact(body, touching, 0);
  check_vertical(body, touching, 0);
  check_vertical(body, inner, -8);
  check_vertical(body, near, tiny);
  const auto miss = local_vertical_clearance(body, rect(11, 0, 1, 1));
  require(!miss.bounds && miss.status == GapStatus::no_common_x,
          "undefined disjoint x domains");
  const auto empty = raw_trace_distance_squared(Outline{}, inner);
  require(!empty.bounds && empty.status == GapStatus::empty_set,
          "empty trace set");
  const auto empty_v = local_vertical_clearance(body, Outline{});
  require(!empty_v.bounds && empty_v.status == GapStatus::empty_set,
          "empty vertical domain");

  const auto diagonal = shape(polygon({{0, 0}, {4, 0}, {4, 4}})),
             mark = rect(0, 3, 1, 1);
  // Vertical difference is 3 - 1 at x=1. Euclidean closest point (2,2)
  // lies in the diagonal edge. Bounding box subtraction would incorrectly give
  // -1.
  check_exact(diagonal, mark, 2);
  check_vertical(diagonal, mark, 2);
  const auto crossing = shape(polygon({{0, 0}, {4, 4}}));
  check_exact(crossing, shape(polygon({{1, 3}, {3, 1}})), 0);
  check_exact(crossing, shape(polygon({{2, 2}, {6, 6}})), 0);
  check_exact(point(1, 2), point(4, 6), 25);
}
void envelopes(const std::optional<fs::path> &out) {
  auto body = rect(0, 0, 10, 10);
  auto reverse_hole = polygon({{2, 2}, {2, 8}, {8, 8}, {8, 2}});
  body.contours.insert(body.contours.begin(), reverse_hole);
  auto marks = rect(2, 13, 1, 2);
  marks.contours.push_back(rect(7, 15, 1, 2).contours.front());
  check_vertical(body, marks, 3);
  require(classify_convex_regions(body, marks) == ConvexRelation::unknown,
          "annulus topology overclaim");
  std::reverse(marks.contours.begin(), marks.contours.end());
  check_vertical(body, marks, 3);
  auto inside = rect(3, 3, 1, 1);
  check_exact(body, inside,
              1); // Hole trace is deliberately part of raw selection.
  auto cancelled = rect(0, 0, 10, 10);
  cancelled.contours.push_back(polygon({{0, 0}, {0, 10}, {10, 10}, {10, 0}}));
  check_exact(cancelled, rect(10, 3, 1, 1), 0);
  auto encoded = inputs(body, marks);
  auto e = verify::encode_vertical_gap(
      encoded, *local_vertical_clearance(body, marks).certificate);
  auto bad = json::parse(e);
  bad.at("proof").at("signed_gap") = "4";
  reject(verify::encode_inputs(encoded), bad);
  auto concave = shape(polygon({{0, 0}, {5, 0}, {2, 2}, {5, 5}, {0, 5}}));
  auto crossing = shape(polygon({{0, 0}, {5, 5}, {5, 0}, {0, 5}}));
  auto outside = shape(polygon({{0, 0}, {10, 0}, {0, 10}}));
  outside.contours.push_back(rect(7, 7, 1, 1).contours.front());
  auto occluded = body;
  occluded.contours.push_back(rect(5, 15, 5, 1).contours.front());
  for (const auto &unsupported :
       {cancelled, concave, crossing, outside, occluded}) {
    auto r = local_vertical_clearance(unsupported, marks);
    require(r.status == GapStatus::unsupported_envelope && !r.bounds,
            "unsafe exterior acceptance");
    auto forged = inputs(unsupported, marks);
    require(!verify::verify_serialized(verify::encode_inputs(forged),
                                       verify::encode_vertical_gap(forged, {3}))
                 .accepted,
            "unsafe vertical replay");
  }
  if (out) {
    write(*out / "vertical-inputs.json", verify::encode_inputs(encoded));
    write(*out / "vertical-proof.json", e);
  }
}
void curves(const std::optional<fs::path> &out) {
  // x=3t-1, y=x^2. Distance to (0,-1) has square x^2+(x^2+1)^2
  // with minimum 1 at t=1/3. The closing line is above y=1.
  Outline parabola =
      shape({{{-1, 1}, {Rational(1) / 2, -2}, {2, 4}}, {{2, 4}, {-1, 1}}});
  auto dot = point(0, -1);
  auto in = inputs(parabola, dot);
  GapLimits l;
  l.squared_tolerance = 0;
  Rational previous_lower = 0, previous_upper = 100;
  std::string saved;
  json::array refinements;
  for (unsigned n : {2, 8, 16, 32, 64}) {
    l.max_nodes = n;
    auto r = raw_trace_distance_squared(parabola, dot, l);
    require(r.bounds && r.certificate && r.visited <= n,
            "budget lost partial bounds");
    require(previous_lower <= r.bounds->lower && r.bounds->lower <= 1 &&
                1 <= r.bounds->upper && r.bounds->upper <= previous_upper,
            "non-enclosing or non-nested refinement");
    previous_lower = r.bounds->lower;
    previous_upper = r.bounds->upper;
    saved = verify::encode_raw_distance(in, *r.certificate);
    replay(in, saved);
    refinements.emplace_back(
        json::object{{"max_nodes", n},
                     {"visited", r.visited},
                     {"stop", gap_status_name(r.status)},
                     {"lower", previous_lower.str()},
                     {"upper", previous_upper.str()},
                     {"width", Rational(previous_upper - previous_lower).str()},
                     {"verification", "verified"}});
  }
  require(previous_upper - previous_lower < Rational(1) / 100 &&
              previous_upper > 1,
          "non-dyadic refinement");
  auto raw = verify::encode_inputs(in);
  auto good = json::parse(saved);
  auto bad = good;
  bad.at("proof").at("squared").at(0) = "2";
  reject(raw, bad);
  bad = good;
  bad.at("proof").at("squared").at(1) = "11";
  reject(raw, bad);
  bad = good;
  bad.at("proof").at("attained").at(1) = "3/2";
  reject(raw, bad);
  bad = good;
  bad.at("proof").at("partition").as_array().pop_back();
  reject(raw, bad);
  bad = good;
  bad.at("proof").at("partition").at(0).as_string().pop_back();
  reject(raw, bad);
  bad = good;
  bad.at("proof").at("partition").at(0).as_string().push_back('.');
  reject(raw, bad);
  bad = good;
  bad.at("proof").at("partition").at(0) = "x";
  reject(raw, bad);
  bad = good;
  bad.at("proof").at("partition").at(0) = std::string(80, 'a');
  reject(raw, bad);
  verify::VerifyLimits limited;
  limited.pieces = 1;
  require(!verify::verify_serialized(raw, saved, limited).accepted,
          "oversized cover accepted");
  l.max_nodes = 1;
  require(!raw_trace_distance_squared(parabola, dot, l).bounds,
          "omitted root produced bound");
  if (out) {
    write(*out / "curve-inputs.json", raw);
    write(*out / "curve-proof.json", saved);
    write(*out / "refinement.json",
          json::serialize(
              json::object{{"schema", "glyphometry.clearance-refinement/1"},
                           {"inputs", "curve-inputs.json"},
                           {"unit", "font-unit-squared"},
                           {"analytic_minimum", "1"},
                           {"max_depth", l.max_depth},
                           {"squared_tolerance", l.squared_tolerance.str()},
                           {"runs", refinements}}));
    std::cout << "parabola squared interval [" << previous_lower << ", "
              << previous_upper << "]\n";
  }
  auto symmetric = shape({{{0, 0}, {1, 2}, {2, 0}}, {{2, 0}, {0, 0}}});
  GapLimits exact;
  exact.squared_tolerance = 0;
  auto tangent = point(1, 1);
  auto t = raw_trace_distance_squared(symmetric, tangent, exact);
  require(t.status == GapStatus::exact && t.bounds == GapInterval{0, 0},
          "quadratic tangency at midpoint");
  auto ti = inputs(symmetric, tangent);
  replay(ti, verify::encode_raw_distance(ti, *t.certificate));
  // The cap has a horizontal tangent at (1,1). The rectangle is filled above
  // that same point, and its bottom edge contains it in its relative interior.
  auto tangent_mark = rect(Rational(1) / 2, 1, 1, 1);
  auto contact = raw_trace_distance_squared(symmetric, tangent_mark, exact);
  require(contact.bounds == GapInterval{0, 0},
          "analytic curve to filled rectangle tangency");
  auto pair = inputs(symmetric, tangent_mark);
  replay(pair, verify::encode_raw_distance(pair, *contact.certificate));
  require(!local_vertical_clearance(symmetric, rect(0, 5, 2, 1)).bounds,
          "curved envelope unsupported");
  auto separated_x = local_vertical_clearance(symmetric, rect(4, 5, 2, 1));
  require(separated_x.status == GapStatus::no_common_x && !separated_x.bounds,
          "disjoint curve projections have no vertical observation");
  check_exact(shape({{{0, 0}, {0, 0}, {0, 0}, {0, 0}}}), point(1, 1), 2);
  // The cubic arch is a degree elevation of the quadratic arch with peak (1,1).
  auto cubic = shape({{{0, 0},
                       {Rational(2) / 3, Rational(4) / 3},
                       {Rational(4) / 3, Rational(4) / 3},
                       {2, 0}},
                      {{2, 0}, {0, 0}}});
  auto cu = raw_trace_distance_squared(cubic, point(1, 2), exact);
  require(cu.bounds == GapInterval{1, 1}, "cubic analytic peak");
  auto ci = inputs(cubic, point(1, 2));
  replay(ci, verify::encode_raw_distance(ci, *cu.certificate));
}
void limits() {
  auto a = rect(0, 0, 1, 1), b = rect(2, 2, 1, 1);
  auto invalid = a;
  invalid.contours[0][0].pop_back();
  require(raw_trace_distance_squared(invalid, b).status ==
              GapStatus::invalid_input,
          "invalid segment");
  auto other = b;
  other.units_per_em = 2000;
  require(local_vertical_clearance(a, other).status ==
              GapStatus::incompatible_frame,
          "UPM mismatch");
  GapLimits l;
  l.max_input_bits = 1;
  require(raw_trace_distance_squared(a, b, l).status == GapStatus::bit_limit,
          "input bit gate");
  l = {};
  l.max_intermediate_bits = 8;
  require(raw_trace_distance_squared(a, b, l).status == GapStatus::bit_limit,
          "intermediate bit gate");
  l = {};
  l.max_segments = 3;
  require(raw_trace_distance_squared(a, b, l).status ==
              GapStatus::segment_limit,
          "segment gate");
  l = {};
  std::stop_source stopped;
  stopped.request_stop();
  l.cancel = stopped.get_token();
  require(local_vertical_clearance(a, b, l).status == GapStatus::cancelled,
          "cancelled envelope");
  require(raw_trace_distance_squared(a, b, l).status == GapStatus::cancelled,
          "cancelled distance");
}
} // namespace
int main(int argc, char **argv) {
  try {
    std::optional<fs::path> out;
    if (argc == 2) {
      out = argv[1];
      fs::create_directories(*out);
    } else if (argc != 1)
      throw std::runtime_error("usage: gap_test [evidence-directory]");
    relations();
    envelopes(out);
    curves(out);
    limits();
    std::cout << "clearance fixtures, replay and corruption tests passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
