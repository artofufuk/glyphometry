// Names and metrics: a small variable font with MVAR, VVAR and VORG tables
// built here, and real fonts whose values were read with fontTools.
#include "../fixtures/variable_font.hpp"
#include <glyphometry/font.hpp>
#include <glyphometry/metrics.hpp>
#include <glyphometry/names.hpp>

#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace glyphometry::fixtures;
using variable_data::Bytes;
using variable_data::words;

void check(bool ok, const std::string &why) {
    if (!ok)
        throw std::runtime_error(why);
}

template <class E, class F> void rejects(F run, const std::string &why) {
    try {
        run();
    } catch (const E &) {
        return;
    }
    throw std::runtime_error("expected rejection: " + why);
}

FontFace face_of(const variable_data::Tables &tables) { return FontFace(variable_data::sfnt(tables)); }

// An item store with one region, the first axis up to its maximum, and one
// delta per item.
void item_store(Bytes &out, const std::vector<int> &deltas) {
    words(out, {1, 0, 12, 1, 0, 28});
    words(out, {2, 1, 0, 16384, 16384, 0, 0, 0});
    words(out, {static_cast<int>(deltas.size()), 1, 1, 0});
    for (const int delta : deltas)
        words(out, {delta});
}

void variable_metrics() {
    auto tables = variable_tables(VariableCase::standard);
    // cpht, hasc and xhgt move; the records are sorted by tag.
    auto &mvar = tables["MVAR"];
    words(mvar, {1, 0, 0, 8, 3, 36});
    words(mvar, {0x6370, 0x6874, 0, 2, 0x6861, 0x7363, 0, 0, 0x7868, 0x6774, 0, 1});
    item_store(mvar, {100, 30, -11});
    const auto face = face_of(tables);
    const FontMetrics regular(face), bold(face, {{"wght", 1000}});
    check(regular.units_per_em == 1000 && regular.hhea.ascender == 800 && regular.hhea.descender == -200, "hhea");
    check(regular.typographic && regular.typographic->ascender == 800 && regular.win_descent == 200, "OS/2");
    check(regular.x_height == 0 && regular.cap_height == 500, "heights");
    check(regular.underline && regular.underline->position == -80 && regular.underline->thickness == 40, "underline");
    check(regular.box == std::array{40, 0, 740, 500} && regular.weight_class == 400u, "head and weight");
    check(bold.line.ascender == 900 && bold.hhea.ascender == 900 && bold.line.descender == -200, "moved ascender");
    check(bold.x_height == 30 && bold.cap_height == 489, "moved heights");
    // The axis map takes 700 to 1/4, half way to the middle of the axis.
    check(FontMetrics(face, {{"wght", 700}}).x_height == Rational(30, 4), "exact position in between");
    rejects<std::invalid_argument>([&] { (void)FontMetrics(face, {{"slnt", 0}}); }, "unknown axis");
}

void glyph_metrics() {
    auto tables = variable_tables(VariableCase::standard);
    {
        // Phantom points: 80 more at maximum width, 12 on both sides otherwise.
        const auto face = face_of(tables);
        check(GlyphMetrics(face).advance(2) == 1000 && GlyphMetrics(face).box(2) == GlyphBox{40, 0, 740, 500}, "defaults");
        const GlyphMetrics wide(face, {{"wdth", 125}});
        check(wide.normalized() == std::vector<Rational>{0, 1}, "normalized location");
        check(wide.advance(1) == 440 && wide.box(1) == GlyphBox{40, 0, 280, 500}, "gvar advance and box");
        check(!wide.box(0) && wide.vertical_advance(1) == 1000 && wide.vertical_origin(1) == 750, "no vertical tables");
    }
    words(tables["vhea"], {1, 1, 500, -500, 0, 900, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2});
    words(tables["vmtx"], {900, 0, 950, 25, 60});
    check(GlyphMetrics(face_of(tables)).vertical_advance(1) == 950 && GlyphMetrics(face_of(tables)).vertical_advance(2) == 950,
          "the last vertical advance repeats");
    check(GlyphMetrics(face_of(tables)).vertical_origin(2) == 560, "origin from the top and its bearing");

    // VVAR: advances by glyph id, VORG through its own map.
    auto &vvar = tables["VVAR"];
    words(vvar, {1, 0, 0, 30, 0, 0, 0, 0, 0, 0, 0, 24});
    words(vvar, {0, 3});
    vvar.insert(vvar.end(), {0, 0, 2, 0}); // one inner index per glyph: 0, 0, 2
    vvar.resize(30);
    vvar.at(24) = 0;    // map format 0
    vvar.at(25) = 0x01; // one byte with two inner bits
    vvar.at(26) = 0;
    vvar.at(27) = 2;
    vvar.at(28) = 0;
    vvar.at(29) = 2;
    item_store(vvar, {0, -50, 70});
    words(tables["VORG"], {1, 0, 880, 1, 1, 700});
    const GlyphMetrics bold(face_of(tables), {{"wght", 1000}});
    check(bold.vertical_advance(1) == 900 && bold.vertical_advance(2) == 1020, "VVAR advances");
    check(bold.vertical_origin(1) == 770 && bold.vertical_origin(0) == 880, "VORG with its deltas");
    rejects<std::out_of_range>([&] { (void)bold.advance(3); }, "glyph outside the font");
}

void name_table() {
    auto tables = variable_tables(VariableCase::standard);
    auto &name = tables["name"];
    name.clear();
    // Family in English and Turkish, a Mac Turkish string, a tagged language,
    // an encoding that is not decoded and a string past the end.
    words(name, {1, 7, 6 + 7 * 12 + 2 + 4});
    words(name, {1, 0, 17, 9, 4, 0, 1, 1, 0, 9, 2, 0});
    words(name, {3, 1, 0x409, 1, 8, 4, 3, 1, 0x41F, 1, 8, 12});
    words(name, {3, 1, 0x8000, 1, 4, 20, 3, 1, 0x409, 2, 4, 24});
    words(name, {3, 1, 0x409, 4, 200, 0, 1, 10, 28});
    const Bytes text{0xDC, 's', 0xDE, 0xDF,       0, 'Y', 0, 'a', 0, 'z', 0, 'i',   0, 'Y', 0, 'a', 0, 'z', 0x01, 0x31,
                     0, 'A', 0, 'b',              0xD8, 0x3D, 0xDE, 0x00,           0, 'd', 0, 'e', 0, '-', 0, 'C', 0, 'H'};
    name.insert(name.end(), text.begin(), text.end());
    const FontNames names(face_of(tables));
    check(names.records().size() == 5, "readable records");
    check(names.find(NameId::designer, "tr") == "\u0130s\u015E\u015F", "Mac Turkish");
    check(names.find(NameId::family) == "Yazi" && names.find(NameId::family, "tr") == "Yaz\u0131", "language");
    check(names.find(NameId::family, "de-CH") == "Ab" && names.find(NameId::family, "de") == "Ab", "language tag record");
    check(names.find(NameId::family, "fr") == "Yazi", "English instead");
    check(names.find(2) == "\U0001F600" && !names.find(NameId::full_name) && !names.find(99), "surrogates and gaps");
    tables.erase("name");
    check(FontNames(face_of(tables)).records().empty(), "no name table");
}

void real_fonts(const std::filesystem::path &raleway) {
    const FontFace face(raleway);
    const FontNames names(face);
    check(names.find(NameId::family) == "Raleway Thin" && names.find(NameId::typographic_family) == "Raleway", "Raleway names");
    const FontMetrics metrics(face);
    check(metrics.line.ascender == 940 && metrics.line.descender == -234 && metrics.cap_height == 710, "Raleway metrics");
    check(GlyphMetrics(face, {{"wght", 555}}).advance(*face.coverage().glyph_id(U'W')) == 1050, "HVAR advance");
}
} // namespace

int main(int argc, char **argv) try {
    check(argc == 2, "usage: metrics_test Raleway.ttf");
    variable_metrics();
    glyph_metrics();
    name_table();
    real_fonts(argv[1]);
    std::cout << "metrics: ok\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "metrics_test: " << e.what() << '\n';
    return 1;
}
