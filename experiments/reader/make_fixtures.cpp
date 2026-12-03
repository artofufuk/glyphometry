// Original synthetic fonts and generator. See the project MIT license.
#include <algorithm>
#include <array>
#include <bit>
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
using Tables = std::map<std::string, Bytes>;
using Box = std::array<int, 4>;

void put(Bytes& b, std::size_t pos, unsigned width, std::uint32_t n) {
    while (width) {
        b.at(pos + --width) = static_cast<std::uint8_t>(n);
        n >>= 8;
    }
}
void number(Bytes& b, unsigned width, std::uint32_t n) {
    const auto pos = b.size();
    b.resize(pos + width);
    put(b, pos, width, n);
}
void append(Bytes& dst, const Bytes& src) { dst.insert(dst.end(), src.begin(), src.end()); }
std::uint32_t sum(const Bytes& b) {
    std::uint32_t total = 0;
    for (std::size_t i = 0; i < b.size(); ++i)
        total += std::uint32_t(b[i]) << (24 - 8 * (i % 4));
    return total;
}
Bytes sfnt(Tables tables, bool cff) {
    const unsigned count = static_cast<unsigned>(tables.size()), power = std::bit_floor(count);
    Bytes bytes(12 + count * 16);
    put(bytes, 0, 4, cff ? 0x4f54544f : 0x10000);
    put(bytes, 4, 2, count);
    put(bytes, 6, 2, 16 * power);
    put(bytes, 8, 2, std::countr_zero(power));
    put(bytes, 10, 2, 16 * (count-power));
    std::size_t record = 12, head = 0;
    for (const auto& [tag, data] : tables) {
        std::copy(tag.begin(), tag.end(), bytes.begin() + record);
        put(bytes, record+4, 4, sum(data));
        put(bytes, record+8, 4, static_cast<unsigned>(bytes.size()));
        put(bytes, record+12, 4, static_cast<unsigned>(data.size()));
        if (tag == "head") head = bytes.size();
        append(bytes, data);
        while (bytes.size() % 4) bytes.push_back(0);
        record += 16;
    }
    put(bytes, head+8, 4, 0xb1b0afba - sum(bytes));
    return bytes;
}
void common(Tables& t, const std::vector<int>& lsbs, bool cff) {
    auto& head = t["head"]; head.resize(54);
    put(head, 0, 4, 0x10000); put(head, 4, 4, 0x10000); put(head, 12, 4, 0x5f0f3cf5);
    put(head, 18, 2, 1000); put(head, 36, 2, -100); put(head, 40, 2, 300);
    put(head, 42, 2, 300); put(head, 46, 2, 8); put(head, 48, 2, 2); put(head, 50, 2, cff ? 0 : 1);
    auto& hhea = t["hhea"]; hhea.resize(36);
    put(hhea, 0, 4, 0x10000); put(hhea, 4, 2, 800); put(hhea, 6, 2, -200);
    put(hhea, 10, 2, 500); put(hhea, 18, 2, 1); put(hhea, 34, 2, static_cast<unsigned>(lsbs.size()));
    for (int value : lsbs) { number(t["hmtx"], 2, 500); number(t["hmtx"], 2, value); }
    auto& maxp = t["maxp"]; maxp.resize(cff ? 6 : 32);
    put(maxp, 0, 4, cff ? 0x5000 : 0x10000); put(maxp, 4, 2, static_cast<unsigned>(lsbs.size()));
    if (!cff) {
        put(maxp, 6, 2, 8); put(maxp, 8, 2, 2); put(maxp, 10, 2, 12);
        put(maxp, 12, 2, 4); put(maxp, 14, 2, 1); put(maxp, 28, 2, 4); put(maxp, 30, 2, 3);
    }
    auto& name = t["name"];
    const std::string family = cff ? "ReaderCubic" : "ReaderQuadratic";
    for (unsigned value : {0u,1u,18u,3u,1u,0x409u,1u,static_cast<unsigned>(family.size()*2),0u})
        number(name, 2, value);
    for (char letter : family) number(name, 2, letter);
    t["post"].resize(32); put(t["post"], 0, 4, 0x30000);
    auto& cmap = t["cmap"];
    for (unsigned value : {0,1,3,1}) number(cmap, 2, value);
    number(cmap, 4, 12);
    // One BMP segment at U+0041 followed by the required sentinel.
    for (unsigned value : {4,32,0,4,4,1,0,65,65535,0,65,65535,65472,1,0,0})
        number(cmap, 2, value);
}
struct Vertex { int x, y; bool on = true; };
Bytes header(int n, Box bounds) {
    Bytes b;
    number(b, 2, n);
    for (auto coord : bounds) number(b, 2, coord);
    return b;
}
Bytes simple(Box bounds, std::vector<Vertex> points) {
    auto b = header(1, bounds);
    number(b, 2, static_cast<unsigned>(points.size()-1));
    number(b, 2, 0);
    for (auto p : points) b.push_back(p.on ? 1 : 0);
    for (auto axis : {&Vertex::x, &Vertex::y}) {
        int last = 0;
        for (auto p : points) { number(b, 2, p.*axis-last); last = p.*axis; }
    }
    return b;
}
Bytes component(int gid, int dx, int dy, unsigned flags = 0, std::vector<int> matrix = {}) {
    Bytes b;
    for (auto value : {int(flags | 3), gid, dx, dy}) number(b, 2, value);
    for (auto value : matrix) number(b, 2, value);
    return b;
}
Bytes composite(Box bounds, const Bytes& components) {
    auto b = header(-1, bounds);
    append(b, components);
    return b;
}
Bytes quadratic_font() {
    Tables t;
    common(t, {0,3,25,61,25,25,4,0,25,10,10,25,0,25,25}, false);
    auto add = [&](const Bytes& glyph) {
        number(t["loca"], 4, static_cast<unsigned>(t["glyf"].size()));
        append(t["glyf"], glyph);
        if (t["glyf"].size() % 2) t["glyf"].push_back(0);
    };
    const Box translated{110,50,130,70};
    add({});
    add(simple({10,0,30,20}, {{10,0},{30,0},{30,20}}));
    add(composite(translated, component(1,100,50)));
    add(composite({70,50,90,70}, component(2,200,0,0x1040,{-16384,16384})));
    add(simple(translated, {{110,50},{130,50},{130,70}}));
    add(composite(translated, component(1,100,50,0x200)));
    add(simple({4,0,30,25}, {{4,2},{10,20,false},{15,25,false},{30,0}}));
    add(composite({10,5,30,35}, component(1,0,0,0x1080,{16384,8192,0,16384})));
    add(composite({55,25,65,35}, component(1,100,50,0x808,{8192})));
    // Second component uses point 1 of the parent and point 0 of the child.
    auto attached = component(1,0,0,0x20);
    for (auto word : {1,1,1,0}) number(attached, 2, word);
    add(composite({10,0,50,20}, attached));
    add(composite({10,0,30,20}, component(1,0,0,0x200)));
    add(composite(translated, component(10,100,50,0x200)));
    add(composite({-20,10,0,30}, component(1,0,0,0x1280,{0,16384,-16384,0})));
    add(composite({105,50,115,60}, component(1,100,50,0x1208,{8192})));
    auto siblings = component(1,100,50,0x220);
    append(siblings, component(6,200,20));
    add(composite({110,20,230,70}, siblings));
    number(t["loca"], 4, static_cast<unsigned>(t["glyf"].size()));
    return sfnt(std::move(t), false);
}
Bytes index(const Bytes& item) {
    if (item.size() > 254) throw std::logic_error("CFF INDEX size");
    Bytes b{0,1,1,1,static_cast<std::uint8_t>(item.size()+1)};
    append(b,item);
    return b;
}
Bytes cubic_font() {
    Tables t;
    common(t, {0,10}, true);
    // This Type 2 program moves to (10,15), draws a line, then a cubic,
    // then endchar closes to the moveto. All coordinates are integral.
    Bytes program{149,154,21,159,139,5,142,143,144,145,146,139,8,14};
    Bytes glyphs{0,2,1,1,2,static_cast<std::uint8_t>(program.size()+2),14};
    append(glyphs, program);
    Bytes cff{1,0,4,4};
    const std::string face = "ReaderCubic";
    append(cff, index(Bytes(face.begin(), face.end())));
    auto dict = [](unsigned charstrings, unsigned priv) {
        Bytes b{29}; number(b,4,charstrings); b.push_back(17);
        b.push_back(139); b.push_back(29); number(b,4,priv); b.push_back(18);
        return index(b);
    };
    const unsigned chars = static_cast<unsigned>(cff.size()+dict(0,0).size()+4);
    append(cff, dict(chars, chars+static_cast<unsigned>(glyphs.size())));
    append(cff, {0,0,0,0}); // Empty String and Global Subr INDEXes.
    append(cff, glyphs);
    t["CFF "] = std::move(cff);
    return sfnt(std::move(t), true);
}
void write(const std::filesystem::path& path, const Bytes& b) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    out.close(); if (!out) throw std::runtime_error("Could not write fixture");
}
}
int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::runtime_error("Usage: reader_fixtures OUTPUT_DIRECTORY");
        const std::filesystem::path dir(argv[1]);
        std::filesystem::create_directories(dir);
        write(dir/"coordinate-cases.ttf", quadratic_font());
        write(dir/"cubic-cases.otf", cubic_font());
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
