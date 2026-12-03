// Independent study audit. Links only to the serialized-certificate verifier.
// The checker never calls the font adapter, fixture generator or comparison
// search.
#include "sha256.hpp"
#include <boost/json.hpp>
#include <chrono>
#include <fstream>
#include <glyphometry/verifier.hpp>
#include <iostream>
#include <iterator>
#include <set>

namespace {
using namespace glyphometry;
namespace j = boost::json;
namespace v = verification;
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<std::uint8_t>;
using Box = std::array<Rational, 4>;
using Matrix = std::array<Rational, 6>;
using Ids = std::vector<std::size_t>;
const Matrix identity{1, 0, 0, 1, 0, 0};
const std::array<std::string, 3> names{"body", "left_dot", "right_dot"};
constexpr auto plan_hash =
    "d7b812a5fd84e5db0507a4b8018d473eec50a063780e4485f27b6e8ce6ad4d1a";
void need(bool p, const std::string &why) {
  if (!p)
    throw std::runtime_error(why);
}
std::string read(const char *path) {
  std::ifstream file(path, std::ios::binary);
  if (!file)
    throw std::runtime_error(std::string("cannot read ") + path);
  return {std::istreambuf_iterator<char>(file), {}};
}
std::string hash(const std::string &s) {
  return detail::sha256(
      {reinterpret_cast<const std::uint8_t *>(s.data()), s.size()});
}
std::string str(const j::value &x) { return std::string(x.as_string()); }
template <std::size_t N>
std::array<Rational, N> numbers(const j::value &value) {
  const auto &a = value.as_array();
  need(a.size() == N, "rational tuple arity");
  std::array<Rational, N> out;
  for (std::size_t i = 0; i < N; ++i)
    out[i] = Rational(str(a[i]));
  return out;
}
template <std::size_t N> j::array encode(const std::array<Rational, N> &a) {
  j::array v;
  for (auto &x : a)
    v.emplace_back(x.str());
  return v;
}
unsigned be(const std::string &b, std::size_t pos, unsigned n) {
  unsigned value = 0;
  for (unsigned i = 0; i < n; ++i)
    value = value * 256 + static_cast<std::uint8_t>(b.at(pos + i));
  return value;
}
std::string table(const std::string &bytes, const std::string &tag) {
  for (unsigned i = 0; i < be(bytes, 4, 2); ++i) {
    auto at = 12 + 16 * i;
    if (bytes.substr(at, 4) == tag)
      return bytes.substr(be(bytes, at + 8, 4), be(bytes, at + 12, 4));
  }
  throw std::runtime_error("missing sfnt table " + tag);
}
std::string glyf(const std::string &bytes, unsigned gid) {
  auto loc = table(bytes, "loca"), data = table(bytes, "glyf");
  need(be(table(bytes, "head"), 50, 2) == 1, "expected long loca");
  return data.substr(be(loc, 4 * gid, 4),
                     be(loc, 4 * (gid + 1), 4) - be(loc, 4 * gid, 4));
}
void check_fonts(const std::string &hist, const std::string &trial) {
  for (auto gid : {50u, 152u, 5910u})
    need(glyf(hist, gid) == glyf(trial, gid), "historical source bytes");
  need(glyf(trial, 5910) == glyf(trial, 5911),
       "copy of identical stored accent");
  auto orig = glyf(trial, 152), alternate = glyf(trial, 153),
       scaled = glyf(trial, 154);
  need(be(orig, 12, 2) == 50 && be(orig, 18, 2) == 5910 &&
           be(alternate, 18, 2) == 5911,
       "actual child GIDs");
  alternate.replace(18, 2, orig, 18, 2);
  need(alternate == orig, "root changed beyond mark component ID");
  need(be(scaled, 12, 2) == 50 && be(scaled, 18, 2) == 5910 &&
           be(scaled, 16, 2) == 0x100f && be(scaled, 20, 2) == 1319 &&
           be(scaled, 22, 2) == 373 && be(scaled, 24, 2) == 20480,
       "stored positive uniform scale");
}
// These quadratic axes attain the extrema of the control-point bounds at
// on-curve endpoints, so the bound equals the exact extent. Reject other
// shapes.
Box exact_extent(const j::array &contours) {
  bool first = true;
  Box hull{}, ends{};
  for (const auto &c : contours)
    for (const auto &s : c.as_array()) {
      const auto &ps = s.as_array();
      for (std::size_t i = 0; i < ps.size(); ++i) {
        auto p = numbers<2>(ps[i]);
        if (first) {
          hull = ends = {p[0], p[1], p[0], p[1]};
          first = false;
        }
        auto extend = [&](Box &b) {
          b[0] = std::min(b[0], p[0]);
          b[1] = std::min(b[1], p[1]);
          b[2] = std::max(b[2], p[0]);
          b[3] = std::max(b[3], p[1]);
        };
        extend(hull);
        if (i == 0 || i + 1 == ps.size())
          extend(ends);
      }
    }
  need(!first && hull == ends, "extrema cannot be certified by endpoints");
  return ends;
}
Matrix fit(const Box &a, const Box &b) {
  Rational sx = (b[2] - b[0]) / (a[2] - a[0]),
           sy = (b[3] - b[1]) / (a[3] - a[1]);
  return {sx, 0, 0, sy, b[0] - sx * a[0], b[1] - sy * a[1]};
}
const j::array &contours(const j::object &in, const char *side) {
  return in.at(side).as_object().at("contours").as_array();
}
const j::object &metadata(const j::object &in, const char *side) {
  return in.at(side).as_object().at("identity").as_object();
}
void check_split(const j::array &a, const j::array &b) {
  // Direct Bernstein evaluation at three distinct parameters uniquely
  // determines each of these quadratic coordinate polynomials.
  auto eval = [](const j::value &seg, const Rational &t) {
    auto &s = seg.as_array();
    need(s.size() == 3, "expected quadratic degree");
    auto x = numbers<2>(s[0]), y = numbers<2>(s[1]), z = numbers<2>(s[2]);
    for (unsigned k = 0; k < 2; ++k)
      x[k] = (1 - t) * (1 - t) * x[k] + 2 * (1 - t) * t * y[k] + t * t * z[k];
    return x;
  };
  for (unsigned c = 0; c < 2; ++c) {
    auto &x = a[c].as_array();
    auto &y = b[c].as_array();
    need(x.size() == 8 && y.size() == 16,
         "all historical O quadratic segments split");
    for (unsigned i = 0; i < 8; ++i)
      for (unsigned half = 0; half < 2; ++half)
        for (Rational t : {Rational(0), Rational(1) / 2, Rational(1)}) {
          Rational before = half ? Rational((1 + 2 * t) / 3) : Rational(t / 3);
          need(eval(x[i], before) == eval(y[2 * i + half], t),
               "incorrect polynomial restriction");
        }
  }
}
void replay(const j::object &in, const j::object &cert) {
  auto result = v::verify_serialized(j::serialize(in), j::serialize(cert));
  need(result.accepted, "certificate rejected: " + result.reason);
}
void probe(const j::object &claim, const j::value &p) {
  auto cert = claim.at("certificate").as_object();
  cert["family"] = "winding-difference-v1";
  cert["proof"] = j::object{{"point", p}, {"winding", j::array{-1, 0}}};
  replay(claim.at("inputs").as_object(), cert);
}
const j::object &named(const j::array &claims, const std::string &name) {
  const j::object *result = nullptr;
  for (const auto &c : claims)
    if (str(c.as_object().at("scope")) == name) {
      need(!result, "duplicate scope");
      result = &c.as_object();
    }
  need(result, "missing scope " + name);
  return *result;
}
j::array subset(const j::array &c, const Ids &indices) {
  j::array result;
  for (auto i : indices)
    result.push_back(c.at(i));
  return result;
}
void check_directed_records(const j::array &before, const j::array &after,
                            const Matrix &pose, const Ids &ids) {
  for (auto id : ids) {
    const auto &a = before.at(id).as_array(), &b = after.at(id).as_array();
    need(a.size() == b.size(), "changed directed segment count");
    for (std::size_t s = 0; s < a.size(); ++s) {
      const auto &p = a[s].as_array(), &q = b[s].as_array();
      need(p.size() == q.size(), "changed Bezier degree");
      for (std::size_t i = 0; i < p.size(); ++i) {
        auto x = numbers<2>(p[i]), y = numbers<2>(q[i]);
        need(y[0] == pose[0] * x[0] + pose[1] * x[1] + pose[4] &&
                 y[1] == pose[2] * x[0] + pose[3] * x[1] + pose[5],
             "changed point outside measured role transform");
      }
    }
  }
}
void check_claim(const j::object &claim, const std::string &decision,
                 const Matrix &transform, const Ids &ids,
                 const j::object &whole, const j::object &cfg) {
  auto &in = claim.at("inputs").as_object();
  need(str(claim.at("decision")) == decision &&
           claim.at("subset") == j::value_from(ids) &&
           in.at("mapping") == claim.at("scope"),
       "claim selection or decision");
  need(in.at("comparison_upm") == 2048, "comparison scale");
  for (auto side : {"left", "right"}) {
    const auto &meta = metadata(in, side);
    const auto &full = metadata(whole, side);
    need(meta.at("source_sha256") == full.at("source_sha256") &&
             meta.at("glyph") == full.at("glyph") &&
             meta.at("snapshot_method") == full.at("snapshot_method") &&
             meta.at("source_kind") == "external" &&
             meta.at("upm") == cfg.at("units_per_em") &&
             meta.at("frame") == "glyph-origin-x-right-y-up",
         "part/source binding");
    need(contours(in, side) == subset(contours(whole, side), ids),
         "part differs from its declared whole-glyph subset");
    need(numbers<6>(meta.at("after_upm_affine")) ==
             (std::string_view(side) == "left" ? transform : identity),
         "comparison affine does not match observed role extents");
  }
  auto &cert = claim.at("certificate").as_object();
  need(cert.at("family") == (decision == "equal" ? "representation-v1"
                                                 : "winding-difference-v1"),
       "proof family");
  replay(in, cert);
}
j::object audit_case(const j::object &report, const j::object &cfg,
                     const j::object &row, const j::object &spec) {
  auto start = Clock::now();
  const auto id = str(spec.at("id"));
  need(str(row.at("id")) == id &&
           row.at("derived_classification") == spec.at("classification"),
       "case label " + id);
  auto &claims = row.at("claims").as_array();
  need(claims.size() == 7,
       "expected whole and six raw/aligned role propositions");
  const auto &wc = named(claims, "whole");
  const auto &whole = wc.at("inputs").as_object();
  const auto &a = contours(whole, "left");
  const auto &b = contours(whole, "right");
  const bool stored = id == "mark_scale" || id == "stored_source_only";
  need(a.size() == 4 && b.size() == 4 &&
           metadata(whole, "left").at("raw_sha256") ==
               cfg.at("original_whole_outline_sha256"),
       "expected original 4-contour glyph");
  const auto &l = metadata(whole, "left");
  const auto &r = metadata(whole, "right");
  need(l.at("glyph") == "152" &&
           l.at("snapshot_method") == "unhinted-static-ttf-gid" &&
           l.at("source_sha256") == report.at(stored
                                                  ? "fixture_font_sha256"
                                                  : "upstream_font_sha256") &&
           r.at("glyph") == (id == "mark_scale"           ? "154"
                             : id == "stored_source_only" ? "153"
                                                          : "152") &&
           r.at("snapshot_method") == (stored ? "unhinted-static-ttf-gid"
                                              : "controlled-host-snapshot") &&
           r.at("source_sha256") ==
               (stored ? report.at("fixture_font_sha256") : r.at("raw_sha256")),
       "file/host identity");
  check_claim(wc, str(spec.at("whole")), identity, {0, 1, 2, 3}, whole, cfg);
  unsigned long long work =
      wc.at("producer_work").to_number<unsigned long long>();
  unsigned probes = 0;
  std::array<Box, 3> before, after;
  std::set<std::size_t> covered;
  j::array offsets, fitted;
  for (unsigned i = 0; i < 3; ++i) {
    auto ids = j::value_to<Ids>(cfg.at("roles").as_object().at(names[i]));
    for (auto n : ids)
      need(n < a.size() && covered.insert(n).second,
           "overlapping role coverage");
    before[i] = exact_extent(subset(a, ids));
    after[i] = exact_extent(subset(b, ids));
    need(before[i] == numbers<4>(cfg.at("before_extents").as_array()[i]) &&
             after[i] == numbers<4>(spec.at("after_extents").as_array()[i]),
         "wrong absolute bounds " + names[i]);
    auto matrix = fit(before[i], after[i]);
    fitted.emplace_back(j::object{{"role", names[i]},
                                  {"before_extent", encode(before[i])},
                                  {"after_extent", encode(after[i])},
                                  {"fitted_affine", encode(matrix)}});
    if (id != "rational_subdivision" || i != 0)
      check_directed_records(a, b, matrix, ids);
    if (matrix[0] == 1 && matrix[3] == 1)
      offsets.emplace_back(encode<2>({matrix[4], matrix[5]}));
    else
      offsets.emplace_back(nullptr);
    auto &raw = named(claims, names[i] + "_raw");
    auto &aligned = named(claims, names[i] + "_aligned");
    check_claim(raw, str(spec.at("parts").as_array()[i]), identity, ids, whole,
                cfg);
    check_claim(aligned, "equal", matrix, ids, whole, cfg);
    work += raw.at("producer_work").to_number<unsigned>() +
            aligned.at("producer_work").to_number<unsigned>();
    const auto &test = spec.at("difference_probes").as_array()[i];
    if (!test.is_null()) {
      probe(raw, test);
      probe(wc, test);
      probes += 2;
    }
  }
  need(covered.size() == a.size() && covered.size() == b.size(),
       "missing contour coverage");
  if (id == "rational_subdivision") {
    check_split(a, b);
    offsets[0] = nullptr;
  }
  need(row.at("measured_directed_translations") == offsets &&
           row.at("two_roles_only_mapping") == "incomplete" &&
           row.at("two_roles_only_attribution") == "partial",
       "directed translations or missing-role guard");
  auto right_left = [&](int axis) -> Rational {
    return (after[2][axis] - after[1][axis]) -
           (before[2][axis] - before[1][axis]);
  };
  auto spacing = encode<2>({right_left(0), right_left(1)});
  need(spacing == spec.at("right_minus_left_spacing_change"),
       "inter-dot spacing");
  auto &graph = row.at("stored").as_object();
  need(graph.at("same_file_distinct_mark_gid").as_bool() ==
           (id == "stored_source_only"),
       "stored identity");
  if (stored) {
    for (auto side : {"before", "after"}) {
      auto &m = graph.at(side).as_object();
      const bool after_side = std::string_view(side) == "after";
      need(m.at("path") == j::array{1} && m.at("range") == j::array{2, 4} &&
               m.at("mark_gid").to_number<int>() ==
                   (after_side && id == "stored_source_only" ? 5911 : 5910),
           "stored source path, GID or coverage");
      auto expected = identity;
      expected[4] = 1319;
      expected[5] = 373;
      if (after_side && id == "mark_scale")
        expected[0] = expected[3] = Rational(5) / 4;
      need(numbers<6>(m.at("pose")) == expected, "stored pose");
    }
    if (id == "stored_source_only")
      need(a == b, "source-only case changed directed geometry");
  }
  j::array families;
  for (auto &c : claims) {
    auto &claim = c.as_object();
    families.emplace_back(j::object{
        {"scope", claim.at("scope")},
        {"decision", claim.at("decision")},
        {"proof_family", claim.at("certificate").as_object().at("family")},
        {"verdict", "accepted"}});
  }
  return {{"id", id},
          {"expected", spec.at("classification")},
          {"observed", row.at("derived_classification")},
          {"whole_decision", wc.at("decision")},
          {"claims", families},
          {"measured_role_placements", fitted},
          {"measured_directed_translations", offsets},
          {"right_minus_left_spacing_change", spacing},
          {"predeclared_probe_replays", probes},
          {"verdict", "accepted"},
          {"width_font_units", nullptr},
          {"width_reason", "binary fill propositions"},
          {"unresolved_reason", nullptr},
          {"producer_us", row.at("producer_us")},
          {"producer_claim_work", work},
          {"audit_us", std::chrono::duration_cast<std::chrono::microseconds>(
                           Clock::now() - start)
                           .count()},
          {"three_role_attribution", row.at("three_role_attribution")},
          {"grouped_mark_attribution", row.at("grouped_mark_attribution")}};
}
} // namespace
int main(int argc, char **argv) try {
  if (argc != 5)
    throw std::runtime_error("usage: real_control_audit EXPECTED.JSON "
                             "ORIGINAL.TTF FIXTURE.TTF REPORT.JSON");
  auto plan = read(argv[1]), hist = read(argv[2]), trial = read(argv[3]);
  need(hash(plan) == plan_hash, "pre-registration file hash");
  const auto cfg = j::parse(plan).as_object(),
             report = j::parse(read(argv[4])).as_object();
  need(str(cfg.at("upstream_font_sha256")) == hash(hist) &&
           str(report.at("upstream_font_sha256")) == hash(hist) &&
           str(report.at("fixture_font_sha256")) == hash(trial),
       "font SHA-256");
  check_fonts(hist, trial);
  need(report.at("schema") == "glyphometry.real-control-report/1" &&
           report.at("role_mapping") == cfg.at("roles") &&
           report.at("population") == cfg.at("population"),
       "study scope or role coverage");
  const auto &specs = cfg.at("cases").as_array();
  const auto &rows = report.at("cases").as_array();
  need(rows.size() == 6 && specs.size() == 6,
       "six preregistered controls required");
  j::array verdicts;
  for (unsigned i = 0; i < 6; ++i)
    verdicts.emplace_back(
        audit_case(report, cfg, rows[i].as_object(), specs[i].as_object()));
  auto mutated = rows.front().as_object();
  mutated.at("claims").as_array().pop_back();
  bool rejected = false;
  try {
    audit_case(report, cfg, mutated, specs.front().as_object());
  } catch (const std::exception &) {
    rejected = true;
  }
  need(rejected, "missing right-dot claim accepted");
  std::cout << j::serialize(j::object{
                   {"schema", "glyphometry.real-control-audit/1"},
                   {"population", cfg.at("population")},
                   {"library_version", report.at("library_version")},
                   {"plan_sha256", plan_hash},
                   {"accepted", 6},
                   {"denominator", 6},
                   {"binary_claims_verified", 42},
                   {"missing_claim_rejected", rejected},
                   {"max_work_per_comparison",
                    report.at("max_work_per_comparison")},
                   {"verifier_wall_time_ms_per_claim",
                    v::VerifyLimits{}.wall_time.count()},
                   {"verifier_visit_cap", v::VerifyLimits{}.winding_visits},
                   {"cases", verdicts}})
            << '\n';
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
