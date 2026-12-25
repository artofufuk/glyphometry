#include "axes.hpp"
#include <glyphometry/font.hpp>

#include <cstdint>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using namespace glyphometry;
using sfnt::Bytes;
using sfnt::read_axes;
using Buffer = std::vector<std::uint8_t>;
using Values = std::vector<Rational>;

void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

template <class Exception, class F> void rejects(F run, const char *message) {
    try {
        run();
    } catch (const Exception &) {
        return;
    }
    throw std::runtime_error(message);
}

void put(Buffer &data, std::size_t offset, std::uint16_t value) {
    data.at(offset) = static_cast<std::uint8_t>(value >> 8);
    data.at(offset + 1) = static_cast<std::uint8_t>(value);
}

void word(Buffer &data, int value) {
    const auto offset = data.size();
    data.resize(offset + 2);
    put(data, offset, static_cast<std::uint16_t>(value));
}

void fixed(Buffer &data, std::int32_t raw) {
    word(data, static_cast<int>(static_cast<std::uint32_t>(raw) >> 16));
    word(data, raw);
}

void axis(Buffer &data, std::string_view tag, int lo, int def, int hi, int flags, int name) {
    data.insert(data.end(), tag.begin(), tag.end());
    fixed(data, lo);
    fixed(data, def);
    fixed(data, hi);
    word(data, flags);
    word(data, name);
}

Buffer font(bool postscript = true, bool store_default = false) {
    // The first record starts at 20, after four bytes of padding.
    Buffer data;
    for (int field : {1, 0, 20, 2, 2, 20, 2, postscript ? 14 : 12, 0, 0})
        word(data, field);
    axis(data, "wght", 100 * 65536, 400 * 65536, 900 * 65536, 0, 256);
    axis(data, "AX1 ", -81920, -32768, -32768, 1, 257);
    for (int i = 0; i < 2; ++i) {
        const bool base = store_default && i == 0;
        word(data, base ? 17 : 258 + i);
        word(data, 0);
        fixed(data, (base ? 400 : i ? 700 : 250) * 65536);
        fixed(data, i ? -81920 : -32768);
        if (postscript)
            word(data, base ? 6 : i ? 260 : 0xffff);
    }
    return data;
}

Buffer mapping() {
    Buffer data;
    // The weight map flattens on [1/4, 1/2]. The other axis is unchanged.
    for (int field : {1, 0, 0, 2, 6, -16384, -16384, -12288, -8192, 0, 0,
                      4096, 12288, 8192, 12288, 16384, 16384, 0})
        word(data, field);
    return data;
}

void metadata() {
    const auto raw = font();
    const auto space = read_axes(Bytes{raw});
    check(space.axes().size() == 2 && space.axes()[0].tag == "wght", "fvar order and offset");
    const auto &axis = space.axes()[1];
    check(axis.tag == "AX1 " && axis.hidden && axis.minimum == Rational(-5, 4) &&
          axis.default_value == Rational(-1, 2) && axis.maximum == axis.default_value &&
          axis.name_id == 257 && axis.avar.empty(), "hidden one-sided axis");
    const auto &records = space.instances();
    check(records.size() == 3 && records[0].name_id == 258 && !records[0].postscript_name_id &&
          records[1].postscript_name_id == 260 && !records[1].implicit, "named instances");
    check(records[2].implicit && records[2].name_id == 2 && records[2].postscript_name_id == 6 &&
          records[2].coordinates == Values{400, Rational(-1, 2)}, "implicit default instance");
    check(space.normalize(records[1].coordinates) == Values{Rational(3, 5), -1}, "stored user coordinates");

    for (bool postscript : {true, false}) {
        const auto data = font(postscript, true);
        const auto stored = read_axes(Bytes{data});
        const auto &names = stored.instances();
        check(names.size() == 2 && names[0].name_id == 17 && !names[0].implicit &&
              names[0].postscript_name_id.has_value() == postscript, "stored default instance");
        check(stored.normalize(names[0].coordinates) == Values{0, 0}, "default origin");
    }
}

void normalization() {
    const auto data = font(), avar = mapping();
    const auto space = read_axes(Bytes{data}, Bytes{avar});
    const auto &knots = space.axes()[0].avar;
    check(knots.size() == 6 && knots[1].from == Rational(-3, 4) && knots[1].to == Rational(-1, 2),
          "normalized map knots");
    check(space.normalize_tags({}) == Values{0, 0}, "omitted coordinates");
    check(space.normalize_tags({{"AX1 ", -2}, {"wght", 990}}) == Values{1, -1}, "clamp and reorder");
    check(space.normalize_tags({{"AX1 ", 3}, {"wght", -10}}) == Values{-1, 0}, "one-sided clamp");

    // OpenType's avar example maps user weight 250 to -1/3 via -1/2.
    check(space.normalize_tags({{"wght", 250}}) == Values{Rational(-1, 3), 0}, "exact avar interpolation");
    check(space.normalize_f2dot14(space.instances()[0].coordinates) == Values{Rational(-5461, 16384), 0},
          "quantized avar interpolation");
    // The default normalized coordinate is two 16.16 steps above -3/4.
    // The avar increment is 4/3 steps. Rounding the ratio separately
    // would make this two steps and change the final 2.14 result.
    const Rational near_knot = 175 + Rational(600, 65536);
    check(space.normalize_f2dot14(Values{near_knot, 0}) == Values{Rational(-1, 2), 0},
          "round avar increment once");
    rejects<std::invalid_argument>([&] { (void)space.normalize(Values{1}); }, "short user tuple");
    rejects<std::invalid_argument>([&] { (void)space.normalize_f2dot14(Values{1, 2, 3}); }, "long user tuple");
    rejects<std::invalid_argument>([&] { (void)space.normalize_tags({{"WGHT", 100}}); }, "unknown axis tag");

    // Independent affine formulae on both sides of every segment boundary.
    for (int i = -1024; i <= 1024; ++i) {
        const Rational x(i, 1024);
        const Rational user = 400 + x * (i < 0 ? 300 : 500);
        Rational expected;
        if (i < -768)
            expected = 2 * x + 1;
        else if (i < 0)
            expected = 2 * x / 3;
        else if (i < 256)
            expected = 3 * x;
        else if (i < 512)
            expected = Rational(3, 4);
        else
            expected = (1 + x) / 2;
        check(space.normalize(Values{user, 0}) == Values{expected, 0}, "piecewise weight scale");
        const auto inverse = space.preimage(0, expected);
        const auto range = expected == Rational(3, 4) ? MeasureInterval{525, 650} : MeasureInterval{user, user};
        check(inverse == range, "inverse weight scale");
    }
}

void inverse_endpoints() {
    const auto data = font();
    auto avar = mapping();
    put(avar, 16, 0xc000); // flatten the first and last segments
    put(avar, 28, 0x4000);
    put(avar, 34, 5);
    for (int field : {-16384, -16384, -8192, 0, 0, 0, 8192, 0, 16384, 16384})
        word(avar, field);
    const auto space = read_axes(Bytes{data}, Bytes{avar});
    check(space.preimage(0, -1) == MeasureInterval{100, 175}, "lower endpoint plateau");
    check(space.preimage(0, 1) == MeasureInterval{650, 900}, "upper endpoint plateau");
    check(space.preimage(1, 0) == MeasureInterval{Rational(-7, 8), Rational(-1, 2)}, "one-sided flat origin");
    rejects<std::invalid_argument>([&] { (void)space.preimage(1, Rational(1, 100)); }, "unreachable side");
    rejects<std::invalid_argument>([&] { (void)space.preimage(2, 0); }, "missing axis");
    rejects<std::invalid_argument>([&] { (void)space.preimage(0, -2); }, "normalized value below -1");
    rejects<std::invalid_argument>([&] { (void)space.preimage(0, 2); }, "normalized value above 1");
}

void grid_rounding() {
    Buffer data;
    for (int field : {1, 0, 16, 2, 3, 20, 0, 16})
        word(data, field);
    axis(data, "AXIS", -65536, 0, 65536, 0, 256);
    axis(data, "ZERO", 0, 0, 0, 0, 257);
    axis(data, "POS ", 0, 0, 65536, 0, 258);
    const auto space = read_axes(Bytes{data});
    check(space.instances().size() == 1 && space.instances()[0].implicit, "default-only instance list");
    check(space.preimage(1, 0) == MeasureInterval{0, 0}, "constant axis preimage");
    check(space.preimage(2, 1) == MeasureInterval{1, 1}, "positive axis preimage");
    check(space.normalize(Values{-1, 1, -1}) == Values{-1, 0, 0}, "pinned and one-sided axes");
    check(space.normalize_f2dot14(Values{Rational(-2, 65536), 0, Rational(2, 65536)}) ==
          Values{0, 0, Rational(1, 16384)}, "negative and positive ties round upward");
    check(space.normalize_f2dot14(Values{Rational(-5, 131072), 0, Rational(3, 131072)}) ==
          Values{0, 0, Rational(1, 16384)}, "16.16 input rounding precedes 2.14 conversion");
    check(space.normalize(Values{Rational(-5, 131072), 0, Rational(3, 131072)}) ==
          Values{Rational(-5, 131072), 0, Rational(3, 131072)}, "exact mode retains sub-grid coordinates");
}

void invalid_tables() {
    const auto data = font(), avar = mapping();
    for (std::size_t i = 0; i < data.size(); ++i)
        rejects<std::runtime_error>([&] { (void)read_axes(Bytes{data}.slice(0, i)); }, "truncated fvar");
    for (std::size_t i = 0; i < avar.size(); ++i)
        rejects<std::runtime_error>([&] { (void)read_axes(Bytes{data}, Bytes{avar}.slice(0, i)); }, "truncated avar");

    const auto bad_font = [&](std::size_t offset, std::uint16_t value) {
        auto changed = data;
        put(changed, offset, value);
        rejects<std::runtime_error>([&] { (void)read_axes(Bytes{changed}); }, "malformed fvar");
    };
    bad_font(0, 2);       // major version
    bad_font(4, 12);      // offset overlaps header
    bad_font(6, 0);       // reserved field
    bad_font(8, 0);       // non-variable font
    bad_font(8, 0xffff);  // too many axes
    bad_font(10, 18);     // bad axis stride
    bad_font(14, 13);     // truncated optional name
    bad_font(20, 0x3967); // digit at start of tag
    bad_font(20, 0x7720); // internal space in tag
    bad_font(24, 450);    // minimum exceeds default
    bad_font(36, 2);      // reserved axis flags
    bad_font(38, 250);    // axis name ID
    bad_font(60, 255);    // subfamily name ID
    bad_font(62, 1);      // reserved instance flags
    bad_font(64, 950);    // instance outside range
    bad_font(72, 5);      // invalid PostScript name ID
    auto duplicate = data;
    put(duplicate, 40, 0x7767);
    put(duplicate, 42, 0x6874);
    rejects<std::runtime_error>([&] { (void)read_axes(Bytes{duplicate}); }, "duplicate tags");

    const auto bad_map = [&](std::size_t offset, std::uint16_t value) {
        auto changed = avar;
        put(changed, offset, value);
        rejects<std::runtime_error>([&] { (void)read_axes(Bytes{data}, Bytes{changed}); }, "malformed avar");
    };
    bad_map(0, 3);      // unsupported version
    bad_map(4, 1);      // reserved field
    bad_map(6, 1);      // wrong axis count
    bad_map(8, 65535);  // oversized map
    bad_map(10, 0xbfff); // below -1
    bad_map(18, 1);     // missing origin
    bad_map(26, 4096);  // duplicate input
    bad_map(28, 8192);  // decreasing output
    bad_map(32, 16383); // missing endpoint

    auto v2 = avar;
    put(v2, 0, 2);
    v2.resize(v2.size() + 8);
    check(read_axes(Bytes{data}, Bytes{v2}).axes()[0].avar.size() == 6, "empty avar 2 tail");
    v2.back() = 1;
    rejects<std::runtime_error>([&] { (void)read_axes(Bytes{data}, Bytes{v2}); }, "avar store inside its header");
}

// avar version 2: the weight moves the second axis, which moves the weight
// back by half as much in turn. Both deltas start from the mapped positions.
Buffer cross_axis(bool with_map) {
    auto data = mapping();
    put(data, 0, 2);
    // The offsets count from the start of the table.
    const auto map = static_cast<int>(data.size()) + 8;
    for (int field : {0, with_map ? map : 0, 0, map + 6})
        word(data, field);
    for (int field : {2, 2, 0x0100}) // two one-byte entries with one inner bit: items 1 and 0
        word(data, field);
    for (int field : {1, 0, 12, 1, 0, 40})
        word(data, field);
    for (int field : {2, 2, 0, 16384, 16384, 0, 0, 0, 0, 0, 0, -16384, -16384, 0})
        word(data, field);
    // Item 0 follows the weight, item 1 the negative side of the other axis.
    for (int field : {2, 2, 2, 0, 1, -20000, 0, 0, 8192})
        word(data, field);
    return data;
}

void cross_axis_maps() {
    const auto data = font(), swapped = cross_axis(true), direct = cross_axis(false);
    const auto space = read_axes(Bytes{data}, Bytes{swapped});
    check(!space.independent() && read_axes(Bytes{data}).independent(), "axes that depend on each other");
    // Weight 700 maps to 3/4 + 1/20; the other axis at its minimum to -1.
    const Values low{700, Rational(-5, 4)};
    check(space.normalize(low) == Values{1, -1}, "both deltas, clamped");
    check(space.normalize_tags({{"wght", 700}}) == Values{Rational(4, 5), Rational(-20000, 16384) * Rational(4, 5)},
          "default of the other axis moves");
    check(space.normalize_f2dot14(Values{700, Rational(-1, 2)}) == Values{Rational(13107, 16384), Rational(-16000, 16384)},
          "rounded before and after the deltas");
    check(space.normalize_tags({}) == Values{0, 0}, "default location");
    // Without the index map item i belongs to axis i.
    check(read_axes(Bytes{data}, Bytes{direct}).normalize(Values{700, Rational(-1, 2)}) ==
              Values{Rational(4, 5) - Rational(20000, 16384) * Rational(4, 5), 0}, "implicit items");
    rejects<Unsupported>([&] { (void)space.preimage(0, 0); }, "inverse of one axis");
    for (std::size_t n = mapping().size(); n < swapped.size(); ++n)
        rejects<std::runtime_error>([&] { (void)read_axes(Bytes{data}, Bytes{swapped}.slice(0, n)); }, "cut avar 2");
}

} // namespace

int main() {
    metadata();
    normalization();
    inverse_endpoints();
    grid_rounding();
    invalid_tables();
    cross_axis_maps();
}
