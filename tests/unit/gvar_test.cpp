#include "gvar.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace glyphometry::sfnt;
using Data = std::vector<std::uint8_t>;

void require(bool condition, const char *what) {
    if (!condition)
        throw std::runtime_error(what);
}

template <class Exception = std::runtime_error, class Action>
void rejects(const Action &action, const char *what) {
    try {
        action();
    } catch (const Exception &) {
        return;
    }
    throw std::runtime_error(what);
}

void word(Data &out, unsigned value) {
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
}

void offset(Data &out, std::size_t value) {
    word(out, static_cast<unsigned>(value >> 16));
    word(out, static_cast<unsigned>(value));
}

// Two glyphs. Glyph zero has no data. The other has one private point list.
Data table(Data payload) {
    Data data{0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1};
    offset(data, 32);
    offset(data, 0);
    offset(data, 0);
    offset(data, 10 + payload.size());
    word(data, 1);
    word(data, 10);
    word(data, static_cast<unsigned>(payload.size()));
    word(data, 0xa000);
    word(data, 8192);
    data.insert(data.end(), payload.begin(), payload.end());
    return data;
}

void scalar() {
    const Rational half(1, 2);
    std::array<TupleAxis, 2> support{{{0, half, 1}, {-1, -half, 0}}};
    const auto at = [&](Rational x, Rational y) {
        return tuple_scalar(support, std::array{x, y});
    };
    require(at(half, -half) == 1 && at(0, -half) == 0 && at(half, 0) == 0, "peak and ends");
    require(at(Rational(3, 4), Rational(-1, 3)) == Rational(1, 3), "product of two decreasing factors");
    require(at(Rational(1, 3), Rational(-3, 4)) == Rational(1, 3), "product of two increasing factors");
    support[1] = {-1, 0, 1};
    require(at(half, 1) == 1, "zero peak ignores axis");
    support[1] = {-1, half, 1};
    require(at(half, 0) == 1, "nonzero peak with a cross-zero extent ignores axis");
    support[1] = {1, half, 1};
    require(at(half, -1) == 1, "out-of-order extent ignores axis");
    support[0] = {half, half, half};
    require(at(half, 0) == 1 && at(0, 0) == 0 && at(1, 0) == 0, "singleton support");
    rejects<std::invalid_argument>([&] { (void)tuple_scalar(support, {}); }, "wrong scalar dimension");
}

void shared_and_private() {
    // Shared peak (1/2, -1). Tuple 0 uses shared points, including point
    // one twice. Tuple 1 overrides them with a private all-points marker.
    const Data shared{5, 1, 1, 0, 0x82, 0, 2, 0, 2, 0, 4};
    const Data first{
        2, 2, 3, 2, 0x40, 1, 44, 0xc0, 0xff, 0xfe, 0xee, 0x90, // x = 2, 3, 2, 300, -70000
        3, 1, 2, 5, 7, 0x80                                     // y = 1, 2, 5, 7, 0
    };
    const Data second{0, 0x8c, 0x8b, 0, 0xfa};
    Data glyph;
    word(glyph, 0x8002);
    word(glyph, 24);
    word(glyph, static_cast<unsigned>(first.size()));
    word(glyph, 0x4000); // shared peak, explicit extent
    for (unsigned value : {0u, 0xc000u, 16384u, 0u})
        word(glyph, value);
    word(glyph, static_cast<unsigned>(second.size()));
    word(glyph, 0xa000);
    word(glyph, 0xe000);
    word(glyph, 0);
    for (const auto *block : {&shared, &first, &second})
        glyph.insert(glyph.end(), block->begin(), block->end());
    if (glyph.size() % 2)
        glyph.push_back(0); // short offsets are stored in pairs of bytes

    Data data{0, 1, 0, 0, 0, 2, 0, 1, 0, 0, 0, 24, 0, 1, 0, 0};
    offset(data, 28);
    word(data, 0);
    word(data, static_cast<unsigned>(glyph.size() / 2));
    word(data, 8192);
    word(data, 0xc000);
    data.insert(data.end(), glyph.begin(), glyph.end());
    const Gvar parser({data}, 2, 1);
    const std::vector<Point> base{{40, 1}, {30, 5}, {17, 8}, {0, 5}, {0, 1}, {1, 0}, {7, 7}, {}, {}};
    const std::array<unsigned, 3> ends{3, 6, 8};
    std::size_t budget = 30;
    const auto tuples = parser.decode(0, base, ends, false, budget);
    require(tuples.size() == 2 && budget == 0, "short offsets and shared peak");
    const auto &a = tuples[0], &b = tuples[1];
    require(tuple_scalar(a.support, std::array<Rational, 2>{Rational(3, 4), Rational(-1, 2)}) == Rational(1, 4),
            "shared intermediate support");
    require(b.support[0].start == Rational(-1, 2) && b.support[0].end == 0 && b.support[1].peak == 0,
            "embedded negative peak");
    require(a.deltas[0] == Point{5, 0} && a.deltas[1] == Point{5, 3}, "wraparound and duplicate indices");
    require(a.deltas[2] == Point{Rational(37, 10), 0}, "exact IUP, tied base coordinates with unequal deltas");
    require(a.deltas[3] == Point{2, 5}, "second direct reference");
    for (unsigned i : {4u, 5u, 6u})
        require(a.deltas[i] == Point{300, 7}, "one reference translates its entire contour");
    require(a.deltas[7] == Point{} && a.deltas[8] == Point{}, "unreferenced contour");
    require(a.deltas[9] == Point{-70000, 0} && a.deltas[10] == Point{}, "phantom points never interpolate");
    require(b.deltas[1] == Point{} && b.deltas[12] == Point{0, -6}, "private points override shared points");

    budget = 29;
    rejects<Unsupported>([&] { (void)parser.decode(0, base, ends, false, budget); }, "variation budget exceeded");
    require(budget == 29, "budget on failure");
}

// Compare the linear contour walk with independent nearest-neighbor
// searches for every nonempty subset of six explicitly moved points.
void all_reference_patterns() {
    constexpr unsigned n = 6;
    const std::array<Point, n> base{{{0, 2}, {7, 2}, {0, 4}, {-3, -1}, {2, 4}, {6, 7}}};
    const std::array<unsigned, 1> ends{n - 1};
    const std::array<int, n> dx{-3, 0, 5, -1, 0, 9}, dy{4, 4, -2, 7, 6, 0};
    for (unsigned bits = 1; bits < (1u << n); ++bits) {
        const auto stored = [&](unsigned i) { return (bits & (1u << i)) != 0; };
        Data indices;
        for (unsigned i = 0; i < n; ++i)
            if (stored(i))
                indices.push_back(static_cast<std::uint8_t>(i));
        const auto count = static_cast<std::uint8_t>(indices.size());
        const auto run = static_cast<std::uint8_t>(count - 1);
        Data payload{count, run};
        unsigned prev = 0;
        for (const auto i : indices) {
            payload.push_back(static_cast<std::uint8_t>(i - prev));
            prev = i;
        }
        for (const auto *values : {&dx, &dy}) {
            payload.push_back(run);
            for (const auto i : indices)
                payload.push_back(static_cast<std::uint8_t>((*values)[i]));
        }
        const auto bytes = table(payload);
        const Gvar parser({bytes}, 1, 2);
        std::size_t budget = n + 5;
        const auto tuples = parser.decode(1, base, ends, false, budget);
        for (unsigned i = 0; i < n; ++i) {
            unsigned a = i, b = i;
            while (!stored(a))
                a = (a + n - 1) % n;
            while (!stored(b))
                b = (b + 1) % n;
            const auto expected = [&](Rational Point::*axis, const auto &d) -> Rational {
                if (base[a].*axis == base[b].*axis)
                    return d[a] == d[b] ? d[a] : 0;
                const Rational t = (base[i].*axis - base[a].*axis) / (base[b].*axis - base[a].*axis);
                return d[a] + (d[b] - d[a]) * std::clamp(t, Rational(0), Rational(1));
            };
            require(tuples.at(0).deltas.at(i) == Point{expected(&Point::x, dx), expected(&Point::y, dy)},
                    "cyclic interpolation does not match nearest explicit neighbors");
        }
    }
}

void component_offsets() {
    const auto bytes = table({2, 1, 1, 3, 1, 4, 5, 0x81});
    const Gvar parser({bytes}, 1, 2);
    const std::array<Point, 3> components{};
    std::size_t budget = 8;
    require(parser.decode(0, components, {}, true, budget).empty() && budget == 8, "empty glyph program");
    const auto tuples = parser.decode(1, components, {}, true, budget);
    const auto &t = tuples.at(0);
    require(t.support[0].start == 0 && t.support[0].peak == Rational(1, 2) &&
            t.support[0].end == Rational(1, 2), "inferred region");
    require(tuple_scalar(t.support, std::array<Rational, 1>{1}) == 0, "outside inferred region");
    require(t.deltas.size() == 7 && t.deltas[1] == Point{4, 0} && t.deltas[4] == Point{5, 0},
            "component and advance phantom adjustments");
    require(t.deltas[0] == Point{} && t.deltas[2] == Point{}, "no component IUP");
    rejects<std::out_of_range>([&] { (void)parser.decode(2, components, {}, true, budget); }, "unknown glyph");
}

void extended_counts() {
    Data payload{0x80, 128, 127, 0};
    payload.insert(payload.end(), 127, 1);
    payload.insert(payload.end(), {0xbf, 0xbe, 0, 0x80, 0xbf, 0xbf});
    const auto bytes = table(payload);
    const Gvar parser({bytes}, 1, 2);
    std::size_t budget = 133;
    const std::vector<Point> base(128);
    const std::array<unsigned, 1> ends{127};
    const auto sets = parser.decode(1, base, ends, false, budget);
    const auto &d = sets.at(0).deltas;
    require(d[0] == Point{} && d[126] == Point{} && d[127] == Point{-128, 0}, "extended point count");
    require(d[128] == Point{} && budget == 0, "untouched phantoms");

    // Five entries for just the first phantom. Account for the extra
    // reference, and sum signed deltas in a wider representation.
    const auto repeated = table({5, 4, 0, 0, 0, 0, 0, 0x44, 0x80, 0, 0x80, 0, 0x80, 0, 0x80, 0, 0x80, 0, 0x84});
    const Gvar packed({repeated}, 1, 2);
    budget = 5;
    rejects<Unsupported>([&] { (void)packed.decode(1, {}, {}, false, budget); }, "duplicate reference budget");
    budget = 6;
    require(packed.decode(1, {}, {}, false, budget).at(0).deltas[0].x == -163840 && !budget,
            "repeated signed deltas");
    budget = 6;
    require(packed.decode_grid(1, 0, {}, false, budget).at(0).deltas[0].x == -163840 && !budget,
            "grid duplicate references");
}

void contracts() {
    const auto valid = table({0, 0x83, 0x83});
    const auto parse = [](const Data &bytes) {
        std::size_t budget = 256;
        const Gvar parser({bytes}, 1, 2);
        (void)parser.decode(1, {}, {}, false, budget);
    };
    parse(valid);
    for (std::size_t n = 0; n < valid.size(); ++n) {
        auto short_table = valid;
        short_table.resize(n);
        rejects([&] { parse(short_table); }, "truncated gvar table");
    }
    const auto change = [&](std::size_t i, std::uint8_t value) {
        auto broken = valid;
        broken.at(i) = value;
        rejects([&] { parse(broken); }, "malformed gvar header");
    };
    change(1, 2);      // version
    change(5, 2);      // axis count
    change(7, 1);      // shared tuple overlaps header
    change(13, 3);     // glyph count
    change(15, 2);     // reserved offset flag
    change(19, 10);    // data overlaps offsets
    change(23, 1);     // descending offsets
    change(32, 0x10);  // reserved count flag
    change(33, 0);     // empty tuple collection
    change(35, 8);     // embedded coordinates overlap data
    change(37, 2);     // tuple payload ends before y deltas
    change(38, 0x20);  // missing shared tuple
    change(38, 0x80);  // no source of point numbers
    change(38, 0xb0);  // reserved tuple flag

    const auto bad = [&](Data payload) {
        rejects([&] { parse(table(std::move(payload))); }, "malformed packed data");
    };
    bad({0x80, 0, 0x83, 0x83});
    bad({1, 1, 0, 0, 0x80, 0x80});
    bad({1, 0, 4, 0x80, 0x80});
    bad({0, 0x84, 0x83});
    bad({0, 0x83, 0x84});
    bad({0, 0x83, 0x83, 1});
    bad({0, 0x83, 0xc0, 0});
    const Gvar parser({valid}, 1, 2);
    const std::array<Point, 2> base{};
    const std::array<unsigned, 2> wrong{1, 0};
    std::size_t budget = 20;
    rejects([&] { (void)parser.decode(1, base, wrong, false, budget); }, "descending contour ends");
    rejects([&] { (void)parser.decode(1, base, {}, false, budget); }, "missing contour ends");
    rejects([&] { (void)parser.decode(1, base, wrong, true, budget); }, "composite with contour ends");
}

} // namespace

int main() {
    try {
        scalar();
        shared_and_private();
        all_reference_patterns();
        component_offsets();
        extended_counts();
        contracts();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
