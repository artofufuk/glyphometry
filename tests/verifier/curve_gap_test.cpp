// This target links only the verifier. Its closed-form controls, cover and
// expected enclosure are authored independently of the producer.
#include <boost/json.hpp>
#include <glyphometry/gap_verifier.hpp>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
namespace v = glyphometry::verification;
namespace json = boost::json;

Contour rectangle(int x, int y, int w, int h) {
  const Point a{x, y}, b{x + w, y}, c{x + w, y + h}, d{x, y + h};
  return {{a, b}, {b, c}, {c, d}, {d, a}};
}
v::Inputs inputs() {
  v::Inputs in;
  // The sloped upper curve is (8,8), (3,5), (0,0). Its dyadic
  // points at t=1/2 and 3/4 are (7/2,9/2) and (13/8,19/8).
  in.left.raw.contours = {
      {{{0, 0}, {8, 0}}, {{8, 0}, {8, 8}}, {{8, 8}, {3, 5}, {0, 0}}},
      rectangle(4, 1, 1, 1)};
  in.right.raw.contours = {rectangle(1, 10, 2, 1)};
  return in;
}
CurveEnvelopeCertificate reference() {
  CurveEnvelopeCertificate cert;
  cert.common_x = {1, 3};
  cert.signed_bounds = {Rational(11) / 2, Rational(61) / 8};
  cert.partitions.assign(12, ".");
  for (std::size_t i = 8; i < 12; ++i)
    cert.partitions[i] = "a.a..";
  return cert;
}
json::value evidence(const v::Inputs &in, const CurveEnvelopeCertificate &c) {
  VerticalGapCertificate certificate;
  certificate.curve = c;
  return json::parse(v::encode_vertical_gap(in, certificate));
}
void expect(bool accepted, const v::Inputs &in, const json::value &doc,
            const char *label, const v::VerifyLimits &limits = {}) {
  auto result =
      v::verify_serialized(v::encode_inputs(in), json::serialize(doc), limits);
  if (accepted != result.accepted)
    throw std::runtime_error(std::string(label) + " / " + result.reason);
}
void replay() {
  const auto in = inputs();
  auto cert = reference();
  auto good = evidence(in, cert);
  expect(true, in, good, "quadratic nonzero-width enclosure");
  auto corrupt = [&](auto change, const char *label) {
    auto doc = good;
    change(doc.at("proof"));
    expect(false, in, doc, label);
  };
  corrupt([](auto &p) { p.at("signed_bounds").at(0) = "6"; }, "false lower");
  corrupt([](auto &p) { p.at("signed_bounds").at(1) = "7"; }, "false upper");
  // Global top is 8 at x=8. No mark point lies over that coordinate.
  corrupt([](auto &p) { p.at("signed_bounds") = json::array{"2", "2"}; },
          "unrelated extrema");
  corrupt([](auto &p) { p.at("signed_bounds").at(1) = "61/08"; },
          "noncanonical bound");
  corrupt([](auto &p) { p.at("common_x").at(1) = "8"; },
          "overstated projection");
  corrupt([](auto &p) { p.at("common_x").at(1) = "2"; },
          "omitted domain endpoint");
  corrupt([](auto &p) { p.at("body_exterior") = 1; },
          "interior contour assigned exterior");
  corrupt([](auto &p) { p.at("mark_exterior") = 1; }, "out-of-range mark");
  corrupt([](auto &p) { p.at("partition").as_array().pop_back(); },
          "missing pair");
  for (const std::string tree : {"", "a.", ".a.", "x", "b..x"})
    corrupt([&](auto &p) { p.at("partition").at(8) = tree; },
            "incomplete or trailing tree");
  corrupt(
      [](auto &p) {
        p.at("partition").at(8) = std::string(61, 'a') + std::string(62, '.');
      },
      "excess partition depth");
  corrupt([](auto &p) { p.as_object().emplace("signed_gap", "2"); },
          "unexpected scalar");
  auto other = in;
  other.mapping = "different-selected-role";
  expect(false, other, good, "binding substitution");

  auto invalid = [&](v::Inputs next, const char *label) {
    // Bind the evidence to the modified snapshot. Geometry must reject it
    // even though all raw and effective identities agree with that snapshot.
    expect(false, next, evidence(next, cert), label);
  };
  auto other_body = [&](auto edit, const char *label) {
    auto next = in;
    edit(next.left.raw.contours);
    invalid(std::move(next), label);
  };
  other_body([](auto &c) { c.push_back(c[0]); }, "coincident retrace");
  other_body([](auto &c) { c[1] = rectangle(1, 4, 1, 1); },
             "hole outside chord core");
  other_body([](auto &c) { c[1] = rectangle(3, 2, 1, 1); },
             "hole touches chord");
  other_body([](auto &c) { c[0][2][1] = {3, 2}; }, "inward bulge");
  other_body([](auto &c) { c[0][2][1] = {8, 20}; }, "arc exits radial sector");
  other_body([](auto &c) { c[0][2] = {{8, 8}, {2, 5}, {4, 6}, {0, 0}}; },
             "x direction reverses");
  other_body([](auto &c) { c[0][1] = {{8, 0}, {8, 4}, {8, 8}}; },
             "curved vertical arc");
  auto bow = in;
  std::swap(bow.right.raw.contours[0][0].back(),
            bow.right.raw.contours[0][1].back());
  auto &c = bow.right.raw.contours[0];
  for (std::size_t i = 0; i < c.size(); ++i)
    c[(i + 1) % c.size()].front() = c[i].back();
  invalid(bow, "bow-tie chord traversal");

  v::VerifyLimits limits;
  limits.pieces = 20; // 12 roots, 28 total nodes.
  expect(false, in, good, "tree budget", limits);
  limits = {};
  limits.winding_visits = 8;
  expect(false, in, good, "predicate budget", limits);
  limits = {};
  limits.input_bits = 2;
  expect(false, in, good, "coordinate budget", limits);
  limits = {};
  limits.wall_time = std::chrono::milliseconds(0);
  expect(false, in, good, "deadline", limits);
  std::stop_source stop;
  stop.request_stop();
  limits = {};
  limits.cancel = stop.get_token();
  expect(false, in, good, "cancelled", limits);

  auto elevated = in;
  elevated.left.raw.contours[0][2] = {
      {8, 8}, {Rational(14) / 3, 6}, {2, Rational(10) / 3}, {0, 0}};
  expect(true, elevated, evidence(elevated, cert), "degree-elevated cubic");
  auto reversed = in;
  auto &ring = reversed.left.raw.contours[0];
  std::reverse(ring.begin(), ring.end());
  for (auto &s : ring)
    std::reverse(s.begin(), s.end());
  auto reverse_cert = cert;
  reverse_cert.partitions.assign(12, ".");
  for (std::size_t i = 0; i < 4; ++i)
    reverse_cert.partitions[i] = "aa...";
  expect(true, reversed, evidence(reversed, reverse_cert), "reversed exterior");

  auto contact = in;
  contact.right.raw.contours = {rectangle(8, 5, 2, 1)};
  cert.common_x = {8, 8};
  cert.signed_bounds = {-3, -3};
  cert.partitions.assign(12, ".");
  expect(true, contact, evidence(contact, cert),
         "singleton closed common x and negative gap");
  contact.right.raw.contours = {rectangle(9, 5, 2, 1)};
  expect(false, contact, evidence(contact, cert), "empty common domain");
}
} // namespace
int main() {
  try {
    replay();
    std::cout << "chord-envelope replay and counterexamples passed\n";
    return 0;
  } catch (const std::exception &ex) {
    std::cerr << ex.what() << '\n';
    return 1;
  }
}
