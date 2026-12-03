#include "component_manifest.hpp"
#include <boost/json.hpp>
#include <algorithm>
#include <stdexcept>
namespace glyphometry::cli {
namespace {
namespace j = boost::json;
void check(bool ok, const char *why) {
    if (!ok)
        throw std::invalid_argument(why);
}
std::size_t members(const j::value &v) {
    std::size_t n = 0;
    if (v.is_object())
        for (auto &e : v.as_object())
            n += 1 + members(e.value());
    if (v.is_array())
        for (auto &e : v.as_array())
            n += members(e);
    return n;
}
std::size_t delimiters(std::string_view text) {
    bool quoted = false, escape = false;
    std::size_t n = 0;
    for (char c : text) {
        if (escape) {
            escape = false;
            continue;
        }
        if (quoted && c == '\\')
            escape = true;
        else if (c == '"')
            quoted = !quoted;
        else if (!quoted && c == ':')
            ++n;
    }
    return n;
}
const j::object &object(const j::value &v, std::initializer_list<std::string_view> keys) {
    const auto &o = v.as_object();
    check(o.size() == keys.size(), "Unexpected manifest fields");
    for (auto k : keys)
        check(o.contains(k), "Missing manifest field");
    return o;
}
std::string string(const j::value &v) { return std::string(v.as_string()); }
GlyphBinding binding(const j::value &v, const SelectionContext &s) {
    const auto &o = object(v, {"sha256", "gid"});
    auto hash = string(o.at("sha256"));
    check(hash.size() == 64 && hash.find_first_not_of("abcdef0123456789") == hash.npos,
          "Invalid font SHA-256");
    check(o.at("gid").is_int64() || o.at("gid").is_uint64(), "Expected integer GID");
    return {hash, o.at("gid").to_number<GlyphId>(), s};
}
PartRole role(const std::string &s) {
    if (s == "body")
        return PartRole::body;
    if (s == "mark")
        return PartRole::mark;
    if (s == "left_dot")
        return PartRole::left_dot;
    if (s == "right_dot")
        return PartRole::right_dot;
    throw std::invalid_argument("Unknown component role");
}
std::vector<std::size_t> indices(const j::value &v) {
    const auto &a = v.as_array();
    check(a.size() <= 4096, "Contour selection limit");
    std::vector<std::size_t> out;
    for (const auto &i : a) {
        check(i.is_int64() || i.is_uint64(), "Expected integral contour index");
        out.push_back(i.to_number<std::size_t>());
    }
    return out;
}
Rational coordinate(const j::value &v) {
    const auto s = string(v);
    check(!s.empty() && s.size() <= 128, "Translation coordinate limit");
    const auto slash = s.find('/');
    auto integer = [](std::string_view token, bool negative) {
        if (negative && token.starts_with("-"))
            token.remove_prefix(1);
        check(!token.empty() && (token.size() == 1 || token.front() != '0') &&
                  token.find_first_not_of("0123456789") == token.npos,
              "Expected decimal integer or fraction");
    };
    integer(std::string_view(s).substr(0, slash), true);
    if (slash != s.npos) {
        auto denominator = std::string_view(s).substr(slash + 1);
        integer(denominator, false);
        check(denominator != "0", "Zero denominator");
    }
    return Rational(s);
}
} // namespace
ComponentManifest parse_component_manifest(std::string_view text) {
    check(text.size() <= 65536, "Manifest exceeds 64 KiB");
    j::parse_options options;
    options.max_depth = 12;
    const auto root = j::parse(text, {}, options);
    // Every valid JSON member contributes one unquoted colon. The DOM collapses repeated keys.
    check(delimiters(text) == members(root), "Duplicate manifest key");
    const auto &o = object(root, {"schema", "selection", "before", "after", "parts"});
    check(string(o.at("schema")) == "glyphometry.component-manifest/1", "Unknown manifest schema");
    const auto &context = object(o.at("selection"), {"method", "script", "language", "features"});
    SelectionContext s;
    s.method = string(context.at("method"));
    s.script = string(context.at("script"));
    s.language = string(context.at("language"));
    check(s.method == "explicit_gid", "The file adapter takes selected GIDs");
    check(s.script.size() <= 512 && s.language.size() <= 512 &&
              context.at("features").as_array().size() <= 256,
          "Selection limit");
    for (const auto &f : context.at("features").as_array()) {
        auto value = string(f);
        check(value.size() <= 128, "Feature length limit");
        s.features.push_back(std::move(value));
    }
    ComponentManifest m{binding(o.at("before"), s), binding(o.at("after"), s), {}};
    const auto &parts = o.at("parts").as_array();
    check(parts.size() <= 4, "Part count limit");
    for (const auto &v : parts) {
        const auto &p = object(v, {"role", "before", "after", "translation"});
        const auto &t = p.at("translation").as_array();
        check(t.size() == 2, "Expected a translation vector");
        m.parts.push_back({role(string(p.at("role"))),
                           indices(p.at("before")),
                           indices(p.at("after")),
                           {coordinate(t[0]), coordinate(t[1])}});
    }
    return m;
}
} // namespace glyphometry::cli
