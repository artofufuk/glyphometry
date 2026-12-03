#pragma once

#include "component_manifest.hpp"
#include "report.hpp"
#include "sha256.hpp"
#include <glyphometry/paired_clearance.hpp>
#include <glyphometry/verifier.hpp>

#include <charconv>
#include <fstream>
#include <map>
#include <set>

namespace paired_example {
using namespace glyphometry;
namespace fs = std::filesystem;
namespace json = boost::json;

inline constexpr char schema[] = "glyphometry.paired-clearance/1";
inline constexpr char font_hash[] = "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22";
inline constexpr char manifest_hash[] = "18ffa62e2bde3822883a8c08d0f1df044ccbee90c775f603f77525472c8d97b9";

inline void require(bool ok, const char *message) {
    if (!ok) throw std::invalid_argument(message);
}

inline std::string read_file(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    std::string bytes;
    char block[4096];
    while (in.read(block, sizeof block) || in.gcount()) {
        require(bytes.size() + in.gcount() <= 65536, "document exceeds 65536 bytes");
        bytes.append(block, static_cast<std::size_t>(in.gcount()));
    }
    require(in.eof() && !in.bad(), "cannot read document");
    return bytes;
}

struct Fixture {
    Outline body, left, right;
    json::object binding;
};

inline Fixture load(const fs::path &fixtures) {
    const auto bytes = read_file(fixtures / "components/dejavu-odiaeresis.json");
    const auto digest = detail::sha256({reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()});
    require(digest == manifest_hash, "unexpected role manifest");
    const auto manifest = cli::parse_component_manifest(bytes);
    const Font font(fixtures / "historical/DejaVuSans-2.35.ttf");
    require(font.sha256() == font_hash && manifest.before.sha256 == font.sha256() &&
            manifest.before.gid == 152 && font.mappings().at({0xd6}) == 152, "unexpected font or glyph");
    const auto glyph = font.sourced_outline(manifest.before.gid);
    require(manifest.before.selection && glyph.source.selection == *manifest.before.selection,
            "unexpected selection context");
    const auto &full = glyph.outline;
    require(full.units_per_em == 2048 && full.frame == "glyph-origin-x-right-y-up", "unexpected font coordinates");
    std::map<PartRole, std::vector<std::size_t>> roles;
    std::set<std::size_t> assigned;
    for (const auto &part : manifest.parts) {
        require(!part.before.empty() && roles.emplace(part.role, part.before).second, "missing or repeated role");
        for (const auto i : part.before)
            require(i < full.contours.size() && assigned.insert(i).second, "invalid contour assignment");
    }
    require(assigned.size() == full.contours.size() && roles.size() == 3, "incomplete glyph partition");
    const auto &body = roles.at(PartRole::body), &left = roles.at(PartRole::left_dot), &right = roles.at(PartRole::right_dot);
    Fixture f{select_contours(full, body), select_contours(full, left), select_contours(full, right), {}};
    f.binding = {{"font", "DejaVuSans-2.35.ttf"}, {"font_sha256", font.sha256()}, {"gid", glyph.source.gid},
                 {"unicode", "U+00D6"}, {"role_manifest_sha256", digest}, {"upm", full.units_per_em},
                 {"frame", full.frame}, {"units", "font_units"}, {"outline_sha256", verification::canonical_outline_hash(full)},
                 {"body_contours", json::value_from(body)}, {"left_contours", json::value_from(left)},
                 {"right_contours", json::value_from(right)}};
    return f;
}

inline Rational threshold(std::string_view text) {
    const auto q = cli::parse_rational(text);
    require((abs(numerator(q)) >> 128) == 0 && (denominator(q) >> 128) == 0, "threshold exceeds 128 bits");
    return q;
}

inline unsigned depth(std::string_view word) {
    unsigned n = 0;
    const auto end = word.data() + word.size();
    const auto [next, error] = std::from_chars(word.data(), end, n);
    require(error == std::errc{} && next == end && 1 <= n && n <= 48, "depth must be from 1 to 48");
    return n;
}

inline json::array interval(const GapInterval &v) { return {v.lower.str(), v.upper.str()}; }
inline json::value interval(const std::optional<GapInterval> &v) { return v ? json::value(interval(*v)) : nullptr; }
} // namespace paired_example
