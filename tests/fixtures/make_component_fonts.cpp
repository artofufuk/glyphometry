// Original polygon lettering, deliberately small enough for hand measurements.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Bytes = std::vector<std::uint8_t>;
void put(Bytes &b, std::size_t offset, unsigned n, std::uint32_t v) {
    while (n) {
        b.at(offset + --n) = static_cast<std::uint8_t>(v);
        v >>= 8;
    }
}
void append(Bytes &b, unsigned n, std::uint32_t v) {
    auto start = b.size();
    b.resize(start + n);
    put(b, start, n, v);
}
void words(Bytes &b, std::initializer_list<int> values) {
    for (int v : values)
        append(b, 2, static_cast<unsigned>(v));
}
struct P {
    int x, y;
};
using Path = std::vector<P>;
Bytes simple(const std::vector<Path> &paths) {
    P lo = paths.front().front(), hi = lo;
    for (const auto &path : paths)
        for (auto p : path) {
            lo.x = std::min(lo.x, p.x);
            lo.y = std::min(lo.y, p.y);
            hi.x = std::max(hi.x, p.x);
            hi.y = std::max(hi.y, p.y);
        }
    Bytes out;
    words(out, {static_cast<int>(paths.size()), lo.x, lo.y, hi.x, hi.y});
    unsigned count = 0;
    for (const auto &path : paths) {
        count += path.size();
        append(out, 2, count - 1);
    }
    append(out, 2, 0);
    out.insert(out.end(), count, 1);
    for (unsigned axis = 0; axis < 2; ++axis) {
        int prev = 0;
        for (const auto &path : paths)
            for (auto p : path) {
                int v = axis ? p.y : p.x;
                append(out, 2, v - prev);
                prev = v;
            }
    }
    return out;
}
Bytes two_children(P lo, P hi, int a, P da, int b, P db, int second_scale = 16384) {
    Bytes out;
    words(out, {-1, lo.x, lo.y, hi.x, hi.y, 0x23, a, da.x, da.y, second_scale == 16384 ? 0x03 : 0x0b, b, db.x,
                db.y});
    if (second_scale != 16384)
        append(out, 2, second_scale);
    return out;
}
std::uint32_t checksum(const Bytes &b) {
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < b.size(); ++i)
        sum += std::uint32_t(b[i]) << (24 - (i % 4) * 8);
    return sum;
}
enum class Variant { before, after, shape, scale };
Bytes make(Variant variant) {
    const bool candidate = variant == Variant::after;
    const bool reshape = variant == Variant::shape;
    const bool scale = variant == Variant::scale;
    std::map<std::string, Bytes> t;
    auto &head = t["head"];
    head.resize(54);
    put(head, 0, 4, 0x10000);
    put(head, 4, 4, 0x10000);
    put(head, 12, 4, 0x5f0f3cf5);
    put(head, 16, 2, 3);
    put(head, 18, 2, 1000);
    put(head, 38, 2, 0xffce);
    put(head, 40, 2, 400);
    put(head, 42, 2, 650);
    put(head, 46, 2, 8);
    put(head, 48, 2, 2);
    put(head, 50, 2, 1);
    const Path outside{{0, 0}, {0, 500}, {400, 500}, {400, 0}};
    const Path counter{{80, 80}, {320, 80}, {320, 420}, {80, 420}};
    const Path dot{{0, 0}, {0, 40}, {40, 40}, {40, 0}};
    int y = candidate ? 610 : 580, x = candidate ? 280 : 260;
    const Path fused{{0, 0},    {0, 300}, {150, 300}, {150, 260}, {50, 260}, {50, 40},
                     {150, 40}, {150, 0}, {90, 0},    {90, -50},  {60, -50}, {60, 0}};
    Path diamond{{0, 20}, {20, 40}, {40, 20}, {20, 0}};
    std::vector<Bytes> glyphs{{},
                              simple({outside, counter}),
                              simple({dot}),
                              simple({reshape ? diamond : dot}),
                              two_children({0, 0}, {x - 80 + (scale ? 60 : 40), scale ? 60 : 40}, 2, {0, 0},
                                           candidate || reshape ? 3 : 2, {x - 80, 0}, scale ? 24576 : 16384),
                              two_children({0, 0}, {400, y + (scale ? 60 : 40)}, 1, {0, 0}, 4, {80, y}),
                              simple({fused})};
    for (const auto &glyph : glyphs) {
        append(t["loca"], 4, t["glyf"].size());
        t["glyf"].insert(t["glyf"].end(), glyph.begin(), glyph.end());
        if (t["glyf"].size() % 2)
            t["glyf"].push_back(0);
    }
    append(t["loca"], 4, t["glyf"].size());
    words(t["maxp"], {1, 0, 7, 12, 2, 16, 4, 2, 0, 0, 0, 0, 0, 0, 0, 2, 2});
    auto &hhea = t["hhea"];
    hhea.resize(36);
    put(hhea, 0, 4, 0x10000);
    put(hhea, 4, 2, 800);
    put(hhea, 6, 2, 0xff38);
    put(hhea, 10, 2, 500);
    put(hhea, 16, 2, 400);
    put(hhea, 18, 2, 1);
    put(hhea, 34, 2, 7);
    for (auto &glyph : glyphs) {
        (void)glyph;
        words(t["hmtx"], {500, 0});
    }
    auto &cmap = t["cmap"];
    words(cmap, {0, 1, 3, 10});
    append(cmap, 4, 12);
    words(cmap, {12, 0});
    append(cmap, 4, 52);
    append(cmap, 4, 0);
    append(cmap, 4, 3);
    for (auto [cp, gid] : std::map<unsigned, unsigned>{{0x4f, 1}, {0xd6, 5}, {0xe7, 6}}) {
        append(cmap, 4, cp);
        append(cmap, 4, cp);
        append(cmap, 4, gid);
    }
    t["post"].resize(32);
    put(t["post"], 0, 4, 0x30000);
    auto &os = t["OS/2"];
    os.resize(78);
    put(os, 2, 2, 500);
    put(os, 4, 2, 400);
    put(os, 6, 2, 5);
    put(os, 62, 2, 64);
    put(os, 64, 2, 0x4f);
    put(os, 66, 2, 0xe7);
    put(os, 68, 2, 800);
    put(os, 70, 2, 0xff38);
    put(os, 74, 2, 800);
    put(os, 76, 2, 200);
    auto &name = t["name"];
    std::map<unsigned, std::string> ns{
        {1, "Glyphometry Polygon Test"},         {2, "Regular"},     {3, "Glyphometry Polygon Test 1"},
        {4, "Glyphometry Polygon Test Regular"}, {5, "Version 1.0"}, {6, "GlyphometryPolygonTest-Regular"}};
    words(name, {0, static_cast<int>(ns.size()), static_cast<int>(6 + ns.size() * 12)});
    Bytes strings;
    for (const auto &[id, value] : ns) {
        words(name, {3, 1, 0x409, static_cast<int>(id), static_cast<int>(2 * value.size()),
                     static_cast<int>(strings.size())});
        for (unsigned char c : value)
            append(strings, 2, c);
    }
    name.insert(name.end(), strings.begin(), strings.end());
    Bytes font;
    append(font, 4, 0x10000);
    const unsigned n = t.size();
    unsigned power = 1, exp = 0;
    while (power * 2 <= n) {
        power *= 2;
        ++exp;
    }
    words(font, {static_cast<int>(n), static_cast<int>(16 * power), static_cast<int>(exp),
                 static_cast<int>(16 * (n - power))});
    font.resize(12 + 16 * n);
    std::size_t rec = 12, head_off = 0;
    for (const auto &[tag, data] : t) {
        std::copy(tag.begin(), tag.end(), font.begin() + rec);
        put(font, rec + 4, 4, checksum(data));
        put(font, rec + 8, 4, font.size());
        put(font, rec + 12, 4, data.size());
        if (tag == "head")
            head_off = font.size();
        rec += 16;
        font.insert(font.end(), data.begin(), data.end());
        while (font.size() % 4)
            font.push_back(0);
    }
    put(font, head_off + 8, 4, 0xb1b0afbA - checksum(font));
    return font;
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc != 2)
            throw std::invalid_argument("usage: make_component_fonts NEW_DIRECTORY");
        std::filesystem::path dir = argv[1];
        std::filesystem::create_directories(dir);
        const std::map<Variant, std::string> names{{Variant::before, "before.ttf"},
                                                   {Variant::after, "after.ttf"},
                                                   {Variant::shape, "shape.ttf"},
                                                   {Variant::scale, "scale.ttf"}};
        for (const auto &[variant, name] : names) {
            auto file = dir / name;
            if (std::filesystem::exists(file))
                throw std::runtime_error("Output already exists");
            auto data = make(variant);
            std::ofstream out(file, std::ios::binary);
            if (!out.write(reinterpret_cast<const char *>(data.data()), data.size()))
                throw std::runtime_error("Fixture write failed");
        }
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
