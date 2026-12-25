// WOFF 1.0 files, data fork suitcases and the DEFLATE decoder under them:
// real fonts against their originals, streams of every block type and damaged
// files that must be rejected cleanly.
#include "deflate.hpp"

#include <glyphometry/font.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace glyphometry;
using Bytes = std::vector<std::uint8_t>;

void check(bool ok, const std::string &why) {
    if (!ok)
        throw std::runtime_error(why);
}

template <class F> void rejects(F run, const std::string &why) {
    try {
        run();
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error("expected rejection: " + why);
}

// Runs on damaged input: a result or std::runtime_error, never a crash.
template <class F> void survives(F run) {
    try {
        run();
    } catch (const std::runtime_error &) {
    }
}

Bytes read(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    check(bool(in), "cannot open " + path.string());
    return Bytes((std::istreambuf_iterator<char>(in)), {});
}

void put16(Bytes &out, std::size_t v) {
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v));
}
void put32(Bytes &out, std::size_t v) {
    put16(out, v >> 16);
    put16(out, v);
}
void set32(Bytes &out, std::size_t at, std::size_t v) {
    for (std::size_t i = 0; i < 4; ++i)
        out.at(at + i) = static_cast<std::uint8_t>(v >> (24 - 8 * i));
}
std::uint32_t get16(const Bytes &b, std::size_t at) { return static_cast<std::uint32_t>(b.at(at) << 8 | b.at(at + 1)); }
std::uint32_t get32(const Bytes &b, std::size_t at) { return get16(b, at) << 16 | get16(b, at + 2); }

const Bytes phrase = [] {
    const std::string line = "harf harf harflendi, harfler harflere\n";
    Bytes out;
    for (int i = 0; i < 6; ++i)
        out.insert(out.end(), line.begin(), line.end());
    return out;
}();

// The phrase as zlib 1.3 compresses it: with its fixed codes, with dynamic
// codes and no matches, and as a gzip member with a file name.
const Bytes fixed{
    0x78, 0x01, 0xCB, 0x48, 0x2C, 0x4A, 0x53, 0xC8, 0x80, 0x11, 0x39, 0xA9, 0x79, 0x29, 0x99, 0x3A, 0x50, 0x66, 0x11,
    0x8C, 0x4E, 0xE5, 0xCA, 0x18, 0xD2, 0xAA, 0x00, 0x28, 0x61, 0x52, 0xED};
const Bytes dynamic{
    0x78, 0x01, 0x05, 0xC1, 0xB1, 0x09, 0x00, 0x20, 0x10, 0x03, 0xC0, 0xDE, 0x29, 0x32, 0x80, 0x4B, 0x05, 0x4C, 0x88,
    0xF0, 0x58, 0x64, 0xFF, 0xC2, 0xBB, 0xB0, 0x46, 0x58, 0x23, 0xAC, 0x47, 0xEF, 0xDC, 0x8D, 0xB0, 0x1E, 0x15, 0x61,
    0x3D, 0xAA, 0x56, 0x58, 0x23, 0xAC, 0x11, 0xD6, 0xA3, 0x77, 0xEE, 0x46, 0x58, 0x8F, 0x8A, 0xB0, 0x1E, 0x55, 0x2B,
    0xAC, 0x11, 0xD6, 0x08, 0xEB, 0xD1, 0x3B, 0x77, 0x23, 0xAC, 0x47, 0x45, 0x58, 0x8F, 0xAA, 0x15, 0xD6, 0x08, 0x6B,
    0x84, 0xF5, 0xE8, 0x9D, 0xBB, 0x11, 0xD6, 0xA3, 0x22, 0xAC, 0x47, 0xD5, 0x0A, 0x6B, 0x84, 0x35, 0xC2, 0x7A, 0xF4,
    0xCE, 0xDD, 0x08, 0xEB, 0x51, 0x11, 0xD6, 0xA3, 0x6A, 0x85, 0x35, 0xC2, 0x1A, 0x61, 0x3D, 0x7A, 0xE7, 0x6E, 0x84,
    0xF5, 0xA8, 0x08, 0xEB, 0x51, 0xB5, 0x3E, 0x28, 0x61, 0x52, 0xED};
const Bytes gzip{
    0x1F, 0x8B, 0x08, 0x08, 0x00, 0x00, 0x00, 0x00, 0x02, 0xFF, 0x61, 0x64, 0x2E, 0x73, 0x76, 0x67, 0x00, 0xCB, 0x48,
    0x2C, 0x4A, 0x53, 0xC8, 0x80, 0x11, 0x39, 0xA9, 0x79, 0x29, 0x99, 0x3A, 0x50, 0x66, 0x11, 0x8C, 0x4E, 0xE5, 0xCA,
    0x18, 0xD2, 0xAA, 0x00, 0xF4, 0xBB, 0x29, 0x11, 0xE4, 0x00, 0x00, 0x00};

// A zlib stream of stored blocks.
Bytes stored_zlib(const Bytes &data) {
    Bytes out{0x78, 0x01};
    std::uint32_t a = 1, b = 0;
    for (const auto byte : data) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    std::size_t at = 0;
    do {
        const auto n = std::min<std::size_t>(data.size() - at, 65535);
        out.push_back(at + n == data.size());
        for (const auto v : {n, n ^ 0xFFFF}) {
            out.push_back(static_cast<std::uint8_t>(v));
            out.push_back(static_cast<std::uint8_t>(v >> 8));
        }
        out.insert(out.end(), data.begin() + static_cast<std::ptrdiff_t>(at),
                   data.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
    } while (at < data.size());
    put16(out, b);
    put16(out, a);
    return out;
}

void deflate_streams() {
    check(deflate::decode_zlib(stored_zlib({}), 0).empty(), "empty stream");
    std::mt19937 random{1};
    Bytes large(200000);
    for (auto &byte : large)
        byte = static_cast<std::uint8_t>(random());
    check(deflate::decode_zlib(stored_zlib(large), large.size()) == large, "stored blocks");
    check(deflate::decode_gzip(gzip, 1000) == phrase, "gzip member with a file name");
    rejects([&] { (void)deflate::decode_gzip(gzip, phrase.size() - 1); }, "gzip size limit");
    for (const auto &stream : {fixed, dynamic}) {
        check(deflate::decode_zlib(stream, phrase.size()) == phrase, "prefix codes");
        rejects([&] { (void)deflate::decode_zlib(stream, phrase.size() - 1); }, "stream longer than the table");
        rejects([&] { (void)deflate::decode_zlib(stream, phrase.size() + 1); }, "stream shorter than the table");
        for (std::size_t n = 0; n < stream.size(); ++n)
            rejects([&] { (void)deflate::decode_zlib(std::span(stream).first(n), phrase.size()); }, "cut stream");
        // The checksum catches damage that still decodes.
        for (std::size_t bit = 0; bit < stream.size() * 8; ++bit) {
            auto copy = stream;
            copy[bit / 8] ^= static_cast<std::uint8_t>(1u << bit % 8);
            survives([&] {
                if (deflate::decode_zlib(copy, phrase.size()) != phrase)
                    throw std::logic_error("damage that the checksum misses");
            });
        }
    }
}

struct Table {
    std::string tag;
    Bytes data;
};

std::vector<Table> tables_of(const Bytes &font) {
    std::vector<Table> out;
    for (std::size_t at = 12; at < 12 + get16(font, 4) * 16; at += 16) {
        const auto name = font.begin() + static_cast<std::ptrdiff_t>(at), data = font.begin() + get32(font, at + 8);
        out.push_back({std::string(name, name + 4), Bytes(data, data + get32(font, at + 12))});
    }
    return out;
}

// A WOFF file with the tables stored as they are, except for the name table
// when its compressed form is given.
Bytes woff(std::uint32_t flavor, const std::vector<Table> &tables, const Bytes &name = {}) {
    Bytes out, data;
    for (const std::size_t v : {std::size_t{0x774F4646}, std::size_t{flavor}, std::size_t{0}, tables.size() << 16})
        put32(out, v);
    out.resize(44);
    for (const auto &table : tables) {
        const auto &stored = table.tag == "name" && !name.empty() ? name : table.data;
        out.insert(out.end(), table.tag.begin(), table.tag.end());
        put32(out, 44 + tables.size() * 20 + data.size());
        put32(out, stored.size());
        put32(out, table.data.size());
        put32(out, 0);
        data.insert(data.end(), stored.begin(), stored.end());
        data.resize((data.size() + 3) / 4 * 4);
    }
    out.insert(out.end(), data.begin(), data.end());
    set32(out, 8, out.size());
    return out;
}

void same_tables(const Bytes &got, const std::vector<Table> &want, const std::string &what) {
    const auto rebuilt = tables_of(got);
    check(rebuilt.size() == want.size(), what + ": table count");
    for (std::size_t i = 0; i < want.size(); ++i) {
        auto a = rebuilt[i].data, b = want[i].data;
        if (want[i].tag == "head")
            for (auto *head : {&a, &b})
                std::fill(head->begin() + 8, head->begin() + 12, std::uint8_t{0});
        check(rebuilt[i].tag == want[i].tag && a == b, what + ": table " + want[i].tag);
    }
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < got.size(); i += 4)
        sum += get32(got, i);
    check(sum == 0xB1B0AFBA, what + ": font checksum");
}

void web_fonts(const std::filesystem::path &path) {
    const auto original = read(path);
    auto tables = tables_of(original);
    const auto plain = woff(get32(original, 0), tables);
    same_tables(FontFace(plain).standalone(), tables, "stored tables");
    check(FontFace::borrow(plain).glyph_count() == FontFace(original).glyph_count(), "borrowed WOFF");
    check(FontCoverage(plain).glyph_id(U'İ') == FontCoverage(original).glyph_id(U'İ'), "coverage of WOFF bytes");

    for (auto &table : tables)
        if (table.tag == "name")
            table.data = phrase;
    const auto file = woff(get32(original, 0), tables, dynamic);
    same_tables(FontFace(file).standalone(), tables, "compressed table");

    const auto saved = std::filesystem::temp_directory_path() / "glyphometry-web-font-test.woff";
    std::ofstream(saved, std::ios::binary)
        .write(reinterpret_cast<const char *>(file.data()), static_cast<std::streamsize>(file.size()));
    check(Font(saved).glyph_id(U'a') == Font(path).glyph_id(U'a'), "WOFF file");
    check(FontCoverage(saved).glyph_id(U'a') == Font(path).glyph_id(U'a'), "coverage of a WOFF file");
    std::filesystem::remove(saved);

    const auto damaged = [&](std::size_t at, std::size_t value, const std::string &why) {
        auto copy = file;
        set32(copy, at, value);
        rejects([&] { (void)FontFace(copy); }, why);
    };
    damaged(4, 0x74746366, "collection flavor");
    damaged(8, 100, "file length");
    damaged(12, 0, "no tables");
    damaged(24, 45, "metadata block");
    damaged(44 + 4, 44, "table over the directory");
    damaged(44 + 20, get32(file, 44), "repeated tag");
    damaged(44 + 8, get32(file, 44 + 12) + 4, "stored length above the original");
    std::mt19937 random{3};
    for (int round = 0; round < 500; ++round) {
        auto copy = file;
        copy[random() % (44 + tables.size() * 20)] ^= static_cast<std::uint8_t>(1u << random() % 8);
        survives([&] { (void)FontFace(copy).standalone(); });
    }
}

// A resource file with the fonts behind a resource of another type.
Bytes suitcase(const std::vector<Bytes> &fonts) {
    Bytes data, map(24);
    std::vector<std::size_t> offsets{0};
    put32(data, 2);
    put16(data, 0xABCD);
    for (const auto &font : fonts) {
        offsets.push_back(data.size());
        put32(data, font.size());
        data.insert(data.end(), font.begin(), font.end());
    }
    for (const std::size_t v : {28, 0, 1}) // type list, name list, two types
        put16(map, v);
    put32(map, 0x46464E54); // FFNT
    put16(map, 0);
    put16(map, 18);
    put32(map, 0x73666E74); // sfnt
    put16(map, fonts.size() - 1);
    put16(map, 30);
    for (std::size_t i = 0; i < offsets.size(); ++i) {
        put16(map, 128 + i);
        put16(map, 0xFFFF);
        put32(map, offsets[i]);
        put32(map, 0);
    }
    Bytes out;
    for (const auto v : {std::size_t{256}, 256 + data.size(), data.size(), map.size()})
        put32(out, v);
    out.resize(256);
    out.insert(out.end(), data.begin(), data.end());
    out.insert(out.end(), map.begin(), map.end());
    return out;
}

void suitcases(const std::filesystem::path &first, const std::filesystem::path &second) {
    const auto one = read(first), two = read(second);
    const auto single = suitcase({one}), both = suitcase({one, two});
    check(FontFace(single).standalone() == one, "suitcase with one font");
    const FontFace face(both);
    check(face.face_count() == 2, "suitcase with two fonts");
    for (std::size_t i = 0; i < 2; ++i)
        for (const auto &table : tables_of(i ? two : one)) {
            const auto view = *face.select(i).table(table.tag);
            check(Bytes(view.begin(), view.end()) == table.data, "suitcase table " + table.tag);
        }
    rejects([&] { (void)FontFace(std::span(both).first(both.size() - 1)); }, "cut suitcase");
    std::mt19937 random{5};
    for (int round = 0; round < 200; ++round) {
        auto copy = single;
        copy[copy.size() - 1 - random() % 74] ^= static_cast<std::uint8_t>(1u << random() % 8);
        survives([&] { (void)FontFace(copy); });
    }
}

} // namespace

int main(int argc, char **argv) try {
    check(argc == 3, "usage: web_font_test first.ttf second.ttf");
    deflate_streams();
    web_fonts(argv[1]);
    suitcases(argv[1], argv[2]);
    std::cout << "web fonts: ok\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "web_font_test: " << e.what() << '\n';
    return 1;
}
