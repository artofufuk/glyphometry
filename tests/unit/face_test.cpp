#include "../fixtures/variable_font.hpp"
#include <glyphometry/variable.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace fixtures::variable_data;

void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}

template <class Error = std::runtime_error, class F> void rejects(F run) {
    try {
        run();
    } catch (const Error &) {
        return;
    }
    throw std::runtime_error("expected rejection");
}

std::uint32_t word(const Bytes &data, std::size_t pos) {
    return (std::uint32_t(data.at(pos)) << 24) | (std::uint32_t(data.at(pos + 1)) << 16) |
           (std::uint32_t(data.at(pos + 2)) << 8) | data.at(pos + 3);
}

// The two directories share every table except the second hmtx.
Bytes collection(unsigned version) {
    const auto font = fixtures::variable_font();
    const auto length = 12 + 16 * (word(font, 4) >> 16);
    const unsigned first = version == 1 ? 20 : 32;
    const auto second = first + length;
    Bytes result(first);
    put32(result, 0, 0x74746366);
    put32(result, 4, version << 16);
    put32(result, 8, 2);
    put32(result, 12, first);
    put32(result, 16, second);
    result.insert(result.end(), font.begin(), font.begin() + length);
    result.insert(result.end(), font.begin(), font.end());
    for (unsigned i = 12; i < length; i += 16) {
        const auto start = second + word(font, i + 8);
        put32(result, first + i + 8, start);
        put32(result, second + i + 8, start);
        if (word(font, i) == 0x686d7478) {
            const auto pos = result.size();
            put32(result, second + i + 8, static_cast<std::uint32_t>(pos));
            result.insert(result.end(), font.begin() + word(font, i + 8),
                          font.begin() + word(font, i + 8) + word(font, i + 12));
            result.at(pos) = 0x12;
            result.at(pos + 1) = 0x34;
        }
    }
    return result;
}

void shared_tables() {
    for (auto version : {1u, 2u}) {
        const auto bytes = collection(version);
        const auto first = FontFace::borrow(bytes);
        const auto next = first.select(1);
        check(first.face_count() == 2 && next.face_index() == 1 && first.face_index() == 0, "face indices");
        check(first.table("head")->data() == next.table("head")->data(), "shared table");
        check(!next.table("CFF2") && next.table("glyf").has_value(), "optional table");
        check(first.default_advance(0) != next.default_advance(0) && next.default_advance(0) == 0x1234, "metrics");
        check(next.glyph_count() == 3 && next.units_per_em() == 1000, "inventory");
        check(first.standalone() == fixtures::variable_font(), "original standalone file");
        const auto extracted = next.standalone();
        check(checksum(extracted) == 0xb1b0afba, "whole file checksum");
        for (unsigned i = 0; i < (word(extracted, 4) >> 16); ++i) {
            const auto pos = 12 + i * 16;
            const auto off = word(extracted, pos + 8), length = word(extracted, pos + 12);
            check(off % 4 == 0 && off <= extracted.size() && length <= extracted.size() - off, "table range");
            Bytes table(extracted.begin() + off, extracted.begin() + off + length);
            if (word(extracted, pos) == 0x68656164)
                put32(table, 8, 0);
            check(word(extracted, pos + 4) == checksum(table), "table checksum");
        }
        const auto font = next.font();
        check(font.default_advance(0) == 0x1234 && first.font().sha256() != font.sha256(), "face identity");
        check(VariableFont(font).fixed_glyph(1).point_count() == 5, "variable subset");
        check(next.coverage().glyph_id(0x49) == 1, "coverage");
        rejects<std::out_of_range>([&] { (void)first.select(2); });
        rejects<std::out_of_range>([&] { (void)first.default_advance(3); });
    }
}

void malformed() {
    const auto valid = collection(2);
    for (unsigned n = 0; n < 44; ++n)
        rejects([&] { (void)FontFace::borrow(std::span(valid).first(n)); });
    for (auto [offset, value] : std::array<std::pair<unsigned, unsigned>, 8>{{
             {4, 0x20001}, {8, 0}, {8, 0xffffffff}, {12, 20}, {12, 33}, {12, 0xfffffffc}, {20, 1}, {28, 128}}}) {
        auto data = valid;
        put32(data, offset, value);
        rejects([&] { (void)FontFace::borrow(data); });
    }
    auto bad = valid;
    put32(bad, 16, 0xfffffffc);
    const auto first = FontFace::borrow(bad);
    rejects([&] { (void)first.select(1); });
    auto tables = fixtures::variable_tables(fixtures::VariableCase::standard);
    for (unsigned i = 0; i < 40; ++i)
        tables[std::to_string(1000 + i)] = {1, 2};
    auto large = fixtures::variable_data::sfnt(tables);
    check(FontFace::borrow(large).table("1039")->size() == 2, "large directory");
    std::swap_ranges(large.begin() + 12, large.begin() + 28, large.begin() + 28);
    check(FontFace::borrow(large).table("1000")->size() == 2, "unordered directory");
    put32(large, 28, word(large, 12));
    rejects([&] { (void)FontFace::borrow(large); });
}

void lifetime() {
    auto bytes = fixtures::variable_font();
    auto view = FontFace::borrow(bytes);
    check(view.standalone() == bytes, "single font");
    rejects<std::out_of_range>([&] { (void)view.select(1); });
    const auto map = view.coverage().compile();
    const auto font = view.font();
    std::fill(bytes.begin(), bytes.end(), 0);
    const std::array<char32_t, 7> text{0x49, 0x2161, 0xd800, 0x10ffff, 0x110000, 0xffffffff, 1};
    std::array<GlyphId, 7> result{};
    map.lookup(text, result);
    check(result == std::array<GlyphId, 7>{1, 2, 0, 0, 0, 0, 0}, "nominal lookup");
    check(font.compile_map().lookup(0x49) == 1 && map.storage_bytes() > 0, "owned map");
    rejects<std::invalid_argument>([&] { map.lookup(text, std::span(result).first(1)); });
    auto tables = fixtures::variable_tables(fixtures::VariableCase::standard);
    tables.erase("cmap");
    const auto empty = FontCoverage(fixtures::variable_data::sfnt(tables)).compile();
    check(!empty.storage_bytes() && !empty.lookup(0), "absent cmap");
}
} // namespace

int main() try {
    shared_tables();
    malformed();
    lifetime();
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
