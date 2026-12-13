#include "../fixtures/variable_font.hpp"
#include <glyphometry/fixed_font.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>

namespace {
using namespace glyphometry;
using fixtures::VariableCase;
using fixtures::variable_data::Bytes;
using fixtures::variable_data::put32;
using fixtures::variable_data::words;
using I = std::int32_t;
constexpr I low = std::numeric_limits<I>::min(), high = std::numeric_limits<I>::max();
using Location = std::array<std::int16_t, 2>;

void check(bool ok, const char *context) {
    if (!ok)
        throw std::runtime_error(context);
}

template <class Error = std::runtime_error, class F> void rejects(F run) {
    try {
        run();
    } catch (const Error &) {
        return;
    }
    throw std::runtime_error("expected rejection");
}

Bytes custom(I minimum, I origin, I maximum, Bytes map) {
    auto tables = fixtures::variable_tables(VariableCase::standard);
    auto &fvar = tables["fvar"];
    fvar.resize(56);
    fvar.at(13) = 0;
    put32(fvar, 20, static_cast<std::uint32_t>(minimum));
    put32(fvar, 24, static_cast<std::uint32_t>(origin));
    put32(fvar, 28, static_cast<std::uint32_t>(maximum));
    auto &avar = tables["avar"];
    avar.resize(8);
    avar.insert(avar.end(), map.begin(), map.end());
    words(avar, {0});
    return fixtures::variable_data::sfnt(tables);
}

void check_axis(const Bytes &bytes) {
    const FixedFont font(bytes);
    const VariableFont exact(bytes);
    const auto &a = font.axis(0);
    const auto &axis = exact.space().axes()[0];
    check(a.tag == axis.tag && a.minimum == axis.minimum * 65536 && a.default_value == axis.default_value * 65536 &&
          a.maximum == axis.maximum * 65536 && a.hidden == axis.hidden && a.name_id == axis.name_id, "axis record");
    const auto probe = [&](I x) {
        const auto tick = font.normalize(0, x);
        const std::array<Rational, 2> coordinates{Rational(x, 65536), 100};
        check(exact.space().normalize_f2dot14(coordinates)[0] * 16384 == tick, "rational normalization");
        const auto cell = font.preimage(0, tick, tick);
        const auto clamped = std::clamp(x, a.minimum, a.maximum);
        check(cell && cell->first <= clamped && clamped <= cell->last, "preimage contains input");
        check(font.normalize(0, cell->first) == tick && font.normalize(0, cell->last) == tick, "closed endpoints");
        check(cell->first == a.minimum || font.normalize(0, cell->first - 1) < tick, "left maximality");
        check(cell->last == a.maximum || font.normalize(0, cell->last + 1) > tick, "right maximality");
    };
    for (auto x : {low, a.minimum, a.default_value, a.maximum, high, -5, -2, -1, 0, 1, 2, 5})
        probe(x);
    std::mt19937 rng(0x7713);
    for (int i = 0; i < 1024; ++i)
        probe(static_cast<I>(rng()));
    check(font.preimage(0, -16384, 16384) == FixedRange{a.minimum, a.maximum}, "entire raw domain");
}

void intervals() {
    Bytes plateau;
    words(plateau, {6, -16384, -16384, -8192, -1, 0, 0, 4096, 0, 4097, 12000, 16384, 16384});
    check_axis(custom(low, -1, high, plateau));
    check_axis(custom(low, low, high, {0, 0}));
    check_axis(custom(low, high, high, {0, 0}));
    check_axis(custom(1, 1, 1, {0, 0}));
    const FixedFont ties(custom(-131072, 0, 131072, {0, 0}));
    check(ties.normalize(0, -5) == -1 && ties.normalize(0, -4) == 0 && ties.normalize(0, 3) == 1, "signed ties");
    const FixedFont font(custom(-257, 0, 113, plateau));
    std::vector<std::optional<FixedRange>> expected(32769);
    for (I x = -257; x <= 113; ++x) {
        const auto tick = font.normalize(0, x);
        auto &r = expected[tick + 16384];
        if (!r)
            r = FixedRange{x, x};
        r->last = x;
    }
    for (int t = -16384; t <= 16384; ++t)
        check(font.preimage(0, t, t) == expected[t + 16384], "exhaustive inverse including skipped ticks");
    check(font.preimage(0, 0, 0)->last > 0, "flat map");
    rejects<std::out_of_range>([&] { (void)font.axis(2); });
    rejects<std::out_of_range>([&] { (void)font.normalize(2, 0); });
    rejects<std::invalid_argument>([&] { (void)font.preimage(0, 1, 0); });
    rejects<std::invalid_argument>([&] { (void)font.preimage(0, -16385, 0); });
    rejects<std::invalid_argument>([&] { (void)font.preimage(0, 0, 16385); });
    plateau.at(6) = 0xc0;
    plateau.at(7) = 0;
    rejects([&] { (void)FixedFont(custom(low, 0, high, plateau)); });
}

void drawings() {
    for (auto kind : {VariableCase::standard, VariableCase::implied, VariableCase::quadratic,
                      VariableCase::coincident, VariableCase::attached, VariableCase::scaled,
                      VariableCase::rotated, VariableCase::one_sided}) {
        const auto bytes = fixtures::variable_font(kind);
        const auto font = FixedFont::borrow(bytes);
        const VariableFont full(bytes);
        for (GlyphId id : {0, 1, 2}) {
            for (unsigned scale : {1u, 16u, 65u}) {
                const auto compiled = font.fixed_glyph(id, scale);
                const FixedGlyph reference(full.glyph(id), scale);
                std::vector<FixedPoint> expected(reference.point_count()), result(compiled.point_count());
                for (Location pos : {Location{}, Location{8192, 8192}, Location{0, -1}, Location{8193, 16383},
                                     Location{-16384, -16384}, Location{16384, 16384}, Location{123, 13213}}) {
                    compiled.evaluate(pos, result);
                    reference.evaluate(pos, expected);
                    const auto once = font.draw(id, pos, scale);
                    check(once.points == expected && result == expected && once.scale == reference.scale(), "grid points");
                    check(std::ranges::equal(once.ends, reference.ends()) &&
                          std::ranges::equal(once.flags, reference.flags()), "grid topology");
                    if (pos == Location{})
                        check(font.default_drawing(id, scale).points == expected, "base drawing");
                }
            }
        }
    }
}

void batches() {
    constexpr std::array<GlyphId, 7> ids{2, 0, 1, 1, 2, 1, 0};
    std::array<std::optional<GridBox>, ids.size()> controls, traces;
    for (const auto kind : {VariableCase::standard, VariableCase::quadratic, VariableCase::implied,
                            VariableCase::coincident, VariableCase::attached, VariableCase::scaled,
                            VariableCase::rotated, VariableCase::one_sided}) {
        const FixedFont font(fixtures::variable_font(kind));
        for (const auto scale : {1u, 16u, 65u}) {
            for (Location pos : {Location{}, Location{8192, 8192}, Location{-16384, 0}, Location{0, 16384},
                                 Location{8193, 16383}, Location{-1, 12345}}) {
                font.control_boxes(ids, pos, controls, scale);
                font.trace_boxes(ids, pos, traces, scale);
                for (std::size_t i = 0; i < ids.size(); ++i) {
                    const auto glyph = font.fixed_glyph(ids[i], scale);
                    std::vector<FixedPoint> points(glyph.point_count());
                    glyph.evaluate(pos, points);
                    check(controls[i] == control_bounds(points), "batch controls");
                    check(traces[i] == grid_bounds(points, glyph.flags(), glyph.ends()), "batch trace");
                }
            }
        }
    }
    const FixedFont font(fixtures::variable_font());
    font.control_boxes({}, Location{}, {});
    font.trace_boxes({}, Location{}, {});
    rejects<std::invalid_argument>([&] { font.control_boxes(ids, Location{}, {}); });
    rejects<std::invalid_argument>([&] { font.trace_boxes({}, Location{}, traces); });
    rejects<std::invalid_argument>([&] { font.trace_boxes({}, {}, {}); });
    rejects<std::invalid_argument>([&] { font.control_boxes(ids, Location{-16385, 0}, controls); });
    rejects<std::invalid_argument>([&] { font.trace_boxes(ids, Location{}, traces, 66); });
    std::array<GlyphId, 7> invalid = ids;
    invalid.back() = 3;
    rejects<std::out_of_range>([&] { font.control_boxes(invalid, Location{}, controls); });
    for (const auto kind : {VariableCase::cycle, VariableCase::bad_attachment, VariableCase::bad_point}) {
        const FixedFont bad(fixtures::variable_font(kind));
        rejects([&] { bad.control_boxes(ids, Location{16384, 0}, controls); });
        rejects([&] { bad.trace_boxes(ids, Location{16384, 0}, traces); });
    }
}

void limits(const char *path) {
    auto bytes = fixtures::variable_font();
    const FixedFont owned(bytes);
    const VariableFont full(bytes);
    const auto mapped_full = VariableFont::map_immutable(path);
    {
        const auto borrowed = VariableFont::borrow(bytes);
        const auto check_full = [&](const VariableFont &other) {
            check(other.font().sha256() == full.font().sha256(), "full reader identity");
            check(other.font().mappings() == full.font().mappings(), "full reader mappings");
            check(other.font().names() == full.font().names(), "full reader names");
            check(other.space().instances().size() == full.space().instances().size(), "named instances");
            check(other.advance(1) == full.advance(1), "full reader advance");
        };
        check_full(borrowed);
        check_full(mapped_full);
    }
    const auto independent = FixedFont::borrow(bytes).fixed_glyph(1);
    std::fill(bytes.begin(), bytes.end(), 0);
    check(owned.draw(1, Location{}).points.size() == independent.point_count(), "owned lifetime");
    const auto mapped = FixedFont(FontFace::map_immutable(path)).fixed_glyph(1);
    std::vector<FixedPoint> a(mapped.point_count()), b(independent.point_count());
    mapped.evaluate(Location{777, 200}, a);
    independent.evaluate(Location{777, 200}, b);
    check(a == b && !a.empty(), "program outlives source");
    rejects<std::out_of_range>([&] { (void)FontFace::map_immutable(path, 1); });
    rejects<std::out_of_range>([&] { (void)owned.draw(3, Location{}); });
    rejects<std::invalid_argument>([&] { (void)owned.draw(2, {}); });
    rejects<std::invalid_argument>([&] { (void)owned.draw(2, Location{0, -16385}); });
    rejects<std::invalid_argument>([&] { (void)owned.draw(2, Location{}, 0); });
    rejects<std::invalid_argument>([&] { (void)owned.default_drawing(2, 66); });
    for (auto k : {VariableCase::bad_axis_count, VariableCase::no_axes, VariableCase::bad_offset})
        rejects([&] { (void)FixedFont(fixtures::variable_font(k)); });
    for (auto k : {VariableCase::cycle, VariableCase::bad_attachment})
        rejects([&] { (void)FixedFont(fixtures::variable_font(k)).draw(2, Location{}); });
    const FixedFont bad(fixtures::variable_font(VariableCase::bad_point));
    rejects([&] { (void)bad.draw(1, Location{16384, 0}); });
    rejects([&] { (void)bad.fixed_glyph(1); });
}
} // namespace

int main(int argc, char **argv) try {
    if (argc != 2)
        return 2;
    intervals();
    drawings();
    batches();
    limits(argv[1]);
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
