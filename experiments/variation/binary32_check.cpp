// Compare drawing callbacks at a mixed location, before reducing the
// drawing to any metric. Build only when HarfBuzz drawing is available.
#include <glyphometry/variable.hpp>
#include <hb-ot.h>

#include <iostream>
#include <memory>
#include <stdexcept>

namespace {
using namespace glyphometry;

enum class Kind { move, line, quadratic, close };

struct Event {
    Kind kind;
    float x{}, y{}, u{}, v{};
};

// Never allocate or unwind through a HarfBuzz callback.
struct Drawing {
    std::span<Event> events;
    std::size_t count{};

    void emit(Event e) {
        if (count < events.size())
            events[count] = e;
        ++count;
    }

    static void move(hb_draw_funcs_t *, void *data, hb_draw_state_t *, float x, float y, void *) {
        static_cast<Drawing *>(data)->emit({Kind::move, x, y});
    }
    static void line(hb_draw_funcs_t *, void *data, hb_draw_state_t *, float x, float y, void *) {
        static_cast<Drawing *>(data)->emit({Kind::line, x, y});
    }
    static void quadratic(hb_draw_funcs_t *, void *data, hb_draw_state_t *, float x, float y, float u, float v, void *) {
        static_cast<Drawing *>(data)->emit({Kind::quadratic, x, y, u, v});
    }
    static void close(hb_draw_funcs_t *, void *data, hb_draw_state_t *, void *) {
        static_cast<Drawing *>(data)->emit({Kind::close});
    }
};

bool compare(const Outline &outline, hb_font_t *font, hb_draw_funcs_t *callbacks, GlyphId gid,
             std::size_t &positions) {
    std::size_t size = 0;
    for (const auto &path : outline.contours)
        size += path.size() + 2;
    std::vector<Event> events(size);
    Drawing drawing{events};
    if (!hb_font_draw_glyph_or_fail(font, gid, callbacks, &drawing))
        throw std::runtime_error("HarfBuzz drawing failed");
    if (drawing.count != size)
        return false;
    std::size_t at = 0;
    const auto same = [&](const Point &p, float x, float y) {
        ++positions;
        return p.x == Rational(x) && p.y == Rational(y);
    };
    for (const auto &path : outline.contours) {
        const auto &start = events.at(at++);
        if (start.kind != Kind::move || !same(path.front().front(), start.x, start.y))
            return false;
        for (const auto &segment : path) {
            const auto &e = events.at(at++);
            if (e.kind != (segment.size() == 2 ? Kind::line : Kind::quadratic) || !same(segment[1], e.x, e.y))
                return false;
            if (e.kind == Kind::quadratic && !same(segment[2], e.u, e.v))
                return false;
        }
        if (events.at(at++).kind != Kind::close)
            return false;
    }
    return true;
}

bool run(const std::filesystem::path &path) {
    const VariableFont native(path);
    std::unique_ptr<hb_blob_t, decltype(&hb_blob_destroy)> blob(hb_blob_create_from_file_or_fail(path.string().c_str()),
                                                               hb_blob_destroy);
    if (!blob)
        throw std::runtime_error("cannot read font");
    std::unique_ptr<hb_face_t, decltype(&hb_face_destroy)> face(hb_face_create(blob.get(), 0), hb_face_destroy);
    if (hb_face_get_glyph_count(face.get()) != native.font().glyph_count() ||
        hb_face_get_upem(face.get()) != native.font().units_per_em())
        throw std::runtime_error("font inventory mismatch");
    std::unique_ptr<hb_font_t, decltype(&hb_font_destroy)> font(hb_font_create(face.get()), hb_font_destroy);
    hb_ot_font_set_funcs(font.get());
    const int scale = static_cast<int>(native.font().units_per_em());
    hb_font_set_scale(font.get(), scale, scale);
    std::unique_ptr<hb_draw_funcs_t, decltype(&hb_draw_funcs_destroy)> ops(hb_draw_funcs_create(), hb_draw_funcs_destroy);
    hb_draw_funcs_set_move_to_func(ops.get(), Drawing::move, nullptr, nullptr);
    hb_draw_funcs_set_line_to_func(ops.get(), Drawing::line, nullptr, nullptr);
    hb_draw_funcs_set_quadratic_to_func(ops.get(), Drawing::quadratic, nullptr, nullptr);
    hb_draw_funcs_set_close_path_func(ops.get(), Drawing::close, nullptr, nullptr);

    std::vector<int> ticks;
    std::vector<Rational> location;
    std::cout << "font=" << path.stem().string() << " HarfBuzz=" << hb_version_string();
    for (const auto &a : native.space().axes()) {
        int v = a.default_value == a.maximum ? -5861 : 8817;
        if (a.tag == "SOFT")
            v = 12013;
        if (a.tag == "WONK" || a.tag == "opsz" || a.minimum == a.maximum)
            v = 0;
        std::cout << ' ' << a.tag << '=' << v;
        ticks.push_back(v);
        location.emplace_back(v, 16384);
    }
    hb_font_set_var_coords_normalized(font.get(), ticks.data(), static_cast<unsigned>(ticks.size()));
    std::size_t differences = 0, positions = 0;
    for (std::size_t i = 0; i < native.font().glyph_count(); ++i) {
        const auto gid = static_cast<GlyphId>(i);
        const auto drawing = native.glyph(gid).sample(location, {OutlinePrecision::binary32});
        if (!compare(drawing, font.get(), ops.get(), gid, positions) && ++differences <= 3)
            std::cerr << "drawing mismatch at gid " << i << '\n';
    }
    std::cout << " glyphs=" << native.font().glyph_count() << " positions=" << positions
              << " differences=" << differences << '\n';
    return !differences;
}
} // namespace

int main(int argc, char **argv) try {
    if (argc != 2)
        throw std::invalid_argument("expected one variable font");
    return run(argv[1]) ? 0 : 1;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
