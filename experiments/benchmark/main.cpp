#include <boost/json.hpp>
#include <chrono>
#include <fstream>
#include <glyphometry/font.hpp>
#include <glyphometry/representation.hpp>
#include <glyphometry/polygon_verifier.hpp>
#include <glyphometry/verifier.hpp>
#include <iostream>
#include <set>
#ifdef __unix__
#include <sys/resource.h>
#endif
#ifdef __APPLE__
#include <sys/resource.h>
#endif

namespace j = boost::json;
using namespace glyphometry;
namespace v = glyphometry::verification;
using Clock = std::chrono::steady_clock;
namespace {
j::object load(const char *path) {
  std::ifstream in(path);
  if (!in)
    throw std::runtime_error("Missing scan report");
  std::string bytes(std::istreambuf_iterator<char>(in), {});
  return j::parse(bytes).as_object();
}
std::string str(const j::value &x) { return std::string(x.as_string()); }
std::pair<GlyphId, GlyphId> ids(const j::value &row) {
  return {row.at("left").at("gid").to_number<GlyphId>(),
          row.at("right").at("gid").to_number<GlyphId>()};
}
void increment(j::object &counts, const std::string &key) {
  auto &total = counts[key];
  total = (total.is_null() ? 0 : total.to_number<std::uint64_t>()) + 1;
}
j::value peak_bytes() {
#if defined(__APPLE__) || defined(__unix__)
  struct rusage r{};
  if (getrusage(RUSAGE_SELF, &r) == 0) {
#ifdef __APPLE__
    return static_cast<std::uint64_t>(r.ru_maxrss);
#else
    return static_cast<std::uint64_t>(r.ru_maxrss) * 1024;
#endif
  }
#endif
  return nullptr;
}
} // namespace
int main(int argc, char **argv) try {
  if (argc != 5)
    throw std::invalid_argument("Usage: glyphometry-benchmark OLD.ttf NEW.ttf "
                                "BASELINE-SCAN.json CURRENT-SCAN.json");
  Font a(argv[1]), b(argv[2]);
  auto old = load(argv[3]), now = load(argv[4]);
  std::map<std::pair<GlyphId, GlyphId>, std::string> baseline;
  for (const auto *report : {&old, &now})
    if (str(report->at("left").at("sha256")) != a.sha256() ||
        str(report->at("right").at("sha256")) != b.sha256())
      throw std::invalid_argument("Font/report hash mismatch");
  for (const auto &row : old.at("pairs").as_array())
    if (!baseline.emplace(ids(row), str(row.at("decision"))).second)
      throw std::invalid_argument("Duplicate old pair");
  std::map<GlyphId, std::size_t> lhs, rhs;
  for (const auto &row : now.at("pairs").as_array()) {
    auto [l, r] = ids(row);
    ++lhs[l];
    ++rhs[r];
  }
  j::object methods, diagnostics, verification, transitions;
  j::array pairs, timings;
  std::size_t ambiguities = 0, unsupported = 0, over256 = 0, wider_changed = 0,
              failed = 0;
  double compare_ms = 0, replay_ms = 0, wider_ms = 0;
  auto since = [](auto start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start)
        .count();
  };
  for (const auto &row : now.at("pairs").as_array()) {
    auto [l, r] = ids(row);
    auto previous = baseline.at({l, r});
    baseline.erase({l, r});
    auto decision = str(row.at("decision")), method = str(row.at("method"));
    std::string status = "no_certificate", diagnosis, family = "none";
    std::size_t segments = 0, pieces = 0, visits = 0;
    double compare_time = 0, replay_time = 0;
    if (lhs[l] > 1 || rhs[r] > 1)
      ++ambiguities;
    if (method == "unsupported") {
      ++unsupported;
      diagnosis = str(row.at("reason"));
    } else {
      auto x = a.outline(l), y = b.outline(r);
      const auto start = Clock::now();
      auto current = compare_region(x, y);
      compare_time = since(start);
      compare_ms += compare_time;
      visits = current.stats.work;
      if (current.detail.decision != decision)
        throw std::runtime_error("Scan/replay decision mismatch");
      segments =
          std::max(current.stats.left_segments, current.stats.right_segments);
      if (segments > 256)
        ++over256;
      if (decision == "inconclusive") {
        ComparisonLimits larger;
        larger.max_search_segments = 512;
        auto timed = Clock::now();
        auto extended = compare_region(x, y, larger);
        wider_ms += since(timed);
        wider_changed += extended.detail.decision != decision;
        diagnosis =
            current.detail.reason.empty() ? method : current.detail.reason;
        status = "inconclusive";
      } else {
        const auto t = Clock::now();
        v::Inputs inputs;
        inputs.left.raw = x;
        inputs.right.raw = y;
        inputs.left.source_sha256 = a.sha256();
        inputs.right.source_sha256 = b.sha256();
        inputs.left.glyph = std::to_string(l);
        inputs.right.glyph = std::to_string(r);
        inputs.comparison_upm = x.units_per_em;
        inputs.mapping = "frozen-scan-gid-pair";
        std::string proof;
        if (decision == "different" && current.detail.witness &&
            current.detail.winding)
          proof = v::encode_difference(inputs, *current.detail.witness,
                                       *current.detail.winding);
        else if (decision == "equal") {
          if (current.proof) {
            proof = v::encode_representation(inputs, *current.proof);
            pieces = current.stats.certificate_pieces;
          } else {
            auto repr = compare_representation(x, y);
            if (repr.proof) {
              proof = v::encode_representation(inputs, *repr.proof);
              pieces = repr.stats.certificate_pieces;
            }
          }
        }
        if (proof.empty() && decision=="equal" && method=="complete_polygon_slabs") {
          try {
            proof=v::encode_polygon_equality(inputs);
            family="polygon-fill-v1";
          } catch (const std::length_error&) { diagnosis="polygon_certificate_budget"; }
        }
        if (!proof.empty()) {
          if (family=="none") family = decision=="different" ? "winding-difference-v1" : "representation-v1";
          auto verdict = v::verify_serialized(v::encode_inputs(inputs), proof);
          status = verdict.accepted ? "verified" : "rejected";
          if (!verdict.accepted) {
            ++failed;
            diagnosis = verdict.reason;
          }
        }
        replay_time = since(t);
        replay_ms += replay_time;
      }
    }
    increment(methods, method);
    increment(verification, status);
    increment(transitions, previous + " -> " + decision);
    if (!diagnosis.empty())
      increment(diagnostics, diagnosis);
    timings.emplace_back(j::object{{"left_gid", l},
                                   {"right_gid", r},
                                   {"comparison_ms", compare_time},
                                   {"proof_and_replay_ms", replay_time},
                                   {"process_high_water_bytes", peak_bytes()}});
    pairs.emplace_back(j::object{{"left_gid", l},
                                 {"right_gid", r},
                                 {"before", previous},
                                 {"after", decision},
                                 {"method", method},
                                 {"diagnostic", diagnosis},
                                 {"independent", status},{"replay_family",family},
                                 {"segments_max", segments},
                                 {"work_charged", visits},
                                 {"proof_pieces", pieces}});
  }
  if (!baseline.empty())
    throw std::runtime_error("Omitted baseline pairs");
  j::object result{
      {"schema", "glyphometry.paired-benchmark/1"},
      {"font_a", a.sha256()},
      {"font_b", b.sha256()},
      {"legacy_summary", old.at("summary")},
      {"new_summary", now.at("summary")},
      {"paired_denominator", pairs.size()},
      {"paired_gid_participates_in_multiple_pairs", ambiguities},
      {"unsupported_within_inconclusive", unsupported},
      {"methods", methods},
      {"diagnostics", diagnostics},
      {"verification", verification},
      {"transitions", transitions},
      {"larger_limit_experiment",
       j::object{{"default_search_segment_cap", 256},
                 {"alternative", 512},
                 {"over_default_cap", over256},
                 {"changed_previously_inconclusive", wider_changed}}},
      {"telemetry", j::object{{"default_comparison_ms", compare_ms},
                              {"wide_inconclusive_only_ms", wider_ms},
                              {"proof_and_verification_ms", replay_ms},
                              {"process_peak_rss_bytes", peak_bytes()},
                              {"by_pair", std::move(timings)}}},
      {"pairs", std::move(pairs)}};
  std::cout << j::serialize(result) << '\n';
  return failed ? 1 : 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 2;
}
