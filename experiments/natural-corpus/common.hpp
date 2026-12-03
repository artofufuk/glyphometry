#pragma once
#include "sha256.hpp"
#include <boost/json.hpp>
#include <filesystem>
#include <fstream>
#include <glyphometry/font.hpp>
#include <glyphometry/verifier.hpp>
#include <map>
#include <set>
#include <string>

namespace nc {
namespace j = boost::json;
namespace fs = std::filesystem;
namespace v = glyphometry::verification;
using namespace glyphometry;
using Key = std::pair<GlyphId, GlyphId>;

inline void require(bool ok, std::string message) {
  if (!ok)
    throw std::runtime_error(std::move(message));
}
inline std::string bytes(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  require(bool(in), "Cannot open " + path.string());
  return {std::istreambuf_iterator<char>(in), {}};
}
inline std::string hash(const std::string &value) {
  return detail::sha256(
      {reinterpret_cast<const std::uint8_t *>(value.data()), value.size()});
}
inline j::object load(const fs::path &path) {
  return j::parse(bytes(path)).as_object();
}
inline void save(const fs::path &path, const j::value &data) {
  std::ofstream out(path, std::ios::binary);
  out << j::serialize(data) << '\n';
  require(bool(out), "Cannot write " + path.string());
}
inline std::string str(const j::value &value) {
  return std::string(value.as_string());
}
inline Key key(const j::value &row) {
  return {row.at("left_gid").to_number<GlyphId>(),
          row.at("right_gid").to_number<GlyphId>()};
}
inline Key scan_key(const j::value &row) {
  return {row.at("left").at("gid").to_number<GlyphId>(),
          row.at("right").at("gid").to_number<GlyphId>()};
}

struct Corpus {
  std::string left, right, scan_hash;
  unsigned count;
};
inline const std::map<std::string, Corpus> corpora{
    {"bangers",
     {"bangers/Bangers-2.000.ttf", "bangers/Bangers-2.100.ttf",
      "b842667a51b0c68349c89c70c121aa489ecfa884d9ca976866faf99603085550", 583}},
    {"historical",
     {"historical/DejaVuSans-2.35.ttf", "historical/DejaVuSans-2.36.ttf",
      "524bd6339ad162ad63c3a53970521941ac4c0624233a2a7fc989f8ea41e1c203",
      6241}},
    {"holdout",
     {"fira/baseline.ttf", "fira/candidate.ttf",
      "14c0da11654a09802774d6e85e7f68a9d6d48d840f484cc7de5036a8b633289d", 7}},
    {"atkinson-self",
     {"atkinson/AtkinsonHyperlegible-Regular.ttf",
      "atkinson/AtkinsonHyperlegible-Regular.ttf",
      "353ea541e7428a0536582c6d0dc5d0b6e7012c6cdcff593d73a117468c8f31b9",
      369}}};
inline const std::string panel_hash =
    "96640b0914892f9ad6730bca3cedd85cc6f19ad3ff83e1c18c9e2d4c2b69e987";
struct Sources {
  Corpus corpus;
  Font left, right;
  j::object scan;
  std::set<Key> panel;
  Sources(const fs::path &src, const std::string &label,
          const fs::path &panel_file)
      : corpus(corpora.at(label)), left(src / "fixtures" / corpus.left),
        right(src / "fixtures" / corpus.right) {
    auto doc = bytes(src / "evidence" / "scans" / (label + ".json"));
    require(hash(doc) == corpus.scan_hash, "Frozen scan bytes differ");
    scan = j::parse(doc).as_object();
    require(str(scan.at("left").at("sha256")) == left.sha256() &&
                str(scan.at("right").at("sha256")) == right.sha256(),
            "Frozen font SHA-256 mismatch");
    std::set<Key> unique;
    for (const auto &row : scan.at("pairs").as_array())
      require(unique.insert(scan_key(row)).second, "Duplicate frozen key");
    require(unique.size() == corpus.count,
            "Frozen paired inventory size mismatch");
    auto manifest = bytes(panel_file);
    require(hash(manifest) == panel_hash, "Panel SHA-256 mismatch");
    if (label == "bangers") {
      auto parsed = j::parse(manifest);
      for (const auto &row : parsed.at("rows").as_array())
        require(unique.contains(key(row)) && panel.insert(key(row)).second,
                "Unknown or duplicate panel key");
      require(panel.size() == 21, "Wrong panel denominator");
    }
  }
  v::Inputs inputs(const j::value &row) const {
    auto [l, r] = scan_key(row);
    require(left.names().at(l) == str(row.at("left").at("name")) &&
                right.names().at(r) == str(row.at("right").at("name")),
            "Frozen glyph name mismatch");
    v::Inputs in;
    in.left.raw = left.outline(l);
    in.right.raw = right.outline(r);
    require(in.left.raw.units_per_em == in.right.raw.units_per_em,
            "Cohort requires common UPM");
    in.left.source_sha256 = left.sha256();
    in.right.source_sha256 = right.sha256();
    in.left.glyph = std::to_string(l);
    in.right.glyph = std::to_string(r);
    in.left.snapshot_method = in.right.snapshot_method =
        "native-sfnt-default-instance";
    in.comparison_upm = in.left.raw.units_per_em;
    in.mapping = j::serialize(j::array{row.at("match"), row.at("mappings")});
    return in;
  }
};
inline void count(j::object &counts, const std::string &name) {
  auto &value = counts[name];
  value = (value.is_null() ? 0 : value.to_number<std::uint64_t>()) + 1;
}
} // namespace nc
