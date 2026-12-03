#include <glyphometry/font.hpp>
#include <glyphometry/gap_verifier.hpp>
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
namespace v = glyphometry::verification;

void check(bool ok, const char *message) {
  if (!ok)
    throw std::runtime_error(message);
}

Contour polygon(const std::vector<Point> &vertices) {
  Contour contour;
  for (std::size_t i = 0; i < vertices.size(); ++i)
    contour.push_back({vertices[i], vertices[(i + 1) % vertices.size()]});
  return contour;
}

Outline select(const Outline &input, std::initializer_list<std::size_t> indices) {
  Outline result{input.units_per_em, input.frame, {}};
  for (auto i : indices)
    result.contours.push_back(input.contours.at(i));
  return result;
}

void reverse_contour(Contour &contour) {
  std::reverse(contour.begin(), contour.end());
  for (auto &segment : contour)
    std::reverse(segment.begin(), segment.end());
}

void replay(const Outline &body, const Outline &mark, const VerticalGapResult &result) {
  check(result.certificate && result.certificate->curve &&
        result.certificate->curve->signed_bounds == result.bounds,
        "missing chord certificate or inconsistent result");
  v::Inputs inputs;
  inputs.left.raw = body;
  inputs.right.raw = mark;
  inputs.comparison_upm = body.units_per_em;
  inputs.mapping = "natural-envelope-test";
  const auto evidence = v::encode_vertical_gap(inputs, *result.certificate);
  const auto verdict = v::verify_serialized(v::encode_inputs(inputs), evidence);
  if (!verdict.accepted)
    throw std::runtime_error("natural envelope replay: " + verdict.reason);
}

// The nearest upper O arc runs from its crest toward the corresponding dot.
// The inner dot edge is 94 units from x=807. Solve the actual quadratic at
// that edge by monotonic bisection, independently of the pair-cell proof.
GapInterval dejavu_oracle(bool left) {
  Rational lo = 0, hi = 1;
  for (unsigned i = 0; i < 64; ++i) {
    const Rational t = (lo + hi) / 2;
    const Rational dx = left ? 630 * t - Rational(253) / 2 * t * t
                             : 628 * t - 126 * t * t;
    if (dx < 94)
      lo = t;
    else
      hi = t;
  }
  const Rational k = Rational(421) / 2;
  return {147 + k * lo * lo, 147 + k * hi * hi};
}

void natural(const char *font) {
  const auto all = Font(font).outline(152), body = select(all, {0, 1});
  for (bool left : {true, false}) {
    const auto mark = select(all, {left ? 3u : 2u});
    const auto oracle = dejavu_oracle(left);
    const GapInterval domain = left ? GapInterval{510, 713} : GapInterval{901, 1104};
    std::optional<GapInterval> previous;
    GapLimits limits;
    for (unsigned depth : {0, 4, 8, 16}) {
      limits.max_depth = depth;
      const auto r = local_vertical_clearance(body, mark, limits);
      replay(body, mark, r);
      const auto &p = *r.certificate->curve;
      check(p.body_exterior == 1 && p.mark_exterior == 0 && p.common_x == domain,
            "incorrect natural exterior or local domain");
      check(r.bounds->lower <= oracle.lower && oracle.upper <= r.bounds->upper,
            "historical O enclosure misses direct quadratic inversion");
      if (previous)
        check(previous->lower < r.bounds->lower && r.bounds->upper < previous->upper,
              "natural depth budget did not tighten both ends");
      previous = r.bounds;
    }
    check(previous->upper - previous->lower <= limits.vertical_tolerance,
          "default tolerance missed on historical O");
    limits.max_depth = 0;
    const auto root = local_vertical_clearance(body, mark, limits);
    limits.max_depth = 24;
    limits.max_nodes = root.visited;
    const auto capped = local_vertical_clearance(body, mark, limits);
    check(capped.status == GapStatus::node_limit && capped.bounds == root.bounds,
          "complete root cover lost at node limit");
    replay(body, mark, capped);
    --limits.max_nodes;
    const auto incomplete = local_vertical_clearance(body, mark, limits);
    check(incomplete.status == GapStatus::node_limit && !incomplete.bounds &&
          !incomplete.certificate, "incomplete domain certified");
  }
}

void shapes() {
  Outline body, mark;
  // y=8t(1-t), x=4t on the upper arc, so for 0 <= x <= 2/3
  // its largest ordinate is 10/9 at t=1/6.
  body.contours.push_back({{{0, 0}, {2, 4}, {4, 0}}, {{4, 0}, {2,-4}}, {{2,-4}, {0, 0}}});
  const Rational x = Rational(2) / 3;
  mark.contours.push_back(polygon({{0, 3}, {x, 3}, {x, 4}, {0, 4}}));
  const Rational target = Rational(17) / 9;
  auto verify_target = [&](const Outline &a, const Outline &b, const Rational &value) {
    auto r = local_vertical_clearance(a, b);
    replay(a, b, r);
    check(r.bounds->lower <= value && value <= r.bounds->upper &&
          r.bounds->upper - r.bounds->lower <= GapLimits{}.vertical_tolerance,
          "analytic signed clearance");
  };
  verify_target(body, mark, target);
  auto touching_domain = mark;
  for (auto &s : touching_domain.contours[0])
    for (auto &p : s)
      p.x += 4;
  verify_target(body, touching_domain, 3);
  auto below = mark;
  for (auto &s : below.contours[0])
    for (auto &p : s)
      p.y -= 5;
  verify_target(body, below, target - 5);
  auto cubic = body;
  cubic.contours[0][0] = {{0,0}, {Rational(4)/3, Rational(8)/3},
                           {Rational(8)/3, Rational(8)/3}, {4,0}};
  verify_target(cubic, mark, target);
  auto hole = polygon({{2,-2}, {Rational(5)/2,-1}, {Rational(3)/2,-1}});
  body.contours.push_back(hole);
  verify_target(body, mark, target);
  reverse_contour(body.contours[1]);
  verify_target(body, mark, target);
  std::swap(body.contours[0], body.contours[1]);
  reverse_contour(body.contours[1]);
  verify_target(body, mark, target);

  auto unproved = [&](const Outline &a) {
    auto r = local_vertical_clearance(a, mark);
    check(r.status == GapStatus::unsupported_envelope && !r.bounds && !r.certificate,
          "uncertified boundary or containment accepted");
  };
  auto cancellation = body;
  cancellation.contours.push_back(cancellation.contours[1]);
  reverse_contour(cancellation.contours.back());
  unproved(cancellation);
  auto touches = body;
  touches.contours[0] = polygon({{2,0}, {2,-1}, {1,-1}});
  unproved(touches);
  auto inward = cubic;
  inward.contours[0][0][1].y = -1;
  unproved(inward);
  auto folds = cubic;
  folds.contours[0][0][1].x = 3;
  unproved(folds);
  GapLimits invalid;
  invalid.vertical_tolerance = -1;
  check(local_vertical_clearance(cubic, mark, invalid).status == GapStatus::invalid_input,
        "negative linear tolerance");
}
} // namespace

int main(int argc, char **argv) try {
  check(argc == 3, "expected the two historical DejaVu font paths");
  shapes();
  natural(argv[1]);
  natural(argv[2]);
  std::cout << "natural curved envelopes, quadratic oracle and replay passed\n";
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
