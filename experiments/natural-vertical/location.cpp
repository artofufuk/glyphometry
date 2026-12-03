#include "component_manifest.hpp"
#include "sha256.hpp"
#include <glyphometry/font.hpp>
#include <glyphometry/gap_verifier.hpp>

#include <boost/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>

namespace {
using namespace glyphometry;
namespace fs = std::filesystem;
namespace j = boost::json;
namespace v = verification;
using Indices = std::vector<std::size_t>;
using Roles = std::map<PartRole, Indices>;

void require(bool ok, const std::string &message) {
    if (!ok)
        throw std::runtime_error(message);
}

std::string read_manifest(const fs::path &path) {
    const auto length = fs::file_size(path);
    require(length <= 65536, "Role manifest exceeds its byte limit");
    std::ifstream file(path, std::ios::binary);
    std::string bytes(static_cast<std::size_t>(length), '\0');
    require(static_cast<bool>(file.read(bytes.data(), bytes.size())), "Cannot read role manifest");
    return bytes;
}

void write(const fs::path &path, std::string_view bytes) {
    std::ofstream file;
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file.open(path, std::ios::binary);
    file << bytes << '\n';
    file.close();
}

Roles partition(const ComponentManifest &manifest, const Outline &full) {
    Roles roles;
    std::set<std::size_t> seen;
    for (const auto &part : manifest.parts) {
        require(!part.before.empty() && roles.emplace(part.role, part.before).second, "Empty or duplicate role");
        for (const auto i : part.before)
            require(i < full.contours.size() && seen.insert(i).second, "Invalid or repeated contour");
    }
    require(roles.size() == 3 && roles.contains(PartRole::body) && roles.contains(PartRole::left_dot) &&
            roles.contains(PartRole::right_dot) && seen.size() == full.contours.size(), "Incomplete role partition");
    return roles;
}

struct Variant {
    const char *name;
    int dx, dy;
};

Outline change_left_dot(const Outline &original, const Roles &roles, const Variant &variant) {
    Outline changed = original;
    for (auto i : roles.at(PartRole::left_dot))
        for (auto &segment : changed.contours[i])
            for (auto &p : segment) {
                p.x += variant.dx;
                p.y += variant.dy;
            }
    for (const auto role : {PartRole::body, PartRole::right_dot})
        for (auto i : roles.at(role))
            require(changed.contours[i] == original.contours[i], "A control changed an unselected contour");
    return changed;
}

j::array interval(const GapInterval &i) { return {i.lower.str(), i.upper.str()}; }

GapInterval subtract(const GapInterval &after, const GapInterval &before) {
    return {after.lower - before.upper, after.upper - before.lower};
}

const char *direction(const GapInterval &d, bool identical, const char *up, const char *down) {
    if (identical) return "unchanged_identical_geometry";
    if (d.lower > 0) return up;
    if (d.upper < 0) return down;
    return "undetermined_from_enclosures";
}

struct Measurement {
    GapInterval clearance;
    std::vector<GapInterval> locations;
};

Measurement measure(const fs::path &out, const SourcedOutline &source, const Roles &roles,
                    const std::string &manifest_hash, const Outline &changed,
                    const std::string &changed_hash, const Variant &variant, PartRole role,
                    const Measurement *baseline, j::array &rows) {
    const bool left = role == PartRole::left_dot;
    const std::string dot = left ? "left_dot" : "right_dot";
    const std::string stem = std::string(variant.name) + "-" + dot;
    const auto &body_indices = roles.at(PartRole::body), &dot_indices = roles.at(role);
    v::Inputs in;
    in.left.raw = select_contours(source.outline, body_indices);
    in.right.raw = select_contours(source.outline, dot_indices);
    in.comparison_upm = source.outline.units_per_em;
    in.mapping = "role_manifest=" + manifest_hash + " control=" + variant.name + " full_outline=" + changed_hash;
    for (auto side : {&in.left, &in.right}) {
        side->source_sha256 = source.source.sha256;
        side->snapshot_method = "static-glyf-unhinted; contour subset in original frame";
    }
    const std::string gid = "U+00D6 gid " + std::to_string(source.source.gid);
    in.left.glyph = gid + " body " + j::serialize(j::value_from(body_indices));
    in.right.glyph = gid + " " + dot + " " + j::serialize(j::value_from(dot_indices));
    if (left) {
        in.right.transform[4] = variant.dx;
        in.right.transform[5] = variant.dy;
    }
    const auto selected = v::prepare(in);
    require(selected[0].contours == select_contours(changed, body_indices).contours &&
            selected[1].contours == select_contours(changed, dot_indices).contours,
            "Selected affine placement does not match the full control outline");
    const bool identical = selected[0].contours == in.left.raw.contours &&
                           selected[1].contours == in.right.raw.contours;
    const Rational x_tolerance = Rational(1) / 100;
    const auto result = local_vertical_clearance_location(selected[0], selected[1], {}, x_tolerance);
    const auto &gap = result.clearance;
    require(gap.bounds && gap.certificate && gap.certificate->curve && !result.possible_x.empty() &&
            result.x_tolerance_met.has_value(),
            stem + ": " + gap_status_name(gap.status));
    const std::string inputs = v::encode_inputs(in);
    const std::string proof = v::encode_clearance_location(in, {*gap.certificate, result.possible_x});
    const auto verdict = v::verify_serialized(inputs, proof);
    require(verdict.accepted, stem + ": " + verdict.reason);
    write(out / (stem + "-inputs.json"), inputs);
    write(out / (stem + "-proof.json"), proof);

    Measurement measured{*gap.bounds, result.possible_x};
    const auto &reference = baseline ? *baseline : measured;
    const auto delta = subtract(measured.clearance, reference.clearance);
    const GapInterval x_delta{measured.locations.front().lower - reference.locations.back().upper,
                              measured.locations.back().upper - reference.locations.front().lower};
    if (identical)
        require(measured.clearance == reference.clearance && measured.locations == reference.locations,
                "Identical geometry produced inconsistent enclosures");
    if (left && variant.dy)
        require(delta.lower > 0 && delta.lower <= variant.dy && delta.upper >= variant.dy,
                "Vertical translation did not enclose the applied increase");
    j::array locations;
    for (const auto &x : measured.locations)
        locations.push_back(interval(x));
    rows.emplace_back(j::object{
        {"variant", variant.name}, {"mark", dot}, {"whole_geometry_sha256", changed_hash},
        {"selected_geometry_identical_to_baseline", identical},
        {"inputs", stem + "-inputs.json"}, {"certificate", stem + "-proof.json"}, {"verifier", verdict.reason},
        {"common_x", interval(gap.certificate->curve->common_x)}, {"clearance", interval(measured.clearance)},
        {"clearance_status", gap_status_name(gap.status)}, {"location_status", gap_status_name(result.location_status)},
        {"requested_x_tolerance", x_tolerance.str()}, {"x_tolerance_met", *result.x_tolerance_met},
        {"possible_x", std::move(locations)}, {"clearance_difference_enclosure", interval(delta)},
        {"clearance_delta", interval(identical ? GapInterval{0, 0} : delta)},
        {"clearance_change", direction(delta, identical, "increased", "decreased")},
        {"possible_x_difference_enclosure", interval(x_delta)},
        {"x_change", direction(x_delta, identical, "right", "left")}, {"visited", gap.visited}});
    return measured;
}
} // namespace

int main(int argc, char **argv) try {
    if (argc != 3)
        throw std::invalid_argument("Usage: glyphometry-clearance-location FIXTURES NEW_OUTPUT_DIRECTORY");
    const fs::path fixtures = argv[1], out = argv[2];
    const auto bytes = read_manifest(fixtures / "components/dejavu-odiaeresis.json");
    const auto manifest = cli::parse_component_manifest(bytes);
    const auto manifest_hash = detail::sha256({reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()});
    const Font font(fixtures / "historical/DejaVuSans-2.35.ttf");
    const auto &binding = manifest.before;
    require(font.sha256() == "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22" &&
            font.sha256() == binding.sha256 && font.mappings().at({0xD6}) == binding.gid, "Font binding mismatch");
    const auto source = font.sourced_outline(binding.gid);
    require(binding.selection && *binding.selection == source.source.selection, "Selection context mismatch");
    const auto roles = partition(manifest, source.outline);
    require(fs::create_directory(out), "Choose a new output directory");
    j::array rows, controls;
    std::map<PartRole, Measurement> baseline;
    for (const auto &variant : {Variant{"baseline", 0, 0}, Variant{"left_x_plus_64", 64, 0},
                                Variant{"left_y_plus_16", 0, 16}, Variant{"unchanged", 0, 0}}) {
        const auto changed = change_left_dot(source.outline, roles, variant);
        const auto hash = v::canonical_outline_hash(changed);
        controls.emplace_back(j::object{{"name", variant.name}, {"source", baseline.empty() ? "natural_font" :
                                      "controlled_change_from_real_geometry"},
                                      {"left_translation", {variant.dx, variant.dy}}, {"full_outline_sha256", hash}});
        for (auto role : {PartRole::left_dot, PartRole::right_dot}) {
            auto it = baseline.find(role);
            auto result = measure(out, source, roles, manifest_hash, changed, hash, variant, role,
                                  it == baseline.end() ? nullptr : &it->second, rows);
            if (it == baseline.end())
                baseline.emplace(role, std::move(result));
        }
    }
    const j::object summary{{"schema", "glyphometry.clearance-location-controls/1"},
        {"font", "DejaVuSans-2.35.ttf"}, {"font_sha256", font.sha256()}, {"gid", binding.gid},
        {"frame", source.outline.frame}, {"units", "font_units"}, {"upm", source.outline.units_per_em},
        {"role_manifest_sha256", manifest_hash}, {"body_contours", j::value_from(roles.at(PartRole::body))},
        {"left_dot_contours", j::value_from(roles.at(PartRole::left_dot))},
        {"right_dot_contours", j::value_from(roles.at(PartRole::right_dot))},
        {"controls", std::move(controls)}, {"rows", std::move(rows)}};
    write(out / "results.json", j::serialize(summary));
    std::cout << "verified eight clearance-location certificates (results.json)\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
