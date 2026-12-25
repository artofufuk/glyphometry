// Shaper: runs through real fonts compared with HarfBuzz 11 (uharfbuzz
// 0.57, default features, Latin, English), the lookups a plan selects, and
// damaged or missing tables that must be rejected or ignored cleanly.
#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>

#include <algorithm>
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

void expect(const std::filesystem::path &font, std::u32string_view text, const std::vector<ShapedGlyph> &want) {
    const Shaper shaper{FontFace{font}};
    ShapeOptions options;
    options.script = "latn";
    options.language = "ENG ";
    const auto got = shaper.shape(text, options);
    check(got == want, font.filename().string() + ": got " + show(got) + "want " + show(want));
}

// A layout table with one feature that applies the first of its lookups.
// Every lookup is given from its type on and has one subtable.
using Words = std::vector<std::uint16_t>;
std::vector<std::uint8_t> layout_table(const char (&tag)[5], const std::vector<Words> &lookups) {
    const auto letters = [&](std::size_t at) {
        return static_cast<std::uint16_t>(static_cast<unsigned char>(tag[at]) << 8 | static_cast<unsigned char>(tag[at + 1]));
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

} // namespace

int main(int argc, char **argv) try {
    check(argc == 4, "usage: shaper_test DejaVuSans.ttf Raleway.ttf Atkinson.ttf");
    const std::filesystem::path dejavu = argv[1], raleway = argv[2], atkinson = argv[3];

    // Ligature over three characters (cluster 1), marks stacked on x with
    // their advances zeroed and their clusters merged into the base's.
    expect(dejavu, U"office AV x\u0302\u0302",
           {{82, 0, 1253, 0, 0, 0}, {5041, 1, 1980, 0, 0, 0}, {70, 4, 1126, 0, 0, 0}, {72, 5, 1260, 0, 0, 0},
            {3, 6, 651, 0, 0, 0}, {36, 7, 1270, 0, 0, 0}, {57, 8, 1401, 0, 0, 0}, {3, 9, 651, 0, 0, 0},
            {91, 10, 1212, 0, 0, 0}, {691, 10, 0, 0, -90, 0}, {691, 10, 0, 0, -90, 0}});
    // Pair kerning and a three-glyph ligature.
    expect(raleway, U"Tay ffi",
           {{175, 0, 490, 0, 0, 0}, {229, 1, 511, 0, 0, 0}, {444, 2, 509, 0, 0, 0}, {901, 3, 261, 0, 0, 0},
            {471, 4, 659, 0, 0, 0}});
    expect(atkinson, U"Wa 1/2",
           {{37, 0, 812, 0, 0, 0}, {41, 1, 526, 0, 0, 0}, {3, 2, 280, 0, 0, 0}, {6, 3, 402, 0, 0, 0},
            {134, 4, 377, 0, 0, 0}, {7, 5, 549, 0, 0, 0}});

    // Without features nothing is substituted or positioned beyond hmtx.
    {
        const Shaper shaper{FontFace{dejavu}};
        ShapeOptions none;
        none.features.clear();
        const auto run = shaper.shape(U"ffi", none);
        check(run.size() == 3, "ffi without liga must stay three glyphs");
        check(shaper.plan(ShapeOptions{}).size() > shaper.plan(none).size(), "default features select lookups");
    }

    // A font without layout tables shapes to its cmap and advances.
    {
        Shaper::Tables bare;
        bare.cmap = [](std::uint32_t c) { return std::optional<GlyphId>(static_cast<GlyphId>(c & 0xFF)); };
        bare.advance = [](GlyphId g) { return 100u + g; };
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
            const Shaper shaper{Shaper::Tables{gsub, {}, {}, nullptr, [](GlyphId) { return 500u; }}};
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
            const Shaper shaper{Shaper::Tables{gsub, {}, {}, nullptr, [](GlyphId) { return 500u; }}};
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
            const Shaper shaper{Shaper::Tables{gsub, {}, {}, nullptr, [](GlyphId) { return 500u; }}};
            const std::vector<GlyphId> in{1};
            const auto out = shaper.shape_glyphs(in);
            check(out.size() == 1 && out[0].glyph == 2,
                  "chained contextual format 2 must allow null backtrack/lookahead ClassDef offsets");
        }
    }

    // Cursive attachment without the RightToLeft flag hangs every glyph on the
    // next one, so the chain is as long as the run.
    {
        const auto gpos = layout_table("curs", {{3, 0, 1, 8, 1, 10, 1, 16, 22, 1, 1, 5, 1, 0, 0, 1, 0, 1}});
        Shaper::Tables tables;
        tables.gpos = gpos;
        const std::vector<GlyphId> glyphs(300000, 5);
        const auto run = Shaper{tables}.shape_glyphs(glyphs);
        check(run.size() == glyphs.size() && run.back().y_offset == 0 && run.front().y_offset == -299999,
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
        const auto gsub = face.table("GSUB").value(), gpos = face.table("GPOS").value(), gdef = face.table("GDEF").value();
        std::mt19937 random{20261224};
        std::size_t rejected = 0, shaped = 0;
        for (int round = 0; round < 300; ++round) {
            std::vector<std::uint8_t> s(gsub.begin(), gsub.end()), p(gpos.begin(), gpos.end()), d(gdef.begin(), gdef.end());
            for (auto *table : {&s, &p, &d}) {
                for (int k = 0; k < 6; ++k) (*table)[random() % table->size()] = static_cast<std::uint8_t>(random());
                if (random() % 8 == 0) table->resize(random() % table->size());
            }
            try {
                Shaper shaper{Shaper::Tables{s, p, d, nullptr, [](GlyphId) { return 600u; }}};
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

    std::cout << "shaper: ok\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "shaper_test: " << e.what() << '\n';
    return 1;
}
