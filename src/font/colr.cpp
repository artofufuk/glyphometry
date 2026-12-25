#include "color_tables.hpp"

#include <glyphometry/font.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace glyphometry::sfnt {
namespace {

constexpr std::size_t base_size = 6, layer_size = 4, base_paint_size = 6, clip_size = 7;
constexpr std::uint16_t no_layers = 0;

// The position of a record in a list sorted by its first field.
template <class Compare>
std::optional<std::size_t> search(std::size_t count, const Compare &compare) {
    std::size_t low = 0, high = count;
    while (low < high) {
        const auto middle = low + (high - low) / 2;
        const int order = compare(middle);
        if (order == 0)
            return middle;
        (order < 0 ? high : low) = order < 0 ? middle : middle + 1;
    }
    return std::nullopt;
}

double radians(double half_turns) { return half_turns * std::numbers::pi; }

using Matrix = std::array<double, 6>;

// The matrix that does the same around another point than the origin.
Matrix around(Matrix m, double x, double y) {
    m[4] += x - m[0] * x - m[2] * y;
    m[5] += y - m[1] * x - m[3] * y;
    return m;
}

} // namespace

ColorLayers::ColorLayers(Bytes table, unsigned glyph_count, unsigned axes) : table_(table), glyph_count_(glyph_count) {
    const auto version = table.u16(0);
    if (version > 1)
        throw Unsupported("Unsupported COLR version");
    const std::size_t bases = table.u16(2), layers = table.u16(12);
    if (bases)
        base_ = table.slice(table.u32(4), bases * base_size);
    if (layers)
        layer_ = table.slice(table.u32(8), layers * layer_size);
    for (std::size_t i = 0; i < bases; ++i) {
        const unsigned glyph = base_.u16(i * base_size);
        const std::size_t first = base_.u16(i * base_size + 2), count = base_.u16(i * base_size + 4);
        if (glyph >= glyph_count || (i && glyph <= base_.u16((i - 1) * base_size)) || first + count > layers)
            invalid("COLR base glyph");
    }
    if (version == 0)
        return;

    const auto list = [&](std::size_t field, std::size_t size, std::size_t header, std::size_t &at,
                          std::size_t &count) {
        const std::size_t offset = table.u32(field);
        if (!offset)
            return;
        at = offset;
        count = table.u32(offset + header - 4);
        if (count > table.size() / size)
            invalid("COLR list");
        table.require(offset, header + count * size);
    };
    list(14, base_paint_size, 4, base_paints_, base_paint_count_);
    list(18, 4, 4, layer_paints_, layer_paint_count_);
    if (const std::size_t clips = table.u32(22)) {
        if (table.u8(clips) != 1)
            throw Unsupported("Unsupported COLR clip list format");
        list(22, clip_size, 5, clips_, clip_count_);
    }
    for (std::size_t i = 0; i < base_paint_count_; ++i) {
        const auto at = base_paints_ + 4 + i * base_paint_size;
        if (table.u16(at) >= glyph_count || (i && table.u16(at) <= table.u16(at - base_paint_size)))
            invalid("COLR base glyph");
    }
    for (std::size_t i = 0; i < clip_count_; ++i) {
        const auto at = clips_ + 5 + i * clip_size;
        if (table.u16(at) > table.u16(at + 2) || (i && table.u16(at) <= table.u16(at - clip_size + 2)))
            invalid("COLR clip range");
    }
    if (!axes)
        return;
    if (const std::size_t map = table.u32(26))
        delta_map_.emplace(table.tail(map), "COLR");
    if (const std::size_t store = table.u32(30))
        store_.emplace(table.tail(store), axes, "COLR");
}

std::optional<std::size_t> ColorLayers::base_record(GlyphId glyph) const {
    const auto found = search(base_.size() / base_size,
                              [&](std::size_t i) { return int{glyph} - int{base_.u16(i * base_size)}; });
    return found ? std::optional(*found * base_size) : std::nullopt;
}

std::optional<std::size_t> ColorLayers::base_paint(GlyphId glyph) const {
    const auto at = [&](std::size_t i) { return base_paints_ + 4 + i * base_paint_size; };
    const auto found = search(base_paint_count_, [&](std::size_t i) { return int{glyph} - int{table_.u16(at(i))}; });
    if (!found)
        return std::nullopt;
    const std::size_t offset = table_.u32(at(*found) + 2);
    if (!offset)
        invalid("COLR base glyph without a paint");
    return base_paints_ + offset;
}

std::vector<bool> ColorLayers::coverage() const {
    std::vector<bool> covered(glyph_count_);
    for (std::size_t at = 0; at < base_.size(); at += base_size)
        if (base_.u16(at + 4) != no_layers)
            covered[base_.u16(at)] = true;
    for (std::size_t i = 0; i < base_paint_count_; ++i)
        covered[table_.u16(base_paints_ + 4 + i * base_paint_size)] = true;
    return covered;
}

std::vector<ColorLayer> ColorLayers::layers(GlyphId glyph) const {
    std::vector<ColorLayer> out;
    const auto record = base_record(glyph);
    if (!record)
        return out;
    const std::size_t first = base_.u16(*record + 2), count = base_.u16(*record + 4);
    for (auto i = first; i < first + count; ++i) {
        out.push_back({layer_.u16(i * layer_size), layer_.u16(i * layer_size + 2)});
        if (out.back().glyph >= glyph_count_)
            invalid("COLR layer outside the font");
    }
    return out;
}

// Reads the paints of version 1 at a location. A table may share paints and
// refer back to itself, so the size of a picture is bounded.
class ColorLayers::Reader {
  public:
    Reader(const ColorLayers &tables, const StoreInstance *deltas)
        : tables_(tables), table_(tables.table_), deltas_(deltas) {}

    Paint glyph(GlyphId glyph, std::size_t paint) {
        return {Paint::Glyph{glyph, clip(glyph)}, {read(paint)}};
    }

  private:
    static constexpr std::size_t max_depth = 64, max_steps = 65536;

    // Fields that vary name consecutive delta sets from a base index.
    struct Fields {
        const Reader &reader;
        std::size_t at;
        std::optional<std::uint32_t> base;
        unsigned varied = 0;

        double add(double stored) { return stored + reader.delta(base, varied++); }
        double units() { return add(reader.table_.i16((at += 2) - 2)); }
        double radius() { return std::max(0.0, add(reader.table_.u16((at += 2) - 2))); }
        double fraction() { return add(reader.table_.i16((at += 2) - 2)) / 16384; }
        double fixed() { return add(static_cast<std::int32_t>(reader.table_.u32((at += 4) - 4))) / 65536; }
        double alpha() { return std::clamp(fraction(), 0.0, 1.0); }
    };

    double delta(std::optional<std::uint32_t> base, unsigned field) const {
        constexpr std::uint32_t none = 0xFFFFFFFF;
        if (!deltas_ || !base || *base == none)
            return 0;
        const std::uint64_t item = std::uint64_t{*base} + field;
        if (tables_.delta_map_)
            return deltas_->delta(tables_.delta_map_->at(static_cast<std::size_t>(item)));
        if (item >= none)
            return 0;
        return deltas_->delta({static_cast<unsigned>(item >> 16), static_cast<unsigned>(item & 0xFFFF)});
    }

    Fields fields(std::size_t at, std::size_t size, bool varies) const {
        return {*this, at, varies ? std::optional(table_.u32(at + size)) : std::nullopt};
    }

    std::optional<std::array<double, 4>> clip(GlyphId glyph) const {
        const auto at = [&](std::size_t i) { return tables_.clips_ + 5 + i * clip_size; };
        const auto found = search(tables_.clip_count_, [&](std::size_t i) {
            return glyph < table_.u16(at(i)) ? -1 : glyph > table_.u16(at(i) + 2) ? 1 : 0;
        });
        if (!found)
            return std::nullopt;
        const auto box = tables_.clips_ + table_.u24(at(*found) + 4);
        const auto format = table_.u8(box);
        if (format != 1 && format != 2)
            throw Unsupported("Unsupported COLR clip box format");
        auto f = fields(box + 1, 8, format == 2);
        std::array<double, 4> out{};
        for (auto &side : out)
            side = f.units();
        return out;
    }

    ColorLine color_line(std::size_t at, bool varies) const {
        ColorLine line;
        const auto extend = table_.u8(at);
        // Engines read extend modes of the future as padding.
        line.extend = extend > 2 ? ColorLine::Extend::pad : static_cast<ColorLine::Extend>(extend);
        const std::size_t count = table_.u16(at + 1), size = varies ? 10 : 6;
        table_.require(at + 3, count * size);
        for (std::size_t i = 0; i < count; ++i) {
            const auto stop = at + 3 + i * size;
            auto f = fields(stop, 6, varies);
            const double offset = f.fraction();
            f.at += 2;
            line.stops.push_back({offset, {table_.u16(stop + 2), f.alpha()}});
        }
        std::stable_sort(line.stops.begin(), line.stops.end(),
                         [](const auto &a, const auto &b) { return a.offset < b.offset; });
        return line;
    }

    GlyphId glyph_id(std::size_t at) const {
        const auto glyph = table_.u16(at);
        if (glyph >= tables_.glyph_count_)
            invalid("COLR paint of a glyph outside the font");
        return glyph;
    }

    std::size_t below(std::size_t paint, std::size_t field) const {
        const std::size_t offset = table_.u24(paint + field);
        if (!offset)
            invalid("COLR paint without the one below");
        return paint + offset;
    }

    Paint read(std::size_t at) {
        if (++steps_ > max_steps)
            invalid("a COLR picture has too many paints");
        if (open_.size() >= max_depth || std::find(open_.begin(), open_.end(), at) != open_.end())
            invalid("COLR paints are nested too deeply or without an end");
        open_.push_back(at);
        auto out = read_step(at);
        open_.pop_back();
        return out;
    }

    Paint read_step(std::size_t at) {
        const unsigned format = table_.u8(at);
        // Formats that vary follow those that do not.
        const bool varies = format < 10 ? format > 2 && format % 2 == 1 : format > 12 && format < 32 && format % 2 == 1;
        switch (varies ? format - 1 : format) {
        case 1: return layers(at);
        case 2: {
            auto f = fields(at + 1, 4, varies);
            f.at += 2;
            return {Paint::Solid{{table_.u16(at + 1), f.alpha()}}, {}};
        }
        case 4: {
            Paint::LinearGradient out{color_line(below(at, 1), varies), {}};
            auto f = fields(at + 4, 12, varies);
            for (auto &value : out.points)
                value = f.units();
            return {out, {}};
        }
        case 6: {
            Paint::RadialGradient out{color_line(below(at, 1), varies), {}};
            auto f = fields(at + 4, 12, varies);
            for (std::size_t i = 0; i < 6; ++i)
                out.circles[i] = i % 3 == 2 ? f.radius() : f.units();
            return {out, {}};
        }
        case 8: {
            Paint::SweepGradient out{color_line(below(at, 1), varies), 0, 0, 0, 0};
            auto f = fields(at + 4, 8, varies);
            out.x = f.units();
            out.y = f.units();
            // Stored less a half turn, so that a whole one can be reached.
            out.start = (f.fraction() + 1) * 180;
            out.end = (f.fraction() + 1) * 180;
            return {out, {}};
        }
        case 10: return {Paint::Outline{glyph_id(at + 4)}, {read(below(at, 1))}};
        case 11: {
            const auto id = glyph_id(at + 1);
            const auto paint = tables_.base_paint(id);
            return paint ? glyph(id, *paint) : Paint{};
        }
        case 32: {
            const auto mode = table_.u8(at + 4);
            if (mode > static_cast<unsigned>(Paint::Mode::luminosity))
                throw Unsupported("Unsupported COLR composite mode");
            auto source = read(below(at, 1));
            auto backdrop = read(below(at, 5));
            return {Paint::Composite{static_cast<Paint::Mode>(mode)}, {std::move(source), std::move(backdrop)}};
        }
        default: return {Paint::Transform{matrix(at, varies ? format - 1 : format, varies)}, {read(below(at, 1))}};
        }
    }

    Paint layers(std::size_t at) {
        const std::size_t count = table_.u8(at + 1), first = table_.u32(at + 2);
        if (first > tables_.layer_paint_count_ || count > tables_.layer_paint_count_ - first)
            invalid("COLR layers");
        Paint out;
        for (std::size_t i = first; i < first + count; ++i)
            out.below.push_back(read(tables_.layer_paints_ + table_.u32(tables_.layer_paints_ + 4 + 4 * i)));
        return out;
    }

    Matrix matrix(std::size_t at, unsigned format, bool varies) const {
        const auto start = at + 4;
        switch (format) {
        case 12: {
            auto f = fields(at + table_.u24(start), 24, varies);
            Matrix out{};
            for (auto &value : out)
                value = f.fixed();
            return out;
        }
        case 14: {
            auto f = fields(start, 4, varies);
            const double x = f.units();
            return {1, 0, 0, 1, x, f.units()};
        }
        case 16: case 18: {
            auto f = fields(start, format == 18 ? 8 : 4, varies);
            const double x = f.fraction(), y = f.fraction();
            return center({x, 0, 0, y, 0, 0}, format == 18, f);
        }
        case 20: case 22: {
            auto f = fields(start, format == 22 ? 6 : 2, varies);
            const double scale = f.fraction();
            return center({scale, 0, 0, scale, 0, 0}, format == 22, f);
        }
        case 24: case 26: {
            auto f = fields(start, format == 26 ? 6 : 2, varies);
            const double angle = radians(f.fraction()), c = std::cos(angle), s = std::sin(angle);
            return center({c, s, -s, c, 0, 0}, format == 26, f);
        }
        case 28: case 30: {
            auto f = fields(start, format == 30 ? 8 : 4, varies);
            const double x = radians(f.fraction()), y = radians(f.fraction());
            return center({1, std::tan(y), -std::tan(x), 1, 0, 0}, format == 30, f);
        }
        default: throw Unsupported("Unsupported COLR paint format");
        }
    }

    static Matrix center(const Matrix &m, bool given, Fields &f) {
        if (!given)
            return m;
        const double x = f.units();
        return around(m, x, f.units());
    }

    const ColorLayers &tables_;
    Bytes table_;
    const StoreInstance *deltas_;
    std::vector<std::size_t> open_;
    std::size_t steps_ = 0;
};

std::optional<Paint> ColorLayers::paint(GlyphId glyph, const StoreInstance *deltas) const {
    if (const auto root = base_paint(glyph))
        return Reader(*this, deltas).glyph(glyph, *root);
    const auto stored = layers(glyph);
    if (stored.empty())
        return std::nullopt;
    Paint out{Paint::Glyph{glyph, std::nullopt}, {Paint{}}};
    for (const auto &layer : stored)
        out.below[0].below.push_back({Paint::Outline{layer.glyph}, {{Paint::Solid{{layer.entry, 1}}, {}}}});
    return out;
}

} // namespace glyphometry::sfnt
