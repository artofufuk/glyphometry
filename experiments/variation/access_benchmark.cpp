#include "box_reference.hpp"

#include <array>
#ifndef GLYPHOMETRY_BASELINE
#include <glyphometry/fixed_font.hpp>
#endif
#include <chrono>
#include <fstream>
#include <iostream>
#include <string>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;
using Clock = std::chrono::steady_clock;
using Bytes = std::span<const std::uint8_t>;
constexpr char32_t probe = U'A';

struct Measurement {
    std::int64_t ns;
    unsigned gid;
};

Measurement finish(Clock::time_point start, unsigned gid) {
    return {std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count(), gid};
}

unsigned lookup(const Font &font) {
#ifdef GLYPHOMETRY_BASELINE
    const auto &map = font.mappings();
    const auto it = map.find({probe});
    return it == map.end() ? 0 : it->second;
#else
    return font.glyph_id(probe).value_or(0);
#endif
}

template <class Source> Measurement measure(const Source &source, unsigned method) {
    const auto start = Clock::now();
#ifndef GLYPHOMETRY_BASELINE
    if (method == 3) {
        const FontCoverage coverage(source);
        return finish(start, coverage.glyph_id(probe).value_or(0));
    }
#endif
    const VariableFont font(source);
    if (method == 4)
        return finish(start, static_cast<unsigned>(font.font().glyph_count()));
    const auto gid = lookup(font.font());
    if (method == 5)
        return finish(start, gid);
    // Charge all work deferred by a compact index.
    (void)font.font().sha256();
    (void)font.font().mappings();
    (void)font.font().names();
    return finish(start, gid);
}

Measurement reference(const Library &library, const Path &path, Bytes bytes, bool memory, unsigned method) {
    const auto start = Clock::now();
    FT_Face face = nullptr;
    if (memory)
        checked(FT_New_Memory_Face(library.lib, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &face),
                "memory face");
    else
        checked(FT_New_Face(library.lib, path.string().c_str(), 0, &face), "file face");
    std::unique_ptr<FT_FaceRec, decltype(&FT_Done_Face)> owner(face, &FT_Done_Face);
    if (method == 0)
        return finish(start, static_cast<unsigned>(face->num_glyphs));
    const auto gid = FT_Get_Char_Index(face, probe);
    if (method == 1)
        return finish(start, gid);
    FT_MM_Var *axes{};
    checked(FT_Get_MM_Var(face, &axes), "variation axes");
    const auto time = finish(start, gid);
    checked(FT_Done_MM_Var(library.lib, axes), "free axes");
    return time;
}

std::vector<std::uint8_t> read(const Path &path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const auto size = in.tellg();
    if (size <= 0 || size > 128 * 1024 * 1024)
        throw std::runtime_error("invalid size");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char *>(bytes.data()), size))
        throw std::runtime_error("read failed");
    return bytes;
}

void inventory(const Library &library, const Path &path) {
    const auto data = read(path);
    const Font font(data);
    const auto &mapping = font.mappings();
    const Face face(library, path);
#ifndef GLYPHOMETRY_BASELINE
    const FontCoverage file(path), memory(data);
#endif
    auto entry = mapping.begin();
    std::size_t scalars = 0;
    for (std::uint32_t cp = 0; cp <= 0x10ffff; ++cp) {
        if (cp >= 0xd800 && cp <= 0xdfff)
            continue;
        ++scalars;
        while (entry != mapping.end() && entry->first.front() < cp)
            ++entry;
        std::optional<GlyphId> expected;
        if (entry != mapping.end() && entry->first.front() == cp && entry->first.size() == 1)
            expected = entry->second;
        if (FT_Get_Char_Index(face.face, cp) != expected.value_or(0))
            throw std::runtime_error("FreeType Unicode difference at " + std::to_string(cp));
#ifndef GLYPHOMETRY_BASELINE
        if (file.glyph_id(cp) != expected || memory.glyph_id(cp) != expected || font.glyph_id(cp) != expected)
            throw std::runtime_error("Unicode index difference at " + std::to_string(cp));
#endif
    }
    std::cout << "font=" << path.stem().string() << " glyphs=" << font.glyph_count() << " scalars=" << scalars
              << " mappings=" << mapping.size() << " stored=" << font.has_stored_names() << " sha256=" << font.sha256()
              << '\n';
    for (const auto &[key, gid] : mapping) {
        std::cout << "map";
        for (auto cp : key)
            std::cout << ' ' << cp;
        std::cout << ' ' << gid << '\n';
#ifndef GLYPHOMETRY_BASELINE
        if (key.size() == 2 && (file.glyph_id(key[0], key[1]) != gid || memory.glyph_id(key[0], key[1]) != gid))
            throw std::runtime_error("variation mapping difference");
#endif
    }
    for (const auto &name : font.names())
        std::cout << "name " << name.size() << ' ' << name << '\n';
    if (!std::cout)
        throw std::runtime_error("inventory write failed");
}

#ifndef GLYPHOMETRY_BASELINE
Measurement measure_fixed(const Path &path, Bytes bytes, bool memory, unsigned method) {
    const auto start = Clock::now();
    if (method == 6) {
        const auto font = memory ? FixedFont(bytes) : FixedFont(path);
        return finish(start, font.face().glyph_count());
    }
    const auto font = memory ? FixedFont::borrow(bytes) : FixedFont(FontFace::map_immutable(path));
    if (method == 4)
        return finish(start, font.face().glyph_count());
    const auto lookup = font.face().coverage();
    return finish(start, lookup.glyph_id(probe).value_or(0));
}
#endif

void run(const Library &library, const Path &path, bool fixed) {
    const auto data = read(path);
    const Bytes bytes(data);
    const VariableFont sample(bytes);
    const auto &font = sample.font();
    const auto expected = lookup(font);
    const auto count = font.glyph_count();
    std::cout << "font=" << path.stem().string() << " bytes=" << bytes.size() << " glyphs=" << count
              << " gid=" << expected << " sha256=" << font.sha256();
    constexpr std::array labels{"ft_open", "ft_lookup", "ft_axes", "coverage", "gm_open", "gm_lookup", "gm_metadata"};
    constexpr auto width = labels.size();
    constexpr std::array grid{"ft_open", "ft_lookup", "ft_axes", "coverage", "grid_open", "grid_lookup", "grid_copy"};
    // The source file, library initialization and the clock are warm.
    // Rotate all slots including the open-only and full-metadata samples.
    for (bool memory : {false, true}) {
        std::array<std::array<std::int64_t, 2 * width>, width> times{};
        for (std::size_t round = 0; round < 2 * width; ++round) {
            for (std::size_t slot = 0; slot < width; ++slot) {
                const unsigned m = static_cast<unsigned>((round + slot) % width);
#ifdef GLYPHOMETRY_BASELINE
                if (m == 3)
                    continue;
#endif
                Measurement result{};
                if (m < 3)
                    result = reference(library, path, bytes, memory, m);
#ifndef GLYPHOMETRY_BASELINE
                else if (fixed && m >= 4)
                    result = measure_fixed(path, bytes, memory, m);
#endif
                else
                    result = memory ? measure(bytes, m) : measure(path, m);
                if (result.gid != ((m == 0 || m == 4 || (fixed && m == 6)) ? count : expected))
                    throw std::runtime_error("inventory or probe mismatch");
                times[m][round] = result.ns;
            }
        }
        for (std::size_t m = 0; m < width; ++m) {
#ifdef GLYPHOMETRY_BASELINE
            if (m == 3)
                continue;
#endif
            std::cout << (memory ? " memory_" : " file_") << (fixed ? grid[m] : labels[m]) << "_ns=";
            for (std::size_t i = 0; i < times[m].size(); ++i)
                std::cout << (i ? "," : "") << times[m][i];
        }
    }
    std::cout << '\n';
}
} // namespace

int main(int argc, char **argv) try {
    if (argc < 2)
        throw std::invalid_argument("expected variable font paths");
    const Library library;
    const bool list = std::string_view(argv[1]) == "--inventory";
    const bool fixed = std::string_view(argv[1]) == "--fixed";
#ifdef GLYPHOMETRY_BASELINE
    if (fixed)
        throw std::invalid_argument("fixed access unavailable in baseline");
#endif
    if ((list || fixed) && argc < 3)
        throw std::invalid_argument("expected font paths after option");
    for (int i = list || fixed ? 2 : 1; i < argc; ++i) {
        if (list)
            inventory(library, argv[i]);
        else
            run(library, argv[i], fixed);
    }
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
