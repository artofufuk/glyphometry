#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace glyphometry::fixtures {

enum class VariableCase {
    standard, implied, quadratic, coincident, attached, scaled, rotated, one_sided,
    no_axes, bad_axis_count, bad_offset, bad_point, bad_attachment, cycle
};

namespace variable_data {
using Bytes = std::vector<std::uint8_t>;
using Tables = std::map<std::string, Bytes>;

inline void put32(Bytes &b, std::size_t position, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
        b.at(position + i) = static_cast<std::uint8_t>(value >> (24 - 8 * i));
}

inline void words(Bytes &b, std::initializer_list<int> values) {
    for (const int v : values) {
        b.push_back(static_cast<std::uint8_t>(static_cast<unsigned>(v) >> 8));
        b.push_back(static_cast<std::uint8_t>(v));
    }
}

inline std::uint32_t checksum(const Bytes &b) {
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < b.size(); ++i)
        sum += std::uint32_t(b[i]) << (24 - 8 * (i % 4));
    return sum;
}

inline Bytes sfnt(const Tables &tables) {
    const int count = static_cast<int>(tables.size());
    int power = 1, exponent = 0;
    while (power * 2 <= count) {
        power *= 2;
        ++exponent;
    }
    Bytes out;
    words(out, {1, 0, count, 16 * power, exponent, 16 * (count - power)});
    std::size_t record = out.size(), head = 0;
    out.resize(record + 16 * tables.size());
    for (const auto &[tag, data] : tables) {
        for (std::size_t j = 0; j < 4; ++j)
            out.at(record + j) = static_cast<std::uint8_t>(tag.at(j));
        put32(out, record + 4, checksum(data));
        put32(out, record + 8, static_cast<std::uint32_t>(out.size()));
        put32(out, record + 12, static_cast<std::uint32_t>(data.size()));
        if (tag == "head")
            head = out.size();
        out.insert(out.end(), data.begin(), data.end());
        while (out.size() % 4)
            out.push_back(0);
        record += 16;
    }
    put32(out, head + 8, 0xb1b0afba - checksum(out));
    return out;
}

inline Bytes names() {
    const std::map<int, std::string_view> entries{
        {1, "Stem Test"}, {2, "Regular"}, {3, "Stem Test 1.0"}, {4, "Stem Test Regular"},
        {5, "Version 1.0"}, {6, "StemTest-Regular"}, {16, "Stem Test"}, {17, "Regular"},
        {256, "Weight"}, {257, "Width"}, {258, "ExtraBold"}, {259, "Normal"}};
    const int count = static_cast<int>(entries.size());
    Bytes out, text;
    words(out, {0, count, 6 + 12 * count});
    for (const auto &[id, name] : entries) {
        words(out, {3, 1, 0x409, id, static_cast<int>(2 * name.size()), static_cast<int>(text.size())});
        for (const char c : name)
            words(text, {c});
    }
    out.insert(out.end(), text.begin(), text.end());
    return out;
}

inline bool point_attachment(VariableCase variant) {
    return variant == VariableCase::attached || variant == VariableCase::bad_attachment;
}

inline Bytes variations(VariableCase variant) {
    // GID 1. The first two tuples share indices 0, 3 and 6 (right phantom).
    // Untouched point 2 gets half the horizontal displacement via IUP.
    Bytes stem;
    const int weight_end = variant == VariableCase::one_sided ? 8192 : 16384;
    words(stem, {0x8004, 40, 5, 0x8000, 16384, 0, 5, 0,
                 10, 0xe000, 8192, 8192, 0, 0, weight_end, 16384,
                 8, 0xa000, -16384, 0});
    stem.insert(stem.end(), {
        3, 2, 0, 3, 3,                     // shared points
        2, 0, 100, 100, 0x82,              // positive weight
        2, 0, 40, 40, 0x82,                // positive width
        3, 2, 1, 1, 1, 0x82, 2, 0, 60, 0, // mixed tent on the three top points
        2, 1, 5, 1, 1, 244, 244, 0x81,     // negative weight shifts both horizontal phantoms by -12
        0});
    if (variant == VariableCase::bad_point)
        stem.at(44) = 6; // index 9 lies beyond the four phantoms

    // GID 2. Shift the second child and the horizontal phantoms at maximum width.
    Bytes pair;
    if (point_attachment(variant)) {
        words(pair, {1, 8, 8, 0x2000});
        pair.insert(pair.end(), {2, 1, 2, 1, 1, 248, 120, 0x81}); // only horizontal phantoms
    } else {
        words(pair, {1, 8, 13, 0x2000});
        pair.insert(pair.end(), {3, 2, 1, 1, 1, 2, 80, 248, 120, 2, 20, 0, 0, 0});
    }

    // Short offsets count pairs of bytes. Both glyphs share the width peak.
    Bytes out;
    const int end = static_cast<int>((stem.size() + pair.size()) / 2);
    words(out, {1, 0, variant == VariableCase::bad_axis_count ? 1 : 2, 1, 0, 28,
                3, 0, 0, 32, 0, 0, static_cast<int>(stem.size() / 2),
                variant == VariableCase::bad_offset ? end + 1 : end, 0, 16384});
    out.insert(out.end(), stem.begin(), stem.end());
    out.insert(out.end(), pair.begin(), pair.end());
    return out;
}
} // namespace variable_data

// U+0049 is a stem. U+2161 uses two instances of that stem. Every
// positive corner has a flat top, but the intermediate peak adds 60 units.
inline variable_data::Tables variable_tables(VariableCase variant) {
    using namespace variable_data;
    Tables t;
    const bool attached = point_attachment(variant);
    const int xmax = attached ? 440 : (variant == VariableCase::scaled ? 370 : 740);
    words(t["head"], {1, 0, 1, 0, 0, 0, 0x5f0f, 0x3cf5, 3, 1000,
                      0, 0, 0, 0, 0, 0, 0, 0, 40, 0, xmax, 500, 0, 8, 2, 1, 0});
    words(t["hhea"], {1, 0, 800, -200, 0, 1000, 40, 160, xmax, 1, 0, 0, 0, 0, 0, 0, 0, 3});
    words(t["hmtx"], {400, 0, 400, 40, 1000, 40});
    words(t["maxp"], {1, 0, 3, 5, 1, 10, 2, 2, 0, 0, 0, 0, 0, 0, 2, 1});
    words(t["post"], {3, 0, 0, 0, -80, 40});
    t["post"].resize(32);
    auto &os = t["OS/2"];
    words(os, {4, 600, 400, 5});
    os.resize(58);
    put32(os, 42, 1); // Basic Latin
    put32(os, 46, 16); // Number Forms
    words(os, {0x4e4f, 0x4e45, 0x40, 0x49, 0x2161, 800, -200, 0, 800, 200,
               0, 0, 0, 0, 0, 500, 0, 0x20, 1});
    t["name"] = names();
    words(t["cmap"], {0, 1, 3, 1, 0, 12, 4, 40, 0, 6, 4, 1, 2, 0x49, 0x2161, 0xffff,
                      0, 0x49, 0x2161, 0xffff, 1 - 0x49, 2 - 0x2161, 1, 0, 0, 0});

    auto &glyf = t["glyf"];
    words(glyf, {1, 40, 0, 240, 500, 4, 0});
    if (variant == VariableCase::quadratic)
        glyf.insert(glyf.end(), {1, 1, 0, 1, 1});
    else if (variant == VariableCase::implied || attached)
        glyf.insert(glyf.end(), {1, 0, 0, 1, 1});
    else
        glyf.insert(glyf.end(), {9, 4}); // five on-curve points, signed 16-bit deltas
    const int step = variant == VariableCase::coincident ? 0 : 100;
    words(glyf, {40, 0, step, 200 - step, 0, 0, 500, 0, 0, -500});
    if (glyf.size() % 2)
        glyf.push_back(0);
    words(t["loca"], {0, 0, 0, 0, 0, static_cast<int>(glyf.size())});
    words(glyf, {-1, 40, 0, xmax, 500, 0x23, 1, 0, 0});
    if (attached)
        words(glyf, {1, 1, variant == VariableCase::bad_attachment ? 5 : 4, 0});
    else if (variant == VariableCase::rotated)
        words(glyf, {0x83, 1, 740, 0, 0, 16384, -16384, 0}); // (740 - y, x)
    else if (variant == VariableCase::scaled)
        words(glyf, {0x080b, 1, 500, 0, 8192}); // scale both the offset and child by 1/2
    else
        words(glyf, {3, variant == VariableCase::cycle ? 2 : 1, 500, 0});
    words(t["loca"], {0, static_cast<int>(glyf.size())});

    constexpr int wg = 0x7767, ht = 0x6874, wd = 0x7764, th = 0x7468;
    words(t["fvar"], {1, 0, 16, 2, 2, 20, 2, 12,
                      wg, ht, 100, 0, 400, 0, 1000, 0, 0, 256,
                      wd, th, 75, 0, 100, 0, 125, 0, 0, 257,
                      2, 0, 400, 0, 100, 0, 258, 0, 800, 0, 100, 0});
    words(t["avar"], {1, 0, 0, 2, 4, -16384, -16384, 0, 0, 8192, 4096, 16384, 16384,
                      3, -16384, -16384, 0, 0, 16384, 16384});
    words(t["STAT"], {1, 1, 8, 2, 0, 20, 3, 0, 36, 2, wg, ht, 256, 0, wd, th, 257, 1,
                      6, 18, 30, 1, 0, 2, 2, 400, 0, 1, 0, 0, 258, 800, 0, 1, 1, 2, 259, 100, 0});
    if (variant == VariableCase::no_axes) {
        t["fvar"].clear();
        words(t["fvar"], {1, 0, 16, 2, 0, 20, 0, 4});
    }
    t["gvar"] = variations(variant);
    return t;
}

inline std::vector<std::uint8_t> variable_font(VariableCase variant = VariableCase::standard) {
    return variable_data::sfnt(variable_tables(variant));
}

} // namespace glyphometry::fixtures
