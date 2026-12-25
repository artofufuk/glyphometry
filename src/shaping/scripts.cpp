#include "scripts.hpp"

#include <algorithm>
#include <cctype>

namespace glyphometry::layout {

using unicode::tag;

namespace {

struct IndicScript {
    Tag script;
    std::string_view first; // the tag without its version, for versions 3 and 2
    std::string_view original;
};
constexpr IndicScript indic_scripts[] = {
    {tag("Beng"), "bng", "beng"}, {tag("Deva"), "dev", "deva"}, {tag("Gujr"), "gjr", "gujr"},
    {tag("Guru"), "gur", "guru"}, {tag("Knda"), "knd", "knda"}, {tag("Mlym"), "mlm", "mlym"},
    {tag("Orya"), "ory", "orya"}, {tag("Taml"), "tml", "taml"}, {tag("Telu"), "tel", "telu"}};

// OpenType tags that are not the ISO code in lower case.
struct Exception {
    Tag script;
    std::string_view opentype;
};
constexpr Exception exceptions[] = {{tag("Hira"), "kana"}, {tag("Laoo"), "lao "}, {tag("Yiii"), "yi  "},
                                    {tag("Nkoo"), "nko "}, {tag("Vaii"), "vai "}};

std::string capitalized(std::string_view name) {
    std::string out;
    for (const char c : name)
        out += static_cast<char>(out.empty() ? std::toupper(static_cast<unsigned char>(c))
                                             : std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string code(Tag script) {
    std::string out;
    for (int shift = 24; shift >= 0; shift -= 8)
        out += static_cast<char>(script >> shift & 0xFF);
    return out;
}

} // namespace

Tag parse_script(std::string_view name) {
    auto lower = std::string(name.substr(0, 4));
    for (auto &c : lower)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower == "dflt")
        return unicode::common;
    lower.resize(4, ' ');
    for (const auto &e : exceptions)
        if (lower == e.opentype)
            return e.script == tag("Hira") ? tag("Kana") : e.script;
    if (lower == "mym2")
        return tag("Mymr");
    if (lower[3] == '2' || lower[3] == '3')
        for (const auto &s : indic_scripts)
            if (lower.substr(0, 3) == s.first)
                return s.script;
    return tag(capitalized(lower));
}

std::vector<std::string> opentype_scripts(Tag script) {
    std::vector<std::string> out;
    const auto indic = std::find_if(std::begin(indic_scripts), std::end(indic_scripts),
                                    [&](const auto &s) { return s.script == script; });
    const auto exception = std::find_if(std::begin(exceptions), std::end(exceptions),
                                        [&](const auto &e) { return e.script == script; });
    if (indic != std::end(indic_scripts)) {
        out = {std::string(indic->first) + '3', std::string(indic->first) + '2', std::string(indic->original)};
    } else if (exception != std::end(exceptions)) {
        out = {std::string(exception->opentype)};
    } else if (script == tag("Mymr")) {
        out = {"mym2", "mymr"};
    } else if (script != unicode::common && script != unicode::inherited && script != unicode::unknown) {
        auto name = code(script);
        name[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(name[0])));
        out = {std::move(name)};
    }
    for (const auto *fallback : {"DFLT", "dflt", "latn"})
        if (std::find(out.begin(), out.end(), fallback) == out.end())
            out.emplace_back(fallback);
    return out;
}

} // namespace glyphometry::layout
