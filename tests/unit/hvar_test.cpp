#include "../fixtures/variable_font.hpp"
#include <glyphometry/variable.hpp>
#include "hvar.hpp"
#include <glyphometry/font.hpp>

#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace glyphometry::sfnt;
using Data = std::vector<std::uint8_t>;
using Position = std::array<Rational, 2>;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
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

void append(Data &data, std::uint32_t value, unsigned width) {
    while (width)
        data.push_back(static_cast<std::uint8_t>(value >> (8 * --width)));
}

// Two axes. Region A ramps from x = 0 to x = 1. B peaks at (1/2,-1)
// and falls to zero at x = 1. C depends only on positive y.
Data sample() {
    Data data(20);
    data[1] = 1;
    data[7] = 20;
    append(data, 1, 2);
    append(data, 20, 4);
    append(data, 3, 2);
    append(data, 60, 4);
    append(data, 80, 4);
    append(data, 0, 4); // null outer subtable
    append(data, 2, 2);
    append(data, 3, 2);
    for (int v : {0, 2, 2, 0, 0, 0,  0, 1, 2, -2, -2, 0,  0, 0, 0, 0, 2, 2})
        append(data, static_cast<std::uint16_t>(v * 8192), 2);

    // First subtable uses a signed 16-bit delta followed by two signed
    // bytes. Its column order differs from the region list.
    for (unsigned field : {2u, 1u, 3u, 1u, 0u, 2u})
        append(data, field, 2);
    append(data, 300, 2);
    append(data, static_cast<std::uint8_t>(-7), 1);
    append(data, 3, 1);
    append(data, static_cast<std::uint16_t>(-350), 2);
    append(data, 32, 1);
    append(data, static_cast<std::uint8_t>(-7), 1);

    // Second subtable uses one 32-bit and one 16-bit delta.
    for (unsigned field : {1u, 0x8001u, 2u, 0u, 2u})
        append(data, field, 2);
    append(data, static_cast<std::uint32_t>(-70000), 4);
    append(data, 6789, 2);
    return data;
}

Data mapped(unsigned format, unsigned width, unsigned bits, const std::vector<unsigned> &entries) {
    auto data = sample();
    data[11] = static_cast<std::uint8_t>(data.size());
    append(data, format, 1);
    append(data, ((width - 1) << 4) | (bits - 1), 1);
    append(data, static_cast<unsigned>(entries.size()), format ? 4 : 2);
    for (const auto value : entries)
        append(data, value, width);
    return data;
}

void implicit_indices() {
    const auto data = sample();
    const Hvar h({data}, 2);
    const Position p{Rational(3, 4), Rational(-1, 3)};
    require(h.advance_delta(0, Position{}) == 0, "default advance");
    require(h.advance_delta(0, p) == Rational(179, 4), "exact multi-axis delta and column reordering");
    require(h.advance_delta(1, p) == Rational(-103, 3), "negative intermediate-region delta");
    require(h.advance_delta(1, Position{1, 1}) == 25, "implicit second row");
    require(h.advance_delta(0, Position{Rational(1, 2), -1}) == Rational(593, 2), "intermediate peak");
    rejects([&] { (void)h.advance_delta(2, p); }, "invalid implicit row");
    rejects<std::invalid_argument>([&] { (void)h.advance_delta(0, {}); }, "wrong dimension");
}

void explicit_indices() {
    for (unsigned width = 1; width <= 4; ++width) {
        const unsigned bits = std::array<unsigned, 4>{2, 9, 11, 16}[width - 1];
        const auto data = mapped(0, width, bits, {1, 0, (2u << bits) | 1u, 1u << bits});
        const Hvar h({data}, 2);
        require(h.advance_delta(0, Position{1, 1}) == 25, "mapped second row");
        require(h.advance_delta(1, Position{1, 1}) == -4, "mapped first row");
        require(h.advance_delta(2, Position{1, 1}) == 0, "null outer ignores inner");
        require(h.advance_delta(3, Position{1, 0}) == -70000, "long word");
        require(h.advance_delta(100, Position{0, 1}) == 6789, "last mapping applies to remaining glyphs");
    }
    const auto data = mapped(1, 4, 16, {0, 0xffffffffu});
    const Hvar h({data}, 2);
    require(h.advance_delta(0, Position{1, 1}) == -4, "32-bit mapping count");
    require(h.advance_delta(1, Position{1, 1}) == 0, "no variation sentinel");
    const auto duplicate = mapped(0, 1, 2, {1, 1});
    const Hvar common({duplicate}, 2);
    require(common.advance_delta(0, Position{1, 1}) == common.advance_delta(1, Position{1, 1}),
            "shared row");
}

void fit_runs() {
    using fixtures::VariableCase;
    using Ranges = std::vector<MeasureInterval>;
    const std::array<GlyphId, 2> repeated{1, 1};
    const VariableFont phantom(fixtures::variable_font());
    AdvanceFitOptions query{"wght", {100, 1000}, {800, 800}, {}};
    auto fit = phantom.fit_advances(repeated, query).fit.value();
    require(fit.extent == MeasureInterval{800, 1000} && fit.solutions == Ranges{{100, 400}}, "flat advance");
    query.target = {900, 900};
    require(phantom.fit_advances(repeated, query).fit->solutions == Ranges{{800, 800}}, "exact target");
    query.target = {1001, 1100};
    require(phantom.fit_advances(repeated, query).fit->solutions.empty(), "impossible target");
    query.target = {0, 0};
    require(phantom.fit_advances({}, query).fit->solutions == Ranges{{100, 1000}}, "empty run");
    query.range = {800, 800};
    query.target = {900, 900};
    require(phantom.fit_advances(repeated, query).fit->solutions == Ranges{{800, 800}}, "point slice");

    auto tables = fixtures::variable_tables(VariableCase::standard);
    tables["HVAR"] = mapped(0, 1, 2, {0, 1, 0});
    const VariableFont font(fixtures::variable_data::sfnt(tables));
    const std::array<GlyphId, 1> one{0};
    query = {"wght", {400, 1000}, {500, 500}, {{"wdth", 75}}};
    fit = font.fit_advances(one, query).fit.value();
    require(fit.extent == MeasureInterval{393, Rational(1393, 2)}, "HVAR peak or endpoint missed");
    require(fit.solutions.size() == 2 && fit.solutions[0].upper < 800 && fit.solutions[1].lower > 800,
            "nonmonotone solutions");
    for (const auto &[lo, hi] : fit.solutions)
        require(lo == hi && font.advance(0, {{"wght", lo}, {"wdth", 75}}) == 500, "wrong inverse");
    query.target = {600, 700};
    require(font.fit_advances(one, query).fit->solutions.size() == 1, "did not merge across peak");
    query.target = {Rational(1393, 2), Rational(1393, 2)};
    require(font.fit_advances(one, query).fit->solutions == Ranges{{800, 800}}, "double-counted peak");

    // A plateau of the avar map has an interval as the inverse of a point.
    auto &map = tables["avar"];
    map.clear();
    fixtures::variable_data::words(map, {1, 0, 0, 2, 5, -16384, -16384, 0, 0, 4096, 8192,
                                        12288, 8192, 16384, 16384, 3, -16384, -16384, 0, 0, 16384, 16384});
    const VariableFont plateau(fixtures::variable_data::sfnt(tables));
    query.range = {600, 900};
    require(plateau.fit_advances(one, query).fit->solutions == Ranges{{600, 850}}, "clipped plateau");
    query.range = {650, 750};
    require(plateau.fit_advances(one, query).fit->solutions == Ranges{{650, 750}}, "constant normalized range");

    query.range = {100, 1000};
    const std::array<GlyphId, 4> mixed{1, 2, 2, 0};
    for (const auto &width : {75, 81, 100, 113, 125}) {
        query.fixed["wdth"] = width;
        query.target = {2750, 2861};
        fit = font.fit_advances(mixed, query).fit.value();
        for (int w = 100; w <= 1000; ++w) {
            const auto x = font.space().normalize_tags({{"wdth", width}, {"wght", w}});
            Rational total = 0;
            for (auto id : mixed)
                total += font.advance_at(id, x);
            bool in = false;
            for (const auto &[lo, hi] : fit.solutions)
                in |= lo <= w && w <= hi;
            require(in == (2750 <= total && total <= 2861), "band test disagrees with direct advances");
            require(fit.extent.lower <= total && total <= fit.extent.upper, "width outside extrema");
            std::size_t i = 1;
            while (fit.profile.at(i).normalized < x[0])
                ++i;
            const auto &a = fit.profile[i - 1], &b = fit.profile[i];
            require(a.advance + (x[0] - a.normalized) * (b.advance - a.advance) /
                                     (b.normalized - a.normalized) == total, "slope sweep disagrees with direct sum");
        }
    }
    // Region B ends at its interior peak. It must be rejected when
    // active, but may be ignored at wdth = 100.
    tables["HVAR"][60] = 32;
    const VariableFont jump(fixtures::variable_data::sfnt(tables));
    query.fixed["wdth"] = 75;
    rejects<Unsupported>([&] { (void)jump.fit_advances(one, query); }, "discontinuous region");
    query.fixed["wdth"] = 100;
    require(jump.fit_advances(one, query).fit.has_value(), "inactive jump");
    ComparisonLimits limits;
    limits.max_work = 1;
    const auto stopped = font.fit_advances(one, query, limits);
    require(!stopped.fit && stopped.stop_reason == StopReason::work_limit, "partial fit");
    std::stop_source source;
    source.request_stop();
    require(font.fit_advances(one, query, {}, source.get_token()).stop_reason == StopReason::cancelled, "cancelled fit");
    rejects<std::out_of_range>([&] { (void)font.fit_advances(std::array<GlyphId, 1>{3}, query); }, "bad gid");
    query.fixed["wght"] = 100;
    rejects<std::invalid_argument>([&] { (void)font.fit_advances(one, query); }, "duplicate axis");
}

void contracts() {
    const auto parse = [](const Data &data) {
        const Hvar h({data}, 2);
        (void)h.advance_delta(0, Position{1, 1});
    };
    const auto valid = mapped(0, 1, 2, {0});
    parse(valid);
    for (std::size_t i = 0; i < valid.size(); ++i) {
        auto truncated = valid;
        truncated.resize(i);
        rejects([&] { parse(truncated); }, "truncated HVAR");
    }

    const auto change = [&](std::size_t i, std::uint8_t value) {
        auto data = valid;
        data.at(i) = value;
        rejects([&] { parse(data); }, "invalid HVAR data");
    };
    change(1, 2);     // version
    change(7, 0);     // missing store
    change(11, 10);   // map inside HVAR header
    change(21, 2);    // unknown item variation format
    change(25, 4);    // regions inside store header
    change(28, 255);  // large store-relative offset
    change(31, 20);   // delta rows overlap region list
    change(41, 1);    // wrong axis count
    change(42, 128);  // reserved region count bit
    change(44, 65);   // coordinate outside [-1,1]
    change(81, 3);    // rows overlap next subtable
    change(83, 4);    // too many word deltas
    change(85, 4);    // too many region columns
    change(87, 3);    // invalid region
    change(116, 2);   // unknown mapping format
    change(117, 128); // reserved mapping bits
    change(117, 15);  // 16 inner bits in a one-byte entry
    change(119, 0);   // empty mapping
    change(120, 2);   // nonexistent row
    change(120, 12);  // nonexistent outer subtable
    auto huge = mapped(1, 4, 16, {0});
    huge[118] = 255;
    rejects([&] { parse(huge); }, "oversized map count");
}

} // namespace

int main() {
    try {
        implicit_indices();
        explicit_indices();
        fit_runs();
        contracts();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
