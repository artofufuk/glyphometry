#include "box_reference.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <string>

#ifdef __APPLE__
#include <CoreGraphics/CoreGraphics.h>
#endif

namespace {
using namespace glyphometry;
using namespace glyphometry::experiments;
using I = std::int64_t;
using Wide = boost::multiprecision::int128_t;

struct Arc {
    FT_Vector a, b, c;
    bool line, start;
};

// Decompose independently of the library. Double before FreeType forms
// implied points. All coordinates entering the oracle are then integers.
struct Trace {
    std::vector<Arc> arcs;
    FT_Vector here{};
    bool start{};

    static int move(const FT_Vector *p, void *data) {
        auto &path = *static_cast<Trace *>(data);
        path.here = *p;
        path.start = true;
        return 0;
    }
    static int add(const FT_Vector *b, const FT_Vector *c, void *data) {
        auto &path = *static_cast<Trace *>(data);
        if (path.arcs.size() == path.arcs.capacity())
            return 1;
        path.arcs.push_back({path.here, b ? *b : path.here, *c, !b, path.start});
        path.here = *c;
        path.start = false;
        return 0;
    }
    static int line(const FT_Vector *c, void *data) { return add(nullptr, c, data); }
    static int cubic(const FT_Vector *, const FT_Vector *, const FT_Vector *, void *) { return 1; }

    explicit Trace(FT_Outline &outline) {
        arcs.reserve(static_cast<std::size_t>(outline.n_points) + outline.n_contours);
        const FT_Outline_Funcs ops{move, line, add, cubic, 1, 0};
        checked(FT_Outline_Decompose(&outline, &ops, this), "decompose");
    }

#ifdef __APPLE__
    GridBox apple() const {
        auto path = CGPathCreateMutable();
        if (!path)
            throw std::bad_alloc();
        for (const auto &[a, b, c, line, start] : arcs) {
            if (start)
                CGPathMoveToPoint(path, nullptr, a.x, a.y);
            if (line)
                CGPathAddLineToPoint(path, nullptr, c.x, c.y);
            else
                CGPathAddQuadCurveToPoint(path, nullptr, b.x, b.y, c.x, c.y);
        }
        const auto r = CGPathGetPathBoundingBox(path);
        CGPathRelease(path);
        if (CGRectIsNull(r) || CGRectIsInfinite(r) ||
            !(std::abs(CGRectGetMinX(r)) < 0x1p32 && std::abs(CGRectGetMinY(r)) < 0x1p32 &&
              std::abs(CGRectGetMaxX(r)) < 0x1p32 && std::abs(CGRectGetMaxY(r)) < 0x1p32))
            throw std::runtime_error("invalid path box");
        return {static_cast<I>(std::floor(CGRectGetMinX(r) / 2)), static_cast<I>(std::floor(CGRectGetMinY(r) / 2)),
                static_cast<I>(std::ceil(CGRectGetMaxX(r) / 2)), static_cast<I>(std::ceil(CGRectGetMaxY(r) / 2))};
    }
#endif

    // Nonnegative Bernstein polynomial on [0,1]. Lines repeat their
    // first endpoint as b, which leaves the range unchanged.
    bool covers(I boundary, bool y, int sign) const {
        constexpr I bound = I{1} << 46;
        if (boundary < -bound || boundary > bound)
            throw std::runtime_error("side outside replay range");
        const auto slack = [&](FT_Vector p) { return sign * ((y ? p.y : p.x) - 2 * boundary); };
        for (const auto &arc : arcs) {
            const I a = slack(arc.a), b = slack(arc.b), c = slack(arc.c);
            if (a < 0 || c < 0 || (b < 0 && Wide{b} * b > Wide{a} * c))
                return false;
        }
        return true;
    }
};

struct Score {
    const char *name;
    std::size_t minimal{}, loose{}, misses{};

    void check(const Trace &path, GridBox box, GlyphId id, std::size_t probe) {
        bool tight = true;
        const std::array<I, 4> sides{box.xmin, box.ymin, box.xmax, box.ymax};
        for (unsigned i = 0; i < sides.size(); ++i) {
            const int sign = i < 2 ? 1 : -1;
            if (!path.covers(sides[i], i % 2, sign)) {
                if (!misses++)
                    std::cerr << name << " first_miss_gid=" << id << " probe=" << probe << " side=" << i
                              << " value=" << sides[i] << '\n';
                return;
            }
            if (path.covers(sides[i] + sign, i % 2, sign))
                tight = false;
        }
        if (!tight && !loose)
            std::cerr << name << " first_loose_gid=" << id << " probe=" << probe << " box=" << box.xmin << ","
                      << box.ymin << "," << box.xmax << "," << box.ymax << "\n";
        ++(tight ? minimal : loose);
    }

    void print() const {
        std::cout << ' ' << name << "_minimal=" << minimal << ' ' << name << "_loose=" << loose << ' ' << name
                  << "_miss=" << misses;
    }
};

std::array<Ticks, 3> probes(const std::vector<VariationAxis> &axes) {
    std::array<Ticks, 3> positions;
    constexpr std::array<int, 3> a{8817, 5861, 12013}, b{3179, 12983, 7541};
    for (std::size_t i = 0; i < axes.size(); ++i) {
        const auto &axis = axes[i];
        const bool up = axis.maximum > axis.default_value, down = axis.minimum < axis.default_value;
        positions[0].push_back(0);
        positions[1].push_back(static_cast<std::int16_t>((up ? 1 : down ? -1 : 0) * a[i % 3]));
        positions[2].push_back(static_cast<std::int16_t>((down ? -1 : up ? 1 : 0) * b[i % 3]));
    }
    return positions;
}

// Check the profile directly at every tick against FreeType's decomposition.
// No call to grid_bounds or to a floating point extremum solver in the replay.
void sweep(const Path &path) {
    const Library library;
    const Face face(library, path);
    const VariableFont font(path);
    Reference ref(face.face, font);
    const auto &axes = font.space().axes();
    const auto w = std::find_if(axes.begin(), axes.end(), [](const auto &a) { return a.tag == "wght"; });
    if (w == axes.end())
        throw std::invalid_argument("missing weight axis");
    ClipOptions q;
    q.axis = static_cast<std::size_t>(w - axes.begin());
    q.first = w->minimum == w->default_value ? 0 : -16384;
    q.last = w->maximum == w->default_value ? 0 : 16384;
    Ticks ticks(axes.size());
    std::size_t outside{}, affected{}, instances{}, stored{}, empty{}, runs{};
    for (std::size_t i = 0; i < font.font().glyph_count(); ++i) {
        const auto id = static_cast<GlyphId>(i);
        const auto glyph = font.fixed_glyph(id);
        const auto check = clip_profile(glyph, q);
        const auto &profile = check.profile.value();
        std::vector<glyphometry::FixedPoint> points(glyph.point_count());
        std::array<bool, 4> frame_tight{}, envelope_tight{};
        std::size_t index{}, crossings{};
        const auto fail = [&](const char *what) {
            throw std::runtime_error(std::string(what) + " gid=" + std::to_string(i) +
                                     " tick=" + std::to_string(ticks[q.axis]));
        };
        for (const auto &run : profile.runs) {
            if (run.first > run.last || run.first < q.first || run.last > q.last || run.sides == ClipSides{})
                fail("invalid run");
            if (index &&
                (profile.runs[index - 1].last >= run.first ||
                 (profile.runs[index - 1].last + 1 == run.first && profile.runs[index - 1].sides == run.sides)))
                fail("overlapping or nonmaximal runs");
            ++index;
        }
        index = 0;
        for (int j = q.first; j <= q.last; ++j) {
            ticks[q.axis] = static_cast<std::int16_t>(j);
            glyph.evaluate(ticks, points);
            auto &shape = ref.load(id, ticks);
            match(glyph, points, shape);
            ++instances;
            stored += points.size();
            const Trace trace(shape);
            if (trace.arcs.empty()) {
                if (profile.frame || profile.envelope || !profile.runs.empty())
                    fail("nonempty profile");
                ++empty;
                continue;
            }
            const auto sides = [](GridBox b) { return std::array<I, 4>{b.xmin, b.ymin, b.xmax, b.ymax}; };
            const auto envelope = sides(profile.envelope.value());
            const auto frame = sides(profile.frame.value());
            std::array<bool, 4> failed{};
            for (unsigned k = 0; k < 4; ++k) {
                const int sign = k < 2 ? 1 : -1;
                const bool y = k % 2;
                if (!trace.covers(envelope[k], y, sign))
                    fail("envelope misses");
                if (!envelope_tight[k])
                    envelope_tight[k] = !trace.covers(envelope[k] + sign, y, sign);
                failed[k] = !trace.covers(frame[k], y, sign);
                if (j == q.first || j == q.last) {
                    if (failed[k])
                        fail("endpoint misses");
                    frame_tight[k] |= !trace.covers(frame[k] + sign, y, sign);
                }
            }
            if (index < profile.runs.size() && j > profile.runs[index].last)
                ++index;
            const auto actual = index < profile.runs.size() && j >= profile.runs[index].first
                                    ? profile.runs[index].sides
                                    : ClipSides{};
            if (actual != ClipSides{failed[0], failed[1], failed[2], failed[3]})
                fail("wrong side");
            crossings += actual != ClipSides{};
        }
        if (profile.frame && (std::count(frame_tight.begin(), frame_tight.end(), true) != 4 ||
                              std::count(envelope_tight.begin(), envelope_tight.end(), true) != 4))
            fail("loose box");
        if (profile.outside != crossings || profile.vertices != static_cast<std::size_t>(q.last - q.first + 1))
            fail("wrong counts");
        if (crossings) {
            ++affected;
            outside += crossings;
            runs += profile.runs.size();
            std::cout << "gid=" << id << " outside=" << crossings;
            for (const auto &[a, b, s] : profile.runs)
                std::cout << ' ' << a << ".." << b << '/' << (s.left ? "L" : "") << (s.bottom ? "B" : "")
                          << (s.right ? "R" : "") << (s.top ? "T" : "");
            std::cout << '\n';
        }
    }
    std::cout << "font=" << path.stem().string() << " glyphs=" << font.font().glyph_count()
              << " instances=" << instances << " points=" << stored << " empty=" << empty << " affected=" << affected
              << " outside=" << outside << " runs=" << runs << '\n';
}

bool run(const Path &path) {
    const Library library;
    const Face face(library, path);
    const VariableFont font(path);
    Reference ref(face.face, font);
    const auto positions = probes(font.space().axes());
    Score gm{"glyphometry"}, bbox{"bbox"}, cbox{"cbox"};
#ifdef __APPLE__
    Score cg{"cg"};
#endif
    std::size_t stored{}, empty{}, anchors{};
    for (std::size_t i = 0; i < font.font().glyph_count(); ++i) {
        const auto id = static_cast<GlyphId>(i);
        const auto glyph = font.fixed_glyph(id);
        std::vector<glyphometry::FixedPoint> points(glyph.point_count());
        for (std::size_t k = 0; k < positions.size(); ++k)
            try {
                glyph.evaluate(positions[k], points);
                auto &shape = ref.load(id, positions[k]);
                match(glyph, points, shape);
                if (!points.empty() && control_bounds(points) != freetype_box(shape, true))
                    throw std::runtime_error("control box mismatch");
                stored += points.size();
                const auto box = grid_bounds(points, glyph.flags(), glyph.ends());
                if (points.empty()) {
                    if (box)
                        throw std::logic_error("box on empty path");
                    ++empty;
                    continue;
                }
                std::size_t first = 0;
                bool anchor = false;
                for (std::size_t last : glyph.ends()) {
                    anchor |= first == last && (glyph.flags()[first] & 1);
                    first = last + 1;
                }
                if (anchor) {
                    ++anchors; // engines disagree on isolated point contours
                    continue;
                }
                const Trace trace(shape);
                if (trace.arcs.empty())
                    throw std::runtime_error("empty decomposition");
                gm.check(trace, box.value(), id, k);
                bbox.check(trace, freetype_box(shape, false), id, k);
                cbox.check(trace, freetype_box(shape, true), id, k);
#ifdef __APPLE__
                cg.check(trace, trace.apple(), id, k);
#endif
            } catch (const std::exception &e) {
                throw std::runtime_error("gid=" + std::to_string(id) + " probe=" + std::to_string(k) + " " + e.what());
            }
    }
    std::cout << "font=" << path.stem().string() << " glyphs=" << font.font().glyph_count() << " points=" << stored
              << " empty=" << empty << " anchors=" << anchors;
    gm.print();
    bbox.print();
    cbox.print();
#ifdef __APPLE__
    cg.print();
#endif
    std::cout << '\n';
    return gm.minimal && !gm.misses && !gm.loose;
}
} // namespace
int main(int argc, char **argv) try {
    if (argc == 3 && std::string_view(argv[1]) == "--sweep") {
        sweep(argv[2]);
        return 0;
    }
    if (argc != 2)
        throw std::invalid_argument("expected one variable font");
    return run(argv[1]) ? 0 : 1;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 2;
}
