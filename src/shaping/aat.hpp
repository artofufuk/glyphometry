#pragma once

#include "glyph_run.hpp"

#include <glyphometry/font.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

// What the tables of Apple's layout have in common: lookups and state machines.

namespace glyphometry::layout::aat {

using sfnt::Bytes;
using sfnt::invalid;

constexpr GlyphId deleted = 0xFFFF;
constexpr std::uint16_t none = 0xFFFF;

// An AAT lookup table: a value of 16 bits for some of the glyphs.
class Lookup {
  public:
    explicit Lookup(Bytes table) : table_(table), format_(table.u16(0)) {
        if (format_ == 2 || format_ == 4 || format_ == 6) {
            unit_ = table_.u16(2);
            units_ = table_.u16(4);
            const std::size_t least = format_ == 6 ? 4 : 6;
            if (unit_ < least)
                invalid("AAT lookup unit size");
            table_.require(12, unit_ * units_);
            // A last unit of 0xFFFF only ends the search.
            const auto last = 12 + unit_ * (units_ - 1);
            if (units_ && table_.u16(last) == none && (format_ == 6 || table_.u16(last + 2) == none))
                --units_;
        } else if (format_ != 0 && format_ != 8 && format_ != 10) {
            throw Unsupported("Unsupported AAT lookup format");
        }
    }

    std::optional<std::uint16_t> value(GlyphId glyph) const {
        switch (format_) {
        case 0: return 2 + 2 * std::size_t{glyph} + 2 <= table_.size() ? std::optional(table_.u16(2 + 2 * glyph))
                                                                       : std::nullopt;
        case 8: return in_array(glyph, 2, 2, 6);
        case 10: return in_array(glyph, 4, table_.u16(2), 8);
        default: break;
        }
        std::size_t low = 0, high = units_;
        while (low < high) {
            const auto middle = low + (high - low) / 2, at = 12 + middle * unit_;
            // Segments start with their last glyph.
            const auto last = table_.u16(at), first = format_ == 6 ? last : table_.u16(at + 2);
            if (glyph > last)
                low = middle + 1;
            else if (glyph < first)
                high = middle;
            else if (format_ == 4)
                return table_.u16(table_.u16(at + 4) + 2 * std::size_t{static_cast<std::uint16_t>(glyph - first)});
            else
                return table_.u16(at + (format_ == 6 ? 2 : 4));
        }
        return std::nullopt;
    }

  private:
    std::optional<std::uint16_t> in_array(GlyphId glyph, std::size_t fields, unsigned size, std::size_t values) const {
        const unsigned first = table_.u16(fields), count = table_.u16(fields + 2);
        if (glyph < first || glyph - first >= count)
            return std::nullopt;
        const auto at = values + std::size_t{glyph - first} * size;
        switch (size) {
        case 1: return table_.u8(at);
        case 2: return table_.u16(at);
        case 4: return static_cast<std::uint16_t>(table_.u32(at));
        default: throw Unsupported("Unsupported AAT lookup value size");
        }
    }

    Bytes table_;
    unsigned format_;
    std::size_t unit_ = 0, units_ = 0;
};

struct Entry {
    std::uint16_t state, flags;
    std::size_t data; // position of the fields that differ by type
};

// The state table that several kinds of subtables share. It runs over the
// glyphs and tells a transition for each to the caller.
class StateMachine {
  public:
    static constexpr std::uint16_t do_not_advance = 0x4000;

    StateMachine(Bytes table, std::size_t data_size)
        : table_(table), classes_(table.u32(0)), class_table_(table.tail(table.u32(4))), states_(table.u32(8)),
          entries_(table.u32(12)), entry_size_(4 + data_size) {
        if (classes_ < 4 || classes_ > 0xFFFF)
            invalid("state table class count");
    }
    Bytes table() const { return table_; }

    // `acts` tells whether an entry does something by itself. As in HarfBuzz
    // a run without any glyph that does so in the first state, or leaves it,
    // is not looked at, not even at the ends of the text.
    template <class Acts, class Transition>
    void run(GlyphRun &glyphs, const Acts &acts, const Transition &transition) const {
        const auto matters = [&](const Item &item) {
            const auto type = item.glyph == deleted ? std::optional<std::uint16_t>(deleted_glyph)
                                                    : class_table_.value(item.glyph);
            if (!type)
                return false;
            const auto entry = this->entry(0, *type);
            return entry.state != 0 || acts(entry);
        };
        if (std::none_of(glyphs.items.begin(), glyphs.items.end(), matters))
            return;
        std::uint16_t state = 0;
        std::size_t work = 64 * glyphs.size() + 4096;
        for (std::size_t at = 0;;) {
            const auto entry = this->entry(state, at < glyphs.size() ? class_of(glyphs.items[at].glyph) : end_of_text);
            const bool last = at >= glyphs.size();
            transition(entry, at);
            state = entry.state;
            if (last || at > glyphs.size())
                return;
            // A machine may stay on a glyph, though not for ever.
            if (!(entry.flags & do_not_advance) || work == 0)
                ++at;
            else
                --work;
        }
    }

  private:
    static constexpr unsigned end_of_text = 0, out_of_bounds = 1, deleted_glyph = 2;

    unsigned class_of(GlyphId glyph) const {
        if (glyph == deleted)
            return deleted_glyph;
        return class_table_.value(glyph).value_or(out_of_bounds);
    }
    Entry entry(std::uint16_t state, unsigned type) const {
        if (type >= classes_)
            type = out_of_bounds;
        const std::size_t index = table_.u16(states_ + 2 * (std::size_t{state} * classes_ + type));
        const auto at = entries_ + index * entry_size_;
        table_.require(at, entry_size_);
        return {table_.u16(at), table_.u16(at + 2), at + 4};
    }

    Bytes table_;
    std::size_t classes_;
    Lookup class_table_;
    std::size_t states_, entries_, entry_size_;
};

} // namespace glyphometry::layout::aat
