// Test-only replay of two pinned explanations. The installed checker has no
// font reader or producer dependency; this driver loads public outline
// snapshots.
#include <boost/json.hpp>
#include <filesystem>
#include <fstream>
#include <glyphometry/font.hpp>
#include <glyphometry/gap_verifier.hpp>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
using namespace glyphometry;
namespace v = glyphometry::verification;
namespace j = boost::json;
namespace fs = std::filesystem;

void check(bool ok, const std::string &label) {
  if (!ok)
    throw std::runtime_error(label);
}
Point point(const j::value &p) {
  const auto &a = p.as_array();
  check(a.size() == 2, "coordinate arity");
  return {Rational(std::string(a[0].as_string())),
          Rational(std::string(a[1].as_string()))};
}
Contour closed(std::initializer_list<Point> pts) {
  std::vector<Point> ring(pts);
  Contour c;
  for (std::size_t i = 0; i < ring.size(); ++i)
    c.push_back({ring[i], ring[(i + 1) % ring.size()]});
  return c;
}
Outline analytic(bool after) {
  const int y = after ? 610 : 580;
  auto dot = [&](int x) {
    return closed({{x, y}, {x, y + 40}, {x + 40, y + 40}, {x + 40, y}});
  };
  Outline shape;
  shape.contours = {closed({{0, 0}, {0, 500}, {400, 500}, {400, 0}}),
                    closed({{80, 80}, {320, 80}, {320, 420}, {80, 420}}),
                    dot(80), dot(after ? 280 : 260)};
  return shape;
}
Outline subset(const Outline &src, const std::vector<unsigned> &ids) {
  Outline result{src.units_per_em, src.frame, {}};
  for (auto id : ids)
    result.contours.push_back(src.contours.at(id));
  return result;
}
void replay(const v::Inputs &inputs, const std::string &evidence) {
  auto verdict = v::verify_serialized(v::encode_inputs(inputs), evidence);
  check(verdict.accepted, inputs.mapping + " / " + verdict.reason);
}
void region(const v::Inputs &in, const j::value &claim, bool equal) {
  const auto &obj = claim.as_object();
  check(obj.at("decision") == (equal ? "proved_equal" : "proved_different"),
        in.mapping + " decision");
  if (!equal) {
    const auto &w = obj.at("winding").as_array();
    check(w.size() == 2, "signed winding count");
    replay(in, v::encode_difference(
                   in, point(obj.at("witness")),
                   {w[0].to_number<int>(), w[1].to_number<int>()}));
    return;
  }
  // These two specimen pairs have identical directed records after their
  // declared translation. Supply that simple correspondence directly.
  RepresentationProof proof{};
  for (std::size_t i = 0; i < in.left.raw.contours.size(); ++i) {
    ContourMatch contour{i, i, {}};
    for (std::size_t s = 0; s < in.left.raw.contours[i].size(); ++s)
      contour.pieces.push_back({{s, 0, 1}, {s, 0, 1}});
    proof.contours.push_back(std::move(contour));
  }
  replay(in, v::encode_representation(in, proof));
}
GapInterval bounds(const j::object &obj) {
  auto p = point(obj.at("bounds"));
  return {p.x, p.y};
}
void gaps(const v::Inputs &pair, const j::value &record, bool controlled,
          bool after, int dot_x) {
  auto &raw = record.as_object().at("raw_trace_distance_squared").as_object();
  auto &vertical =
      record.as_object().at("local_vertical_clearance").as_object();
  RawDistanceCertificate cert;
  if (controlled) {
    int d = after ? 110 : 80;
    check(raw.at("status") == "exact" && vertical.at("status") == "exact" &&
              bounds(raw) == GapInterval{d * d, d * d} &&
              bounds(vertical) == GapInterval{d, d},
          "analytic clearances");
    // Pair the body's top edge with the bottom-left corner of the square.
    // Every one of the eight body edges and four mark edges gets a root.
    cert = {bounds(raw),           1, 0,
            Rational(dot_x) / 400, 0, std::vector<std::string>(32, ".")};
    replay(pair, v::encode_vertical_gap(pair, {bounds(vertical).lower, std::nullopt}));
  } else {
    check(raw.at("status") == "depth_limit" &&
              bounds(raw).lower < bounds(raw).upper,
          "bounded raw distance");
    const auto reported = bounds(vertical);
    check(vertical.at("status") == "bounded" &&
              vertical.at("unit") == "font_units" &&
              reported.lower < reported.upper &&
              reported.upper - reported.lower <= GapLimits{}.vertical_tolerance,
          "natural vertical enclosure");
    auto local = local_vertical_clearance(pair.left.raw, pair.right.raw);
    check(local.certificate && local.certificate->curve,
          "missing chord-envelope certificate");
    // Authenticate the reported endpoints by replaying the candidate covering
    // trees against the immutable selected snapshots and the entire domain.
    local.certificate->curve->signed_bounds = reported;
    replay(pair, v::encode_vertical_gap(pair, *local.certificate));
    // The explanation does not embed the parameter tree. Ask for a candidate
    // tree and witness, substitute the reported endpoints, then check every
    // parameter rectangle independently in the standalone verifier.
    auto evidence = raw_trace_distance_squared(pair.left.raw, pair.right.raw);
    check(evidence.certificate.has_value(), "missing raw distance certificate");
    cert = std::move(*evidence.certificate);
    cert.squared = bounds(raw);
  }
  replay(pair, v::encode_raw_distance(pair, cert));
}

struct Sample {
  bool controlled;
  std::array<Outline, 2> shapes;
  std::array<std::string, 2> hash;
  unsigned gid;
  v::Inputs pair(unsigned a, Outline left, unsigned b, Outline right,
                 std::string purpose) const {
    v::Inputs in;
    in.left.raw = std::move(left);
    in.right.raw = std::move(right);
    in.left.source_sha256 = hash[a];
    in.right.source_sha256 = hash[b];
    in.left.glyph = in.right.glyph = std::to_string(gid);
    in.left.snapshot_method = in.right.snapshot_method =
        controlled ? "pinned-analytic-outline" : "public-font-outline";
    in.mapping = std::move(purpose);
    in.comparison_upm = shapes[0].units_per_em;
    return in;
  }
};
Sample load(const fs::path &fixtures, bool controlled) {
  Sample s{controlled, {}, {}, controlled ? 5u : 152u};
  for (unsigned side = 0; side < 2; ++side) {
    const auto file =
        controlled
            ? fixtures / "components" / (side ? "after.ttf" : "before.ttf")
            : fixtures / "historical" /
                  (side ? "DejaVuSans-2.36.ttf" : "DejaVuSans-2.35.ttf");
    s.hash[side] = controlled ? (side ? "bef7107612cfc45bc6a11c0a7a14fef5560140"
                                        "a993442bf70cd0a2241aaf3491"
                                      : "f7650f688b27e1b6e9c0cd7953e32a809b173f"
                                        "9cd9282c2dcdda5339d79b86f3")
                              : (side ? "511f7641ba7f59b2fc6bef4a53e4cc7ee1b0fb"
                                        "e8aae4a097a875d32af07b7d2d"
                                      : "3fdf69cabf06049ea70a00b5919340e2ce1e6d"
                                        "02b0cc3c4b44fb6801bd1e0d22");
    Font font(file);
    check(font.sha256() == s.hash[side] && font.mappings().at({0xd6}) == s.gid,
          "pinned U+00D6 input");
    auto snapshot = font.outline(static_cast<GlyphId>(s.gid));
    check(snapshot.contours.size() == 4,
          "complete coverage of four original contours");
    s.shapes[side] = controlled ? analytic(side) : snapshot;
    check(v::canonical_outline_hash(snapshot) ==
              v::canonical_outline_hash(s.shapes[side]),
          "reference outline records");
  }
  return s;
}
void audit(const Sample &s, const j::object &report) {
  check(report.at("schema") == "glyphometry.component-explanation/1" &&
            report.at("fill") == "regularized_nonzero" &&
            report.at("role_evidence") == "user_manifest" &&
            report.at("mapping") == "complete",
        "report scope");
  check(report.at("attribution") ==
            (s.controlled ? "only_mark_translation" : "unchanged"),
        "attribution");
  for (unsigned side = 0; side < 2; ++side) {
    auto &row = report.at(side ? "after" : "before").as_object();
    check(std::string(row.at("sha256").as_string()) == s.hash[side] &&
              row.at("gid").to_number<unsigned>() == s.gid &&
              std::string(row.at("outline_sha256").as_string()) ==
                  v::canonical_outline_hash(s.shapes[side]) &&
              row.at("upm").to_number<unsigned>() ==
                  s.shapes[side].units_per_em &&
              std::string(row.at("frame").as_string()) == s.shapes[side].frame,
          "report binding");
  }
  region(s.pair(0, s.shapes[0], 1, s.shapes[1], "U+00D6 entire glyph"),
         report.at("whole_raw"), !s.controlled);
  const auto &parts = report.at("parts").as_array();
  check(parts.size() == 3, "role count");
  const std::array<std::string, 3> roles{"body", "left_dot", "right_dot"};
  const std::array<std::vector<unsigned>, 3> ids{
      {{0, 1}, {s.controlled ? 2u : 3u}, {s.controlled ? 3u : 2u}}};
  for (unsigned k = 0; k < 3; ++k) {
    auto &item = parts[k].as_object();
    check(std::string(item.at("role").as_string()) == roles[k] &&
              item.at("before_contours") == j::value_from(ids[k]) &&
              item.at("after_contours") == j::value_from(ids[k]),
          "incomplete or misassigned roles");
    Point delta = s.controlled && k ? Point{k == 2 ? 20 : 0, 30} : Point{};
    check(point(item.at("translation")) == delta,
          "wrong submitted translation");
    auto in = s.pair(0, subset(s.shapes[0], ids[k]), 1,
                     subset(s.shapes[1], ids[k]), roles[k]);
    region(in, item.at("raw"), delta == Point{});
    in.left.transform[4] = delta.x;
    in.left.transform[5] = delta.y;
    region(in, item.at("under_translation"), true);
    auto aligned = v::prepare(in);
    check(item.at("directed_records_match").as_bool() &&
              aligned[0].contours == aligned[1].contours,
          "directed records");
    if (k)
      for (unsigned side = 0; side < 2; ++side)
        gaps(s.pair(side, subset(s.shapes[side], ids[0]), side,
                    subset(s.shapes[side], ids[k]),
                    roles[k] + " gap, side " + std::to_string(side)),
             item.at(side ? "after_gaps" : "before_gaps"), s.controlled, side,
             k == 1 ? 80 : (side ? 280 : 260));
  }
  check(point(report.at("right_minus_left_translation")) ==
            Point{s.controlled ? 20 : 0, 0},
        "dot spacing change");
  for (unsigned side = 0; side < 2; ++side) {
    auto &matched = report.at(side ? "after_dot_pair" : "before_dot_pair");
    auto &source = report.at(side ? "after_dot_sources" : "before_dot_sources");
    if (!s.controlled) {
      check(matched.is_null() && source == "unavailable",
            "individual stored dot references");
      continue;
    }
    check(source == (side ? "same_file_distinct_gid" : "same_file_same_gid"),
          "stored dot references");
    auto &nodes = report.at(side ? "after" : "before")
                      .as_object()
                      .at("instances")
                      .as_array();
    check(nodes.size() == 4 &&
              nodes[2].as_object().at("gid").to_number<unsigned>() == 2 &&
              nodes[3].as_object().at("gid").to_number<unsigned>() ==
                  (side ? 3 : 2),
          "pinned fixture child GIDs");
    for (unsigned k = 0; k < 2; ++k) {
      auto &node = nodes[2 + k].as_object();
      check(node.at("path") == j::array{1, k} &&
                node.at("contours") == j::array{2 + k, 3 + k} &&
                node.at("placed") == j::array{"1", "0", "0", "1",
                                              k ? (side ? "280" : "260") : "80",
                                              side ? "610" : "580"},
            "pinned nested dot assignment");
    }
    Point shift{side ? 200 : 180, 0};
    check(point(matched.as_object().at("right_origin_minus_left_origin")) ==
              shift,
          "stored origin difference");
    auto in = s.pair(side, subset(s.shapes[side], ids[1]), side,
                     subset(s.shapes[side], ids[2]), "dot pair");
    in.left.transform[4] = shift.x;
    region(in, matched.as_object().at("shape_under_origin_translation"), true);
  }
}
} // namespace
int main(int argc, char **argv) {
  try {
    if (argc != 4)
      throw std::invalid_argument("usage: component_evidence_audit FIXTURES "
                                  "controlled|historical REPORT");
    std::string mode = argv[2];
    check(mode == "controlled" || mode == "historical", "invalid specimen");
    auto specimen = load(argv[1], mode == "controlled");
    std::ifstream file(argv[3]);
    std::string text{std::istreambuf_iterator<char>(file), {}};
    auto report = j::parse(text).as_object();
    audit(specimen, report);
    report.at("parts").as_array()[1].as_object().at("before_contours") =
        j::array{0};
    bool rejected = false;
    try {
      audit(specimen, report);
    } catch (const std::exception &) {
      rejected = true;
    }
    check(rejected, "accepted an overlapping anatomical role assignment");
    std::cout
        << j::serialize(j::object{
               {"schema", "glyphometry.component-specimen-audit/1"},
               {"specimen", mode},
               {"font_sha256", j::array{specimen.hash[0], specimen.hash[1]}},
               {"gid", specimen.gid},
               {"raw_and_aligned_parts_verified", 6},
               {"whole_verified", true},
               {"dot_pair_shape_proofs_verified", specimen.controlled ? 2 : 0},
               {"squared_distance_proofs_verified", 4},
               {"vertical_proofs_verified", 4},
               {"vertical_scope", specimen.controlled
                                      ? "exact_polygon"
                                      : "bounded_chord_envelope"},
               {"geometry_reference", specimen.controlled
                                          ? "analytic_control_points"
                                          : "shared_font_adapter_snapshots"},
               {"role_semantics", "user_manifest"},
               {"role_partition_verified", true},
               {"corrupt_partition_rejected", true}})
        << '\n';
  } catch (const std::exception &ex) {
    std::cerr << ex.what() << '\n';
    return 1;
  }
}
