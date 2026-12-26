// Shaper: runs through real fonts compared with HarfBuzz 12.1 (uharfbuzz
// 0.53), the lookups a plan selects, and damaged or missing tables that must
// be rejected or ignored cleanly.
#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace glyphometry;

void check(bool ok, const std::string &why) {
    if (!ok) throw std::runtime_error(why);
}

std::string show(const std::vector<ShapedGlyph> &run) {
    std::string out;
    for (const auto &g : run)
        out += "{" + std::to_string(g.glyph) + ", " + std::to_string(g.cluster) + ", " + std::to_string(g.x_advance) +
               ", " + std::to_string(g.y_advance) + ", " + std::to_string(g.x_offset) + ", " +
               std::to_string(g.y_offset) + "} ";
    return out;
}

void expect(const std::filesystem::path &font, std::u32string_view text, const ShapeOptions &options,
            const AxisLocation &location, const std::vector<ShapedGlyph> &want) {
    const Shaper shaper{FontFace{font}, location};
    const auto got = shaper.shape(text, options);
    check(got == want, font.filename().string() + ": got " + show(got) + "want " + show(want));
}

using Glyphs = std::vector<GlyphId>;
Shaper::Tables tables_of(std::span<const std::uint8_t> gsub, std::span<const std::uint8_t> gpos = {},
                         std::span<const std::uint8_t> gdef = {}) {
    Shaper::Tables tables;
    tables.gsub = gsub;
    tables.gpos = gpos;
    tables.gdef = gdef;
    tables.advance = [](GlyphId) { return 500; };
    return tables;
}

// A layout table with one feature that applies the first of its lookups.
// Every lookup is given from its type on and has one subtable.
using Words = std::vector<std::uint16_t>;
std::vector<std::uint8_t> layout_table(const char (&tag)[5], const std::vector<Words> &lookups) {
    const auto letters = [&](std::size_t at) {
        return static_cast<std::uint16_t>(static_cast<unsigned char>(tag[at]) << 8 |
                                          static_cast<unsigned char>(tag[at + 1]));
    };
    Words words{1, 0, 10, 30, 44};
    for (const std::uint16_t w : {1, 0x4446, 0x4C54, 8, 4, 0, 0, 0xFFFF, 1, 0}) // DFLT with the feature
        words.push_back(w);
    for (const std::uint16_t w : {std::uint16_t{1}, letters(0), letters(2), std::uint16_t{8}, std::uint16_t{0},
                                  std::uint16_t{1}, std::uint16_t{0}})
        words.push_back(w);
    words.push_back(static_cast<std::uint16_t>(lookups.size()));
    std::size_t offset = 2 + lookups.size() * 2;
    for (const auto &lookup : lookups) {
        words.push_back(static_cast<std::uint16_t>(offset));
        offset += lookup.size() * 2;
    }
    for (const auto &lookup : lookups)
        words.insert(words.end(), lookup.begin(), lookup.end());
    std::vector<std::uint8_t> out;
    for (const auto w : words) {
        out.push_back(static_cast<std::uint8_t>(w >> 8));
        out.push_back(static_cast<std::uint8_t>(w));
    }
    return out;
}

// Apple's kerx: a pair of glyphs 5 and 6, and glyph 8 on the glyph before it.
void apple_positions() {
    const auto bytes = [](const Words &words) {
        std::vector<std::uint8_t> out;
        for (const auto word : words) {
            out.push_back(static_cast<std::uint8_t>(word >> 8));
            out.push_back(static_cast<std::uint8_t>(word));
        }
        return out;
    };
    const auto subtable = [](std::uint16_t type, const Words &body) {
        Words out{0, static_cast<std::uint16_t>(12 + body.size() * 2), 0, type, 0, 0};
        out.insert(out.end(), body.begin(), body.end());
        return out;
    };
    const auto down = [](int value) { return static_cast<std::uint16_t>(value); };
    const auto pairs = subtable(0, {0, 1, 0, 0, 0, 0, 0, 0, 5, 6, down(-41)});
    // Classes 4 for glyph 5 and 5 for glyph 8. A base is marked, and in the
    // second state the mark goes from (30, 40) of itself to (200, 700).
    const auto marks = subtable(4, {0, 6, 0, 20, 0, 34, 0, 58, 0x8000, 76, // machine, coordinates at 76
                                    8, 5, 4, 4, 1, 1, 5,                  // classes of glyphs 5 to 8
                                    0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 2,   // two states
                                    0, 0, 0xFFFF, 1, 0x8000, 0xFFFF, 1, 0, 0, // entries
                                    200, 700, 30, 40});
    Words words{4, 0, 0, 2};
    words.insert(words.end(), pairs.begin(), pairs.end());
    words.insert(words.end(), marks.begin(), marks.end());
    const auto table = bytes(words);

    Shaper::Tables tables;
    tables.kerx = table;
    tables.advance = [](GlyphId glyph) { return glyph == 8 ? 0 : 500; };
    using Place = std::array<std::int32_t, 3>;
    const auto shape = [&](const Glyphs &glyphs, const ShapeOptions &options = {}) {
        std::vector<Place> out;
        for (const auto &g : Shaper(tables).shape_glyphs(glyphs, options))
            out.push_back({g.x_advance, g.x_offset, g.y_offset});
        return out;
    };
    using Places = std::vector<Place>;
    check(shape({5, 6, 5}) == Places{{479, 0, 0}, {480, -20, 0}, {500, 0, 0}}, "a pair of kerx");
    check(shape({5, 6}, {.features = {{"kern", 0}}}) == Places{{500, 0, 0}, {500, 0, 0}}, "kerx without kerning");
    check(shape({5, 8, 6}) == Places{{500, 0, 0}, {0, -330, 660}, {500, 0, 0}}, "a mark of kerx");
    for (std::size_t size = 0; size < table.size(); size += 2) {
        Shaper::Tables cut = tables;
        cut.kerx = std::span(table).first(size);
        try {
            (void)Shaper(cut).shape_glyphs(Glyphs{5, 8, 6});
        } catch (const std::runtime_error &) {
        }
    }
}

// Two subtables of Apple's morx, which name glyphs 5 and 6: a ligature of
// both that is always on, and small capitals 7 and 8 that a setting turns on.
void apple_layout() {
    const Words lookup{8, 5, 2, 7, 8}; // glyphs 5 and 6 to 7 and 8
    const Words classes{8, 5, 2, 4, 5};
    Words states;
    for (const std::uint16_t entry : {0, 0, 0, 0, 1, 0, /**/ 0, 0, 0, 0, 1, 0, /**/ 0, 0, 0, 0, 1, 2})
        states.push_back(entry);
    const Words entries{0, 0, 0, /**/ 2, 0x8000, 0, /**/ 0, 0xA000, 0};
    // Glyph 6 takes component 0, then glyph 5 component 1 and the ligature.
    const Words actions{0x3FFF, 0xFFFA, 0xBFFF, 0xFFFC}, components{0, 1}, ligatures{99, 30};
    Words machine{0, 6};
    std::size_t at = 28;
    const std::initializer_list<const Words *> parts{&classes, &states, &entries, &actions, &components, &ligatures};
    for (const auto *part : parts) {
        machine.push_back(0);
        machine.push_back(static_cast<std::uint16_t>(at));
        at += part->size() * 2;
    }
    for (const auto *part : parts)
        machine.insert(machine.end(), part->begin(), part->end());

    Words words{2, 0, 0, 1}; // version and one chain
    const auto subtable = [](std::uint16_t type, std::uint16_t flag, const Words &body) {
        Words out{0, static_cast<std::uint16_t>(12 + body.size() * 2), 0x2000, type, 0, flag};
        out.insert(out.end(), body.begin(), body.end());
        return out;
    };
    const auto ligature = subtable(2, 1, machine), capitals = subtable(4, 2, lookup);
    const auto length = static_cast<std::uint16_t>(16 + 12 + 2 * (ligature.size() + capitals.size()));
    // On by default is flag 1. The lower case small capitals turn it off and flag 2 on.
    for (const int word : {0, 1, 0, int{length}, 0, 1, 0, 2, 37, 1, 0, 2, 0xFFFF, 0xFFFE})
        words.push_back(static_cast<std::uint16_t>(word));
    words.insert(words.end(), ligature.begin(), ligature.end());
    words.insert(words.end(), capitals.begin(), capitals.end());
    std::vector<std::uint8_t> table;
    for (const auto word : words) {
        table.push_back(static_cast<std::uint8_t>(word >> 8));
        table.push_back(static_cast<std::uint8_t>(word));
    }

    Shaper::Tables tables;
    tables.morx = table;
    tables.advance = [](GlyphId) { return 500; };
    const auto shape = [&](const Glyphs &glyphs, const ShapeOptions &options = {}) {
        std::vector<std::pair<GlyphId, std::size_t>> out;
        for (const auto &g : Shaper(tables).shape_glyphs(glyphs, options))
            out.emplace_back(g.glyph, g.cluster);
        return out;
    };
    using Run = std::vector<std::pair<GlyphId, std::size_t>>;
    check(shape({5, 6, 5, 5, 6, 9}) == Run{{30, 0}, {5, 2}, {30, 3}, {9, 5}}, "ligatures of morx");
    check(shape({5, 6}, {.features = {{"smcp"}}}) == Run{{7, 0}, {8, 1}}, "a setting of morx");
    for (std::size_t size = 0; size < table.size(); size += 2) {
        Shaper::Tables cut = tables;
        cut.morx = std::span(table).first(size);
        try {
            (void)Shaper(cut).shape_glyphs(Glyphs{5, 6});
        } catch (const std::runtime_error &) {
            continue;
        }
        check(size == 0, "a cut morx table was accepted");
    }
}

} // namespace

int main(int argc, char **argv) try {
    check(argc == 4, "usage: shaper_test DejaVuSans.ttf Raleway.ttf Atkinson.ttf");
    const std::filesystem::path dejavu = argv[1], raleway = argv[2], atkinson = argv[3];

    // Ligature over three characters (cluster 1), marks stacked on x with
    // their advances zeroed and their clusters merged into the base's.
    expect(dejavu, U"office AV x\u0302\u0302", {}, {},
           {{82, 0, 1253, 0, 0, 0}, {5041, 1, 1980, 0, 0, 0}, {70, 4, 1126, 0, 0, 0}, {72, 5, 1260, 0, 0, 0},
            {3, 6, 651, 0, 0, 0}, {36, 7, 1270, 0, 0, 0}, {57, 8, 1401, 0, 0, 0}, {3, 9, 651, 0, 0, 0},
            {91, 10, 1212, 0, 0, 0}, {691, 10, 0, 0, -90, 0}, {691, 10, 0, 0, -90, 0}});
    // Pair kerning and a three-glyph ligature.
    expect(raleway, U"Tay ffi", {}, {},
           {{175, 0, 490, 0, 0, 0}, {229, 1, 511, 0, 0, 0}, {444, 2, 509, 0, 0, 0}, {901, 3, 261, 0, 0, 0},
            {471, 4, 659, 0, 0, 0}});
    expect(atkinson, U"Wa 1/2", {}, {},
           {{37, 0, 812, 0, 0, 0}, {41, 1, 526, 0, 0, 0}, {3, 2, 280, 0, 0, 0}, {6, 3, 402, 0, 0, 0},
            {134, 4, 377, 0, 0, 0}, {7, 5, 549, 0, 0, 0}});

    // Letters join, lam and alef form a ligature, and the marks sit on it.
    expect(dejavu, U"\u0633\u0644\u0627\u0645\u064C \u0644\u064E\u0627", {}, {},
           {{1398, 6, 0, 0, 355, 450}, {5362, 6, 1168, 0, 0, 0}, {3, 5, 651, 0, 0, 0}, {1396, 3, 0, 0, 138, -250},
            {1389, 3, 1268, 0, 0, 0}, {5363, 1, 1222, 0, 0, 0}, {5290, 0, 1716, 0, 0, 0}});
    // A mirrored parenthesis and a word that a non-joiner splits.
    expect(dejavu, U"(\u0645\u06CC\u200C\u062E)", {}, {},
           {{11, 5, 799, 0, 0, 0}, {1371, 4, 1322, 0, 0, 0}, {3, 3, 0, 0, 0, 0}, {5201, 2, 1707, 0, 0, 0},
            {5338, 1, 1097, 0, 0, 0}, {12, 0, 799, 0, 0, 0}});
    // Numbers set from left to right keep their order in Arabic text.
    expect(dejavu, U"\u0661\u0662", {.direction = Direction::left_to_right}, {},
           {{1409, 0, 1100, 0, 0, 0}, {1410, 1, 1100, 0, 0, 0}});
    // Points are sorted: the shin dot before the dagesh.
    expect(dejavu, U"\u05E9\u05BC\u05C1\u05DC\u05D5\u05B9\u05DD", {}, {},
           {{1331, 6, 1359, 0, 0, 0}, {1305, 4, 0, 0, 0, 0}, {1323, 4, 558, 0, 0, 0}, {1330, 3, 1164, 0, 0, 0},
            {1308, 0, 0, 0, 0, 0}, {1313, 0, 0, 0, 0, 0}, {1343, 0, 1451, 0, 0, 0}});
    // Sara am splits and its ring goes under the tone mark.
    expect(dejavu, U"\u0E94\u0EB3 \u0E99\u0EC9\u0EB3", {}, {},
           {{1577, 0, 1371, 0, 0, 0}, {1622, 0, 0, 0, 0, 6}, {1600, 0, 1104, 0, 0, 0}, {3, 2, 651, 0, 0, 0},
            {1581, 3, 1349, 0, 0, 0}, {1622, 3, 0, 0, 0, 25}, {1618, 3, 0, 0, 0, -5}, {1600, 3, 1104, 0, 0, 0}});
    // Composed letters are found from their parts, and marks in the wrong order.
    expect(raleway, U"e\u0301 a\u0302\u0323 \u01D7", {}, {},
           {{271, 0, 576, 0, 0, 0}, {901, 2, 261, 0, 0, 0}, {239, 3, 524, 0, 0, 0}, {901, 6, 261, 0, 0, 0},
            {187, 7, 756, 0, 0, 0}, {982, 7, 0, 0, 0, 0}});
    // Spaces that the font lacks.
    expect(atkinson, U"a\u2004b\u2011c\u3000", {}, {},
           {{41, 0, 526, 0, 0, 0}, {3, 1, 333, 0, 0, 0}, {42, 2, 566, 0, 0, 0}, {0, 3, 527, 0, 0, 0},
            {43, 4, 500, 0, 0, 0}, {3, 5, 1000, 0, 0, 0}});
    // Kerning and advances at a weight.
    expect(raleway, U"AVA Tay\u0301", {}, {{"wght", 650}},
           {{1, 0, 616, 0, 0, 0}, {205, 1, 619, 0, 0, 0}, {1, 2, 643, 0, 0, 0}, {901, 3, 215, 0, 0, 0},
            {175, 4, 527, 0, 0, 0}, {229, 5, 550, 0, 0, 0}, {445, 6, 548, 0, 0, 0}});
    // The second alternate of a feature for two of the letters.
    expect(raleway, U"aaaa", {.features = {{"salt", 1, 1, 3}}}, {},
           {{229, 0, 524, 0, 0, 0}, {459, 1, 526, 0, 0, 0}, {459, 2, 526, 0, 0, 0}, {229, 3, 524, 0, 0, 0}});
    // Lookups turned off for a part of the text.
    expect(raleway, U"ffi ffi", {.features = {{"liga", 0, 4, 7}}}, {},
           {{471, 0, 659, 0, 0, 0}, {901, 3, 261, 0, 0, 0}, {294, 4, 299, 0, 0, 0}, {294, 5, 299, 0, 0, 0},
            {307, 6, 188, 0, 0, 0}});
    // Digits around a fraction slash.
    expect(raleway, U"12\u20443", {}, {},
           {{825, 0, 252, 0, 0, 0}, {826, 1, 369, 0, 0, 0}, {844, 2, 120, 0, 0, 0}, {817, 3, 380, 0, 0, 0}});
    // Down the page the glyphs hang from their vertical origins.
    expect(dejavu, U"ab\u0301", {.direction = Direction::top_to_bottom}, {},
           {{68, 0, 0, -2384, -627, -1751}, {69, 1, 0, -2384, -650, -1955}, {5911, 1, 0, 0, 140, 802}});

    // Without features nothing is substituted or positioned beyond hmtx.
    {
        const Shaper shaper{FontFace{dejavu}};
        ShapeOptions none;
        none.default_features = false;
        const auto run = shaper.shape(U"ffi", none);
        check(run.size() == 3, "ffi without liga must stay three glyphs");
        check(shaper.plan(ShapeOptions{}).size() > shaper.plan(none).size(), "default features select lookups");
    }

    // A font without layout tables shapes to its cmap and advances.
    {
        Shaper::Tables bare;
        bare.cmap = [](std::uint32_t c) { return std::optional<GlyphId>(static_cast<GlyphId>(c & 0xFF)); };
        bare.advance = [](GlyphId g) { return 100 + g; };
        const auto run = Shaper{bare}.shape(U"AB");
        check(run == std::vector<ShapedGlyph>{{65, 0, 165, 0, 0, 0}, {66, 1, 166, 0, 0, 0}}, "bare tables");
    }

    // Regression cases for contextual nested substitutions and optional ClassDefs.
    {
        auto push16 = [](std::vector<std::uint8_t> &v, std::uint16_t x) {
            v.push_back(static_cast<std::uint8_t>(x >> 8));
            v.push_back(static_cast<std::uint8_t>(x & 0xFF));
        };
        auto push_tag = [](std::vector<std::uint8_t> &v, const char *s) {
            for (int k = 0; k < 4; ++k) v.push_back(static_cast<std::uint8_t>(s[k]));
        };
        auto make_gsub = [&](const std::vector<std::pair<std::uint16_t, std::vector<std::uint8_t>>> &lookups,
                             const std::vector<std::uint16_t> &feature_lookups) {
            // Minimal GSUB v1.0 with DFLT/dflt -> liga -> feature_lookups.
            std::vector<std::uint8_t> t;
            push16(t, 1); push16(t, 0); // version 1.0
            push16(t, 10);              // scriptListOffset
            push16(t, 30);              // featureListOffset
            const std::uint16_t lookup_list_off = static_cast<std::uint16_t>(42 + feature_lookups.size() * 2);
            push16(t, lookup_list_off); // lookupListOffset
            // ScriptList at 10 (20 bytes): 1 script "DFLT" -> Script at +8 -> DefaultLangSys at +4 -> feature 0
            push16(t, 1); push_tag(t, "DFLT"); push16(t, 8);
            push16(t, 4); push16(t, 0); // Script: DefaultLangSys=+4, langSysCount=0
            push16(t, 0); push16(t, 0xFFFF); push16(t, 1); push16(t, 0); // LangSys: 1 feature (0)
            // FeatureList at 30: 1 feature "liga" -> Feature at +8
            push16(t, 1); push_tag(t, "liga"); push16(t, 8);
            push16(t, 0); push16(t, static_cast<std::uint16_t>(feature_lookups.size()));
            for (auto fl : feature_lookups) push16(t, fl);
            // LookupList at lookup_list_off
            const std::size_t n = lookups.size();
            push16(t, static_cast<std::uint16_t>(n));
            const std::size_t off_pos = t.size();
            for (std::size_t k = 0; k < n; ++k) push16(t, 0);
            for (std::size_t k = 0; k < n; ++k) {
                const std::uint16_t rel = static_cast<std::uint16_t>(t.size() - lookup_list_off);
                t[off_pos + k * 2] = static_cast<std::uint8_t>(rel >> 8);
                t[off_pos + k * 2 + 1] = static_cast<std::uint8_t>(rel & 0xFF);
                push16(t, lookups[k].first); // lookupType
                push16(t, 0);                // lookupFlag
                push16(t, 1);                // subTableCount
                push16(t, 8);                // subtable offset
                t.insert(t.end(), lookups[k].second.begin(), lookups[k].second.end());
            }
            return t;
        };

        // 1. Contextual lookup deleting the last glyph via MultipleSubst (0 glyphs) followed by a second record.
        {
            std::vector<std::uint8_t> del_sub; // MultipleSubst fmt 1: gid 1 -> []
            push16(del_sub, 1); push16(del_sub, 8); push16(del_sub, 1); push16(del_sub, 14);
            push16(del_sub, 1); push16(del_sub, 1); push16(del_sub, 1); // Coverage fmt 1: [1]
            push16(del_sub, 0);                                         // Sequence: 0 glyphs

            std::vector<std::uint8_t> single_sub; // SingleSubst fmt 1: gid 1 -> +1
            push16(single_sub, 1); push16(single_sub, 6); push16(single_sub, 1);
            push16(single_sub, 1); push16(single_sub, 1); push16(single_sub, 1);

            std::vector<std::uint8_t> ctx_sub; // ContextSubst fmt 3: 1 input [1], 2 records (0->L0, 0->L1)
            push16(ctx_sub, 3); push16(ctx_sub, 1); push16(ctx_sub, 2); push16(ctx_sub, 16);
            push16(ctx_sub, 0); push16(ctx_sub, 0); // seq 0 -> lookup 0 (delete)
            push16(ctx_sub, 0); push16(ctx_sub, 1); // seq 0 -> lookup 1 (must not read OOB)
            push16(ctx_sub, 1); push16(ctx_sub, 1); push16(ctx_sub, 1); // Coverage at 16: [1]

            const auto gsub = make_gsub({{2, del_sub}, {1, single_sub}, {5, ctx_sub}}, {2});
            const Shaper shaper{tables_of(gsub)};
            const std::vector<GlyphId> in{1};
            check(shaper.shape_glyphs(in).empty(), "contextual deletion of last glyph must not read out of bounds");
        }

        // 2. Contextual 1-glyph match invoking a 3-glyph ligature must not underflow end and skip the rest of the run.
        {
            std::vector<std::uint8_t> lig_sub; // LigatureSubst fmt 1: 1 + 2 + 3 -> 10
            push16(lig_sub, 1); push16(lig_sub, 8); push16(lig_sub, 1); push16(lig_sub, 14);
            push16(lig_sub, 1); push16(lig_sub, 1); push16(lig_sub, 1); // Coverage at 8: [1]
            push16(lig_sub, 1); push16(lig_sub, 4);                     // LigatureSet at 14: 1 lig at +4
            push16(lig_sub, 10); push16(lig_sub, 3); push16(lig_sub, 2); push16(lig_sub, 3);

            std::vector<std::uint8_t> ctx_sub; // ContextSubst fmt 3: 1 input [1], 1 record (0->L0)
            push16(ctx_sub, 3); push16(ctx_sub, 1); push16(ctx_sub, 1); push16(ctx_sub, 12);
            push16(ctx_sub, 0); push16(ctx_sub, 0);
            push16(ctx_sub, 1); push16(ctx_sub, 1); push16(ctx_sub, 1);

            const auto gsub = make_gsub({{4, lig_sub}, {5, ctx_sub}}, {1});
            const Shaper shaper{tables_of(gsub)};
            const std::vector<GlyphId> in{1, 2, 3, 1, 2, 3};
            const auto out = shaper.shape_glyphs(in);
            check(out.size() == 2 && out[0].glyph == 10 && out[1].glyph == 10,
                  "contextual nested 3-glyph ligature must continue shaping the rest of the run");
        }

        // 3. ChainedContextSubst format 2 with null backtrackClassDefOffset and lookaheadClassDefOffset.
        {
            std::vector<std::uint8_t> single_sub; // SingleSubst fmt 1: gid 1 -> gid 2
            push16(single_sub, 1); push16(single_sub, 6); push16(single_sub, 1);
            push16(single_sub, 1); push16(single_sub, 1); push16(single_sub, 1);

            std::vector<std::uint8_t> chain_sub; // ChainedContextSubst fmt 2
            push16(chain_sub, 2);  // format 2
            push16(chain_sub, 16); // coverageOffset
            push16(chain_sub, 0);  // backtrackClassDefOffset (NULL allowed)
            push16(chain_sub, 22); // inputClassDefOffset
            push16(chain_sub, 0);  // lookaheadClassDefOffset (NULL allowed)
            push16(chain_sub, 2);  // chainClassSetCount
            push16(chain_sub, 0);  // class 0 -> null
            push16(chain_sub, 30); // class 1 -> ChainClassSet at 30
            // Coverage at 16 (6 bytes): [1]
            push16(chain_sub, 1); push16(chain_sub, 1); push16(chain_sub, 1);
            // InputClassDef fmt 1 at 22 (8 bytes): start=1, count=1, class=1
            push16(chain_sub, 1); push16(chain_sub, 1); push16(chain_sub, 1); push16(chain_sub, 1);
            // ChainClassSet at 30: 1 rule at +4
            push16(chain_sub, 1); push16(chain_sub, 4);
            // ChainClassRule: back=0, input=1, ahead=0, lookupCount=1, (seq=0, lookup=0)
            push16(chain_sub, 0); push16(chain_sub, 1); push16(chain_sub, 0); push16(chain_sub, 1);
            push16(chain_sub, 0); push16(chain_sub, 0);

            const auto gsub = make_gsub({{1, single_sub}, {6, chain_sub}}, {1});
            const Shaper shaper{tables_of(gsub)};
            const std::vector<GlyphId> in{1};
            const auto out = shaper.shape_glyphs(in);
            check(out.size() == 1 && out[0].glyph == 2,
                  "chained contextual format 2 must allow null backtrack/lookahead ClassDef offsets");
        }
    }

    // Cursive attachment without the RightToLeft flag hangs every glyph on the
    // one before, so the chain is as long as the run.
    {
        const auto gpos = layout_table("curs", {{3, 0, 1, 8, 1, 10, 1, 16, 22, 1, 1, 5, 1, 0, 0, 1, 0, 1}});
        Shaper::Tables tables;
        tables.gpos = gpos;
        const std::vector<GlyphId> glyphs(300000, 5);
        const auto run = Shaper{tables}.shape_glyphs(glyphs);
        check(run.size() == glyphs.size() && run.front().y_offset == 0 && run.back().y_offset == 299999,
              "a long cursive chain adds up");
    }

    // A GSUB written over the one of a font replaces glyph 5 with one that the
    // font does not have.
    {
        std::ifstream file(dejavu, std::ios::binary);
        std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
        const FontFace whole{dejavu};
        const auto old = whole.table("GSUB").value();
        const auto place = std::search(bytes.begin(), bytes.end(), old.begin(), old.end());
        const auto gsub = layout_table("liga", {{1, 0, 1, 8, 1, 6, 0xFFFF - 5, 1, 1, 5}});
        check(place != bytes.end() && gsub.size() < old.size(), "GSUB of the font");
        std::copy(gsub.begin(), gsub.end(), place);
        const FontFace face{std::span<const std::uint8_t>(bytes)};
        const Shaper shaper{face};
        const std::vector<GlyphId> glyphs{4, 5};
        bool rejected = false;
        try {
            (void)shaper.shape_glyphs(glyphs);
        } catch (const std::runtime_error &) {
            rejected = true;
        }
        check(rejected, "a substitute outside the font");
    }

    // Damaged GSUB, GPOS and GDEF: std::runtime_error or a result, never a crash.
    {
        const FontFace face{dejavu};
        const auto gsub = face.table("GSUB").value(), gpos = face.table("GPOS").value(),
                   gdef = face.table("GDEF").value();
        std::mt19937 random{20261224};
        std::size_t rejected = 0, shaped = 0;
        for (int round = 0; round < 300; ++round) {
            std::vector<std::uint8_t> s(gsub.begin(), gsub.end()), p(gpos.begin(), gpos.end()),
                d(gdef.begin(), gdef.end());
            for (auto *table : {&s, &p, &d}) {
                for (int k = 0; k < 6; ++k) (*table)[random() % table->size()] = static_cast<std::uint8_t>(random());
                if (random() % 8 == 0) table->resize(random() % table->size());
            }
            try {
                const Shaper shaper{tables_of(s, p, d)};
                std::vector<GlyphId> glyphs;
                for (int k = 0; k < 24; ++k) glyphs.push_back(static_cast<GlyphId>(random() % face.glyph_count()));
                (void)shaper.shape_glyphs(glyphs);
                ++shaped;
            } catch (const std::runtime_error &) {
                ++rejected;
            }
        }
        check(rejected > 0 && shaped > 0, "damaged tables: both outcomes expected");
    }

    apple_layout();
    apple_positions();
    std::cout << "shaper: ok\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "shaper_test: " << e.what() << '\n';
    return 1;
}
