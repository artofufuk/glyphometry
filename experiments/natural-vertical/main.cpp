#include "component_manifest.hpp"
#include "sha256.hpp"
#include <boost/json.hpp>
#include <chrono>
#include <fstream>
#include <glyphometry/font.hpp>
#include <glyphometry/gap_verifier.hpp>
#include <iostream>
#include <set>

using namespace glyphometry;
namespace fs = std::filesystem;
namespace j = boost::json;
namespace v = glyphometry::verification;
namespace {
void require(bool condition, const std::string &why) {
  if (!condition)
    throw std::runtime_error(why);
}
void write(const fs::path &path, const std::string &bytes) {
  std::ofstream out(path, std::ios::binary);
  out.exceptions(std::ios::failbit | std::ios::badbit);
  out << bytes << '\n';
}
std::string read_roles(const fs::path &path) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  const auto size = in.tellg();
  require(size >= 0 && size <= 65536,
          "Cannot read role manifest within its limit");
  std::string bytes(static_cast<std::size_t>(size), '\0');
  in.seekg(0);
  require(bool(in.read(bytes.data(), size)), "Incomplete role manifest");
  return bytes;
}
using Index = std::vector<std::size_t>;
struct Roles {
  Index body, left, right;
};
Roles roles(const ComponentManifest &m, bool after, const Outline &o) {
  std::set<std::size_t> seen;
  Roles r;
  for (const auto &p : m.parts) {
    const Index &group = after ? p.after : p.before;
    for (auto i : group)
      require(i < o.contours.size() && seen.insert(i).second,
              "Overlapping or invalid role");
    Index *dst = p.role == PartRole::body        ? &r.body
                 : p.role == PartRole::left_dot  ? &r.left
                 : p.role == PartRole::right_dot ? &r.right
                                                 : nullptr;
    require(dst && dst->empty() && !group.empty(),
            "Expected one body and two named dot roles");
    *dst = group;
  }
  require(!r.body.empty() && !r.left.empty() && !r.right.empty() &&
              seen.size() == o.contours.size(),
          "Incomplete glyph coverage");
  return r;
}
j::array interval(const GapInterval &i) {
  return {i.lower.str(), i.upper.str()};
}
void measure(const fs::path &dir, const std::string &version,
             const SourcedOutline &glyph, const Index &body, const Index &dot,
             const char *part, const std::string &manifest_hash,
             j::array &rows) {
  v::Inputs in;
  in.left.raw = select_contours(glyph.outline, body);
  in.right.raw = select_contours(glyph.outline, dot);
  in.comparison_upm = glyph.outline.units_per_em;
  in.mapping = "explicit contour roles " + manifest_hash;
  for (auto side : {&in.left, &in.right}) {
    side->source_sha256 = glyph.source.sha256;
    side->snapshot_method =
        "static-glyf-unhinted; contour subset in original frame";
  }
  std::string identity = "U+00D6 gid " + std::to_string(glyph.source.gid);
  in.left.glyph = identity + " body " + j::serialize(j::value_from(body));
  in.right.glyph =
      identity + " " + part + " " + j::serialize(j::value_from(dot));
  const std::string stem = version + "-" + part;
  const auto inputs = v::encode_inputs(in);
  write(dir / (stem + "-inputs.json"), inputs);
  std::optional<GapInterval> previous;
  for (unsigned depth : {0u, 4u, 10u, 16u, 24u}) {
    GapLimits limits;
    limits.max_depth = depth;
    const auto start = std::chrono::steady_clock::now();
    auto measured = local_vertical_clearance(in.left.raw, in.right.raw, limits);
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - start)
                        .count();
    require(
        measured.bounds && measured.certificate && measured.certificate->curve,
        stem + " lacks a curved-envelope certificate at depth " +
            std::to_string(depth) + ": " + gap_status_name(measured.status));
    const auto &bounds = *measured.bounds;
    if (previous)
      require(bounds.lower >= previous->lower &&
                  bounds.upper <= previous->upper,
              "Refinement widened the enclosure");
    previous = bounds;
    const std::string proof_file =
        stem + "-depth-" + std::to_string(depth) + ".json";
    const auto proof = v::encode_vertical_gap(in, *measured.certificate);
    auto verdict = v::verify_serialized(inputs, proof);
    require(verdict.accepted, stem + " independent replay: " + verdict.reason);
    write(dir / proof_file, proof);
    rows.emplace_back(j::object{
        {"font_release", version},
        {"font_sha256", glyph.source.sha256},
        {"gid", glyph.source.gid},
        {"role_manifest_sha256", manifest_hash},
        {"body_contours", j::value_from(body)},
        {"mark", part},
        {"mark_contours", j::value_from(dot)},
        {"units_per_em", in.comparison_upm},
        {"coordinate_frame", glyph.outline.frame},
        {"units", "font_units"},
        {"quantity", "infimum_mark_lower_minus_body_upper_at_shared_x"},
        {"common_x", interval(measured.certificate->curve->common_x)},
        {"max_depth", depth},
        {"max_nodes", limits.max_nodes},
        {"vertical_tolerance", limits.vertical_tolerance.str()},
        {"work", measured.visited},
        {"producer_us", us},
        {"interval", interval(bounds)},
        {"width", Rational(bounds.upper - bounds.lower).str()},
        {"status", gap_status_name(measured.status)},
        {"verifier_verdict", verdict.reason},
        {"accepted", verdict.accepted},
        {"inputs", stem + "-inputs.json"},
        {"certificate", proof_file}});
  }
}
} // namespace

int main(int argc, char **argv) try {
  if (argc != 3)
    throw std::runtime_error(
        "Usage: glyphometry-natural-vertical FIXTURES NEW_OUTPUT_DIRECTORY");
  fs::path fixtures = argv[1], out = argv[2];
  require(fs::create_directory(out), "Choose a new output directory");
  auto bytes = read_roles(fixtures / "components/dejavu-odiaeresis.json");
  const auto m = cli::parse_component_manifest(bytes);
  const auto hash = detail::sha256(
      {reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()});
  j::array rows;
  for (bool after : {false, true}) {
    std::string release = after ? "2.36" : "2.35";
    const Font f(fixtures / "historical" / ("DejaVuSans-" + release + ".ttf"));
    const auto &binding = after ? m.after : m.before;
    require(f.sha256() == binding.sha256 &&
                f.mappings().at({0xD6}) == binding.gid,
            "Glyph or font binding mismatch");
    const auto s = f.sourced_outline(binding.gid);
    auto r = roles(m, after, s.outline);
    measure(out, release, s, r.body, r.left, "left_dot", hash, rows);
    measure(out, release, s, r.body, r.right, "right_dot", hash, rows);
  }
  write(out / "refinement.json",
        j::serialize(j::object{{"schema", "glyphometry.natural-vertical/1"},
                               {"rows", std::move(rows)}}));
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
