#include <glyphometry/font.hpp>

#include <algorithm>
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
using Bytes = std::vector<std::uint8_t>;
using namespace glyphometry;
namespace fs = std::filesystem;

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void put(Bytes& dst, std::size_t pos, unsigned width, std::uint32_t value) {
    for (unsigned byte = width; byte > 0; --byte) {
        dst.at(pos + byte - 1) = static_cast<std::uint8_t>(value);
        value >>= 8;
    }
}

void append(Bytes& dst, unsigned width, std::uint32_t value) {
    const auto pos = dst.size();
    dst.resize(pos + width);
    put(dst, pos, width, value);
}

std::uint32_t get(const Bytes& src, std::size_t pos, unsigned width) {
    std::uint32_t result = 0;
    for (unsigned i = 0; i < width; ++i) result = (result << 8) | src.at(pos + i);
    return result;
}

std::uint32_t checksum(const Bytes& bytes, std::size_t start, std::size_t length) {
    std::uint32_t result = 0;
    for (std::size_t i = 0; i < length; ++i)
        result += std::uint32_t(bytes.at(start + i)) << (24 - (i % 4) * 8);
    return result;
}

enum class Variant { reference, candidate, bad_default_offset, bad_gid, conflicting_uvs };

Bytes charmap(Variant variant) {
    const bool candidate = variant == Variant::candidate;
    Bytes legacy;
    for (unsigned n : {6, 14, 0, 65, 2, 6, 6}) append(legacy, 2, n);

    Bytes base;
    append(base, 2, 12);
    append(base, 2, 0);
    for (unsigned n : {52, 0, 3}) append(base, 4, n);
    for (auto [scalar, glyph] : std::map<unsigned, unsigned>{
             {65, 2}, {66, candidate ? 3u : 2u}, {candidate ? 68u : 67u, candidate ? 6u : 5u}}) {
        append(base, 4, scalar);
        append(base, 4, scalar);
        append(base, 4, glyph);
    }

    Bytes uvs;
    append(uvs, 2, 14);
    append(uvs, 4, 38);
    append(uvs, 4, 1);
    append(uvs, 3, 0xfe0f);
    append(uvs, 4, variant == Variant::bad_default_offset ? 0xffffff00u : 21u);
    append(uvs, 4, 29);
    append(uvs, 4, 1);
    append(uvs, 3, 65);
    append(uvs, 1, 0);
    append(uvs, 4, 1);
    append(uvs, 3, variant == Variant::conflicting_uvs ? 65u : 66u);
    append(uvs, 2, variant == Variant::bad_gid ? 7u : 4u);

    Bytes table;
    append(table, 2, 0);
    append(table, 2, 3);
    auto record = [&](unsigned platform, unsigned encoding, std::uint32_t offset) {
        append(table, 2, platform);
        append(table, 2, encoding);
        append(table, 4, offset);
    };
    record(0, 5, 28 + static_cast<unsigned>(legacy.size() + base.size()));
    record(3, 1, 28);
    record(3, 10, 28 + static_cast<unsigned>(legacy.size()));
    for (const auto* part : {&legacy, &base, &uvs}) table.insert(table.end(), part->begin(), part->end());
    return table;
}

Bytes modified_font(const Bytes& original, Variant variant) {
    const auto count = get(original, 4, 2);
    const auto header = 12 + count * 16;
    check(original.size() >= header, "Incomplete fixture directory");
    Bytes result(original.begin(), original.begin() + header);
    std::size_t head_offset = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto record = 12 + i * 16;
        const std::string tag(original.begin() + record, original.begin() + record + 4);
        const auto offset = get(original, record + 8, 4), length = get(original, record + 12, 4);
        check(offset <= original.size() && length <= original.size() - offset, "Invalid source fixture");
        Bytes table(original.begin() + offset, original.begin() + offset + length);
        if (tag == "cmap") table = charmap(variant);
        if (tag == "post") {
            table.resize(32);
            put(table, 0, 4, 0x00030000);
        }
        if (tag == "head") {
            put(table, 8, 4, 0);
            head_offset = result.size();
        }
        put(result, record + 4, 4, checksum(table, 0, table.size()));
        put(result, record + 8, 4, static_cast<std::uint32_t>(result.size()));
        put(result, record + 12, 4, static_cast<std::uint32_t>(table.size()));
        result.insert(result.end(), table.begin(), table.end());
        while (result.size() % 4 != 0) result.push_back(0);
    }
    check(head_offset != 0, "Missing head");
    put(result, head_offset + 8, 4, 0xb1b0afbAu - checksum(result, 0, result.size()));
    return result;
}

void write(const fs::path& path, const Bytes& data) {
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    check(bool(output), "Cannot write synthetic font");
}

void test(const fs::path& fixtures, const fs::path& scratch) {
    std::ifstream input(fixtures / "fira/baseline.ttf", std::ios::binary);
    check(bool(input), "Missing Fira fixture");
    const Bytes original(std::istreambuf_iterator<char>(input), {});
    fs::create_directories(scratch);
    const auto old_path = scratch / "reference.ttf", new_path = scratch / "candidate.ttf";
    write(old_path, modified_font(original, Variant::reference));
    write(new_path, modified_font(original, Variant::candidate));
    const Font a(old_path), b(new_path);
    check(a.glyph_count() == 7 && b.glyph_count() == 7, "Wrong inventory");
    check(!a.has_stored_names() && !b.has_stored_names(), "post format 3 has no stored glyph names");
    check(a.mappings().at({65}) == 2 && a.mappings().at({66}) == 2, "Preferred cmap or alias lost");
    check(b.mappings().at({65}) == 2 && b.mappings().at({66}) == 3, "Alias split lost");
    for (const Font* font : {&a, &b}) {
        check(font->mappings().size() == 5, "Wrong number of mappings");
        check(font->mappings().at({65, 0xfe0f}) == 2 && font->mappings().at({66, 0xfe0f}) == 4,
              "Default and explicit variation sequence did not resolve correctly");
    }
    for (auto variant : {Variant::bad_default_offset, Variant::bad_gid, Variant::conflicting_uvs}) {
        const auto invalid = scratch / "invalid.ttf";
        write(invalid, modified_font(original, variant));
        bool rejected = false;
        try { (void)Font(invalid); }
        catch (const std::exception&) { rejected = true; }
        check(rejected, "Malformed variation mapping was accepted");
    }
}
}

int main(int argc, char** argv) {
    try {
        check(argc == 3, "Usage: cmap_test FIXTURE_DIR SCRATCH_DIR");
        test(argv[1], argv[2]);
        std::cout << "Preferred cmap, variations, alias split, anonymous names and rejection controls passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
