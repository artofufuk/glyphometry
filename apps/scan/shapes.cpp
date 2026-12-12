#include "shapes.hpp"
#include "report.hpp"
#include <glyphometry/ink_verifier.hpp>
#include <glyphometry/shape_verifier.hpp>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace glyphometry::cli {
namespace {

constexpr auto help = R"(glyphometry find FONT GLYPH [SEARCH_FONT] [--json]
glyphometry match FONT GLYPH FONT GLYPH [--proof DIRECTORY] [--json]
glyphometry shapes FONT [--json]

Select a glyph by Unicode (U+0041), decimal glyph id or stored name.
Find searches one font for affine copies of the selected drawing.
Match returns every exact map and optionally saves the first proof.
Shapes groups all repeated drawings within one font.
All maps use the first font's design units after UPM normalization.
Exit 0 for success, 1 for no match, 2 for error, 3 for incomplete.
)";

struct Face {
    Font font;
    std::vector<std::string> labels;

    explicit Face(const std::string &path) : font(path), labels(font.glyph_count()) {
        for (const auto &[mapping, id] : font.mappings()) {
            if (mapping.size() != 1 || !labels[id].empty())
                continue;
            std::ostringstream out;
            out << "U+" << std::uppercase << std::hex << std::setfill('0') << std::setw(4) << mapping[0];
            labels[id] = out.str();
        }
        for (std::size_t i = 0; i < labels.size(); ++i)
            if (labels[i].empty())
                labels[i] = "gid" + std::to_string(i);
    }

    GlyphId select(std::string_view token) const {
        const bool unicode = token.starts_with("U+");
        if (unicode)
            token.remove_prefix(2);
        else if (token.find_first_not_of("0123456789") != token.npos && font.has_stored_names()) {
            const auto &names = font.names();
            const auto it = std::find(names.begin(), names.end(), token);
            if (it != names.end())
                return static_cast<GlyphId>(it - names.begin());
        }
        std::uint32_t value{};
        const auto end = token.data() + token.size();
        const auto read = std::from_chars(token.data(), end, value, unicode ? 16 : 10);
        if (read.ec != std::errc{} || read.ptr != end)
            throw std::invalid_argument("Invalid glyph selector");
        if (unicode) {
            if (token.size() > 6 || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
                throw std::invalid_argument("Invalid Unicode scalar");
            const auto it = font.mappings().find({value});
            if (it == font.mappings().end())
                throw std::invalid_argument("Missing Unicode mapping");
            return it->second;
        }
        if (value >= font.glyph_count())
            throw std::invalid_argument("Glyph id out of range");
        return static_cast<GlyphId>(value);
    }

    json::object reference(GlyphId id) const { return {{"gid", id}, {"label", labels.at(id)}}; }

    verification::Selection selection(GlyphId id) const {
        verification::Selection s;
        s.raw = font.outline(id);
        s.source_sha256 = font.sha256();
        s.glyph = std::to_string(id);
        s.snapshot_method = "static-font-explicit-gid";
        return s;
    }
};

const char *kind(const Affine &m) {
    if (m.xy == 0 && m.yx == 0 && m.xx == 1 && m.yy == 1)
        return m.dx == 0 && m.dy == 0 ? "identity" : "translation";
    if (m.xx == m.yy && m.xy == -m.yx) {
        if (m.xx == -1 && m.xy == 0)
            return "half-turn";
        if (m.xx == 0 && abs(m.xy) == 1)
            return m.xy > 0 ? "quarter-turn ccw" : "quarter-turn cw";
        if (m.xx * m.xx + m.xy * m.xy == 1)
            return "rotation";
        return m.xy == 0 && m.xx > 0 ? "scale" : "similarity";
    }
    if (m.xx == -m.yy && m.xy == m.yx && m.xx * m.xx + m.xy * m.xy == 1) {
        const auto twice = m.apply({m.dx, m.dy});
        return twice == Point{} ? "reflection" : "glide reflection";
    }
    return "affine";
}

json::object matrix(const ShapeMap &map) {
    const auto &m = map.transform;
    return {{"kind", kind(m)},
            {"reversed", map.proof.reversed},
            {"rows", json::array{json::array{m.xx.str(), m.yx.str(), m.dx.str()},
                                 json::array{m.xy.str(), m.yy.str(), m.dy.str()}}}};
}

std::string equation(const Rational &x, const Rational &y, const Rational &offset) {
    std::string out;
    auto term = [&](const Rational &value, std::string_view axis) {
        if (value == 0)
            return;
        if (!out.empty())
            out += value < 0 ? " - " : " + ";
        else if (value < 0)
            out += "-";
        const Rational magnitude = abs(value);
        if (axis.empty() || magnitude != 1) {
            out += magnitude.str();
            if (!axis.empty())
                out += "*";
        }
        out += axis;
    };
    term(x, "x");
    term(y, "y");
    term(offset, "");
    return out.empty() ? "0" : out;
}

std::string describe(const ShapeMap &map) {
    const auto &m = map.transform;
    return std::string(kind(m)) + "  (" + equation(m.xx, m.yx, m.dx) + ", " + equation(m.xy, m.yy, m.dy) + ")";
}

void write_file(const fs::path &path, const std::string &bytes) {
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(path, std::ios::binary);
    out << bytes;
    out.close();
}

struct Evidence {
    std::string inputs, proof;

    void save(const fs::path &directory) const {
        if (!fs::create_directory(directory))
            throw std::invalid_argument("Proof directory already exists");
        write_file(directory / "inputs.json", inputs + "\n");
        write_file(directory / "proof.json", proof + "\n");
    }
};

// Re-evaluate every interval of the original curves in the verifier.
// A hash hit alone is never printed as a match.
Evidence confirm(const Face &a, GlyphId i, const Face &b, GlyphId j, const ShapeMap &map) {
    const auto inputs = verification::shape_inputs(a.selection(i), b.selection(j), map.transform);
    Evidence evidence{verification::encode_inputs(inputs), verification::encode_representation(inputs, map.proof)};
    const auto verdict = verification::verify_serialized(evidence.inputs, evidence.proof);
    if (!verdict.accepted)
        throw std::runtime_error("Shape replay rejected: " + verdict.reason);
    return evidence;
}

int pair(const Face &a, GlyphId i, const Face &b, GlyphId j, bool machine, const std::optional<fs::path> &output) {
    const auto left = a.font.outline(i), right = b.font.outline(j);
    const auto result = match_shapes(left, right);
    const bool complete = result.status == ShapeStatus::complete;
    json::object report{{"schema", "glyphometry.match/1"},
                        {"left", a.reference(i)},
                        {"right", b.reference(j)},
                        {"left_sha256", a.font.sha256()},
                        {"right_sha256", b.font.sha256()},
                        {"comparison_upm", left.units_per_em},
                        {"complete", complete}};
    json::array maps;
    Evidence first;
    for (const auto &map : result.matches) {
        auto evidence = confirm(a, i, b, j, map);
        if (maps.empty())
            first = std::move(evidence);
        maps.push_back(matrix(map));
    }
    const bool matched = !maps.empty();
    report["status"] = !complete ? "unresolved" : matched ? "matched" : "distinct";
    report["maps"] = std::move(maps);
    report["changed_area"] = nullptr;
    std::optional<MeasureInterval> changed;
    if (complete) {
        const auto ink = compare_ink(left, right);
        if (ink.certificate && verification::verify_ink(left, right, *ink.certificate).accepted) {
            changed = ink.certificate->area(RegionOp::symmetric_difference);
            report["changed_area"] = json::array{changed->lower.str(), changed->upper.str()};
        }
    }
    if (matched && output)
        first.save(*output);
    if (machine) {
        std::cout << json::serialize(report) << '\n';
    } else {
        std::cout << a.labels[i] << "  ->  " << b.labels[j] << '\n';
        if (!complete)
            std::cout << "unresolved shape comparison\n";
        else if (!matched)
            std::cout << "no exact affine match\n";
        for (const auto &map : result.matches)
            std::cout << describe(map) << "  verified\n";
        if (changed) {
            std::cout << "changed area before alignment  ";
            if (changed->lower == changed->upper)
                std::cout << changed->lower << '\n';
            else
                std::cout << "[" << changed->lower << ", " << changed->upper << "]\n";
        }
        if (matched)
            std::cout << "changed area after alignment   0\n";
    }
    return !complete ? 3 : matched ? 0 : 1;
}

int catalog(const Face &source, std::optional<GlyphId> query, const Face &target, bool machine) {
    std::optional<ShapeKey> key;
    if (query) {
        key = shape_key(source.font.outline(*query)).key;
        if (!key) {
            if (machine)
                std::cout << "{\"schema\":\"glyphometry.find/1\",\"complete\":false,\"groups\":[]}\n";
            else
                std::cout << "query has no two-dimensional shape key\n";
            return 3;
        }
    }
    const auto index = index_shapes(target.font);
    if (!index)
        throw std::runtime_error("Shape indexing cancelled");
    std::size_t empty = 0, collinear = 0, skipped = 0, count = 0, verified = 0, families = 0;
    for (const auto &[id, status] : index->excluded) {
        if (status == ShapeStatus::empty)
            ++empty;
        else if (status == ShapeStatus::collinear)
            ++collinear;
        else
            ++skipped;
    }
    json::array groups;
    for (const auto &[digest, ids] : index->buckets) {
        if (key ? digest != key->sha256 : ids.size() < 2)
            continue;
        const auto anchor = query.value_or(ids.front());
        const auto left = source.font.outline(anchor);
        json::array members;
        std::size_t hits = 0;
        std::ostringstream text;
        if (!machine)
            text << source.labels[anchor] << "  " << digest.substr(0, 12) << '\n';
        for (const auto id : ids) {
            if (!query && id == anchor)
                continue;
            const auto pair = match_shapes(left, target.font.outline(id));
            if (pair.status != ShapeStatus::complete || pair.matches.empty()) {
                ++skipped;
                continue;
            }
            json::array maps;
            for (const auto &map : pair.matches) {
                confirm(source, anchor, target, id, map);
                ++verified;
                if (machine)
                    maps.push_back(matrix(map));
            }
            ++hits;
            if (machine) {
                auto member = target.reference(id);
                member["maps"] = std::move(maps);
                members.push_back(std::move(member));
            } else {
                text << "  " << std::setw(8) << std::left << target.labels[id] << "  "
                     << describe(pair.matches.front());
                if (pair.matches.size() > 1)
                    text << "  [" << pair.matches.size() << " maps]";
                text << '\n';
            }
        }
        if (!hits)
            continue;
        ++families;
        count += hits;
        if (machine)
            groups.emplace_back(json::object{
                {"key", digest}, {"source", source.reference(anchor)}, {"members", std::move(members)}});
        else
            std::cout << text.str();
    }
    if (machine) {
        json::object report{{"schema", query ? "glyphometry.find/1" : "glyphometry.shapes/1"},
                            {"source_sha256", source.font.sha256()},
                            {"target_sha256", index->font_sha256},
                            {"comparison_upm", source.font.units_per_em()},
                            {"glyphs", target.font.glyph_count()},
                            {"keys", index->buckets.size()},
                            {"empty", empty},
                            {"collinear", collinear},
                            {"unresolved", skipped},
                            {"complete", skipped == 0},
                            {"matches", count},
                            {"verified_maps", verified},
                            {"groups", std::move(groups)}};
        if (query)
            report["query"] = source.reference(*query);
        std::cout << json::serialize(report) << '\n';
    } else {
        if (!query)
            std::cout << families << " repeated shapes  " << index->buckets.size() << " keys  ";
        std::cout << count << " matches  " << verified << " verified maps\n"
                  << target.font.glyph_count() << " glyphs  " << empty << " empty  " << collinear << " collinear  "
                  << skipped << " unresolved\n";
    }
    return skipped ? 3 : (query && !count ? 1 : 0);
}

} // namespace

int shapes(std::span<const std::string> args) {
    const auto &command = args.front();
    bool machine = false;
    std::optional<fs::path> proof;
    std::vector<std::string> files;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const auto &s = args[i];
        if (s == "--help" || s == "-h") {
            std::cout << help;
            return 0;
        }
        if (s == "--json" && !machine)
            machine = true;
        else if (s == "--proof" && command == "match" && !proof && i + 1 < args.size() && !args[i + 1].empty() &&
                 !args[i + 1].starts_with('-'))
            proof = args[++i];
        else if (s.starts_with('-'))
            throw std::invalid_argument("Unknown, incomplete or repeated shape option");
        else
            files.push_back(s);
    }
    if ((command == "match" && files.size() != 4) ||
        (command == "find" && files.size() != 2 && files.size() != 3) ||
        (command == "shapes" && files.size() != 1))
        throw std::invalid_argument(help);
    const Face source(files[0]);
    int status;
    if (command == "shapes")
        status = catalog(source, std::nullopt, source, machine);
    else if (command == "match") {
        const Face target(files[2]);
        status = pair(source, source.select(files[1]), target, target.select(files[3]), machine, proof);
    } else if (files.size() == 3) {
        const Face target(files[2]);
        status = catalog(source, source.select(files[1]), target, machine);
    } else {
        status = catalog(source, source.select(files[1]), source, machine);
    }
    std::cout.flush();
    if (!std::cout)
        throw std::runtime_error("Cannot write shape report");
    return status;
}

} // namespace glyphometry::cli
