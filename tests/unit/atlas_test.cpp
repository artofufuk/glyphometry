#include "../fixtures/variable_font.hpp"
#include <glyphometry/atlas.hpp>
#include <glyphometry/glyph_math.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

namespace {
using namespace glyphometry;
using fixtures::VariableCase;
using fixtures::variable_data::Bytes;
using I = std::int32_t;
using U = std::uint64_t;
using Box = std::optional<GridBox>;
constexpr I low = std::numeric_limits<I>::min(), high = std::numeric_limits<I>::max();
constexpr I width = 112 * 65536 + 32768;

void check(bool passed, const char *message) {
    if (!passed)
        throw std::runtime_error(message);
}

template <class F> void rejects(F f) {
    try {
        f();
    } catch (const std::logic_error &) {
        return;
    }
    throw std::runtime_error("invalid request was accepted");
}

Bytes stem(VariableCase kind, I first, I origin, I last, std::initializer_list<int> map) {
    using namespace fixtures::variable_data;
    auto tables = fixtures::variable_tables(kind);
    auto &axes = tables["fvar"];
    axes.resize(56);
    axes.at(13) = 0; // Drop named instances before changing the axis.
    put32(axes, 20, static_cast<std::uint32_t>(first));
    put32(axes, 24, static_cast<std::uint32_t>(origin));
    put32(axes, 28, static_cast<std::uint32_t>(last));
    auto &avar = tables["avar"];
    avar.resize(8);
    words(avar, map);
    words(avar, {0});
    return fixtures::variable_data::sfnt(tables);
}

// Use the rational evaluator and extrema, including implied quadratic joins.
Box measure(const VariableGlyph &glyph, std::span<const Rational> location, unsigned scale) {
    const auto box = bounds(glyph.sample(location, {OutlinePrecision::fixed_26_6, scale}));
    if (!box)
        return {};
    check(box->exact, "quadratic extrema must be exact");
    const auto floor = [scale](Rational x) {
        x *= 64 * scale;
        const auto n = x.convert_to<std::int64_t>();
        return n - (x < n);
    };
    return GridBox{floor(box->xmin), floor(box->ymin), -floor(-box->xmax), -floor(-box->ymax)};
}

Box merge(Box a, Box b) {
    if (!a || !b)
        return a ? a : b;
    return GridBox{std::min(a->xmin, b->xmin), std::min(a->ymin, b->ymin),
                   std::max(a->xmax, b->xmax), std::max(a->ymax, b->ymax)};
}

void include(AtlasRun &run, GlyphId id, GridBox f, GridBox b) {
    const auto probe = [&](AtlasEdge edge, Rational overflow) {
        if (overflow > run.padding ||
            (overflow == run.padding && overflow > 0 && std::tie(id, edge) < std::tie(run.glyph, run.edge)))
            run = {run.range, overflow.convert_to<U>(), id, edge};
    };
    probe(AtlasEdge::top, Rational(b.ymax) - f.ymax);
    probe(AtlasEdge::right, Rational(b.xmax) - f.xmax);
    probe(AtlasEdge::bottom, Rational(f.ymin) - b.ymin);
    probe(AtlasEdge::left, Rational(f.xmin) - b.xmin);
}

U size(FixedRange r) {
    return static_cast<U>(std::int64_t{r.last} - r.first + 1);
}

bool better(AtlasBand a, AtlasBand b) {
    return size(a.range) > size(b.range) || (size(a.range) == size(b.range) && a.range.first < b.range.first);
}

// Enumerate every consecutive interval. A budget can change the answer
// only at an attained maximum. Check both sides of each such breakpoint.
void query_oracle(const AtlasProfile &p, const std::vector<AtlasRun> &points) {
    std::map<U, AtlasBand> candidates;
    for (std::size_t i = 0; i < points.size(); ++i) {
        U required = 0;
        for (std::size_t j = i; j < points.size(); ++j) {
            required = std::max(required, points[j].padding);
            const AtlasBand band{{points[i].range.first, points[j].range.last}, required};
            const auto [it, added] = candidates.emplace(required, band);
            if (!added && better(band, it->second))
                it->second = band;
        }
    }
    std::optional<AtlasBand> best;
    std::vector<AtlasBand> frontier;
    for (const auto &[padding, band] : candidates) {
        if (padding)
            check(p.widest(padding - 1) == best, "widest immediately below breakpoint");
        if (!best || better(band, *best)) {
            best = band;
            frontier.push_back(band);
        }
        check(p.widest(padding) == best, "widest at breakpoint");
    }
    check(p.frontier == frontier && p.widest(UINT64_MAX) == best, "complete padding frontier");
    for (U n = 1; n <= points.size(); ++n) {
        const auto it = std::find_if(candidates.begin(), candidates.end(),
                                     [&](const auto &row) { return size(row.second.range) >= n; });
        check(it != candidates.end() && p.fit(n) == it->second, "minimum padding for consecutive values");
    }
    check(!p.fit(points.size() + 1) && !p.fit(UINT64_MAX), "unattainable count");
    rejects([&] { (void)p.fit(0); });
}

AtlasProfile compare(const FixedFont &font, const VariableFont &ref,
                     const std::vector<AtlasSlot> &slots, const AtlasOptions &o) {
    const auto result = atlas_profile(font, slots, o);
    check(result.stop_reason == StopReason::none && result.profile.has_value(), "missing atlas profile");
    const auto &p = *result.profile;
    check(p.scale == 64 * o.ppem_scale && p.slots.size() == slots.size(), "slot metadata");

    std::vector<Rational> user;
    for (std::size_t i = 0; i < ref.space().axes().size(); ++i)
        user.push_back(o.fixed.empty() ? ref.space().axes()[i].default_value : Rational(o.fixed[i], 65536));
    std::vector<AtlasRun> points;
    std::vector<std::vector<Rational>> locations;
    std::set<Rational> ticks;
    for (std::int64_t i = o.range.first; i <= o.range.last; ++i) {
        const auto x = static_cast<I>(i);
        points.push_back({{x, x}});
        user[o.axis] = Rational(x, 65536);
        locations.push_back(ref.space().normalize_f2dot14(user));
        ticks.insert(locations.back()[o.axis]);
    }
    check(p.positions == ticks.size(), "count only reachable ticks");
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto &slot = slots[i];
        const auto glyph = ref.glyph(slot.glyph);
        std::vector<Box> boxes;
        Box envelope;
        for (const auto &location : locations) {
            boxes.push_back(measure(glyph, location, o.ppem_scale));
            envelope = merge(envelope, boxes.back());
        }
        const auto frame = slot.frame ? slot.frame : merge(boxes.front(), boxes.back());
        check(p.slots[i] == AtlasBounds{slot.glyph, frame, envelope}, "frame, envelope or slot order");
        for (std::size_t j = 0; j < boxes.size(); ++j)
            if (boxes[j])
                include(points[j], slot.glyph, frame.value(), *boxes[j]);
    }
    std::vector<AtlasRun> runs;
    for (const auto &point : points) {
        if (!runs.empty() && runs.back().padding == point.padding && runs.back().glyph == point.glyph &&
            runs.back().edge == point.edge)
            runs.back().range.last = point.range.last;
        else
            runs.push_back(point);
    }
    check(p.runs == runs, "padding and witness partition");
    query_oracle(p, points);
    return p;
}

void ranges() {
    // The final two distinct design values collapse onto one weight.
    // At 30 units of padding both two-value bands fit, switching the
    // winner from the right end to the left without increasing its width.
    const auto bytes = stem(VariableCase::standard, 0, 0, 4,
                            {5, -16384, -16384, 0, 0, 8192, 8192, 12288, 16384, 16384, 16384});
    const FixedFont font(bytes);
    const VariableFont ref(bytes);
    const AtlasOptions q{0, {0, 4}, {low, width}};
    const auto p = compare(font, ref, {{2, {}}, {1, {}}, {0, {}}}, q);
    check(p.frontier == std::vector<AtlasBand>{{{3, 4}, 0}, {{0, 1}, 30 * 64}, {{0, 4}, 60 * 64}},
          "equal-width tie changed the earliest safe band");
    check(p.runs.at(1).glyph == 1 && p.runs.at(1).edge == AtlasEdge::top, "tied glyph priority");

    // The top of glyph 1 ties the constant left overflow of glyph 2 only
    // at the middle setting. The witness changes, the optimum does not.
    const GridBox shifted{p.slots.at(0).envelope.value().xmin + 60 * 64, 0, 1000 * 64, 600 * 64};
    const auto tied_slots = compare(font, ref, {{2, shifted}, {1, {}}}, q);
    check(tied_slots.runs.size() == 3 && tied_slots.runs.at(1).glyph == 1 &&
              tied_slots.frontier == std::vector<AtlasBand>{{{0, 4}, 60 * 64}},
          "constant requirement with changing witness");
    compare(font, ref, {{0, GridBox{0, 0, 0, 0}}}, q);
    const GridBox tied{40 * 64 + 1, 1, 240 * 64 - 1, 500 * 64 - 1};
    const auto exact = compare(font, ref, {{1, tied}}, {0, {0, 0}, {}});
    check(exact.runs.front().edge == AtlasEdge::left, "edge priority");
    constexpr auto min = std::numeric_limits<std::int64_t>::min();
    const auto wide = compare(font, ref, {{1, GridBox{min, 0, min, 600 * 64}}}, q);
    check(wide.runs.front().padding > INT64_MAX, "full-width unsigned padding");
}

void variations() {
    // The peak at tick 8192 lies strictly between the only two encodable
    // settings. Counting it would allocate an extra 60 font units.
    const auto sparse = stem(VariableCase::standard, 0, 0, 1, {0});
    const auto two = compare(FixedFont(sparse), VariableFont(sparse), {{1, {}}}, {0, {0, 1}, {0, width}});
    check(two.positions == 2 && two.fit(2).value().padding == 0, "unreachable interior peak");

    for (auto kind : {VariableCase::implied, VariableCase::quadratic, VariableCase::rotated,
                      VariableCase::attached, VariableCase::scaled, VariableCase::one_sided}) {
        const auto bytes = stem(kind, -19, 0, 53,
                                {5, -16384, -16384, 0, 0, 4096, 0, 8192, 8192, 16384, 16384});
        const FixedFont font(bytes);
        const VariableFont ref(bytes);
        compare(font, ref, {{2, {}}, {0, {}}, {1, {}}}, {0, {-19, 53}, {high, width}, 3});
        compare(font, ref, {{1, GridBox{2600, 0, 28200, 52500}}, {2, {}}}, {0, {3, 46}, {0, width}, 2});
        compare(font, ref, {{1, {}}, {2, {}}}, {1, {width - 70, width + 28}, {19, high}});
    }
    const auto bytes = stem(VariableCase::standard, low, 0, high, {0});
    const FixedFont font(bytes);
    const VariableFont ref(bytes);
    const std::array empty{AtlasSlot{0, {}}};
    const auto all = atlas_profile(font, empty, {0, {low, high}, {}}).profile.value();
    const AtlasBand full{{low, high}, 0};
    check(full.count() == (U{1} << 32) && all.positions == 32769 && all.fit(full.count()) == full &&
              !all.fit(full.count() + 1) && all.widest(0) == full, "full 32-bit design interval");
    for (auto r : {FixedRange{low, low + 4}, FixedRange{high - 4, high}})
        compare(font, ref, {{1, {}}}, {0, r, {}});
}

void limits() {
    const FixedFont font(fixtures::variable_font());
    const std::array slots{AtlasSlot{1, {}}, AtlasSlot{2, {}}};
    const I base = 400 * 65536;
    const AtlasOptions q{0, {base, base + 9000}, {}};
    const auto full = atlas_profile(font, slots, q);
    check(full.profile.has_value() && full.stats.work > 1, "budget baseline");
    const auto exact = atlas_profile(font, slots, q, {.max_segments = 10, .max_work = full.stats.work});
    check(exact.profile && exact.stats.left_segments == 15, "per-glyph segment limit and exact budget");
    const auto stopped = [&](ComparisonLimits limits, StopReason reason, std::stop_token token = {}) {
        const auto result = atlas_profile(font, slots, q, limits, token);
        check(!result.profile && result.stop_reason == reason, "partial result escaped");
    };
    stopped({.max_work = full.stats.work - 1}, StopReason::work_limit);
    stopped({.max_contours = 1}, StopReason::contour_limit);
    stopped({.max_segments = 4}, StopReason::segment_limit);
    stopped({.max_coordinate_bits = 1}, StopReason::coordinate_bits);
    std::stop_source cancel;
    cancel.request_stop();
    stopped({}, StopReason::cancelled, cancel.get_token());
    rejects([&] { (void)atlas_profile(font, {}, q); });
    rejects([&] { (void)atlas_profile(font, std::array{slots[0], slots[0]}, q); });
    rejects([&] { (void)atlas_profile(font, std::array{AtlasSlot{3, {}}}, q); });
    rejects([&] { (void)atlas_profile(font, std::array{AtlasSlot{1, GridBox{3, 1, 2, 4}}}, q); });
    for (const auto &bad : {AtlasOptions{2, q.range, {}}, AtlasOptions{0, {base, base - 1}, {}},
                            AtlasOptions{0, {low, base}, {}}, AtlasOptions{0, {base, high}, {}},
                            AtlasOptions{0, q.range, {base}}, AtlasOptions{0, q.range, {0, high}},
                            AtlasOptions{0, q.range, {}, 0}, AtlasOptions{0, q.range, {}, 66}})
        rejects([&] { (void)atlas_profile(font, slots, bad); });
}

void raleway(const char *path) {
    const FixedFont font(path);
    const VariableFont ref(path);
    const auto start = font.preimage(0, 16158, 16158).value().first;
    const GridBox frame{2 * 64, 573 * 64, 536 * 64, 858 * 64};
    const auto p = compare(font, ref, {{1043, frame}}, {0, {start - 3, start + 3}, {}});
    check(p.safe_ranges(0) == std::vector<FixedRange>{{start - 3, start - 1}}, "safe settings");
    const auto cost = p.required({start - 2, start});
    check(cost.glyph == 1043 && cost.edge == AtlasEdge::bottom && cost.range == FixedRange{start, start} &&
              cost.padding > 0, "clipped worst witness");
    check(p.safe_ranges(cost.padding) == std::vector<FixedRange>{{start - 3, start + 3}}, "join safe runs");
    check(p.required({start - 1, start - 1}).padding == 0, "last safe setting");
    rejects([&] { (void)p.required({start - 4, start}); });
    rejects([&] { (void)p.required({start, start + 4}); });
    rejects([&] { (void)p.required({start, start - 1}); });
    check(p.runs.size() == 2 && !p.runs.front().padding && p.runs.back().range.first == start &&
              p.runs.back().edge == AtlasEdge::bottom, "Raleway narrow crossing");
}
} // namespace

int main(int argc, char **argv) try {
    if (argc != 2)
        return 2;
    ranges();
    variations();
    limits();
    raleway(argv[1]);
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
