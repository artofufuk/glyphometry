#include "sfnt_cmap.hpp"
#include "../fixtures/variable_font.hpp"

#include <array>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using Buffer = std::vector<std::uint8_t>;

void put16(Buffer& b, unsigned value) {
    b.push_back(static_cast<std::uint8_t>(value >> 8));
    b.push_back(static_cast<std::uint8_t>(value));
}
void put24(Buffer& b, unsigned value) {
    b.push_back(static_cast<std::uint8_t>(value >> 16)); put16(b, value);
}
void put32(Buffer& b, unsigned value) { put16(b, value >> 16); put16(b, value); }

void expect(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

Buffer unicode_table() {
    Buffer bmp, full, variation, result;
    // The legacy BMP mapping conflicts with the preferred platform 3/10 mapping for A.
    put16(bmp, 6); put16(bmp, 12); put16(bmp, 0); put16(bmp, 65); put16(bmp, 1); put16(bmp, 3);
    put16(full, 12); put16(full, 0); put32(full, 28); put32(full, 0); put32(full, 1);
    put32(full, 65); put32(full, 66); put32(full, 1);
    put16(variation, 14); put32(variation, 38); put32(variation, 1);
    put24(variation, 0xfe0f); put32(variation, 21); put32(variation, 29);
    put32(variation, 1); put24(variation, 65); variation.push_back(0);
    put32(variation, 1); put24(variation, 66); put16(variation, 3);
    put16(result, 0); put16(result, 3);
    put16(result, 3); put16(result, 1); put32(result, 28);
    put16(result, 3); put16(result, 10); put32(result, 28 + bmp.size());
    put16(result, 0); put16(result, 5); put32(result, 28 + bmp.size() + full.size());
    for (const auto* sub : {&bmp, &full, &variation}) result.insert(result.end(), sub->begin(), sub->end());
    return result;
}

void check_uvs_and_bounds() {
    auto bytes = unicode_table();
    auto tables = glyphometry::fixtures::variable_tables(glyphometry::fixtures::VariableCase::standard);
    tables["maxp"][5] = 4;
    tables["cmap"] = bytes;
    const glyphometry::FontCoverage coverage(glyphometry::fixtures::variable_data::sfnt(tables));
    expect(coverage.glyph_id(65, 0xfe0f) == 1 && coverage.glyph_id(66, 0xfe0f) == 3 &&
           !coverage.glyph_id(65, 0xfe0e) && !coverage.glyph_id(67, 0xfe0f), "coverage selectors");
    const auto index = glyphometry::sfnt::index_cmap({bytes}, 4);
    expect(index.lookup(65)==1 && index.lookup(66)==2 && !index.lookup(67),"indexed scalars");
    expect(index.sequences.at({65,0xfe0f})==1 && index.sequences.at({66,0xfe0f})==3,"indexed selectors");
    auto map = glyphometry::sfnt::read_cmap({bytes}, 4);
    expect(map.size() == 4 && map.at({65}) == 1 && map.at({66}) == 2, "preferred cmap");
    expect(map.at({65,0xfe0f}) == 1 && map.at({66,0xfe0f}) == 3, "variation sequences");
    for (std::size_t n = 0; n < bytes.size(); ++n) {
        bool rejected = false;
        try { glyphometry::sfnt::read_cmap({std::span(bytes).first(n)}, 4); }
        catch (const std::exception&) { rejected = true; }
        expect(rejected, "truncated cmap accepted");
    }
    const auto reject = [](const Buffer &data, const char *message) {
        try {
            (void)glyphometry::sfnt::read_cmap({data}, 4);
        } catch (const std::runtime_error &) {
            return;
        }
        throw std::runtime_error(message);
    };
    const auto variation = bytes.size() - 38;
    auto bad = bytes;
    bad[variation + 11] = 0;
    reject(bad, "ordinary scalar accepted as variation selector");
    bad = bytes;
    bad[variation + 16] = 10;
    reject(bad, "default offset points inside selector array");
    bad = bytes;
    bad[variation + 35] = 65;
    bad.back() = 1;
    reject(bad, "default and non-default variation overlap");
    bad = bytes;
    bad[variation + 29] = 255;
    reject(bad, "excessive variation table count");
    bad = bytes;
    bad[27] = 4;
    reject(bad, "subtable overlaps cmap directory");
    bytes.back() = 4;
    bool rejected = false;
    try { glyphometry::sfnt::read_cmap({bytes}, 4); }
    catch (const std::runtime_error&) { rejected = true; }
    expect(rejected, "out-of-range glyph ID accepted");
}

Buffer last_resort_table(std::initializer_list<std::array<unsigned, 3>> groups) {
    Buffer bytes;
    put16(bytes, 0); put16(bytes, 1);
    put16(bytes, 0); put16(bytes, 4); put32(bytes, 12);
    put16(bytes, 13); put16(bytes, 0); put32(bytes, 16 + 12 * groups.size());
    put32(bytes, 0); put32(bytes, groups.size());
    for (const auto& [first, last, glyph] : groups) {
        put32(bytes, first); put32(bytes, last); put32(bytes, glyph);
    }
    return bytes;
}

void check_last_resort() {
    // LastResort.otf assigns distinct glyphs to high and low surrogates.
    // Restrict the outer groups here to keep the test inventory small.
    auto bytes = last_resort_table({{0xd7fe, 0xd7ff, 4}, {0xd800, 0xdbff, 5},
                                    {0xdc00, 0xdfff, 6}, {0xe000, 0xe001, 4},
                                    {0x10ffff, 0x10ffff, 4}});
    const auto all = last_resort_table({{0, 0x10ffff, 1}});
    auto tables = glyphometry::fixtures::variable_tables(glyphometry::fixtures::VariableCase::standard);
    tables["cmap"] = all;
    const auto pages = glyphometry::FontCoverage(glyphometry::fixtures::variable_data::sfnt(tables)).compile();
    expect(pages.lookup(0) == 1 && pages.lookup(0xd7ff) == 1 && pages.lookup(0xe000) == 1 &&
           pages.lookup(0x10ffff) == 1 && !pages.lookup(0xd800) && !pages.lookup(0xdfff) &&
           !pages.lookup(0x110000) && pages.storage_bytes() < 2300000, "last resort page index");
    const auto index = glyphometry::sfnt::index_cmap({all}, 7);
    expect(index.ranges.size()==2 && index.lookup(0)==1 && index.lookup(0x10ffff)==1 &&
           !index.lookup(0xd800) && !index.lookup(0xdfff) && !index.lookup(0x110000),"compact last resort");
    const auto map = glyphometry::sfnt::read_cmap({bytes}, 7);
    expect(map.size() == 5 && map.at({0xd7fe}) == 4 && map.at({0xd7ff}) == 4 &&
           map.at({0xe000}) == 4 && map.at({0xe001}) == 4 && map.at({0x10ffff}) == 4,
           "last-resort scalar inventory");

    bytes = last_resort_table({{0xd7ff, 0xe000, 3}});
    const auto spanning = glyphometry::sfnt::read_cmap({bytes}, 7);
    expect(spanning.size() == 2 && spanning.at({0xd7ff}) == 3 && spanning.at({0xe000}) == 3,
           "scalar endpoints of a format 13 group spanning the surrogate block");
}

void check_shared_glyph_array() {
    using glyphometry::fixtures::variable_data::words;
    Buffer cmap;
    words(cmap, {0, 1, 3, 1, 0, 12});
    words(cmap, {4, 48, 0, 6, 4, 1, 2});
    words(cmap, {0x101, 0xd800, 0xffff, 0});
    words(cmap, {0xfe, 0xd7fd, 0xffff});
    const auto deltas = cmap.size();
    words(cmap, {0, -1, 1});
    words(cmap, {6, 4, 0});
    // The second segment shares the first segment's array. Its delta
    // preserves holes and maps the last entry (a surrogate) to zero.
    words(cmap, {2, 0, 2, 1});
    const auto index = glyphometry::sfnt::index_cmap({cmap}, 3);
    const auto mappings = index.materialize();
    expect(mappings.size() == 5 && mappings.at({0xfe}) == 2 && mappings.at({0x100}) == 2 &&
           mappings.at({0x101}) == 1 && mappings.at({0xd7fd}) == 1 && mappings.at({0xd7ff}) == 1,
           "shared cmap array with different deltas");
    auto tables = glyphometry::fixtures::variable_tables(glyphometry::fixtures::VariableCase::standard);
    tables["cmap"] = cmap;
    const auto pages = glyphometry::FontCoverage(glyphometry::fixtures::variable_data::sfnt(tables)).compile();
    for (unsigned cp = 0; cp <= 0xffff; ++cp) {
        const auto it = mappings.find({cp});
        const auto expected = it == mappings.end() ? 0 : it->second;
        expect(index.lookup(cp).value_or(0) == expected && pages.lookup(cp) == expected, "indexed cmap pages");
    }
    expect(!index.lookup(0xff) && !index.lookup(0xd7fe) && !index.lookup(0xd800), "explicit missing glyph");

    const auto reject = [](const Buffer &data) {
        try {
            (void)glyphometry::sfnt::index_cmap({data}, 3);
        } catch (const std::runtime_error &) {
            return;
        }
        throw std::runtime_error("invalid indexed cmap accepted");
    };
    auto broken = cmap;
    broken[deltas + 2] = broken[deltas + 3] = 0;
    reject(broken);
    cmap.back() = 3;
    reject(cmap);
}

void check_lira(const char* path, unsigned expected_gid, int ymin, int ymax) {
    glyphometry::Font font(path);
    auto gid = font.mappings().at({0x20ba});
    expect(gid == expected_gid && font.names().at(gid) == "uni20BA", "glyph ID or stored name");
    auto outline = font.outline(gid);
    expect(outline.units_per_em == 2048 && outline.contours.size() == 1, "lira frame");
    auto lo = outline.contours[0][0][0].y;
    auto hi = lo;
    for (const auto& segment : outline.contours[0])
        for (const auto& pt : segment) { lo = std::min(lo, pt.y); hi = std::max(hi, pt.y); }
    expect(lo == ymin && hi == ymax, "lira vertical control bounds");
}
}

int main(int argc, char** argv) {
    try {
        if (argc != 3) throw std::runtime_error("Need both historical DejaVu Sans files");
        check_uvs_and_bounds();
        check_last_resort();
        check_shared_glyph_array();
        check_lira(argv[1], 2959, 5, 1498);
        check_lira(argv[2], 2960, 0, 1493);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
