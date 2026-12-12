#include "report.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace glyphometry::cli {
namespace {
std::string text(const json::value &v) {
    const auto &s = v.as_string();
    return {s.data(), s.size()};
}

boost::multiprecision::cpp_int digits(std::string_view s) {
    if (s.empty())
        throw std::invalid_argument("Missing coordinate digits");
    boost::multiprecision::cpp_int n = 0;
    for (char c : s) {
        if (c < '0' || c > '9')
            throw std::invalid_argument("Invalid coordinate");
        n = n * 10 + (c - '0');
    }
    return n;
}

Rational coordinate(const json::value &v) {
    if (v.is_int64())
        return Rational(v.as_int64());
    if (v.is_uint64())
        return Rational(v.as_uint64());
    if (v.is_string())
        return parse_rational(text(v));
    throw std::invalid_argument("Use an integer or exact coordinate string");
}

}

GlyphId select_glyph(const Font &font, const std::string &name) {
    if (name.starts_with("U+")) {
        std::string_view value(name.data() + 2, name.size() - 2);
        std::uint32_t scalar{};
        auto parsed = std::from_chars(value.data(), value.data() + value.size(), scalar, 16);
        if (value.empty() || value.size() > 6 || parsed.ec != std::errc{} ||
            parsed.ptr != value.data() + value.size() || scalar > 0x10ffff ||
            (scalar >= 0xd800 && scalar <= 0xdfff))
            throw std::invalid_argument("Invalid Unicode value: " + name);
        auto it = font.mappings().find({scalar});
        if (it == font.mappings().end())
            throw std::invalid_argument("No mapping for " + name);
        return it->second;
    }
    auto it = std::find(font.names().begin(), font.names().end(), name);
    if (it == font.names().end())
        throw std::invalid_argument("Unknown glyph: " + name);
    if (std::find(it + 1, font.names().end(), name) != font.names().end()) {
        throw std::invalid_argument("Ambiguous glyph name: " + name);
    }
    return static_cast<GlyphId>(it - font.names().begin());
}

Rational parse_rational(std::string_view token) {
    if (token.empty() || token.size() > 160)
        throw std::invalid_argument("Invalid coordinate length");
    const bool negative = token.front() == '-';
    if (negative || token.front() == '+')
        token.remove_prefix(1);
    const auto slash = token.find('/');
    const auto dot = token.find('.');
    Rational n;
    if (slash != token.npos) {
        auto den = digits(token.substr(slash + 1));
        if (den == 0)
            throw std::invalid_argument("Zero denominator");
        n = Rational(digits(token.substr(0, slash))) / den;
    } else if (dot != token.npos) {
        auto tail = token.substr(dot + 1);
        auto frac = digits(tail);
        boost::multiprecision::cpp_int den = 1;
        for (std::size_t i = 0; i < tail.size(); ++i)
            den *= 10;
        n = Rational(frac) / den;
        if (dot)
            n += digits(token.substr(0, dot));
    } else {
        n = digits(token);
    }
    if (boost::multiprecision::numerator(n) >> 256 || boost::multiprecision::denominator(n) >> 256) {
        throw Unsupported("Coordinate precision exceeds 256 bits");
    }
    return negative ? -n : n;
}

Outline read_outline(const fs::path &file) {
    return read_outline(file, nullptr);
}

Outline read_outline(const fs::path &file, std::string *source_sha256) {
    std::ifstream input(file, std::ios::binary);
    if (!input)
        throw std::runtime_error("Cannot open " + file.string());
    json::stream_parser parser;
    char buffer[8192];
    std::vector<std::uint8_t> source;
    std::size_t bytes = 0, nodes = 1;
    bool quoted = false, escaped = false;
    while (input.read(buffer, sizeof(buffer)) || input.gcount()) {
        const auto size = static_cast<std::size_t>(input.gcount());
        bytes += size;
        if (bytes > 4 * 1024 * 1024) throw Unsupported("Outline JSON byte budget");
        for (std::size_t i = 0; i < size; ++i) {
            char c = buffer[i];
            if (quoted) {
                if (escaped) escaped = false;
                else if (c == '\\') escaped = true;
                else if (c == '"') quoted = false;
            } else if (c == '"') quoted = true;
            else if (c == '{' || c == '[' || c == ',' || c == ':') ++nodes;
        }
        if (nodes > 450000) throw Unsupported("Outline JSON node budget");
        if (source_sha256) source.insert(source.end(), buffer, buffer + size);
        parser.write(buffer, size);
    }
    if (input.bad())
        throw std::runtime_error("Cannot read " + file.string());
    parser.finish();
    auto doc = parser.release();
    const auto &obj = doc.as_object();
    const auto &schema = obj.at("schema");
    if ((!schema.is_int64() && !schema.is_uint64()) || schema != 1) {
        throw std::invalid_argument("Expected outline schema 1");
    }
    if (const auto *fill = obj.if_contains("fill_rule"); fill && *fill != "nonzero") {
        throw Unsupported("Only nonzero fill is supported");
    }
    Outline outline;
    const auto &upem = obj.at("units_per_em");
    if (!upem.is_int64() && !upem.is_uint64())
        throw std::invalid_argument("Expected integer units per em");
    outline.units_per_em = upem.to_number<unsigned>();
    if (!outline.units_per_em)
        throw std::invalid_argument("Invalid units per em");
    if (const auto *frame = obj.if_contains("frame_id"))
        outline.frame = text(*frame);
    if (outline.frame.empty())
        throw std::invalid_argument("Empty frame identifier");
    for (const auto &contour : obj.at("contours").as_array()) {
        auto &dst = outline.contours.emplace_back();
        for (const auto &piece : contour.as_array()) {
            auto &seg = dst.emplace_back();
            const auto &pts = piece.as_array();
            if (pts.size() < 2 || pts.size() > 4)
                throw std::invalid_argument("Invalid segment degree");
            for (const auto &point : pts) {
                const auto &xy = point.as_array();
                if (xy.size() != 2)
                    throw std::invalid_argument("Expected two coordinates");
                seg.push_back({coordinate(xy[0]), coordinate(xy[1])});
            }
        }
        if (dst.empty())
            throw std::invalid_argument("Empty contour");
        for (std::size_t i = 0; i < dst.size(); ++i) {
            if (dst[i].back() != dst[(i + 1) % dst.size()].front())
                throw std::invalid_argument("Open or discontinuous contour");
        }
    }
    if (source_sha256) *source_sha256 = detail::sha256(source);
    return outline;
}

json::object decision_json(const Result &r) {
    json::object row{{"decision", r.decision}, {"method", r.method}};
    auto point = [](const Point &p) { return json::array{p.x.str(), p.y.str()}; };
    if (!r.reason.empty())
        row["reason"] = r.reason;
    if (r.witness)
        row["witness"] = point(*r.witness);
    if (r.winding)
        row["winding"] = json::array{(*r.winding)[0], (*r.winding)[1]};
    if (r.witness_cell) {
        json::array bounds;
        for (const auto &coordinate : *r.witness_cell)
            bounds.emplace_back(coordinate.str());
        row["witness_cell"] = std::move(bounds);
    }
    if (r.spatial_stats) {
        const auto &s = *r.spatial_stats;
        row["spatial_search"] = json::object{{"rows", s.spatial_rows}, {"cells", s.spatial_cells},
            {"max_depth_reached", s.spatial_depth}, {"hulls_at_depth_limit", s.spatial_depth_limited_hulls},
            {"winding_queries", s.spatial_queries}, {"work", s.spatial_work}, {"total_work", s.work}};
    }
    if (r.translation)
        row["translation"] = point(*r.translation);
    return row;
}
}
