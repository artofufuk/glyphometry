#include "box_reference.hpp"

#include <glyphometry/fixed_font.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <memory>
#include <string_view>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;
using Clock = std::chrono::steady_clock;

enum class Reader { snapshot, mapped, borrowed };

struct Work {
    Path path;
    std::vector<GlyphId> ids;
    std::vector<Ticks> ticks;
    std::vector<std::vector<FT_Fixed>> blends;

    Work(const Library &lib, const Path &file, int frames, bool interior) : path(file) {
        const Face face(lib, file);
        const VariableFont font(file);
        for (auto cp : std::u32string_view(U"AagÅé0%@بաকकሀაאகก")) {
            const auto id = FT_Get_Char_Index(face.face, cp);
            if (id != font.font().glyph_id(cp).value_or(0))
                throw std::runtime_error("different glyph selection");
            if (id && std::find(ids.begin(), ids.end(), id) == ids.end())
                ids.push_back(static_cast<GlyphId>(id));
        }
        const auto &axes = font.space().axes();
        const auto w = std::find_if(axes.begin(), axes.end(), [](const auto &a) { return a.tag == "wght"; });
        if (ids.empty() || w == axes.end())
            throw std::runtime_error("missing weight or glyphs");
        const int lo = w->minimum < w->default_value ? -16384 : 0;
        const int hi = w->maximum > w->default_value ? 16384 : 0;
        const int single = interior ? (hi ? hi : lo) / 2 : hi;
        if (interior && !single)
            throw std::runtime_error("constant weight axis");
        for (int i = 0; i < frames; ++i) {
            const int tick = frames == 1 ? single : lo + (hi - lo) * i / (frames - 1);
            ticks.emplace_back(axes.size())[w - axes.begin()] = static_cast<std::int16_t>(tick);
            blends.emplace_back(axes.size())[w - axes.begin()] = 4L * tick;
        }
    }
};

struct Drawing {
    FixedGlyph glyph;
    std::vector<FixedPoint> points;
    explicit Drawing(FixedGlyph g) : glyph(std::move(g)), points(glyph.point_count()) {}
};

template <class FontType>
void sweep(const FontType &font, const Work &work, std::vector<GridBox> &boxes) {
    std::vector<Drawing> drawings;
    drawings.reserve(work.ids.size());
    for (auto id : work.ids)
        drawings.emplace_back(font.fixed_glyph(id));
    auto out = boxes.begin();
    for (const auto &ticks : work.ticks) {
        for (auto &drawing : drawings) {
            drawing.glyph.evaluate(ticks, drawing.points);
            *out++ = control_bounds(drawing.points).value();
        }
    }
}

using Bytes = std::span<const std::uint8_t>;

void evaluate(Reader reader, Bytes bytes, const Work &work, std::vector<GridBox> &boxes) {
    if (reader == Reader::snapshot) {
        sweep(VariableFont(work.path), work, boxes);
        return;
    }
    const auto font = reader == Reader::mapped ? FixedFont(FontFace::map_immutable(work.path))
                                                : FixedFont::borrow(bytes);
    if (work.ticks.size() == 1) {
        const auto &location = work.ticks.front();
        const bool base = std::all_of(location.begin(), location.end(), [](auto x) { return x == 0; });
        auto dest = boxes.begin();
        for (auto id : work.ids) {
            const auto drawing = base ? font.default_drawing(id) : font.draw(id, location);
            *dest++ = control_bounds(drawing.points).value();
        }
    } else {
        sweep(font, work, boxes);
    }
}

void reference(const Library &lib, Bytes bytes, Work &work, std::vector<GridBox> &boxes) {
    FT_Face face{};
    if (bytes.empty())
        checked(FT_New_Face(lib.lib, work.path.string().c_str(), 0, &face), "file face");
    else
        checked(FT_New_Memory_Face(lib.lib, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &face), "memory face");
    std::unique_ptr<FT_FaceRec, decltype(&FT_Done_Face)> owner(face, FT_Done_Face);
    checked(FT_Set_Pixel_Sizes(face, 0, face->units_per_EM), "set ppem");
    auto out = boxes.begin();
    for (auto &coords : work.blends) {
        checked(FT_Set_Var_Blend_Coordinates(face, static_cast<FT_UInt>(coords.size()), coords.data()), "set blend");
        for (auto id : work.ids) {
            checked(FT_Load_Glyph(face, id, FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING | FT_LOAD_IGNORE_TRANSFORM), "load");
            if (face->glyph->format != FT_GLYPH_FORMAT_OUTLINE || !face->glyph->outline.n_points)
                throw std::runtime_error("missing drawing");
            *out++ = freetype_box(face->glyph->outline, true);
        }
    }
}

void run(const Library &lib, const Path &path, int frames, Reader reader, bool interior = false) {
    std::vector<std::uint8_t> buffer;
    if (reader == Reader::borrowed) {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        const auto size = in.tellg();
        if (size <= 0 || size > 128 * 1024 * 1024)
            throw std::runtime_error("invalid size");
        buffer.resize(static_cast<std::size_t>(size));
        in.seekg(0);
        if (!in.read(reinterpret_cast<char *>(buffer.data()), size))
            throw std::runtime_error("read failed");
    }
    Work work(lib, path, frames, interior);
    const auto count = work.ids.size() * work.ticks.size();
    std::vector<GridBox> gm(count), ft(count);
    constexpr int rounds = 8;
    std::array<std::array<std::int64_t, rounds>, 2> ns{};
    for (int r = 0; r < rounds; ++r) {
        for (int slot = 0; slot < 2; ++slot) {
            const auto method = (r + slot) % 2;
            const auto start = Clock::now();
            if (method == 0)
                evaluate(reader, buffer, work, gm);
            else
                reference(lib, buffer, work, ft);
            ns[method][r] = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        }
        if (gm != ft)
            throw std::runtime_error("control boxes differ");
    }
    std::uint64_t sum{};
    for (const auto &b : gm)
        for (auto value : {b.xmin, b.ymin, b.xmax, b.ymax})
            sum = sum * 31 + static_cast<std::uint64_t>(value);
    std::cout << "font=" << path.stem().string() << " frames=" << frames << " queries=" << count
              << " checksum=" << sum;
    if (interior)
        std::cout << " interior=1";
    if (reader != Reader::snapshot)
        std::cout << " reader=" << (reader == Reader::mapped ? "mapped" : "borrowed");
    for (int m = 0; m < 2; ++m) {
        std::cout << (m ? " ft_ns=" : " gm_ns=");
        for (int r = 0; r < rounds; ++r)
            std::cout << (r ? "," : "") << ns[m][r];
    }
    std::cout << '\n';
}
} // namespace

int main(int argc, char **argv) try {
    if (argc < 2)
        throw std::invalid_argument("expected variable font paths");
    const Library lib;
    const std::string_view arg(argv[1]);
    const auto reader = arg == "--fixed" ? Reader::mapped
                        : arg == "--fixed-memory" ? Reader::borrowed
                                                  : Reader::snapshot;
    int first = reader == Reader::snapshot ? 1 : 2;
    const bool interior = first < argc && std::string_view(argv[first]) == "--interior";
    if (interior)
        ++first;
    if (first >= argc)
        throw std::invalid_argument("expected font paths after reader option");
    for (int i = first; i < argc; ++i) {
        if (interior)
            run(lib, argv[i], 1, reader, true);
        else
            for (int frames : {1, 17, 65, 257, 1025})
                run(lib, argv[i], frames, reader);
    }
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
