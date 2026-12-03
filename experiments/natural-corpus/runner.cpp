#include "common.hpp"
#include <chrono>
#include <glyphometry/polygon_verifier.hpp>
#include <glyphometry/representation.hpp>
#include <iostream>
#if defined(__unix__) || defined(__APPLE__)
#include <sys/resource.h>
#endif

namespace {
using namespace nc;
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start)
      .count();
}
j::value peak_rss() {
#if defined(__unix__) || defined(__APPLE__)
  rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) == 0) {
    std::uint64_t scale = 1024;
#ifdef __APPLE__
    scale = 1;
#endif
    return std::uint64_t(usage.ru_maxrss) * scale;
  }
#endif
  return nullptr;
}
template <class Limits>
j::object configure(Limits &limits, const std::string &arm) {
  require(arm == "release" || arm == "disabled" || arm == "tight" ||
              arm == "wide" || arm == "grid-tight",
          "Unknown arm");
#ifdef GLYPHOMETRY_CONTROL_GRID
  require(arm == "grid-tight", "Grid-only control must run in grid-tight arm");
#else
  require(arm != "grid-tight",
          "Grid-only control requires frozen patched target");
#endif
  limits.max_work = arm == "wide"                           ? 4000000
                    : arm == "tight" || arm == "grid-tight" ? 8192
                                                            : 2000000;
  limits.max_search_segments = arm == "wide" ? 512 : 256;
  limits.max_contours = 4096;
  limits.max_segments = 32768;
  limits.max_coordinate_bits = 512;
  limits.max_intermediate_bits = 131072;
  limits.max_certificate_pieces = 65536;
  j::object p{{"max_work", limits.max_work},
              {"max_search_segments", limits.max_search_segments},
              {"max_contours", limits.max_contours},
              {"max_segments", limits.max_segments},
              {"max_coordinate_bits", limits.max_coordinate_bits},
              {"max_intermediate_bits", limits.max_intermediate_bits},
              {"max_certificate_pieces", limits.max_certificate_pieces},
              {"legacy_grid_cap", arm == "grid-tight" ? 65536 : 100},
              {"spatial_enabled", false},
              {"max_spatial_cells", nullptr},
              {"max_spatial_depth", nullptr},
              {"comparison_wall_limit_ms", 0}};
  if constexpr (requires { limits.enable_spatial_witness; }) {
    limits.enable_spatial_witness = arm != "disabled";
    limits.max_spatial_cells = 256;
    limits.max_spatial_depth = 16;
    limits.max_spatial_rows = 31;
    limits.wall_time = std::chrono::milliseconds(0);
    p["spatial_enabled"] = limits.enable_spatial_witness;
    p["max_spatial_cells"] = limits.max_spatial_cells;
    p["max_spatial_depth"] = limits.max_spatial_depth;
    p["max_spatial_rows"] = limits.max_spatial_rows;
  } else
    require(arm != "disabled",
            "Disabled-spatial ablation requires the candidate executable");
  return p;
}
template <class Stats> j::object spatial_stats(const Stats &s) {
  if constexpr (requires { s.spatial_cells; })
    return {{"depth_limited_hulls", s.spatial_depth_limited_hulls},
            {"cells", s.spatial_cells},
            {"rows", s.spatial_rows},
            {"queries", s.spatial_queries},
            {"work", s.spatial_work},
            {"depth", s.spatial_depth}};
  return {{"depth_limited_hulls", 0},
          {"cells", 0},
          {"rows", 0},
          {"queries", 0},
          {"work", 0},
          {"depth", 0}};
}
template <class ResultType>
void record_cell(const ResultType &result, j::object &row) {
  if constexpr (requires { result.witness_cell; }) {
    if (result.witness_cell) {
      j::array cell;
      for (const auto &value : *result.witness_cell)
        cell.emplace_back(value.str());
      row["witness_cell"] = std::move(cell);
    }
  }
}
bool selected(const Sources &sources, const j::value &row,
              const std::string &subset) {
  if (subset == "all")
    return true;
  if (subset == "survivors")
    return row.at("decision") == "inconclusive";
  if (subset == "panel")
    return sources.panel.contains(scan_key(row));
  throw std::invalid_argument("Unknown subset");
}
void run(const fs::path &src, const std::string &label, const fs::path &panel,
         const std::string &subset, const std::string &arm,
         const fs::path &dest) {
  const auto started = Clock::now();
  const Sources sources(src, label, panel);
  ComparisonLimits limits;
  auto settings = configure(limits, arm);
  j::array rows;
  j::object decisions, methods, diagnostics, verifiers;
  double comparisons = 0, replays = 0;
  std::size_t total_work = 0;
  std::ofstream proofs(dest.string() + ".wires", std::ios::binary);
  require(bool(proofs), "Cannot open difference wire output");
  for (const auto &frozen : sources.scan.at("pairs").as_array()) {
    if (!selected(sources, frozen, subset))
      continue;
    auto [l, r] = scan_key(frozen);
    auto in = sources.inputs(frozen);
    const auto tic = Clock::now();
    auto cmp = compare_region(in.left.raw, in.right.raw, limits);
    const double compare_ms = elapsed(tic);
    require(cmp.stats.work <= limits.max_work, "Work exceeds declared limit");
    const auto verify_start = Clock::now();
    auto decision = cmp.detail.decision;
    std::string wire, family = "none", verdict = "no_claim", message;
    if (decision == "different") {
      require(cmp.detail.witness && cmp.detail.winding,
              "Missing winding witness");
      family = "winding-difference-v1";
      wire = v::encode_difference(in, *cmp.detail.witness, *cmp.detail.winding);
      proofs << j::serialize(j::object{
                    {"left_gid", l}, {"right_gid", r}, {"certificate", wire}})
             << '\n';
    } else if (decision == "equal") {
      if (cmp.proof) {
        family = "representation-v1";
        wire = v::encode_representation(in, *cmp.proof);
      } else if (cmp.detail.method == "complete_polygon_slabs") {
        family = "polygon-fill-v1";
        wire = v::encode_polygon_equality(in);
      } else
        throw std::runtime_error(
            "Unsupported equality proof in evaluated corpus");
    }
    if (!wire.empty()) {
      auto result = v::verify_serialized(v::encode_inputs(in), wire);
      verdict = result.accepted ? "accepted" : "rejected";
      message = result.reason;
    }
    double replay_ms = wire.empty() ? 0 : elapsed(verify_start);
    std::string reason = cmp.detail.reason;
    if (decision == "inconclusive" && reason.empty())
      reason = cmp.detail.method;
    j::object row{
        {"left_gid", l},
        {"right_gid", r},
        {"old_scan_decision", frozen.at("decision")},
        {"old_scan_method", frozen.at("method")},
        {"representative", sources.panel.contains({l, r})},
        {"snapshot_sha256", j::array{v::canonical_outline_hash(in.left.raw),
                                     v::canonical_outline_hash(in.right.raw)}},
        {"decision", decision},
        {"method", cmp.detail.method},
        {"reason", reason},
        {"proof_family", family},
        {"verifier", verdict},
        {"verifier_reason", message},
        {"interval_width", nullptr},
        {"work", cmp.stats.work},
        {"segments",
         j::array{cmp.stats.left_segments, cmp.stats.right_segments}},
        {"spatial", spatial_stats(cmp.stats)},
        {"compare_ms", compare_ms},
        {"proof_and_replay_ms", replay_ms},
        {"process_high_water_bytes", peak_rss()}};
    if (decision == "different") {
      auto &p = *cmp.detail.witness;
      auto &w = *cmp.detail.winding;
      row["witness"] = j::array{p.x.str(), p.y.str()};
      row["winding"] = j::array{w[0], w[1]};
      row["wire_sha256"] = hash(wire);
    }
    record_cell(cmp.detail, row);
    rows.emplace_back(std::move(row));
    count(decisions, decision);
    count(methods, cmp.detail.method);
    count(verifiers, verdict);
    if (decision == "inconclusive")
      count(diagnostics, reason);
    comparisons += compare_ms;
    replays += replay_ms;
    total_work += cmp.stats.work;
  }
  proofs.close();
  require(bool(proofs), "Cannot flush difference wire output");
  auto count_rows = rows.size();
  if (subset == "all")
    require(count_rows == sources.corpus.count, "Lost cohort rows");
  if (subset == "survivors" && label == "bangers")
    require(count_rows == 423, "Lost survivor rows");
  if (subset == "panel")
    require(count_rows == 21, "Lost panel rows");
  save(dest,
       j::object{{"corpus", label},
                 {"font_sha256",
                  j::array{sources.left.sha256(), sources.right.sha256()}},
                 {"scan_sha256", sources.corpus.scan_hash},
                 {"panel_sha256", panel_hash},
                 {"arm", arm},
                 {"subset", subset},
                 {"settings", settings},
                 {"total", count_rows},
                 {"decisions", decisions},
                 {"methods", methods},
                 {"verifier", verifiers},
                 {"unresolved", diagnostics},
                 {"total_work", total_work},
                 {"comparison_ms", comparisons},
                 {"proof_and_replay_ms", replays},
                 {"process_elapsed_ms_before_serialization", elapsed(started)},
                 {"process_peak_rss_bytes_before_serialization", peak_rss()},
                 {"rows", std::move(rows)}});
  save(dest.string() + ".telemetry", j::object{{"elapsed_ms", elapsed(started)},
                                               {"peak_rss_bytes", peak_rss()}});
}
void replay(const fs::path &src, const std::string &label,
            const fs::path &panel, const fs::path &candidate,
            const fs::path &dest, const fs::path &directory) {
  Sources expected(src, label, panel);
  if (!directory.empty())
    fs::create_directories(directory);
  auto run = load(candidate);
  std::map<Key, const j::value *> original, claimed;
  for (const auto &row : expected.scan.at("pairs").as_array())
    original.emplace(scan_key(row), &row);
  for (const auto &row : run.at("rows").as_array())
    if (row.at("decision") == "different")
      require(claimed.emplace(key(row), &row).second, "Duplicate difference");
  std::ifstream wires(candidate.string() + ".wires", std::ios::binary);
  require(bool(wires), "Missing wire file");
  j::array records;
  std::string line;
  while (std::getline(wires, line)) {
    auto wire = j::parse(line);
    auto k = key(wire);
    const auto &row = *claimed.at(k);
    const auto &certificate = str(wire.at("certificate"));
    require(str(row.at("wire_sha256")) == hash(certificate),
            "Candidate wire checksum mismatch");
    auto inputs = expected.inputs(*original.at(k));
    const auto expected_doc = v::encode_inputs(inputs);
    auto result = v::verify_serialized(expected_doc, certificate);
    if (!directory.empty()) {
      const auto prefix = directory / (std::to_string(k.first) + "-" +
                                       std::to_string(k.second));
      std::ofstream input(prefix.string() + ".inputs.json", std::ios::binary);
      std::ofstream proof(prefix.string() + ".proof.json", std::ios::binary);
      input << expected_doc;
      proof << certificate;
      require(bool(input) && bool(proof),
              "Failed to write standalone replay documents");
    }
    records.emplace_back(j::object{{"left_gid", k.first},
                                   {"right_gid", k.second},
                                   {"wire_sha256", hash(certificate)},
                                   {"accepted", result.accepted},
                                   {"reason", result.reason}});
    claimed.erase(k);
  }
  require(wires.eof() && claimed.empty(),
          "Missing wire for a different decision");
  save(dest, j::object{{"corpus", label}, {"rows", std::move(records)}});
}
} // namespace
int main(int argc, char **argv) try {
  if (argc == 8 && std::string(argv[1]) == "run")
    run(argv[2], argv[3], argv[4], argv[5], argv[6], argv[7]);
  else if ((argc == 7 || argc == 8) && std::string(argv[1]) == "replay")
    replay(argv[2], argv[3], argv[4], argv[5], argv[6],
           argc == 8 ? argv[7] : "");
  else
    throw std::invalid_argument(
        "run SOURCE CORPUS PANEL SUBSET ARM OUT | replay FROZEN_SOURCE CORPUS "
        "PANEL CANDIDATE OUT");
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
