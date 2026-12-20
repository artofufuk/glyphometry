// Prints a font's OpenType layout tables in a line-oriented form that tests
// and other tools can compare: language systems, features, lookups, every
// single substitution and ligature, and the pair adjustments of given pairs.
//
//   glyphometry-layout-info font.ttf                 language systems, features, lookups
//   glyphometry-layout-info font.ttf GSUB            ... and every substitution rule
//   glyphometry-layout-info font.ttf GPOS L R [L R]  ... and each PairPos lookup's value for the pairs
//   glyphometry-layout-info font.ttf GPOS -          ... pairs read from standard input, "L R" per line
//
// Glyphs are glyph IDs. Output lines:
//   table GSUB|GPOS
//   language <script> <language> required <feature|-> features <i>...
//   feature <index> <tag> lookups <i>...
//   lookup <index> type <t> flag <f> subtables <n> [extension]
//   single <lookup> <glyph> <substitute>
//   ligature <lookup> <glyph>... -> <ligature>
//   pair <lookup> <first> <second> <x_placement> <y_placement> <x_advance> <y_advance>|none

#include <glyphometry/font.hpp>
#include <glyphometry/layout.hpp>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

using namespace glyphometry;

namespace {
GlyphId glyph_id(const std::string &text, unsigned glyph_count) {
    std::size_t used = 0;
    const auto value = std::stoul(text, &used);
    if (used != text.size() || value >= glyph_count) throw std::invalid_argument("not a glyph ID in this font: " + text);
    return static_cast<GlyphId>(value);
}

void summary(const LayoutTable &table) {
    for (const auto &lang : table.languages()) {
        std::cout << "language " << lang.script << ' ' << lang.language << " required ";
        if (lang.required_feature) std::cout << *lang.required_feature;
        else std::cout << '-';
        std::cout << " features";
        for (const auto f : lang.features) std::cout << ' ' << f;
        std::cout << '\n';
    }
    for (std::size_t i = 0; i < table.features().size(); ++i) {
        const auto &f = table.features()[i];
        std::cout << "feature " << i << ' ' << f.tag << " lookups";
        for (const auto l : f.lookups) std::cout << ' ' << l;
        std::cout << '\n';
    }
    for (std::size_t i = 0; i < table.lookups().size(); ++i) {
        const auto &l = table.lookups()[i];
        std::cout << "lookup " << i << " type " << l.type << " flag " << l.flag << " subtables "
                  << l.subtables.size() << (l.extension ? " extension" : "") << '\n';
    }
}
} // namespace

int main(int argc, char **argv) try {
    if (argc < 2) {
        std::cerr << "usage: glyphometry-layout-info font [GSUB | GPOS first second ... | GPOS -]\n";
        return 2;
    }
    const FontFace face{std::filesystem::path(argv[1])};
    const std::string detail = argc > 2 ? argv[2] : "";
    if (!detail.empty() && detail != "GSUB" && detail != "GPOS") {
        std::cerr << "unknown table " << detail << "; expected GSUB or GPOS\n";
        return 2;
    }

    for (const auto *tag : {"GSUB", "GPOS"}) {
        const auto bytes = face.table(tag);
        if (!bytes) continue;
        const bool gsub = std::string(tag) == "GSUB";
        const LayoutTable table{*bytes, gsub ? LayoutTable::Kind::substitution : LayoutTable::Kind::positioning};
        std::cout << "table " << tag << '\n';
        summary(table);
        if (detail != tag) continue;

        if (gsub) {
            for (std::size_t i = 0; i < table.lookups().size(); ++i) {
                const auto type = table.lookups()[i].type;
                if (type == 1) {
                    for (const auto &[from, to] : table.single_substitutions(i))
                        std::cout << "single " << i << ' ' << from << ' ' << to << '\n';
                } else if (type == 4) {
                    for (const auto &lig : table.ligatures(i)) {
                        std::cout << "ligature " << i;
                        for (const auto g : lig.components) std::cout << ' ' << g;
                        std::cout << " -> " << lig.glyph << '\n';
                    }
                }
            }
            continue;
        }

        std::vector<std::pair<GlyphId, GlyphId>> pairs;
        if (argc == 4 && std::string(argv[3]) == "-") {
            std::string first, second;
            while (std::cin >> first >> second)
                pairs.emplace_back(glyph_id(first, face.glyph_count()), glyph_id(second, face.glyph_count()));
        } else {
            if ((argc - 3) % 2 != 0) throw std::invalid_argument("pairs need a first and a second glyph");
            for (int i = 3; i + 1 < argc; i += 2)
                pairs.emplace_back(glyph_id(argv[i], face.glyph_count()), glyph_id(argv[i + 1], face.glyph_count()));
        }
        for (std::size_t i = 0; i < table.lookups().size(); ++i) {
            if (table.lookups()[i].type != 2) continue;
            for (const auto &[first, second] : pairs) {
                std::cout << "pair " << i << ' ' << first << ' ' << second;
                if (const auto v = table.pair_value(i, first, second))
                    std::cout << ' ' << v->x_placement << ' ' << v->y_placement << ' ' << v->x_advance << ' '
                              << v->y_advance << '\n';
                else
                    std::cout << " none\n";
            }
        }
    }
    return 0;
} catch (const std::exception &e) {
    std::cerr << "glyphometry-layout-info: " << e.what() << '\n';
    return 1;
}
