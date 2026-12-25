// The syllables of Brahmic scripts: how Shaper orders their characters, where
// it puts a dotted circle, and which characters a feature sees. The font maps
// every character to a glyph of the same number. The expected runs are those
// of HarfBuzz 12.1 (uharfbuzz 0.53) with a font of the same lookups.
#include <glyphometry/shaper.hpp>

#include <cstdint>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace glyphometry;

// A feature that joins glyphs into one.
struct Join {
    std::string_view feature;
    std::vector<std::uint16_t> glyphs;
    std::uint16_t joined;
};

struct Placed {
    GlyphId glyph;
    std::size_t cluster;
    bool operator==(const Placed &) const = default;
};

class TableWriter {
public:
    void u16(std::size_t value) {
        bytes.push_back(static_cast<std::uint8_t>(value >> 8));
        bytes.push_back(static_cast<std::uint8_t>(value));
    }
    void tag(std::string_view tag) { bytes.insert(bytes.end(), tag.begin(), tag.end()); }
    std::vector<std::uint8_t> bytes;
};

// GSUB with one script and, for every feature, a lookup of its own.
std::vector<std::uint8_t> gsub(std::string_view script, const std::vector<Join> &joins) {
    const auto n = joins.size();
    const std::size_t script_list = 10, features = script_list + 18 + 2 * n, lookups = features + 2 + 12 * n;
    TableWriter out;
    for (const auto value : {std::size_t{1}, std::size_t{0}, script_list, features, lookups})
        out.u16(value);
    out.u16(1);
    out.tag(script);
    for (const std::size_t value : {8, 4, 0, 0, 0xFFFF})
        out.u16(value);
    out.u16(n);
    for (std::size_t i = 0; i < n; ++i)
        out.u16(i);
    out.u16(n);
    for (std::size_t i = 0; i < n; ++i) {
        out.tag(joins[i].feature);
        out.u16(2 + 6 * n + 6 * i);
    }
    for (std::size_t i = 0; i < n; ++i)
        for (const std::size_t value : {std::size_t{0}, std::size_t{1}, i})
            out.u16(value);
    out.u16(n);
    std::size_t offset = 2 + 2 * n;
    for (const auto &join : joins) {
        out.u16(offset);
        offset += 2 * (13 + join.glyphs.size());
    }
    for (const auto &join : joins) {
        // The lookup, its subtable, the coverage, and one set of one ligature.
        for (const std::size_t value : {4, 0, 1, 8, 1, 8, 1, 14, 1, 1})
            out.u16(value);
        out.u16(join.glyphs.front());
        for (const std::size_t value : {std::size_t{1}, std::size_t{4}, std::size_t{join.joined}, join.glyphs.size()})
            out.u16(value);
        for (std::size_t i = 1; i < join.glyphs.size(); ++i)
            out.u16(join.glyphs[i]);
    }
    return out.bytes;
}

std::string show(const std::vector<Placed> &run) {
    std::ostringstream out;
    out << std::hex << std::uppercase << std::setfill('0');
    for (const auto &g : run)
        out << "{0x" << std::setw(4) << g.glyph << ", " << g.cluster << "} ";
    return out.str();
}

void expect(std::string_view script, const std::vector<Join> &joins, std::u32string_view text,
            const std::vector<Placed> &want) {
    const auto table = gsub(script, joins);
    Shaper::Tables tables;
    if (!joins.empty())
        tables.gsub = table;
    tables.cmap = [](std::uint32_t c) { return std::optional<GlyphId>{static_cast<GlyphId>(c)}; };
    tables.advance = [](GlyphId) { return 500; };
    std::vector<Placed> got;
    for (const auto &g : Shaper{tables}.shape(text))
        got.push_back({g.glyph, g.cluster});
    if (got != want)
        throw std::runtime_error(std::string(script) + ": got " + show(got) + "want " + show(want));
}

} // namespace

int main() try {
    // A vowel sign before its consonant in the order of the page.
    expect("dev2", {}, U"\u0915\u093F",
           {{0x093F, 0}, {0x0915, 0}});
    // Conjuncts keep their order without lookups, and the vowel goes before what they join.
    expect("dev2", {}, U"\u0915\u094D\u0937\u093F",
           {{0x0915, 0}, {0x094D, 0}, {0x093F, 2}, {0x0937, 2}});
    // The first ra becomes a reph and moves behind the vowel.
    expect("dev2", {{"rphf", {0x0930, 0x094D}, 0xE000}}, U"\u0930\u094D\u0915\u093F\u0902",
           {{0x093F, 0}, {0x0915, 0}, {0xE000, 0}, {0x0902, 0}});
    // A half form: the vowel stays outside of it.
    expect("dev2", {{"half", {0x0938, 0x094D}, 0xE001}}, U"\u0938\u094D\u0925\u093F\u0924\u093F",
           {{0x093F, 0}, {0xE001, 0}, {0x0925, 0}, {0x093F, 4}, {0x0924, 4}});
    // A non-joiner ends the conjunct before the vowel sign.
    expect("dev2", {}, U"\u0915\u094D\u200C\u0937\u093F",
           {{0x0915, 0}, {0x094D, 0}, {0x0020, 0}, {0x093F, 3}, {0x0937, 3}});
    // A vowel sign with two parts on both sides.
    expect("bng2", {{"rphf", {0x09B0, 0x09CD}, 0xE000}}, U"\u0995\u09CB \u09B0\u09CD\u0995\u09CC",
           {{0x09C7, 0}, {0x0995, 0}, {0x09BE, 0}, {0x0020, 2}, {0x09C7, 3}, {0x0995, 3}, {0xE000, 3}, {0x09D7, 3}});
    // The same in Tamil, where a dead consonant shows its sign.
    expect("tml2", {}, U"\u0B95\u0BCA\u0BB2\u0BCD",
           {{0x0BC6, 0}, {0x0B95, 0}, {0x0BBE, 0}, {0x0BB2, 2}, {0x0BCD, 2}});
    // A ra joined below its consonant goes in front of it.
    expect("mlm2", {{"pref", {0x0D4D, 0x0D30}, 0xE002}}, U"\u0D15\u0D4D\u0D30\u0D46",
           {{0x0D46, 0}, {0xE002, 0}, {0x0D15, 0}});
    // A sign without a consonant hangs on a dotted circle.
    expect("dev2", {}, U"\u093F \u0915",
           {{0x093F, 0}, {0x25CC, 0}, {0x0020, 1}, {0x0915, 2}});
    // A dotted circle also shows letters that only look like another vowel.
    expect("dev2", {}, U"\u0905\u093E",
           {{0x0905, 0}, {0x25CC, 0}, {0x093E, 0}});
    // Split vowels, and a vowel that goes before a pair.
    expect("sinh", {}, U"\u0D9A\u0DDC\u0D9A\u0DCA\u200D\u0DBB\u0DDA",
           {{0x0DD9, 0}, {0x0D9A, 0}, {0x0DCF, 0}, {0x0D9A, 2}, {0x0DCA, 2}, {0x0DD9, 2}, {0x0020, 2},
            {0x0DBB, 2}, {0x0DCA, 2}});
    // Khmer: the subscript ro and the vowel before the consonant.
    expect("khmr", {{"pref", {0x17D2, 0x179A}, 0xE003}}, U"\u1781\u17D2\u1798\u17C2\u179A \u1780\u17D2\u179A\u17BE",
           {{0x17C2, 0}, {0x1781, 0}, {0x17D2, 0}, {0x1798, 0}, {0x179A, 4}, {0x0020, 5}, {0x17C1, 6},
            {0xE003, 6}, {0x1780, 6}, {0x17BE, 6}});
    // Myanmar: the medial ra and the vowel before the consonant, a kinzi after.
    expect("mym2", {{"rphf", {0x1004, 0x103A, 0x1039}, 0xE004}}, U"\u1000\u103C\u1031 \u1004\u103A\u1039\u1000\u1031",
           {{0x1031, 0}, {0x103C, 0}, {0x1000, 0}, {0x0020, 3}, {0x1031, 4}, {0x1000, 4}, {0xE004, 4}});
    // The universal engine moves vowels and the medial ra of Javanese.
    expect("java", {{"pref", {0xA9BF}, 0xE005}}, U"\uA98F\uA9BA\uA9B4 \uA98F\uA9BF\uA9BA",
           {{0xA9BA, 0}, {0xA98F, 0}, {0xA9B4, 0}, {0x0020, 3}, {0xA9BA, 4}, {0xE005, 4}, {0xA98F, 4}});
    // Balinese, with a vowel of two parts.
    expect("bali", {}, U"\u1B13\u1B40\u1B13\u1B44\u1B13\u1B3E",
           {{0x1B3E, 0}, {0x1B13, 0}, {0x1B35, 0}, {0x1B13, 2}, {0x1B44, 2}, {0x1B3E, 4}, {0x1B13, 4}});
    // Tibetan stacks do not move, and a lone sign gets its circle.
    expect("tibt", {}, U"\u0F40\u0FB1\u0F72\u0F0B\u0F72",
           {{0x0F40, 0}, {0x0FB1, 0}, {0x0F72, 0}, {0x0F0B, 3}, {0x0F72, 3}});
    // Tai Tham: the medial ra goes before the consonant.
    expect("lana", {{"pref", {0x1A55}, 0xE006}}, U"\u1A20\u1A55\u1A6E",
           {{0x1A6E, 0}, {0xE006, 0}, {0x1A20, 0}});

    std::cout << "the syllables of 11 scripts have the order that HarfBuzz gives them\n";
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
