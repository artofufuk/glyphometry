#include "report.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <glyphometry/measure_evidence.hpp>
#include <glyphometry/polygon_verifier.hpp>
#include <iostream>
#if defined(__unix__) || defined(__APPLE__)
#include <sys/resource.h>
#endif

using namespace glyphometry;
namespace v = glyphometry::verification;
namespace j = boost::json;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {
void require(bool condition, const std::string &message) {
  if (!condition)
    throw std::runtime_error(message);
}
std::string string(const j::value &x) { return std::string(x.as_string()); }
std::string read(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  require(bool(in), "Cannot open " + path.string());
  return {std::istreambuf_iterator<char>(in), {}};
}
void write(const fs::path &path, std::string_view bytes) {
  std::ofstream out(path, std::ios::binary);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out << bytes << '\n';
  out.close();
}
double elapsed(Clock::time_point t) {
  return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}
j::value peak() {
#if defined(__unix__) || defined(__APPLE__)
  struct rusage r{};
  if (getrusage(RUSAGE_SELF, &r) == 0) {
    std::uint64_t bytes = r.ru_maxrss;
#ifndef __APPLE__
    bytes *= 1024;
#endif
    return bytes;
  }
#endif
  return nullptr;
}

struct Side {
  v::Selection selection;
  j::object record;
  std::string unsupported;
};
Side select(const fs::path &root, const j::value &file, const std::string &kind,
            unsigned value) {
  Side side;
  auto path = string(file.at("path"));
  auto &s = side.selection;
  auto gid = value;
  side.record["file"] = path;
  if (kind == "outline_json" || kind == "freetype_outline") {
    s.raw = cli::read_outline(root / path, &s.source_sha256);
    s.snapshot_method = kind == "freetype_outline"
                            ? "freetype-2.15.0-outline-only"
                            : "historical-outline-json-stage";
    side.record["component_instances"] = nullptr;
  } else {
    Font font(root / path);
    if (kind == "cmap")
      gid = font.mappings().at({value});
    else
      require(kind == "gid", "Unknown selector");
    require(gid < font.glyph_count(), "Invalid GID");
    s.source_sha256 = font.sha256();
    s.snapshot_method = "static-font-explicit-gid";
    try {
      auto sourced = font.sourced_outline(gid);
      s.raw = sourced.outline;
      if (!sourced.components.instances.empty()) {
        j::array edges;
        for (const auto &edge : sourced.components.instances) {
          j::array path;
          for (unsigned index : edge.path)
            path.emplace_back(index);
          const auto &m = edge.placed;
          edges.emplace_back(j::object{
              {"path", path},
              {"referenced_gid", edge.source_gid},
              {"contour_range", j::array{edge.contour_begin, edge.contour_end}},
              {"pose", j::array{m.xx.str(), m.xy.str(), m.yx.str(), m.yy.str(),
                                m.dx.str(), m.dy.str()}}});
        }
        side.record["components"] = std::move(edges);
      }
      if (sourced.components.evidence == GraphEvidence::unavailable)
        side.record["component_instances"] = nullptr;
      else
        side.record["component_instances"] =
            sourced.components.instances.size();
    } catch (const Unsupported &e) {
      side.unsupported = e.what();
      side.record["reader_stop"] = side.unsupported;
    }
  }
  require(s.source_sha256 == string(file.at("sha256")),
          "File digest mismatch: " + path);
  s.glyph = std::to_string(gid);
  side.record["gid"] = gid;
  side.record["sha256"] = s.source_sha256;
  return side;
}
void split_and_reorder(v::Selection &s) {
  auto &contours = s.raw.contours;
  auto &first = contours.at(0);
  const auto line = first.at(0);
  require(line.size() == 2, "Expected a line");
  Point m{(line[0].x + line[1].x) / 2, (line[0].y + line[1].y) / 2};
  first[0] = {m, line[1]};
  first.insert(first.begin(), Segment{line[0], m});
  for (auto &c : contours)
    std::rotate(c.begin(), c.begin() + 1, c.end());
  std::reverse(contours.begin(), contours.end());
  s.source_sha256.clear();
  s.snapshot_method = "host-exact-line-split-rotate-reorder";
}
template <class Limits> j::object limits_record(const Limits &l) {
  j::object o{{"max_work", l.max_work},
              {"max_segments", l.max_segments},
              {"max_search_segments", l.max_search_segments},
              {"max_contours", l.max_contours},
              {"max_coordinate_bits", l.max_coordinate_bits},
              {"max_intermediate_bits", l.max_intermediate_bits},
              {"max_certificate_pieces", l.max_certificate_pieces}};
  if constexpr (requires { l.enable_spatial_witness; })
    o["spatial"] = j::object{{"enabled", l.enable_spatial_witness},
                             {"max_cells", l.max_spatial_cells},
                             {"max_depth", l.max_spatial_depth},
                             {"max_rows", l.max_spatial_rows},
                             {"wall_time_ms", l.wall_time.count()}};
  return o;
}
template <class Stats> j::value spatial_record(const Stats &s) {
  if constexpr (requires { s.spatial_cells; })
    return j::object{{"cells", s.spatial_cells},
                     {"depth", s.spatial_depth},
                     {"rows", s.spatial_rows},
                     {"queries", s.spatial_queries},
                     {"work", s.spatial_work}};
  return nullptr;
}
j::object replay(const v::Inputs &in, const std::string &proof,
                 const fs::path &dest, std::string stem) {
  const auto bytes = v::encode_inputs(in);
  auto start = Clock::now();
  auto verdict = v::verify_serialized(bytes, proof);
  double ms = elapsed(start);
  write(dest / (stem + ".inputs.json"), bytes);
  write(dest / (stem + ".proof.json"), proof);
  require(verdict.accepted, stem + " verifier rejected: " + verdict.reason);
  return {{"verifier", "accepted"},
          {"reason", verdict.reason},
          {"verify_ms", ms},
          {"inputs_bytes", bytes.size()},
          {"proof_bytes", proof.size()}};
}
j::object do_fill(const v::Inputs &in, const fs::path &dest) {
  ComparisonLimits limits;
  auto t = Clock::now();
  auto r = compare_region(in.left.raw, in.right.raw, limits);
  double ms = elapsed(t);
  require(r.stats.work <= limits.max_work, "Reported work exceeds limit");
  std::string wire, family = "none";
  t = Clock::now();
  if (r.decision == Decision::proved_different) {
    require(bool(r.detail.witness) && bool(r.detail.winding),
            "Missing winding certificate");
    family = "winding-difference-v1";
    wire = v::encode_difference(in, *r.detail.witness, *r.detail.winding);
  } else if (r.proof) {
    family = "representation-v1";
    wire = v::encode_representation(in, *r.proof);
  } else if (r.detail.method == "complete_polygon_slabs" &&
             r.decision == Decision::proved_equal) {
    family = "polygon-fill-v1";
    wire = v::encode_polygon_equality(in);
  } else
    require(r.decision == Decision::inconclusive,
            "Exact verdict without replay route");
  double encode_ms = elapsed(t);
  j::object record{
      {"decision", r.detail.decision},
      {"method", r.detail.method},
      {"stop_reason",
       r.detail.reason.empty() && r.decision == Decision::inconclusive
           ? r.detail.method
           : r.detail.reason},
      {"proof_family", family},
      {"compare_ms", ms},
      {"proof_encode_ms", encode_ms},
      {"interval_width", nullptr},
      {"segments", j::array{r.stats.left_segments, r.stats.right_segments}},
      {"work", r.stats.work},
      {"certificate_pieces", r.stats.certificate_pieces},
      {"limits", limits_record(limits)},
      {"spatial", spatial_record(r.stats)}};
  if (wire.empty()) {
    record["replay"] =
        j::object{{"verifier", "no_claim"}, {"reason", record["stop_reason"]}};
    write(dest / "fill.inputs.json", v::encode_inputs(in));
  } else
    record["replay"] = replay(in, wire, dest, "fill");
  if (r.detail.witness)
    record["witness"] =
        j::array{r.detail.witness->x.str(), r.detail.witness->y.str()};
  if (r.detail.winding)
    record["winding"] =
        j::array{r.detail.winding->at(0), r.detail.winding->at(1)};
  return record;
}
j::object do_area(const v::Inputs &in, const fs::path &dest) {
  MeasureLimits limits;
  limits.max_depth = 5;
  limits.max_cells = 1365;
  auto t = Clock::now();
  auto r = measure_regions(in.left.raw, in.right.raw, limits);
  double ms = elapsed(t);
  const std::array<const char *, 12> stops{
      "complete",        "depth_limit",     "cell_limit",
      "work_limit",      "invalid_outline", "incompatible_frame",
      "coordinate_bits", "segment_limit",   "piece_limit",
      "invalid_limits",  "cancelled",       "unknown"};
  auto stop = stops.at(static_cast<std::size_t>(r.stop));
  j::object record{{"region", "symmetric_difference"},
                   {"unit", "squared_font_units"},
                   {"compute_ms", ms},
                   {"work", r.work},
                   {"cells", r.cells},
                   {"pieces", r.pieces},
                   {"stop", stop},
                   {"interval_width", nullptr},
                   {"limits", j::object{{"max_depth", limits.max_depth},
                                        {"curve_depth", limits.curve_depth},
                                        {"max_cells", limits.max_cells},
                                        {"max_work", limits.max_work},
                                        {"max_segments", limits.max_segments},
                                        {"max_pieces", limits.max_pieces}}}};
  if (r.certificate) {
    const auto &iv =
        r.certificate
            ->regions[static_cast<std::size_t>(RegionOp::symmetric_difference)]
            .area;
    record["bounds"] = j::array{iv.lower.str(), iv.upper.str()};
    record["interval_width"] = Rational(iv.upper - iv.lower).str();
    record["replay"] =
        replay(in, v::encode_measure(in, *r.certificate), dest, "area");
  } else
    record["replay"] = j::object{{"verifier", "no_claim"}, {"reason", stop}};
  return record;
}
j::array check_dots(const v::Inputs &source, const fs::path &dest) {
  const std::array<int, 4> dy{0, -1600, -1100, -1100};
  require(source.left.raw.contours.size() == 4 &&
              source.right.raw.contours.size() == 4,
          "Unexpected partition");
  j::array rows;
  for (std::size_t i = 0; i < dy.size(); ++i) {
    auto part = source;
    for (auto *side : {&part.left, &part.right}) {
      side->raw = select_contours(side->raw, {i});
      side->snapshot_method = "static-gid-contour-" + std::to_string(i);
    }
    part.mapping =
        i == 0 ? "declared-body" : "declared-dot-" + std::to_string(i);
    part.left.transform[5] = dy[i];
    auto placed = v::prepare(part);
    require(placed[0].contours == placed[1].contours,
            "Declared translation fails directed records");
    auto r = compare_representation(placed[0], placed[1]);
    require(bool(r.proof), "Missing constituent proof");
    rows.emplace_back(j::object{
        {"contour", i},
        {"dy", dy[i]},
        {"directed_records_identical", true},
        {"fill", replay(part, v::encode_representation(part, *r.proof), dest,
                        "part-" + std::to_string(i))}});
  }
  return rows;
}
} // namespace

int main(int argc, char **argv) try {
  require(argc == 4,
          "Usage: production-case FIXTURES CASE_ID OUTPUT_DIRECTORY");
  fs::path root = argv[1], dest = argv[3];
  std::string id = argv[2];
  fs::create_directories(dest);
  auto manifest = j::parse(
      read(root / (id.starts_with("snapshot-") ? "production/supplement.json"
                                               : "production/cases.json")));
  auto &selected = manifest.at("cases").at(id);
  auto kind = string(selected.at("selector"));
  auto side = [&](unsigned index) {
    auto name = string(selected.at("files").at(index));
    return select(root, manifest.at("files").at(name), kind,
                  selected.at("values").at(index).to_number<unsigned>());
  };
  j::object result{{"case", id}, {"group", selected.at("group")}};
  try {
    auto a = side(0), b = side(1);
    result["before"] = a.record;
    result["after"] = b.record;
    if (!a.unsupported.empty() || !b.unsupported.empty())
      throw Unsupported(!a.unsupported.empty() ? a.unsupported : b.unsupported);
    if (id == "controlled-split")
      split_and_reorder(b.selection);
    if (id == "source-decompose")
      require(a.record.at("component_instances") == 2 &&
                  b.record.at("component_instances") == 0,
              "Expected stored components in the first compiler output only");
    v::Inputs in{std::move(a.selection), std::move(b.selection)};
    in.mapping = "production-case-" + id;
    in.comparison_upm = in.left.raw.units_per_em;
    require(in.right.raw.units_per_em == in.comparison_upm &&
                in.left.raw.frame == in.right.raw.frame,
            "Incompatible selections");
    a.record["raw_sha256"] = v::canonical_outline_hash(in.left.raw);
    b.record["raw_sha256"] = v::canonical_outline_hash(in.right.raw);
    result["before"] = a.record;
    result["after"] = b.record;
    result["fill"] = do_fill(in, dest);
    result["peak_after_fill_bytes"] = peak();
    if (id == "shantell-grid" || id == "holdout-o" || id == "snapshot-o")
      result["area"] = do_area(in, dest);
    if (id == "djv-dots")
      result["parts"] = check_dots(in, dest);
  } catch (const Unsupported &e) {
    result["fill"] = j::object{
        {"decision", "unsupported"},
        {"stop_reason", e.what()},
        {"interval_width", nullptr},
        {"work", 0},
        {"compare_ms", nullptr},
        {"proof_family", "none"},
        {"limits", limits_record(ComparisonLimits{})},
        {"replay", j::object{{"verifier", "no_claim"}, {"reason", e.what()}}}};
    if (id == "holdout-o")
      result["area"] = j::object{{"stop", "no_supported_outline"},
                                 {"interval_width", nullptr}};
  }
  result["process_peak_bytes"] = peak();
  write(dest / "result.json", j::serialize(result));
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
