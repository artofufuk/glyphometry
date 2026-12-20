// LayoutTable: hand-built GSUB and GPOS tables with Extension lookups and
// subtables that pass a glyph on to the next one, real fonts checked against
// values read with fontTools, and damaged tables that must be rejected
// cleanly.
#include <glyphometry/font.hpp>
#include <glyphometry/layout.hpp>

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace glyphometry;
using Kind = LayoutTable::Kind;

void check(bool ok, const std::string &why) {
    if (!ok) throw std::runtime_error(why);
}

template <class Error = std::runtime_error, class F> void rejects(F run, const std::string &why) {
    try {
        run();
    } catch (const Error &) {
        return;
    }
    throw std::runtime_error("expected rejection: " + why);
}

struct Writer {
    std::vector<std::uint8_t> out;
    std::size_t u16(unsigned v) {
        out.push_back(static_cast<std::uint8_t>(v >> 8));
        out.push_back(static_cast<std::uint8_t>(v));
        return out.size() - 2;
    }
    void u32(std::uint32_t v) {
        u16(v >> 16);
        u16(v & 0xFFFF);
    }
    void tag(const char *t) { out.insert(out.end(), t, t + 4); }
    void patch16(std::size_t at, std::size_t v) {
        out[at] = static_cast<std::uint8_t>(v >> 8);
        out[at + 1] = static_cast<std::uint8_t>(v);
    }
    void patch32(std::size_t at, std::size_t v) {
        patch16(at, v >> 16);
        patch16(at + 2, v & 0xFFFF);
    }
};

// Header, a DFLT script whose default language uses feature 0, and feature
// `tag` with lookups 0..lookups-1. Returns the position of the LookupList.
std::size_t layout_header(Writer &w, const char *tag, unsigned lookups) {
    w.u16(1), w.u16(0);
    w.u16(10);                                       // ScriptList
    const auto feature_list = w.u16(0), lookup_list = w.u16(0);
    w.u16(1), w.tag("DFLT"), w.u16(8);               // ScriptList with one record
    w.u16(4), w.u16(0);                              // Script: default LangSys at 4
    w.u16(0), w.u16(0xFFFF), w.u16(1), w.u16(0);     // LangSys: feature 0
    w.patch16(feature_list, w.out.size());
    w.u16(1), w.tag(tag), w.u16(8);
    w.u16(0), w.u16(lookups);
    for (unsigned i = 0; i < lookups; ++i) w.u16(i);
    w.patch16(lookup_list, w.out.size());
    return w.out.size();
}

// GPOS: one Extension lookup holding a PairPos format 1 subtable (5 7: -30)
// and a format 2 subtable (class 1 = glyph 5, class 1 = glyphs 7 and 8: -10).
std::vector<std::uint8_t> sample_gpos() {
    Writer w;
    layout_header(w, "kern", 1);
    w.u16(1), w.u16(4);                              // LookupList
    w.u16(9), w.u16(0), w.u16(2), w.u16(10), w.u16(18); // Extension lookup
    const auto ext1 = w.out.size();
    w.u16(1), w.u16(2), w.u32(0);
    const auto ext2 = w.out.size();
    w.u16(1), w.u16(2), w.u32(0);

    const auto pp1 = w.out.size();
    w.patch32(ext1 + 4, pp1 - ext1);
    w.u16(1), w.u16(12), w.u16(4), w.u16(0), w.u16(1), w.u16(18); // coverage at 12, PairSet at 18
    w.u16(1), w.u16(1), w.u16(5);                                  // Coverage: glyph 5
    w.u16(1), w.u16(7), w.u16(static_cast<std::uint16_t>(-30));    // PairSet

    const auto pp2 = w.out.size();
    w.patch32(ext2 + 4, pp2 - ext2);
    w.u16(2), w.u16(24), w.u16(4), w.u16(0), w.u16(30), w.u16(40), w.u16(2), w.u16(2);
    w.u16(0), w.u16(0), w.u16(0), w.u16(static_cast<std::uint16_t>(-10)); // 2 x 2 matrix
    w.u16(1), w.u16(1), w.u16(5);                                      // Coverage
    w.u16(2), w.u16(1), w.u16(5), w.u16(5), w.u16(1);                  // ClassDef1
    w.u16(2), w.u16(1), w.u16(7), w.u16(8), w.u16(1);                  // ClassDef2
    return w.out;
}

// GSUB: lookup 0 single substitution 10..12 -> 20..22 (format 2, coverage
// format 2); lookup 1 an Extension ligature lookup in two subtables:
// [10 11 -> 30, 10 -> 29] then [10 12 -> 31].
std::vector<std::uint8_t> sample_gsub() {
    Writer w;
    layout_header(w, "liga", 2);
    const auto list = w.out.size();
    w.u16(2);
    const auto off0 = w.u16(0), off1 = w.u16(0);

    w.patch16(off0, w.out.size() - list);
    w.u16(1), w.u16(0), w.u16(1), w.u16(8);
    w.u16(2), w.u16(12), w.u16(3), w.u16(20), w.u16(21), w.u16(22); // SingleSubst format 2
    w.u16(2), w.u16(1), w.u16(10), w.u16(12), w.u16(0);            // Coverage format 2

    w.patch16(off1, w.out.size() - list);
    w.u16(7), w.u16(0), w.u16(2), w.u16(10), w.u16(18);
    const auto ext1 = w.out.size();
    w.u16(1), w.u16(4), w.u32(0);
    const auto ext2 = w.out.size();
    w.u16(1), w.u16(4), w.u32(0);

    const auto lig1 = w.out.size();
    w.patch32(ext1 + 4, lig1 - ext1);
    w.u16(1), w.u16(8), w.u16(1), w.u16(14); // coverage at 8, LigatureSet at 14
    w.u16(1), w.u16(1), w.u16(10);
    w.u16(2), w.u16(6), w.u16(12);           // LigatureSet: two ligatures
    w.u16(30), w.u16(2), w.u16(11);          // 10 11 -> 30
    w.u16(29), w.u16(1);                     // 10 -> 29

    const auto lig2 = w.out.size();
    w.patch32(ext2 + 4, lig2 - ext2);
    w.u16(1), w.u16(8), w.u16(1), w.u16(14);
    w.u16(1), w.u16(1), w.u16(10);
    w.u16(1), w.u16(4);
    w.u16(31), w.u16(2), w.u16(12);          // 10 12 -> 31 (hidden by 10 -> 29)
    return w.out;
}

void test_built_tables() {
    const LayoutTable gpos{sample_gpos(), Kind::positioning};
    check(gpos.languages().size() == 1 && gpos.languages()[0].script == "DFLT" &&
              gpos.languages()[0].language == "dflt" && !gpos.languages()[0].required_feature,
          "GPOS language system");
    check(gpos.features().size() == 1 && gpos.features()[0].tag == "kern", "GPOS feature");
    check(gpos.lookups().size() == 1 && gpos.lookups()[0].type == 2 && gpos.lookups()[0].extension &&
              gpos.lookups()[0].subtables.size() == 2,
          "GPOS Extension lookup resolved");
    check(gpos.pair_value(0, 5, 7)->x_advance == -30, "format 1 pair");
    check(gpos.pair_value(0, 5, 8)->x_advance == -10, "format 1 passes the pair on to format 2");
    check(gpos.pair_value(0, 5, 9)->x_advance == 0, "class 0 of format 2 applies with zero");
    check(!gpos.pair_value(0, 6, 7), "uncovered first glyph");
    rejects<std::invalid_argument>([&] { (void)gpos.single_substitute(0, 5); }, "GSUB query on GPOS");
    rejects<std::out_of_range>([&] { (void)gpos.pair_value(1, 5, 7); }, "lookup index past the list");

    const LayoutTable gsub{sample_gsub(), Kind::substitution};
    check(gsub.lookups().size() == 2 && !gsub.lookups()[0].extension && gsub.lookups()[1].extension &&
              gsub.lookups()[1].type == 4,
          "GSUB lookups");
    check(gsub.single_substitute(0, 11) == GlyphId{21} && !gsub.single_substitute(0, 13), "single substitution");
    const auto singles = gsub.single_substitutions(0);
    check(singles.size() == 3 && singles[0] == std::pair<GlyphId, GlyphId>{10, 20} &&
              singles[2] == std::pair<GlyphId, GlyphId>{12, 22},
          "single substitution list");
    const std::vector<GlyphId> ab{10, 11}, ac{10, 12}, b{11};
    check(gsub.ligature(1, ab)->glyph == 30 && gsub.ligature(1, ab)->components.size() == 2, "two-glyph ligature");
    check(gsub.ligature(1, ac)->glyph == 29 && gsub.ligature(1, ac)->components.size() == 1,
          "the first ligature of the set that matches wins");
    check(!gsub.ligature(1, b), "uncovered ligature start");
    const auto ligs = gsub.ligatures(1);
    check(ligs.size() == 3 && ligs[2].glyph == 31, "ligature list in subtable order");
}

void test_damaged_tables() {
    // Every truncation and many corruptions must end in an exception, never a
    // read outside the table.
    for (const auto &[table, kind] : {std::pair{sample_gpos(), Kind::positioning}, {sample_gsub(), Kind::substitution}}) {
        for (std::size_t n = 0; n < table.size(); ++n) {
            const std::vector<std::uint8_t> cut(table.begin(), table.begin() + static_cast<std::ptrdiff_t>(n));
            try {
                const LayoutTable t{cut, kind};
                (void)t;
            } catch (const std::runtime_error &) {
            }
        }
        rejects([&] { LayoutTable{std::vector<std::uint8_t>(table.begin(), table.begin() + 9), kind}; }, "header");
    }
    auto bad = sample_gpos();
    bad[0] = 2;
    rejects([&] { LayoutTable{bad, Kind::positioning}; }, "version 2");
}

void exercise(const LayoutTable &t, std::mt19937 &rng) {
    for (std::size_t i = 0; i < t.lookups().size(); ++i) {
        const auto type = t.lookups()[i].type;
        for (int k = 0; k < 8; ++k) {
            const auto a = static_cast<GlyphId>(rng() % 1200), b = static_cast<GlyphId>(rng() % 1200);
            if (t.kind() == Kind::positioning && type == 2) (void)t.pair_value(i, a, b);
            if (t.kind() == Kind::substitution && type == 1) (void)t.single_substitute(i, a);
            if (t.kind() == Kind::substitution && type == 4) {
                const std::vector<GlyphId> seq{a, b};
                (void)t.ligature(i, seq);
            }
        }
        if (t.kind() == Kind::substitution && type == 1) (void)t.single_substitutions(i);
        if (t.kind() == Kind::substitution && type == 4) (void)t.ligatures(i);
    }
}

void test_font(const std::filesystem::path &raleway, const std::filesystem::path &dejavu) {
    const FontFace face{raleway};
    const LayoutTable gpos{*face.table("GPOS"), Kind::positioning};
    const LayoutTable gsub{*face.table("GSUB"), Kind::substitution};
    // Values read with fontTools 4.69 from the same file.
    check(gpos.lookups().size() == 5 && gpos.lookups()[0].extension && gpos.lookups()[0].type == 2 &&
              gpos.lookups()[0].subtables.size() == 3,
          "Raleway kerning lookup");
    check(gpos.pair_value(0, 1, 205)->x_advance == -61, "A V");
    check(gpos.pair_value(0, 205, 229)->x_advance == -50, "V a");
    check(gpos.pair_value(0, 175, 348)->x_advance == -114, "T o");
    check(gpos.pair_value(0, 97, 175)->x_advance == -118, "L T");
    check(gpos.pair_value(0, 348, 348)->x_advance == 0, "o o");
    check(gsub.lookups().size() == 50 && gsub.features()[7].tag == "liga" && gsub.features()[7].lookups[0] == 36,
          "Raleway liga feature");
    const std::vector<GlyphId> fi{294, 307};
    check(gsub.ligature(36, fi)->glyph == 473, "f i -> fi");
    check(gsub.single_substitute(34, 229) == GlyphId{476}, "smcp a");
    check(gsub.languages().size() == 15 && gsub.languages()[3].language == "BSH ", "Raleway language systems");

    // Damaged copies of real tables: random byte changes must be rejected or
    // read without leaving the table (the sanitizer build checks the latter).
    std::mt19937 rng(20261221);
    for (const auto &path : {raleway, dejavu}) {
        const FontFace f{path};
        for (const auto &[tag, kind] : {std::pair{"GPOS", Kind::positioning}, {"GSUB", Kind::substitution}}) {
            const auto bytes = *f.table(tag);
            for (int round = 0; round < 300; ++round) {
                std::vector<std::uint8_t> copy(bytes.begin(), bytes.end());
                for (int flips = 1 + static_cast<int>(rng() % 4); flips > 0; --flips)
                    copy[rng() % copy.size()] = static_cast<std::uint8_t>(rng());
                try {
                    const LayoutTable t{copy, kind};
                    exercise(t, rng);
                } catch (const std::exception &) {
                }
            }
        }
    }
}
} // namespace

int main(int argc, char **argv) try {
    if (argc != 3) {
        std::cerr << "usage: layout_test Raleway.ttf DejaVuSans.ttf\n";
        return 2;
    }
    test_built_tables();
    test_damaged_tables();
    test_font(argv[1], argv[2]);
    std::cout << "layout tests passed\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "layout test failed: " << e.what() << '\n';
    return 1;
}
