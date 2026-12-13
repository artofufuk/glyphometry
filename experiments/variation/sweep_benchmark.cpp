#include "box_reference.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;
using Clock = std::chrono::steady_clock;

struct Work {
    Path path;
    std::vector<GlyphId> ids;
    std::vector<Ticks> ticks;
    std::vector<std::vector<FT_Fixed>> blends;

    Work(const Library &lib, const Path &file, int frames) : path(file) {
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
        for (int i = 0; i < frames; ++i) {
            const int tick = frames == 1 ? hi : lo + (hi - lo) * i / (frames - 1);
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

void evaluate(const Work &work, std::vector<GridBox> &boxes) {
    const VariableFont font(work.path);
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

void reference(const Library &lib, Work &work, std::vector<GridBox> &boxes) {
    const Face file(lib, work.path);
    const auto face = file.face;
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

void run(const Library &lib, const Path &path, int frames) {
    Work work(lib, path, frames);
    const auto count = work.ids.size() * work.ticks.size();
    std::vector<GridBox> gm(count), ft(count);
    constexpr int rounds = 8;
    std::array<std::array<std::int64_t, rounds>, 2> ns{};
    for (int r = 0; r < rounds; ++r) {
        for (int slot = 0; slot < 2; ++slot) {
            const auto method = (r + slot) % 2;
            const auto start = Clock::now();
            if (method == 0)
                evaluate(work, gm);
            else
                reference(lib, work, ft);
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
    for (int i = 1; i < argc; ++i)
        for (int frames : {1, 17, 65, 257, 1025})
            run(lib, argv[i], frames);
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
