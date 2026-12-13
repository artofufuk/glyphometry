#include "../reader/freetype_outline.hpp"

#include <glyphometry/freetype.hpp>
#include <hb-ot.h>
#ifdef __APPLE__
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#endif
#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <type_traits>
#include <vector>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;
using Bytes = std::span<const std::uint8_t>;
using Clock = std::chrono::steady_clock;
using Blob = std::unique_ptr<hb_blob_t, decltype(&hb_blob_destroy)>;
using HbFace = std::unique_ptr<hb_face_t, decltype(&hb_face_destroy)>;
using HbFont = std::unique_ptr<hb_font_t, decltype(&hb_font_destroy)>;
using FtFace = std::unique_ptr<FT_FaceRec, decltype(&FT_Done_Face)>;

void require(bool test, const char *message) {
    if (!test)
        throw std::runtime_error(message);
}

std::vector<std::uint8_t> read(const Path &path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    require(size > 0 && size <= 128 * 1024 * 1024, "font size");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    require(bool(file.read(reinterpret_cast<char *>(bytes.data()), size)), "read font");
    return bytes;
}

FtFace open_ft(const Library &library, Bytes bytes, unsigned index) {
    FT_Face face{};
    checked(FT_New_Memory_Face(library.lib, bytes.data(), static_cast<FT_Long>(bytes.size()), index, &face), "open");
    return {face, FT_Done_Face};
}

HbFace open_hb(Bytes bytes, unsigned index) {
    Blob blob(hb_blob_create(reinterpret_cast<const char *>(bytes.data()), static_cast<unsigned>(bytes.size()),
                             HB_MEMORY_MODE_READONLY, nullptr, nullptr), hb_blob_destroy);
    return {hb_face_create(blob.get(), index), hb_face_destroy};
}

unsigned nominal(hb_font_t *font, std::uint32_t cp) {
    hb_codepoint_t gid{};
    return hb_font_get_nominal_glyph(font, cp, &gid) ? gid : 0;
}

std::int64_t elapsed(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
}

template <std::size_t N, std::size_t R> struct Trials {
    std::array<std::array<std::int64_t, R>, N> ns{};

    template <class F> void measure(F run, const std::array<const char *, N> &labels) {
        static_assert(R % N == 0);
        for (std::size_t r = 0; r < R; ++r)
            for (std::size_t slot = 0; slot < N; ++slot) {
                const auto method = (r + slot) % N;
                ns[method][r] = run(method);
            }
        for (std::size_t method = 0; method < N; ++method) {
            std::cout << ' ' << labels[method] << "_ns=";
            for (std::size_t r = 0; r < R; ++r)
                std::cout << (r ? "," : "") << ns[method][r];
        }
    }
};

std::string_view format(const FontFace &face) {
    if (face.table("CFF2"))
        return "CFF2";
    if (face.table("CFF "))
        return "CFF";
    if (face.table("glyf"))
        return face.table("gvar") ? "gvar" : "glyf";
    throw std::runtime_error("unexpected outline format");
}

#ifdef __APPLE__
// Each selected scalar occupies one UTF-16 unit. Build the Core Text
// font directly from the same face, without system font substitution.
void ordered_bmp(const FontFace &face, FT_Face ft, hb_font_t *hb, const GlyphMap &map,
                 std::span<const char32_t> present) {
    const auto file = face.standalone();
    const auto provider = std::unique_ptr<CGDataProvider, decltype(&CGDataProviderRelease)>(
        CGDataProviderCreateWithData(nullptr, file.data(), file.size(), nullptr), CGDataProviderRelease);
    require(bool(provider), "Core Graphics provider");
    const auto graphics = std::unique_ptr<CGFont, decltype(&CGFontRelease)>(
        CGFontCreateWithDataProvider(provider.get()), CGFontRelease);
    require(bool(graphics), "Core Graphics face");
    const auto font = std::unique_ptr<std::remove_pointer_t<CTFontRef>, decltype(&CFRelease)>(
        CTFontCreateWithGraphicsFont(graphics.get(), 12, nullptr, nullptr), CFRelease);
    require(font && CTFontGetGlyphCount(font.get()) == face.glyph_count(), "Core Text inventory");

    // Keep selectors out of the UTF-16 stream. Consecutive values
    // could otherwise form a variation sequence in the Core Text call.
    std::vector<char32_t> bmp;
    for (auto cp : present) {
        if (cp >= 0x10000)
            break;
        if ((cp >= 0xfe00 && cp <= 0xfe0f) || (cp >= 0x180b && cp <= 0x180d) || cp == 0x180f)
            continue;
        bmp.push_back(cp);
    }
    require(!bmp.empty(), "no covered BMP characters");
    constexpr unsigned n = 32768;
    std::vector<UniChar> characters(n);
    std::vector<char32_t> text(n);
    std::vector<hb_codepoint_t> inputs(n), glyphs(n);
    std::vector<GlyphId> expected(n), out(n);
    for (unsigned i = 0; i < n; ++i) {
        text[i] = bmp[i % bmp.size()];
        inputs[i] = text[i];
        characters[i] = static_cast<UniChar>(text[i]);
        expected[i] = static_cast<GlyphId>(FT_Get_Char_Index(ft, text[i]));
    }
    // Let Core Text initialize any tables it needs outside the trials.
    require(CTFontGetGlyphsForCharacters(font.get(), characters.data(), out.data(), n) && out == expected,
            "Core Text warm-up mismatch");
    Trials<4, 12>{}.measure([&](auto method) {
        const auto start = Clock::now();
        bool complete = true;
        if (method == 0)
            map.lookup(text, out);
        else if (method == 1)
            for (unsigned i = 0; i < n; ++i)
                out[i] = static_cast<GlyphId>(FT_Get_Char_Index(ft, text[i]));
        else if (method == 2)
            complete = hb_font_get_nominal_glyphs(hb, n, inputs.data(), sizeof(hb_codepoint_t),
                                                  glyphs.data(), sizeof(hb_codepoint_t)) == n;
        else
            complete = CTFontGetGlyphsForCharacters(font.get(), characters.data(), out.data(), n);
        const auto dt = elapsed(start);
        require(complete && (method == 2 ? std::equal(expected.begin(), expected.end(), glyphs.begin())
                                         : expected == out), "ordered BMP results");
        return dt;
    }, {"gm_bmp", "ft_bmp", "hb_bmp", "ct_bmp"});
}
#endif

void benchmark(const Library &library, Bytes bytes, unsigned index, const FontFace &face, bool verify,
               FT_Face original) {
    const auto ft = open_ft(library, bytes, index);
    const auto hb = open_hb(bytes, index);
    HbFont font(hb_font_create(hb.get()), hb_font_destroy);
    const auto count = face.glyph_count(), upem = face.units_per_em();
    require(count == static_cast<unsigned>(ft->num_glyphs) && count == hb_face_get_glyph_count(hb.get()) &&
            upem == ft->units_per_EM && upem == hb_face_get_upem(hb.get()), "inventory mismatch");

    const auto coverage = face.coverage();
    const auto map = coverage.compile();
    std::vector<char32_t> present;
    if (verify) {
        const auto extracted = face.standalone();
        const auto standalone = FontFace::borrow(extracted);
        const auto ft_copy = open_ft(library, extracted, 0);
        require(standalone.face_count() == 1 && standalone.glyph_count() == count &&
                standalone.units_per_em() == upem && ft_copy->num_glyphs == ft->num_glyphs, "extracted face");
        for (unsigned i = 0; i < count; ++i) {
            const auto id = static_cast<GlyphId>(i);
            require(standalone.default_advance(id) == face.default_advance(id), "advance changed on extraction");
        }
        std::size_t tested = 0;
        for (std::uint32_t cp = 0; cp < 0x110000; ++cp) {
            if (cp >= 0xd800 && cp <= 0xdfff)
                continue;
            const auto gid = map.lookup(cp);
            if (coverage.glyph_id(cp).value_or(0) != gid || FT_Get_Char_Index(ft.get(), cp) != gid ||
                FT_Get_Char_Index(ft_copy.get(), cp) != gid || nominal(font.get(), cp) != gid ||
                (original && FT_Get_Char_Index(original, cp) != gid))
                throw std::runtime_error("different nominal mapping at scalar " + std::to_string(cp));
            tested++;
            if (gid)
                present.push_back(cp);
        }
        std::cout << " scalars=" << tested << " present=" << present.size() << " storage=" << map.storage_bytes();
        return;
    }

    for (std::uint32_t cp = 0; cp < 0x110000; ++cp)
        if (map.lookup(cp))
            present.push_back(cp);
    require(!present.empty(), "empty nominal map");
    constexpr std::size_t n = 32768;
    std::vector<char32_t> mixed(n), covered(n);
    std::vector<hb_codepoint_t> inputs(n), hb_output(n);
    std::vector<GlyphId> out(n), expected(n);
    std::mt19937 rng(0x17c0);
    for (std::size_t i = 0; i < n; ++i) {
        covered[i] = present[rng() % present.size()];
        const auto scalar = rng() % (0x110000 - 0x800);
        mixed[i] = i % 4 ? covered[i] : static_cast<char32_t>(scalar < 0xd800 ? scalar : scalar + 0x800);
        inputs[i] = covered[i];
    }
    std::cout << " present=" << present.size() << " storage=" << map.storage_bytes() << " queries=" << n;
    // Repeat short operations to reduce clock quantization. Include
    // teardown on all three paths. Compiling a map is a separate task.
    constexpr unsigned repeats = 16;
    std::cout << " repeats=" << repeats;
    Trials<4, 16>{}.measure([&](auto method) {
        const auto start = Clock::now();
        if (method == 3) {
            const auto f = FontFace::borrow(bytes, index);
            const auto compiled = f.coverage().compile();
            const auto dt = elapsed(start);
            require(compiled.storage_bytes() == map.storage_bytes(), "compiled inventory");
            return dt;
        }
        unsigned glyphs = 0, units = 0;
        for (unsigned j = 0; j < repeats; ++j) {
            if (method == 0) {
                const auto f = FontFace::borrow(bytes, index);
                glyphs += f.glyph_count();
                units += f.units_per_em();
            } else if (method == 1) {
                const auto f = open_ft(library, bytes, index);
                glyphs += static_cast<unsigned>(f->num_glyphs);
                units += f->units_per_EM;
            } else {
                const auto f = open_hb(bytes, index);
                glyphs += hb_face_get_glyph_count(f.get());
                units += hb_face_get_upem(f.get());
            }
        }
        const auto dt = elapsed(start);
        require(glyphs == count * repeats && units == upem * repeats, "face inventory");
        return dt;
    }, {"gm_face", "ft_face", "hb_face", "gm_compile"});

    for (std::size_t i = 0; i < n; ++i)
        expected[i] = static_cast<GlyphId>(FT_Get_Char_Index(ft.get(), mixed[i]));
    Trials<3, 9>{}.measure([&](auto method) {
        const auto start = Clock::now();
        if (method == 0) {
            for (std::size_t i = 0; i < n; ++i)
                out[i] = map.lookup(mixed[i]);
        } else if (method == 1) {
            for (std::size_t i = 0; i < n; ++i)
                out[i] = static_cast<GlyphId>(FT_Get_Char_Index(ft.get(), mixed[i]));
        } else {
            for (std::size_t i = 0; i < n; ++i)
                out[i] = static_cast<GlyphId>(nominal(font.get(), mixed[i]));
        }
        const auto dt = elapsed(start);
        require(expected == out, "mixed results");
        return dt;
    }, {"gm_mixed", "ft_mixed", "hb_mixed"});

    for (std::size_t i = 0; i < n; ++i)
        expected[i] = static_cast<GlyphId>(FT_Get_Char_Index(ft.get(), covered[i]));
    // Charge every preparation step, the entire lookup run and teardown.
    // All output buffers and the FreeType library are reused.
    Trials<3, 9>{}.measure([&](auto method) {
        const auto start = Clock::now();
        unsigned done = n;
        if (method == 0) {
            const auto ready = FontFace::borrow(bytes, index).coverage().compile();
            ready.lookup(covered, out);
        } else if (method == 1) {
            const auto f = open_ft(library, bytes, index);
            for (std::size_t i = 0; i < n; ++i)
                out[i] = static_cast<GlyphId>(FT_Get_Char_Index(f.get(), covered[i]));
        } else {
            const auto f = open_hb(bytes, index);
            HbFont fresh(hb_font_create(f.get()), hb_font_destroy);
            done = hb_font_get_nominal_glyphs(fresh.get(), n, inputs.data(), sizeof(hb_codepoint_t),
                                              hb_output.data(), sizeof(hb_codepoint_t));
        }
        const auto dt = elapsed(start);
        if (method == 2)
            require(done == n && std::equal(expected.begin(), expected.end(), hb_output.begin()), "HB full run");
        else
            require(expected == out, "full run");
        return dt;
    }, {"gm_total", "ft_total", "hb_total"});

    // HarfBuzz's bulk API stops at the first missing character.
    Trials<3, 9>{}.measure([&](auto method) {
        const auto start = Clock::now();
        unsigned done = n;
        if (method == 0)
            map.lookup(covered, out);
        else if (method == 1)
            for (std::size_t i = 0; i < n; ++i)
                out[i] = static_cast<GlyphId>(FT_Get_Char_Index(ft.get(), covered[i]));
        else
            done = hb_font_get_nominal_glyphs(font.get(), n, inputs.data(), sizeof(hb_codepoint_t),
                                              hb_output.data(), sizeof(hb_codepoint_t));
        const auto dt = elapsed(start);
        if (method == 2)
            require(done == n && std::equal(expected.begin(), expected.end(), hb_output.begin()), "HB batch");
        else
            require(expected == out, "covered results");
        return dt;
    }, {"gm_covered", "ft_covered", "hb_covered"});
#ifdef __APPLE__
    ordered_bmp(face, ft.get(), font.get(), map, present);
#endif
}

void run(const Library &library, const Path &path, bool verify) {
    auto storage = read(path);
    const bool web = path.extension() == ".woff" || path.extension() == ".woff2";
    // All three timed readers start from the same decoded bytes. Keep
    // the original buffer alive for FreeType's independent webfont check.
    std::vector<std::uint8_t> compressed;
    FtFace original(nullptr, FT_Done_Face);
    if (web) {
        compressed = std::move(storage);
        original = open_ft(library, compressed, 0);
        storage = path.extension() == ".woff2" ? sfnt_from_woff2(original.get()) : sfnt_from_freetype(original.get());
        if (verify) {
            const Font imported(storage);
            require(imported.glyph_count() == static_cast<unsigned>(original->num_glyphs), "web font glyph count");
            (void)imported.outline(static_cast<GlyphId>(imported.glyph_count() - 1));
        }
    }
    const auto first = FontFace::borrow(storage);
    const auto ft = open_ft(library, storage, 0);
    require(first.face_count() == static_cast<std::size_t>(ft->num_faces), "face count");
    for (unsigned i = 0; i < first.face_count(); ++i) {
        const auto face = first.select(i);
        std::cout << "file=" << path.filename().string() << " face=" << i << " format=" << format(face)
                  << " glyphs=" << face.glyph_count();
        benchmark(library, storage, i, face, verify, original.get());
        std::cout << '\n';
    }
}
} // namespace

int main(int argc, char **argv) try {
    const bool verify = argc > 1 && std::string_view(argv[1]) == "--verify";
    require(argc > (verify ? 2 : 1), "expected font paths");
    const Library library;
    for (int i = verify ? 2 : 1; i < argc; ++i)
        run(library, argv[i], verify);
    if (!std::cout)
        throw std::runtime_error("output failed");
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
