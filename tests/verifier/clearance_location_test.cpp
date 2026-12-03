#include <glyphometry/gap_verifier.hpp>

#include <algorithm>
#include <boost/json.hpp>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
namespace v = glyphometry::verification;
namespace json = boost::json;
using Locations = std::vector<GapInterval>;

void require(bool condition, const char *message) {
  if (!condition)
    throw std::runtime_error(message);
}

Contour polygon(std::initializer_list<Point> points) {
  std::vector<Point> p(points);
  Contour result;
  for (std::size_t i = 0; i < p.size(); ++i)
    result.push_back({p[i], p[(i + 1) % p.size()]});
  return result;
}

Contour rectangle(int left, int bottom, int right, int top) {
  return polygon({{left, bottom}, {right, bottom}, {right, top}, {left, top}});
}

v::Inputs selections(std::vector<Contour> body, std::vector<Contour> mark) {
  v::Inputs inputs;
  inputs.left.raw.contours = std::move(body);
  inputs.right.raw.contours = std::move(mark);
  return inputs;
}

bool contains(const Locations &ranges, const Rational &x) {
  return std::any_of(ranges.begin(), ranges.end(), [&](const GapInterval &r) {
    return r.lower <= x && x <= r.upper;
  });
}

void expect_replay(const v::Inputs &in, const std::string &doc, bool expected) {
  const auto result = v::verify_serialized(v::encode_inputs(in), doc);
  if (result.accepted != expected)
    throw std::runtime_error("unexpected location verdict: " + result.reason);
}

std::string checked_wire(const v::Inputs &in, const auto &result) {
  require(result.clearance.certificate.has_value(), "missing scalar certificate");
  const auto doc = v::encode_clearance_location(
      in, {*result.clearance.certificate, result.possible_x});
  expect_replay(in, doc, true);
  return doc;
}

std::string exact_polygon(const v::Inputs &in, int gap, const Locations &expected) {
  const auto result = local_vertical_clearance_location(in.left.raw, in.right.raw);
  require(result.clearance.bounds == GapInterval{gap, gap}, "wrong polygon minimum");
  require(result.location_status == GapStatus::exact && result.possible_x == expected,
          "wrong exact polygon minimizers");
  return checked_wire(in, result);
}

void polygon_controls() {
  const auto flat = selections({rectangle(-4, -1, 4, 0)}, {rectangle(-2, 3, 3, 4)});
  exact_polygon(flat, 3, {{-2, 3}});
  const auto plateau = local_vertical_clearance_location(flat.left.raw, flat.right.raw, {}, Rational(1, 2));
  require(plateau.location_status == GapStatus::exact && plateau.x_tolerance_met == false &&
          plateau.possible_x == Locations{{-2, 3}}, "flat optimum must retain its entire span");
  checked_wire(flat, plateau);

  const auto touch = selections({rectangle(-3, 0, 0, 4)}, {rectangle(0, 2, 3, 3)});
  exact_polygon(touch, -2, {{0, 0}});

  // Two roof tips are equally high. At x=0 the body has no contour at all.
  const Contour west = polygon({{-4, 0}, {-1, 0}, {-2, 2}});
  const Contour east = polygon({{1, 0}, {4, 0}, {2, 2}});
  const auto pair = selections({west, east}, {rectangle(-5, 6, 5, 7)});
  const auto doc = exact_polygon(pair, 4, {{-2, -2}, {2, 2}});
  const auto inputs = v::encode_inputs(pair);
  const auto typed = v::verify_clearance_location(inputs, doc);
  require(typed.measurement && typed.measurement->signed_bounds == GapInterval{4, 4} &&
          typed.measurement->possible_x == Locations{{-2, -2}, {2, 2}},
          "typed replay omitted a disconnected minimizer");
  auto altered = json::parse(doc);
  altered.at("proof").at("possible_x") = json::array{json::array{"-2", "2"}};
  expect_replay(pair, json::serialize(altered), false);
  require(!v::verify_clearance_location(inputs, json::serialize(altered)).measurement,
          "rejected cover exposed an authenticated measurement");
  altered = json::parse(doc);
  auto &ranges = altered.at("proof").at("possible_x").as_array();
  std::swap(ranges[0], ranges[1]);
  expect_replay(pair, json::serialize(altered), false);
  altered = json::parse(doc);
  altered.at("proof").at("clearance").at("signed_gap") = "5";
  expect_replay(pair, json::serialize(altered), false);

  const auto west_only = selections({west}, pair.right.raw.contours);
  const auto partial = json::parse(exact_polygon(west_only, 4, {{-2, -2}}));
  const auto rebound = v::wrap_evidence(pair, "clearance-location-v1", json::serialize(partial.at("proof")));
  expect_replay(pair, rebound, false);

  // One mark covers a level roof and another covers a tip, at the same gap.
  const auto mixed = selections({rectangle(-5, -1, -1, 2), east},
                                {rectangle(-4, 6, -2, 8), rectangle(1, 6, 4, 8)});
  exact_polygon(mixed, 4, {{-4, -2}, {2, 2}});
}

void curve_controls() {
  auto body = rectangle(0, -4, 4, 0);
  body[2] = {{4, 0}, {2, 4}, {0, 0}};
  const auto in = selections({body}, {rectangle(0, 5, 4, 6)});
  // x=4(1-t), y=8t(1-t); the unique maximum is y=2 at x=2.
  // Without subdivision the top control hull spans heights [0,4].
  // The mark floor is 5 and the vertical sides give an upper bound of 5.
  VerticalGapCertificate root;
  root.curve = CurveEnvelopeCertificate{0, 0, {0, 4}, {1, 5}, std::vector<std::string>(16, ".")};
  expect_replay(in, v::encode_clearance_location(in, {root, {{0, 4}}}), true);
  // The analytic singleton is true, but the supplied root trees cannot certify it.
  expect_replay(in, v::encode_clearance_location(in, {root, {{2, 2}}}), false);

  GapLimits limits;
  limits.vertical_tolerance = 4;
  limits.max_depth = 0;
  const Rational width(1, 2);
  const auto stopped = local_vertical_clearance_location(in.left.raw, in.right.raw, limits, width);
  require(stopped.location_status == GapStatus::depth_limit && stopped.x_tolerance_met == false,
          "location target at depth zero");
  require(stopped.possible_x == Locations{{0, 4}}, "root should retain the full possible domain");
  checked_wire(in, stopped);

  limits.max_depth = 24;
  GapLimits node_bound = limits;
  node_bound.max_nodes = stopped.clearance.visited;
  const auto no_split = local_vertical_clearance_location(in.left.raw, in.right.raw, node_bound, width);
  require(no_split.location_status == GapStatus::node_limit && no_split.x_tolerance_met == false &&
          no_split.possible_x == stopped.possible_x, "initialized node-limited cover");
  checked_wire(in, no_split);

  const auto fine = local_vertical_clearance_location(in.left.raw, in.right.raw, limits, width);
  require(fine.clearance.bounds && fine.clearance.bounds->lower <= 3 && fine.clearance.bounds->upper >= 3,
          "quadratic minimum outside height interval");
  require(fine.x_tolerance_met == true && contains(fine.possible_x, 2),
          "missing quadratic minimum after location refinement");
  for (const auto &r : fine.possible_x)
    require(r.upper - r.lower <= width, "reported location target exceeded");
  require(!contains(fine.possible_x, 0) && !contains(fine.possible_x, 4), "retained excluded endpoints");
  const auto doc = checked_wire(in, fine);
  auto altered = json::parse(doc);
  altered.at("proof").at("possible_x") = json::array{json::array{"1", "1"}};
  expect_replay(in, json::serialize(altered), false);
  altered = json::parse(doc);
  altered.at("proof").at("clearance").at("partition").as_array().pop_back();
  expect_replay(in, json::serialize(altered), false);

  // On the right-hand cap x=4-4t and y=8t-6t^2. Reflection gives the
  // left-hand cap. Their maxima are y=8/3 at x=4/3 and -4/3.
  auto twin = polygon({{-4, -4}, {4, -4}, {4, 0}, {0, 2}, {-4, 0}});
  twin[2] = {{4, 0}, {2, 4}, {0, 2}};
  twin[3] = {{0, 2}, {-2, 4}, {-4, 0}};
  const auto peaks = selections({twin}, {rectangle(-4, 6, 4, 7)});
  limits.vertical_tolerance = Rational(1, 128);
  const auto ties = local_vertical_clearance_location(peaks.left.raw, peaks.right.raw, limits, width);
  const Rational min_gap(10, 3), x(4, 3);
  require(ties.clearance.bounds && ties.clearance.bounds->lower <= min_gap &&
          min_gap <= ties.clearance.bounds->upper, "height excludes twin maxima");
  require(contains(ties.possible_x, -x) && contains(ties.possible_x, x) && !contains(ties.possible_x, 0),
          "curve cover must distinguish the two true minimizers");
  checked_wire(peaks, ties);
}

void horizontal_sweep() {
  // With x=2-4t the quadratic top is y=16t(1-t)=4-x^2. A unit-wide
  // mark at height 6 has gap 2+x^2, minimized at the x nearest zero.
  auto body = rectangle(-2, -12, 2, 0);
  body[2] = {{2, 0}, {0, 8}, {-2, 0}};
  struct Placement { Rational left, minimum_x, gap; };
  const std::vector<Placement> sweep{
      {Rational(-1, 2), 0, 2}, {0, 0, 2}, {Rational(1, 2), Rational(1, 2), Rational(9, 4)}, {1, 1, 3}};
  GapLimits limits;
  limits.vertical_tolerance = Rational(1, 1024);
  const Rational width(1, 32);
  for (const auto &[lo, minimum_x, gap] : sweep) {
    const Rational hi = lo + 1;
    const auto in = selections({body}, {polygon({{lo, 6}, {hi, 6}, {hi, 7}, {lo, 7}})});
    const auto result = local_vertical_clearance_location(in.left.raw, in.right.raw, limits, width);
    require(result.clearance.bounds && result.clearance.bounds->lower <= gap && gap <= result.clearance.bounds->upper &&
            result.clearance.bounds->upper - result.clearance.bounds->lower <= limits.vertical_tolerance,
            "horizontal sweep missed analytic minimum or vertical target");
    require(result.x_tolerance_met == true && result.possible_x.size() == 1,
            "horizontal sweep missed a single localized minimum");
    const auto &range = result.possible_x.front();
    require(lo <= range.lower && range.lower <= minimum_x && minimum_x <= range.upper && range.upper <= hi &&
            range.upper - range.lower <= width, "horizontal sweep x outside the exact control");
    checked_wire(in, result);
  }
}

void unavailable_controls() {
  const auto a = rectangle(0, 0, 2, 2), distant = rectangle(3, 1, 4, 2);
  auto no_claim = [](const v::Inputs &in, const GapLimits &limits, GapStatus expected,
                     std::optional<Rational> x_tolerance = std::nullopt) {
    const auto r = local_vertical_clearance_location(in.left.raw, in.right.raw, limits, x_tolerance);
    require(r.clearance.status == expected && r.location_status == expected &&
            !r.clearance.certificate && r.possible_x.empty() && !r.x_tolerance_met.has_value(),
            "unexpected location claim for unavailable clearance");
  };
  no_claim(selections({a}, {distant}), {}, GapStatus::no_common_x);
  no_claim(selections({}, {a}), {}, GapStatus::empty_set);
  no_claim(selections({a, rectangle(1, 4, 3, 7)}, {a}), {}, GapStatus::unsupported_envelope);
  GapLimits tiny;
  tiny.max_nodes = 1;
  no_claim(selections({a}, {a}), tiny, GapStatus::node_limit);
  no_claim(selections({a}, {a}), {}, GapStatus::invalid_input, Rational(-1, 2));
  std::stop_source stop;
  stop.request_stop();
  GapLimits cancelled;
  cancelled.cancel = stop.get_token();
  no_claim(selections({a}, {a}), cancelled, GapStatus::cancelled, Rational(1, 2));
}
}

int main() try {
  polygon_controls();
  curve_controls();
  horizontal_sweep();
  unavailable_controls();
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
