// WOFF2: a real font against its TrueType original, files built here with
// plain tables, a collection, a hand-made glyf and hmtx transform with
// every point encoding, and damaged files that must be rejected cleanly.
#include <glyphometry/font.hpp>
#include <glyphometry/geometry.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace glyphometry;
using Bytes = std::vector<std::uint8_t>;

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

Bytes read(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    check(bool(in), "cannot open " + path.string());
    return Bytes((std::istreambuf_iterator<char>(in)), {});
}

std::uint32_t tag(const std::string &s) {
    return (std::uint32_t(std::uint8_t(s[0])) << 24) | (std::uint32_t(std::uint8_t(s[1])) << 16) |
           (std::uint32_t(std::uint8_t(s[2])) << 8) | std::uint8_t(s[3]);
}
void put16(Bytes &out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v));
}
void put32(Bytes &out, std::uint32_t v) {
    put16(out, v >> 16);
    put16(out, v);
}
void set32(Bytes &out, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.at(at + i) = static_cast<std::uint8_t>(v >> (24 - 8 * i));
}
std::uint16_t get16(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::uint16_t>((b[at] << 8) | b[at + 1]);
}
std::uint32_t get32(std::span<const std::uint8_t> b, std::size_t at) {
    return (std::uint32_t(get16(b, at)) << 16) | get16(b, at + 2);
}
void base128(Bytes &out, std::uint32_t v) {
    Bytes digits{static_cast<std::uint8_t>(v & 0x7f)};
    while (v >>= 7) digits.push_back(static_cast<std::uint8_t>(0x80 | (v & 0x7f)));
    out.insert(out.end(), digits.rbegin(), digits.rend());
}
void uint255(Bytes &out, unsigned v) {
    if (v < 253) {
        out.push_back(static_cast<std::uint8_t>(v));
    } else {
        out.push_back(253);
        put16(out, v);
    }
}

// The tables of an sfnt, by tag.
std::map<std::string, Bytes> tables_of(std::span<const std::uint8_t> font, std::size_t directory = 0) {
    std::map<std::string, Bytes> out;
    const unsigned count = get16(font, directory + 4);
    for (unsigned i = 0; i < count; ++i) {
        const auto record = directory + 12 + 16 * i;
        const std::string name(reinterpret_cast<const char *>(font.data() + record), 4);
        const auto offset = get32(font, record + 8), length = get32(font, record + 12);
        out[name] = Bytes(font.begin() + offset, font.begin() + offset + length);
    }
    return out;
}

// A Brotli stream that stores its data in uncompressed meta-blocks.
Bytes stored_brotli(const Bytes &data) {
    Bytes out;
    unsigned used = 0;
    const auto put = [&](std::uint32_t v, unsigned n) {
        for (unsigned i = 0; i < n; ++i, ++used) {
            if (used % 8 == 0) out.push_back(0);
            if ((v >> i) & 1) out.back() |= static_cast<std::uint8_t>(1u << (used % 8));
        }
    };
    put(0, 1); // WBITS 16
    for (std::size_t at = 0; at < data.size(); at += 65536) {
        const auto n = std::min<std::size_t>(65536, data.size() - at);
        put(0, 1); // ISLAST
        put(0, 2); // four length nibbles
        put(static_cast<std::uint32_t>(n - 1), 16);
        put(1, 1); // ISUNCOMPRESSED
        used = static_cast<unsigned>(out.size() * 8);
        out.insert(out.end(), data.begin() + static_cast<std::ptrdiff_t>(at),
                   data.begin() + static_cast<std::ptrdiff_t>(at + n));
        used = static_cast<unsigned>(out.size() * 8);
    }
    put(1, 1); // ISLAST
    put(1, 1); // ISLASTEMPTY
    return out;
}

struct Entry {
    std::string tag;
    Bytes data;               // as stored in the stream
    std::uint32_t orig = 0;   // origLength; defaults to the data size
    bool transformed = false; // glyf, loca or hmtx transform
};

// A WOFF2 file; `collection` is the collection directory, if any.
Bytes woff2(std::uint32_t flavor, const std::vector<Entry> &entries, const Bytes &collection = {}) {
    static const char *known[] = {"cmap", "head", "hhea", "hmtx", "maxp", "name", "OS/2", "post", "cvt ", "fpgm",
                                  "glyf", "loca", "prep"};
    Bytes directory, stream;
    for (const auto &e : entries) {
        unsigned index = 63;
        for (unsigned i = 0; i < std::size(known); ++i)
            if (e.tag == known[i]) index = i;
        unsigned version = 0;
        if (e.tag == "glyf" || e.tag == "loca") version = e.transformed ? 0 : 3;
        else if (e.transformed) version = 1;
        directory.push_back(static_cast<std::uint8_t>(index | (version << 6)));
        if (index == 63) put32(directory, tag(e.tag));
        base128(directory, e.orig ? e.orig : static_cast<std::uint32_t>(e.data.size()));
        if (e.transformed) base128(directory, static_cast<std::uint32_t>(e.data.size()));
        stream.insert(stream.end(), e.data.begin(), e.data.end());
    }
    const auto compressed = stored_brotli(stream);
    Bytes out;
    put32(out, tag("wOF2"));
    put32(out, flavor);
    put32(out, 0); // length, below
    put16(out, static_cast<std::uint32_t>(entries.size()));
    put16(out, 0);
    put32(out, 0);
    put32(out, static_cast<std::uint32_t>(compressed.size()));
    put32(out, 0x00010000);
    for (int i = 0; i < 5; ++i) put32(out, 0);
    out.insert(out.end(), directory.begin(), directory.end());
    out.insert(out.end(), collection.begin(), collection.end());
    out.insert(out.end(), compressed.begin(), compressed.end());
    set32(out, 8, static_cast<std::uint32_t>(out.size()));
    return out;
}

const std::filesystem::path fixtures = GLYPHOMETRY_FIXTURES;

void real_font() {
    const auto ttf_path = fixtures / "atkinson" / "AtkinsonHyperlegible-Regular.ttf";
    const auto woff2_path = fixtures / "atkinson" / "AtkinsonHyperlegible-Regular.woff2";
    const Font ttf(ttf_path), web(woff2_path);
    check(web.glyph_count() == ttf.glyph_count() && web.units_per_em() == ttf.units_per_em(), "font header");
    for (GlyphId g = 0; g < ttf.glyph_count(); ++g) {
        check(web.outline(g).contours == ttf.outline(g).contours, "outline of glyph " + std::to_string(g));
        check(web.default_advance(g) == ttf.default_advance(g), "advance of glyph " + std::to_string(g));
    }
    check(web.mappings() == ttf.mappings(), "character mappings");
    check(FontCoverage(woff2_path).glyph_id('A') == ttf.glyph_id('A'), "coverage from a WOFF2 file");

    // Every table but the rebuilt glyf and loca is the original's; the
    // encoder dropped DSIG, set bit 11 of head.flags and the checksum changed.
    const auto bytes = read(woff2_path);
    const auto face = FontFace(bytes);
    auto original = tables_of(read(ttf_path));
    original.erase("DSIG");
    const auto decoded = face.standalone();
    const auto rebuilt = tables_of(decoded);
    check(rebuilt.size() == original.size(), "table count");
    for (const auto &[name, data] : original) {
        if (name == "glyf" || name == "loca") continue;
        auto a = data, b = rebuilt.at(name);
        if (name == "head") {
            for (auto *t : {&a, &b}) {
                std::fill(t->begin() + 8, t->begin() + 12, 0);
                t->at(16) &= ~0x08;
            }
        }
        check(a == b, "table " + name);
    }
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < decoded.size(); i += 4) sum += get32(decoded, i);
    check(sum == 0xb1b0afba, "font checksum");
    check(FontFace::borrow(bytes).glyph_count() == ttf.glyph_count(), "borrowed WOFF2 bytes");
    check(FontFace::adopt(Bytes(bytes)).glyph_count() == ttf.glyph_count(), "adopted WOFF2 bytes");
    check(FontFace::map_immutable(woff2_path).glyph_count() == ttf.glyph_count(), "mapped WOFF2 file");
    check(Font(bytes).sha256() == Font(decoded).sha256(), "digest of the decoded font");

    for (std::size_t n = 0; n < bytes.size(); n += 1 + n / 16) {
        Bytes cut(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(n));
        if (n >= 12) set32(cut, 8, static_cast<std::uint32_t>(n));
        rejects([&] { (void)FontFace(cut); }, "truncated at " + std::to_string(n));
    }
}

void plain_tables() {
    const auto ttf = read(fixtures / "historical" / "DejaVuSans-2.35.ttf");
    const auto original = tables_of(ttf);
    std::vector<Entry> entries;
    for (const auto &[name, data] : original) entries.push_back({name, data});
    const auto file = woff2(get32(ttf, 0), entries);
    const auto rebuilt = tables_of(FontFace(file).standalone());
    for (const auto &[name, data] : original) {
        auto a = data, b = rebuilt.at(name);
        if (name == "head") {
            std::fill(a.begin() + 8, a.begin() + 12, 0);
            std::fill(b.begin() + 8, b.begin() + 12, 0);
        }
        check(a == b, "plain table " + name);
    }

    const auto damaged = [&](auto change) {
        auto copy = file;
        change(copy);
        return copy;
    };
    rejects([&] { (void)FontFace(damaged([](Bytes &b) { b[3] = '3'; })); }, "signature");
    rejects([&] { (void)FontFace(damaged([](Bytes &b) { set32(b, 8, get32(b, 8) + 1); })); }, "length");
    rejects([&] { (void)FontFace(damaged([](Bytes &b) { b[15] = 1; })); }, "reserved field");
    rejects([&] { (void)FontFace(damaged([](Bytes &b) { set32(b, 28, 4); set32(b, 32, 4); })); }, "metadata block");
    rejects([&] { (void)FontFace(damaged([](Bytes &b) { set32(b, 40, static_cast<std::uint32_t>(b.size())); set32(b, 44, 1); })); },
            "private block");

    auto shorter = entries;
    shorter.front().orig += 1; // directory and stream disagree
    rejects([&] { (void)FontFace(woff2(get32(ttf, 0), shorter)); }, "decompressed size");
    auto twice = entries;
    twice.push_back(entries.front());
    rejects([&] { (void)FontFace(woff2(get32(ttf, 0), twice)); }, "duplicate table");
    std::vector<Entry> without_loca;
    for (const auto &e : entries)
        if (e.tag != "loca") without_loca.push_back(e);
    rejects([&] { (void)FontFace(woff2(get32(ttf, 0), without_loca)); }, "glyf without loca");
    auto odd = entries;
    odd.front().transformed = true; // cmap version 1: no such transform
    rejects<Unsupported>([&] { (void)FontFace(woff2(get32(ttf, 0), odd)); }, "unknown transform");

    // A leading zero byte in a UIntBase128 length.
    auto padded = file;
    // First entry: flags byte, a tag if the index is 63, then its length.
    const std::size_t at = 48 + 1 + ((file[48] & 63) == 63 ? 4 : 0);
    padded.insert(padded.begin() + at, 0x80);
    set32(padded, 8, static_cast<std::uint32_t>(padded.size()));
    rejects([&] { (void)FontFace(padded); }, "UIntBase128 leading zero");

    // Flipped bits in the header and directory never crash.
    std::uint32_t s = 7;
    for (int round = 0; round < 2000; ++round) {
        auto copy = file;
        s = s * 1664525u + 1013904223u;
        copy[(s >> 8) % 400] ^= static_cast<std::uint8_t>(1u << (s >> 29));
        try {
            (void)FontFace(copy).standalone();
        } catch (const std::runtime_error &) {
        }
    }
}

void collection() {
    const auto one = tables_of(read(fixtures / "bangers" / "Bangers-2.000.ttf"));
    const auto two = tables_of(read(fixtures / "bangers" / "Bangers-2.100.ttf"));
    std::vector<Entry> entries;
    std::vector<unsigned> first, second;
    for (const auto &[name, data] : one) {
        first.push_back(static_cast<unsigned>(entries.size()));
        entries.push_back({name, data});
    }
    for (const auto &[name, data] : two) {
        unsigned index = static_cast<unsigned>(entries.size());
        for (unsigned i = 0; i < first.size(); ++i)
            if (entries[i].tag == name && entries[i].data == data) index = i;
        if (index == entries.size()) entries.push_back({name, data});
        second.push_back(index);
    }
    check(entries.size() < first.size() + second.size(), "fonts share tables");
    Bytes directory;
    put32(directory, 0x00010000);
    uint255(directory, 2);
    for (const auto *face : {&first, &second}) {
        uint255(directory, static_cast<unsigned>(face->size()));
        put32(directory, 0x00010000);
        for (auto i : *face) uint255(directory, i);
    }
    const auto file = woff2(tag("ttcf"), entries, directory);
    const FontFace face(file);
    check(face.face_count() == 2, "two fonts");
    for (std::size_t f = 0; f < 2; ++f) {
        const auto &expected = f ? two : one;
        const auto selected = face.select(f);
        for (const auto &[name, data] : expected) {
            if (name == "head") continue;
            const auto view = *selected.table(name);
            check(Bytes(view.begin(), view.end()) == data, "collection table " + name);
        }
    }
    auto bad = directory;
    bad.back() = static_cast<std::uint8_t>(entries.size()); // index past the directory
    rejects([&] { (void)FontFace(woff2(tag("ttcf"), entries, bad)); }, "collection table index");
}

// A glyf transform with one glyph of each kind and every size of point
// encoding (sections 5.1 to 5.3), with hmtx transformed as well.
struct Transformed {
    std::vector<Entry> entries;
    Bytes components;
};

Transformed transformed(int contour_count_of_composite = -1, bool box_for_empty = false, unsigned head_format = 0,
                        unsigned loca_length = 10, unsigned glyph_count = 4, unsigned hmtx_flags = 3) {
    Transformed t;
    Bytes contours, points, flags, glyphs, composite, boxes, instructions;
    for (int n : {0, 2, contour_count_of_composite, 1}) put16(contours, static_cast<std::uint16_t>(n));
    for (unsigned n : {3u, 3u, 1u}) uint255(points, n);
    // Glyph 1: one triplet of each kind, then two instruction bytes.
    for (unsigned f : {0x05u, 0x8au, 0x33u, 100u, 121u, 127u}) flags.push_back(static_cast<std::uint8_t>(f));
    for (unsigned b : {3u, 7u, 0x25u, 0x10u, 0x20u, 0x12u, 0x34u, 0x56u, 0x01u, 0x00u, 0x02u, 0x00u})
        glyphs.push_back(static_cast<std::uint8_t>(b));
    uint255(glyphs, 2);
    instructions.insert(instructions.end(), {0x40, 0x01});
    // Glyph 2: two components, the second with instructions.
    put16(composite, 0x0001 | 0x0002 | 0x0008 | 0x0020); // words, xy, scale, more
    put16(composite, 1);
    put16(composite, 100);
    put16(composite, static_cast<std::uint16_t>(-50));
    put16(composite, 0x4000);
    put16(composite, 0x0002 | 0x0080 | 0x0100); // xy, two by two, instructions
    put16(composite, 1);
    composite.insert(composite.end(), {5, 6});
    for (unsigned v : {0x4000u, 0u, 0u, 0x4000u}) put16(composite, v);
    t.components = composite;
    uint255(glyphs, 3);
    instructions.insert(instructions.end(), {0xb0, 0x01, 0x2c});
    // Glyph 3: one point, explicit box, overlap flag.
    flags.push_back(0x00);
    glyphs.push_back(0x00);
    uint255(glyphs, 0);
    boxes.insert(boxes.end(), {static_cast<std::uint8_t>(box_for_empty ? 0xb0 : 0x30), 0, 0, 0});
    if (box_for_empty)
        for (int v : {0, 0, 1, 1}) put16(boxes, static_cast<std::uint16_t>(v));
    for (int v : {-10, -20, 30, 40, 0, 0, 1000, 1000}) put16(boxes, static_cast<std::uint16_t>(v));

    Bytes glyf;
    put16(glyf, 0);
    put16(glyf, 1); // overlap bitmap present
    put16(glyf, glyph_count);
    put16(glyf, 0); // short loca
    for (const auto *s : {&contours, &points, &flags, &glyphs, &composite, &boxes, &instructions})
        put32(glyf, static_cast<std::uint32_t>(s->size()));
    for (const auto *s : {&contours, &points, &flags, &glyphs, &composite, &boxes, &instructions})
        glyf.insert(glyf.end(), s->begin(), s->end());
    glyf.push_back(0x10); // glyph 3 overlaps

    Bytes head(54, 0);
    head[18] = 1000 >> 8;
    head[19] = 1000 & 0xff;
    head[51] = static_cast<std::uint8_t>(head_format);
    Bytes maxp;
    put32(maxp, 0x00005000);
    put16(maxp, 4);
    Bytes hhea(36, 0);
    hhea[35] = 2; // numberOfHMetrics
    Bytes hmtx{static_cast<std::uint8_t>(hmtx_flags)};
    put16(hmtx, 500);
    put16(hmtx, 600);
    t.entries = {{"head", head}, {"hhea", hhea}, {"maxp", maxp}, {"glyf", glyf, 1, true},
                 {"loca", {}, loca_length, true}, {"hmtx", hmtx, 12, true}};
    return t;
}

struct Parsed {
    int contours = 0;
    std::array<int, 4> box{};
    std::vector<int> ends;
    Bytes instructions, rest;
    std::vector<std::array<int, 3>> points; // x, y, flags
};

// Reads one glyph of the rebuilt glyf, independently of how it was written.
Parsed parse(std::span<const std::uint8_t> g) {
    Parsed p;
    if (g.empty()) return p;
    p.contours = static_cast<std::int16_t>(get16(g, 0));
    for (int i = 0; i < 4; ++i) p.box[i] = static_cast<std::int16_t>(get16(g, 2 + 2 * i));
    if (p.contours < 0) {
        p.rest.assign(g.begin() + 10, g.end());
        return p;
    }
    std::size_t at = 10;
    for (int c = 0; c < p.contours; ++c, at += 2) p.ends.push_back(get16(g, at));
    const auto length = get16(g, at);
    at += 2;
    p.instructions.assign(g.begin() + static_cast<std::ptrdiff_t>(at), g.begin() + static_cast<std::ptrdiff_t>(at + length));
    at += length;
    const std::size_t count = p.ends.back() + 1;
    std::vector<int> f;
    while (f.size() < count) {
        const int flag = g[at++];
        f.push_back(flag);
        if (flag & 8)
            for (int r = g[at++]; r > 0; --r) f.push_back(flag);
    }
    int x = 0, y = 0;
    std::vector<int> xs, ys;
    for (auto flag : f) {
        if (flag & 2) x += (flag & 0x10) ? g[at++] : -g[at++];
        else if (!(flag & 0x10)) x += static_cast<std::int16_t>(get16(g, (at += 2) - 2));
        xs.push_back(x);
    }
    for (auto flag : f) {
        if (flag & 4) y += (flag & 0x20) ? g[at++] : -g[at++];
        else if (!(flag & 0x20)) y += static_cast<std::int16_t>(get16(g, (at += 2) - 2));
        ys.push_back(y);
    }
    for (std::size_t i = 0; i < f.size(); ++i) p.points.push_back({xs[i], ys[i], f[i] & ~0x3e});
    return p;
}

void transforms() {
    const auto t = transformed();
    const FontFace face(woff2(0x00010000, t.entries));
    const auto glyf = *face.table("glyf");
    const auto loca = *face.table("loca");
    check(loca.size() == 10, "short loca");
    const auto glyph = [&](unsigned g) { return glyf.subspan(2u * get16(loca, 2 * g), 2u * (get16(loca, 2 * g + 2) - get16(loca, 2 * g))); };
    check(glyph(0).empty(), "empty glyph");

    const auto simple = parse(glyph(1));
    check(simple.contours == 2 && simple.ends == std::vector<int>{2, 5}, "contours");
    const std::vector<std::array<int, 3>> expected{
        {0, 515, 1}, {-7, 515, 0}, {12, 569, 1}, {-261, 280, 1}, {30, -830, 1}, {286, -318, 1}};
    check(simple.points == expected, "points of every triplet size");
    check((simple.box == std::array<int, 4>{-261, -830, 286, 569}), "computed bounding box");
    check(simple.instructions == Bytes{0x40, 0x01}, "simple glyph instructions");

    const auto composite = parse(glyph(2));
    check(composite.contours == -1 && (composite.box == std::array<int, 4>{-10, -20, 30, 40}), "composite header");
    Bytes rest = t.components;
    put16(rest, 3);
    rest.insert(rest.end(), {0xb0, 0x01, 0x2c});
    check(Bytes(composite.rest.begin(), composite.rest.begin() + static_cast<std::ptrdiff_t>(rest.size())) == rest,
          "components and instructions");

    const auto dot = parse(glyph(3));
    check((dot.box == std::array<int, 4>{0, 0, 1000, 1000}) && dot.points.size() == 1 && dot.points[0][2] == 0x41,
          "explicit box and overlap flag");

    Bytes hmtx;
    for (int v : {500, 0, 600, -261, -10, 0}) put16(hmtx, static_cast<std::uint16_t>(v));
    const auto stored = *face.table("hmtx");
    check(Bytes(stored.begin(), stored.end()) == hmtx, "hmtx side bearings from glyf");

    // hmtx may be transformed alone, with glyf and loca as they are.
    const auto plain = [&](std::span<const std::uint8_t> data) { return Bytes(data.begin(), data.end()); };
    auto metrics_only = t.entries;
    metrics_only[3] = {"glyf", plain(glyf)};
    metrics_only[4] = {"loca", plain(loca)};
    const FontFace alone(woff2(0x00010000, metrics_only));
    check(plain(*alone.table("hmtx")) == hmtx && plain(*alone.table("glyf")) == plain(glyf), "only hmtx transformed");
    metrics_only[4].data.pop_back();
    rejects([&] { (void)FontFace(woff2(0x00010000, metrics_only)); }, "short loca under a transformed hmtx");

    rejects([&] { (void)FontFace(woff2(0x00010000, transformed(-2).entries)); }, "contour count -2");
    rejects([&] { (void)FontFace(woff2(0x00010000, transformed(-1, true).entries)); }, "box for an empty glyph");
    rejects([&] { (void)FontFace(woff2(0x00010000, transformed(-1, false, 1).entries)); }, "head index format");
    rejects([&] { (void)FontFace(woff2(0x00010000, transformed(-1, false, 0, 12).entries)); }, "loca length");
    rejects([&] { (void)FontFace(woff2(0x00010000, transformed(-1, false, 0, 10, 5).entries)); }, "glyph count");
    rejects([&] { (void)FontFace(woff2(0x00010000, transformed(-1, false, 0, 10, 4, 0).entries)); }, "hmtx flags");
    auto with_data = t.entries;
    with_data[4].data = {0};
    rejects([&] { (void)FontFace(woff2(0x00010000, with_data)); }, "transformed loca with data");
    // Every shorter glyf transform is rejected.
    for (std::size_t n = 0; n + 1 < t.entries[3].data.size(); ++n) {
        auto cut = t.entries;
        cut[3].data.resize(n);
        rejects([&] { (void)FontFace(woff2(0x00010000, cut)); }, "glyf transform cut at " + std::to_string(n));
    }
    // Damaged transforms are rejected or rebuilt, never read out of bounds.
    std::uint32_t s = 3;
    for (int round = 0; round < 3000; ++round) {
        auto copy = t.entries;
        auto &data = copy[3].data;
        s = s * 1664525u + 1013904223u;
        data[(s >> 8) % data.size()] ^= static_cast<std::uint8_t>(1u << (s >> 29));
        try {
            (void)FontFace(woff2(0x00010000, copy)).standalone();
        } catch (const std::runtime_error &) {
        }
    }
}
} // namespace

int main() {
    try {
        real_font();
        plain_tables();
        collection();
        transforms();
    } catch (const std::exception &e) {
        std::cerr << "woff2_test: " << e.what() << '\n';
        return 1;
    }
    std::cout << "woff2_test: ok\n";
    return 0;
}
