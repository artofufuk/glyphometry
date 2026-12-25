#include "layout_data.hpp"

#include <bit>
#include <string>

namespace glyphometry::layout {

using sfnt::invalid;

std::size_t follow(const Bytes &b, std::size_t base, std::size_t field, const char *what) {
    const std::size_t offset = b.u16(field);
    if (offset == 0)
        invalid(std::string("missing ") + what);
    b.require(base + offset, 2);
    return base + offset;
}

namespace {

// Position of the record that holds a glyph. Records are sorted, start with
// their first glyph and end with it too unless they are ranges.
std::optional<std::size_t> find_record(const Bytes &b, std::size_t records, std::size_t count, std::size_t size,
                                       GlyphId glyph) {
    b.require(records, count * size);
    std::size_t low = 0, high = count;
    while (low < high) {
        const auto middle = (low + high) / 2;
        const auto found = b.u16(records + middle * size);
        if (found < glyph)
            low = middle + 1;
        else if (found > glyph)
            high = middle;
        else
            return records + middle * size;
    }
    return std::nullopt;
}

std::optional<std::size_t> find_range(const Bytes &b, std::size_t ranges, std::size_t count, GlyphId glyph,
                                      const char *what) {
    b.require(ranges, count * 6);
    std::size_t low = 0, high = count;
    while (low < high) {
        const auto middle = (low + high) / 2;
        const auto at = ranges + middle * 6;
        const auto start = b.u16(at), end = b.u16(at + 2);
        if (end < start)
            invalid(std::string(what) + " range ends before it starts");
        if (glyph < start)
            high = middle;
        else if (glyph > end)
            low = middle + 1;
        else
            return at;
    }
    return std::nullopt;
}

} // namespace

std::optional<std::size_t> coverage_index(const Bytes &b, std::size_t at, GlyphId glyph) {
    const auto format = b.u16(at);
    const std::size_t count = b.u16(at + 2), records = at + 4;
    if (format == 1) {
        const auto found = find_record(b, records, count, 2, glyph);
        return found ? std::optional((*found - records) / 2) : std::nullopt;
    }
    if (format == 2) {
        const auto found = find_range(b, records, count, glyph, "Coverage");
        return found ? std::optional(std::size_t{b.u16(*found + 4)} + (glyph - b.u16(*found))) : std::nullopt;
    }
    invalid("unknown Coverage format");
}

std::uint16_t class_of(const Bytes &b, std::size_t at, GlyphId glyph) {
    const auto format = b.u16(at);
    if (format == 1) {
        const std::size_t start = b.u16(at + 2), count = b.u16(at + 4);
        b.require(at + 6, count * 2);
        return glyph >= start && glyph - start < count ? b.u16(at + 6 + (glyph - start) * 2) : 0;
    }
    if (format == 2) {
        const auto found = find_range(b, at + 4, b.u16(at + 2), glyph, "ClassDef");
        return found ? b.u16(*found + 4) : 0;
    }
    invalid("unknown ClassDef format");
}

std::size_t value_size(std::uint16_t format) {
    if (format & 0xFF00)
        invalid("reserved ValueFormat bits set");
    return 2 * static_cast<std::size_t>(std::popcount(static_cast<unsigned>(format)));
}

namespace {

std::int32_t adjustment(const Bytes &b, std::size_t parent, std::size_t field, const sfnt::StoreInstance *deltas) {
    const std::size_t offset = b.u16(field);
    if (!offset || !deltas)
        return 0;
    const auto at = parent + offset;
    constexpr std::uint16_t variation_index = 0x8000;
    return b.u16(at + 4) == variation_index ? deltas->rounded({b.u16(at), b.u16(at + 2)}) : 0;
}

} // namespace

Value read_value(const Bytes &b, std::size_t parent, std::size_t at, std::uint16_t format,
                 const sfnt::StoreInstance *deltas) {
    b.require(at, value_size(format));
    Value value;
    std::int32_t *fields[] = {&value.x_placement, &value.y_placement, &value.x_advance, &value.y_advance};
    for (unsigned bit = 0; bit < 8; ++bit)
        if (format & (1u << bit)) {
            *fields[bit % 4] += bit < 4 ? b.i16(at) : adjustment(b, parent, at, deltas);
            at += 2;
        }
    return value;
}

std::optional<PairValues> pair_values(const Bytes &b, std::size_t st, GlyphId first, GlyphId second) {
    const auto format = b.u16(st);
    const auto index = coverage_index(b, follow(b, st, st + 2, "Coverage"), first);
    if (!index)
        return std::nullopt;
    PairValues out{st, 0, 0, b.u16(st + 4), b.u16(st + 6)};
    const auto first_size = value_size(out.first_format), size = first_size + value_size(out.second_format);
    if (format == 1) {
        if (*index >= b.u16(st + 8))
            invalid("PairPos coverage beyond its pair sets");
        const auto set = follow(b, st, st + 10 + *index * 2, "PairSet");
        const auto found = find_record(b, set + 2, b.u16(set), 2 + size, second);
        if (!found)
            return std::nullopt;
        out.parent = set;
        out.first = *found + 2;
    } else if (format == 2) {
        const std::size_t first_class = class_of(b, follow(b, st, st + 8, "ClassDef1"), first);
        const std::size_t second_class = class_of(b, follow(b, st, st + 10, "ClassDef2"), second);
        const std::size_t first_count = b.u16(st + 12), second_count = b.u16(st + 14);
        if (first_class >= first_count || second_class >= second_count)
            return std::nullopt;
        out.first = st + 16 + (first_class * second_count + second_class) * size;
        b.require(out.first, size);
    } else {
        invalid("unknown PairPos format");
    }
    out.second = out.first + first_size;
    return out;
}

Anchor read_anchor(const Bytes &b, std::size_t at, const sfnt::StoreInstance *deltas) {
    const auto format = b.u16(at);
    if (format < 1 || format > 3)
        invalid("unknown Anchor format");
    Anchor out{b.i16(at + 2), b.i16(at + 4)};
    if (format == 3) {
        out.x += adjustment(b, at, at + 6, deltas);
        out.y += adjustment(b, at, at + 8, deltas);
    }
    return out;
}

Gdef::Gdef(std::span<const std::uint8_t> bytes) : b_{bytes} {
    if (bytes.empty())
        return;
    const auto major = b_.u16(0), minor = b_.u16(2);
    if (major != 1)
        invalid("unsupported GDEF version");
    if (b_.u16(4))
        glyph_classes_ = follow(b_, 0, 4, "GlyphClassDef");
    if (b_.u16(10))
        attach_classes_ = follow(b_, 0, 10, "MarkAttachClassDef");
    if (minor >= 2 && b_.u16(12))
        mark_sets_ = follow(b_, 0, 12, "MarkGlyphSetsDef");
    if (minor >= 3)
        variation_store_ = b_.u32(14);
}

unsigned Gdef::glyph_class(GlyphId glyph) const { return glyph_classes_ ? class_of(b_, *glyph_classes_, glyph) : 0; }

unsigned Gdef::attach_class(GlyphId glyph) const {
    return attach_classes_ ? class_of(b_, *attach_classes_, glyph) : 0;
}

bool Gdef::in_mark_set(std::uint16_t set, GlyphId glyph) const {
    if (!mark_sets_)
        return false;
    const auto at = *mark_sets_;
    if (b_.u16(at) != 1)
        invalid("unknown MarkGlyphSets format");
    if (set >= b_.u16(at + 2))
        return false;
    const std::size_t offset = b_.u32(at + 4 + set * 4);
    if (offset == 0)
        invalid("missing MarkGlyphSet Coverage");
    const auto coverage = at + offset;
    b_.require(coverage, 4);
    return coverage_index(b_, coverage, glyph).has_value();
}

} // namespace glyphometry::layout
