#include "common.hpp"
#include <iostream>
namespace {
using namespace nc;
j::object describe(j::object run, const fs::path &path) {
  run.erase("rows");
  run["process"] = load(path.string() + ".telemetry");
  return run;
}
void strip(j::object &row) {
  for (auto field : {"left_gid", "right_gid", "snapshot_sha256",
                     "old_scan_method", "old_scan_decision", "representative"})
    row.erase(field);
}
void pair_runs(const fs::path &source, const fs::path &a, const fs::path &b,
               const fs::path &replay, const fs::path &cli,
               const fs::path &dest) {
  auto old = load(a), now = load(b), checked = load(replay);
  for (auto field : {"corpus", "scan_sha256", "font_sha256", "panel_sha256",
                     "subset", "total"})
    require(old.at(field) == now.at(field),
            "Paired cohort mismatch: " + std::string(field));
  for (auto field :
       {"max_work", "max_search_segments", "max_contours", "max_segments",
        "max_coordinate_bits", "max_intermediate_bits",
        "max_certificate_pieces", "comparison_wall_limit_ms"})
    require(old.at("settings").at(field) == now.at("settings").at(field),
            "Unequal deterministic budget");
  require(checked.at("corpus") == old.at("corpus"), "Wrong replay corpus");
  std::map<Key, j::value> verified;
  for (const auto &row : checked.at("rows").as_array())
    require(verified.emplace(key(row), row).second, "Duplicate frozen replay");
  auto label = str(old.at("corpus"));
  auto frozen = load(source / "evidence" / "scans" / (label + ".json"));
  const bool primary = cli != "-";
  j::object scan;
  if (primary) {
    scan = load(cli);
    for (auto field : {"left", "right", "mapping_changes", "unpaired", "scope"})
      require(frozen.at(field) == scan.at(field),
              "Live CLI inventory differs from 0.5.0");
    require(scan.at("pairs").as_array().size() ==
                old.at("rows").as_array().size(),
            "CLI inventory size changed");
  }
  const auto &previous = old.at("rows").as_array();
  const auto &next = now.at("rows").as_array();
  require(previous.size() == next.size() &&
              previous.size() == old.at("total").to_number<std::size_t>(),
          "Unpaired cohort");
  j::array rows, representatives;
  j::object transitions, from_unresolved, panel_transitions, replay_status;
  std::set<Key> unique;
  std::size_t frozen_accepted = 0, rejections = 0, regressions = 0;
  for (std::size_t i = 0; i != previous.size(); ++i) {
    const auto &left = previous[i];
    const auto &right = next[i];
    const auto k = key(left);
    require(k == key(right) && unique.insert(k).second,
            "Missing, reordered or duplicate key");
    for (auto field : {"old_scan_decision", "old_scan_method", "representative",
                       "snapshot_sha256"})
      require(left.at(field) == right.at(field),
              "Frozen identity or snapshot changed");
    if (primary) {
      const auto &expected = frozen.at("pairs").as_array()[i];
      const auto &actual = scan.at("pairs").as_array()[i];
      require(scan_key(expected) == k && scan_key(actual) == k,
              "CLI pair order or identity changed");
      for (auto field : {"left", "right", "mappings", "match"})
        require(expected.at(field) == actual.at(field), "CLI mapping drift");
      require(expected.at("decision") == left.at("decision") &&
                  actual.at("decision") == right.at("decision"),
              "Normal CLI and paired runner disagree");
      if (actual.at("decision") != "equal")
        require(actual.at("method") == right.at("method"),
                "Normal CLI and runner disagree on difference/search method");
    }
    auto before = str(left.at("decision")), after = str(right.at("decision"));
    std::string status = "no_difference_claim";
    if (after == "different") {
      auto it = verified.find(k);
      require(it != verified.end() &&
                  it->second.at("wire_sha256") == right.at("wire_sha256"),
              "Missing/mismatched frozen proof");
      status = it->second.at("accepted").as_bool() ? "accepted" : "rejected";
      if (status == "accepted")
        ++frozen_accepted;
      else
        ++rejections;
      verified.erase(it);
    }
    if (left.at("verifier") == "rejected" || right.at("verifier") == "rejected")
      ++rejections;
    if (before != "inconclusive" && before != after)
      ++regressions;
    count(transitions, before + " -> " + after);
    if (left.at("old_scan_decision") == "inconclusive")
      count(from_unresolved, after);
    count(replay_status, status);
    auto x = left.as_object();
    auto y = right.as_object();
    strip(x);
    strip(y);
    j::object comparison{{"left_gid", k.first},
                         {"right_gid", k.second},
                         {"representative", left.at("representative")},
                         {"snapshot_sha256", left.at("snapshot_sha256")},
                         {"frozen_scan_decision", left.at("old_scan_decision")},
                         {"frozen_scan_method", left.at("old_scan_method")},
                         {"old", std::move(x)},
                         {"new", std::move(y)},
                         {"frozen_verifier", status}};
    if (primary)
      comparison["new_scan_method"] =
          scan.at("pairs").as_array()[i].at("method");
    if (left.at("representative").as_bool()) {
      count(panel_transitions, before + " -> " + after);
      representatives.emplace_back(comparison);
    }
    rows.emplace_back(std::move(comparison));
  }
  require(verified.empty(), "Extra serialized difference");
  j::object summary{
      {"schema", "glyphometry.natural-paired/1"},
      {"corpus", label},
      {"paired_denominator", unique.size()},
      {"old", describe(std::move(old), a)},
      {"new", describe(std::move(now), b)},
      {"transitions", transitions},
      {"original_inconclusive_new_decisions", from_unresolved},
      {"panel_transitions", panel_transitions},
      {"candidate_differences_replayed_with_0.5.0", frozen_accepted},
      {"frozen_verifier", replay_status},
      {"rejected_claims", rejections},
      {"formerly_conclusive_decision_changes", regressions},
      {"old_scan_inventory", frozen.at("summary")},
      {"new_scan_inventory", primary ? scan.at("summary") : j::value(nullptr)}};
  save(dest.string() + ".summary.json", summary);
  if (label == "bangers" && primary)
    save(dest.string() + ".panel.json", representatives);
  save(dest, rows);
  require(rejections == 0,
          "Independent verifier rejected a claim; see retained rows");
  if (primary)
    require(regressions == 0,
            "A previously conclusive decision changed; see retained rows");
}
} // namespace
int main(int argc, char **argv) try {
  if (argc != 7)
    throw std::invalid_argument(
        "SOURCE OLD_RUN NEW_RUN FROZEN_REPLAY CURRENT_CLI_OR_DASH OUTPUT");
  pair_runs(argv[1], argv[2], argv[3], argv[4], argv[5], argv[6]);
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
