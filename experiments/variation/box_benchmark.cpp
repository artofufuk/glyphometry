#include "box_reference.hpp"

#include <array>
#include <chrono>
#include <iostream>
#include <string>
#include <utility>

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;
using Clock = std::chrono::steady_clock;

struct Input {
    FixedGlyph glyph;
    std::vector<FixedPoint> points;
    explicit Input(FixedGlyph g) : glyph(std::move(g)), points(glyph.point_count()) {}
};

std::int64_t nanos(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
}

void run(const Path &path) {
    auto start = Clock::now();
    const Library library;
    const Face face(library, path);
    const auto ft_open = nanos(start);
    start = Clock::now();
    const VariableFont font(path);
    const auto gm_open = nanos(start);
    Reference ref(face.face, font);
    const auto &axes = font.space().axes();
    const auto weight = std::find_if(axes.begin(), axes.end(), [](const auto &a) { return a.tag == "wght"; });
    if (weight == axes.end())
        throw std::invalid_argument("missing weight axis");
    const int lo = weight->minimum < weight->default_value ? -16384 : 0;
    const int hi = weight->maximum > weight->default_value ? 16384 : 0;
    std::vector<Ticks> positions;
    for (int k = 0; k <= 256; ++k) {
        Ticks p(axes.size());
        p[weight - axes.begin()] = static_cast<std::int16_t>(lo + (hi - lo) * k / 256);
        positions.push_back(std::move(p));
    }
    std::vector<GlyphId> ids;
    for (char32_t cp : std::u32string_view(U"AagÅé0%@بաকकሀაאகก")) {
        const auto id = FT_Get_Char_Index(face.face, cp);
        if (id && std::find(ids.begin(), ids.end(), id) == ids.end())
            ids.push_back(static_cast<GlyphId>(id));
    }
    if (ids.empty())
        throw std::runtime_error("empty benchmark");
    start = Clock::now();
    std::vector<Input> inputs;
    for (auto id : ids)
        inputs.emplace_back(font.fixed_glyph(id));
    const auto compile = nanos(start);
    std::size_t points{};
    for (auto &[g, out] : inputs) {
        for (const auto &p : positions) {
            g.evaluate(p, out);
            auto &shape = ref.load(g.glyph_id(), p);
            match(g, out, shape);
            if (control_bounds(out) != freetype_box(shape, true))
                throw std::runtime_error("control bounds differ");
            points += out.size();
        }
    }
    // Each engine occupies each timing slot once. Locations change on
    // every full query. Static queries reuse the last prepared drawing.
    constexpr std::array names{"gm", "bbox", "cbox", "control",
                               "gm_static", "bbox_static", "cbox_static", "control_static"};
    constexpr std::size_t count = names.size();
    std::array<std::array<std::int64_t, count>, count> times{};
    std::array<std::uint64_t, count> checks{};
    for (std::size_t round = 0; round < count; ++round) {
        for (std::size_t slot = 0; slot < count; ++slot) {
            const auto index = (round + slot) % count;
            const auto operation = index % (count / 2);
            const bool prepared = index >= count / 2;
            std::uint64_t checksum{};
            for (auto &[g, out] : inputs) {
                FT_Outline *frozen = nullptr;
                if (prepared) {
                    g.evaluate(positions.back(), out);
                    frozen = &ref.load(g.glyph_id(), positions.back());
                }
                start = Clock::now();
                for (const auto &p : positions) {
                    GridBox box;
                    if (operation == 0 || operation == 3) {
                        if (!prepared)
                            g.evaluate(p, out);
                        box = operation == 0 ? grid_bounds(out, g.flags(), g.ends()).value()
                                             : control_bounds(out).value();
                    } else {
                        auto &outline = prepared ? *frozen : ref.load(g.glyph_id(), p);
                        box = freetype_box(outline, operation == 2);
                    }
                    for (auto x : {box.xmin, box.ymin, box.xmax, box.ymax})
                        checksum = checksum * 31 + static_cast<std::uint64_t>(x);
                }
                times[index][round] += nanos(start);
            }
            if (round && checks[index] != checksum)
                throw std::runtime_error("unstable bounds");
            checks[index] = checksum;
        }
    }
    if (checks[2] != checks[3] || checks[6] != checks[7])
        throw std::runtime_error("timed control checksums differ");
    std::cout << "font=" << path.stem().string() << " glyphs=" << ids.size()
              << " queries=" << positions.size() * ids.size() << " points=" << points << " ft_open_ns=" << ft_open
              << " gm_open_ns=" << gm_open << " compile_ns=" << compile;
    for (std::size_t i = 0; i < count; ++i) {
        std::cout << ' ' << names[i] << "_ns=";
        for (std::size_t r = 0; r < count; ++r)
            std::cout << (r ? "," : "") << times[i][r];
        std::cout << ' ' << names[i] << "_checksum=" << checks[i];
    }
    std::cout << '\n';
}
} // namespace

int main(int argc, char **argv) try {
    if (argc != 2)
        throw std::invalid_argument("expected one variable font");
    run(argv[1]);
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
