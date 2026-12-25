#include "morx.hpp"

#include "positioning.hpp"

#include <glyphometry/font.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <utility>

namespace glyphometry::layout {
namespace {

using sfnt::Bytes;
using sfnt::invalid;

constexpr GlyphId deleted = 0xFFFF;
constexpr std::uint16_t none = 0xFFFF;

// Apple's name of a setting: a type and the selectors for on and off.
struct Setting {
    std::string_view tag;
    std::uint16_t type, on, off;
};
constexpr Setting settings[] = {
    {"afrc", 11, 1, 0},  {"c2pc", 38, 2, 0},  {"c2sc", 38, 1, 0},  {"calt", 36, 0, 1},   {"case", 33, 0, 1},
    {"clig", 1, 18, 19}, {"cpsp", 33, 2, 3},  {"cswh", 36, 4, 5},  {"dlig", 1, 4, 5},    {"expt", 20, 10, 16},
    {"frac", 11, 2, 0},  {"fwid", 22, 1, 7},  {"halt", 22, 6, 7},  {"hist", 40, 0, 1},   {"hkna", 34, 0, 1},
    {"hlig", 1, 20, 21}, {"hngl", 23, 1, 0},  {"hojo", 20, 12, 16}, {"hwid", 22, 2, 7},  {"ital", 32, 2, 3},
    {"jp04", 20, 11, 16}, {"jp78", 20, 2, 16}, {"jp83", 20, 3, 16}, {"jp90", 20, 4, 16}, {"liga", 1, 2, 3},
    {"lnum", 21, 1, 2},  {"mgrk", 15, 10, 11}, {"nlck", 20, 13, 16}, {"onum", 21, 0, 2}, {"ordn", 10, 3, 0},
    {"palt", 22, 5, 7},  {"pcap", 37, 2, 0},  {"pkna", 22, 0, 7},  {"pnum", 6, 1, 4},    {"pwid", 22, 0, 7},
    {"qwid", 22, 4, 7},  {"rlig", 1, 0, 1},   {"ruby", 28, 2, 3},  {"sinf", 10, 4, 0},   {"smcp", 37, 1, 0},
    {"smpl", 20, 1, 16}, {"ss01", 35, 2, 3},  {"ss02", 35, 4, 5},  {"ss03", 35, 6, 7},   {"ss04", 35, 8, 9},
    {"ss05", 35, 10, 11}, {"ss06", 35, 12, 13}, {"ss07", 35, 14, 15}, {"ss08", 35, 16, 17}, {"ss09", 35, 18, 19},
    {"ss10", 35, 20, 21}, {"ss11", 35, 22, 23}, {"ss12", 35, 24, 25}, {"ss13", 35, 26, 27}, {"ss14", 35, 28, 29},
    {"ss15", 35, 30, 31}, {"ss16", 35, 32, 33}, {"ss17", 35, 34, 35}, {"ss18", 35, 36, 37}, {"ss19", 35, 38, 39},
    {"ss20", 35, 40, 41}, {"subs", 10, 2, 0},  {"sups", 10, 1, 0},  {"swsh", 36, 2, 3},  {"titl", 19, 4, 0},
    {"tnam", 20, 14, 16}, {"tnum", 6, 0, 4},   {"trad", 20, 0, 16}, {"twid", 22, 3, 7},  {"unic", 3, 14, 15},
    {"valt", 22, 5, 7},  {"vert", 4, 0, 1},   {"vhal", 22, 6, 7},  {"vkna", 34, 2, 3},   {"vpal", 22, 5, 7},
    {"vrt2", 4, 0, 1},   {"zero", 14, 4, 5}};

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

// The state table that four kinds of subtables share. It runs over the
// glyphs and tells a transition for each to the caller.
class StateMachine {
  public:
    static constexpr std::uint16_t do_not_advance = 0x4000;

    StateMachine(Bytes table, std::size_t data_size)
        : table_(table), classes_(table.u32(0)), class_table_(table.tail(table.u32(4))), states_(table.u32(8)),
          entries_(table.u32(12)), entry_size_(4 + data_size) {
        if (classes_ < 4 || classes_ > 0xFFFF)
            invalid("morx class count");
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

void replace(GlyphRun &run, std::size_t at, GlyphId glyph) {
    auto &item = run.items[at];
    item.glyph = glyph;
    run.classify(item);
}

void rearrange(GlyphRun &run, Bytes table) {
    constexpr std::uint16_t mark_first = 0x8000, mark_last = 0x2000, verb = 0x000F;
    // How many glyphs move from the start and from the end; 3 stands for two
    // that also change places.
    constexpr std::array<std::pair<unsigned, unsigned>, 16> moves{
        {{0, 0}, {1, 0}, {0, 1}, {1, 1}, {2, 0}, {3, 0}, {0, 2}, {0, 3},
         {1, 2}, {1, 3}, {2, 1}, {3, 1}, {2, 2}, {3, 2}, {2, 3}, {3, 3}}};
    std::size_t first = 0, end = 0;
    const StateMachine machine(table, 0);
    const auto acts = [](const Entry &entry) { return entry.flags & (mark_first | verb); };
    machine.run(run, acts, [&](const Entry &entry, std::size_t at) {
        if (entry.flags & mark_first)
            first = at;
        if (entry.flags & mark_last)
            end = std::min(at + 1, run.size());
        const auto [left, right] = moves[entry.flags & verb];
        const std::size_t l = std::min(2u, left), r = std::min(2u, right);
        constexpr std::size_t max_context = 64;
        if ((!left && !right) || first >= end || end - first < l + r || end - first > max_context)
            return;
        merge_clusters(run.items, first, std::min(at + 1, run.size()));
        merge_clusters(run.items, first, end);
        const auto begin = iterator_at(run.items, first), stop = iterator_at(run.items, end);
        std::vector<Item> moved(stop - static_cast<std::ptrdiff_t>(r), stop);
        if (right == 3)
            std::swap(moved[0], moved[1]);
        moved.insert(moved.end(), begin + static_cast<std::ptrdiff_t>(l), stop - static_cast<std::ptrdiff_t>(r));
        moved.insert(moved.end(), begin, begin + static_cast<std::ptrdiff_t>(l));
        if (left == 3)
            std::swap(moved[moved.size() - 2], moved.back());
        std::move(moved.begin(), moved.end(), begin);
    });
}

void replace_in_context(GlyphRun &run, Bytes table) {
    constexpr std::uint16_t set_mark = 0x8000;
    const StateMachine machine(table, 4);
    const auto lists = table.tail(table.u32(16));
    std::size_t mark = 0;
    bool marked = false;
    const auto substitute = [&](std::uint16_t index, std::size_t at) {
        if (index == none)
            return;
        const Lookup lookup(lists.tail(lists.u32(4 * std::size_t{index})));
        if (const auto glyph = lookup.value(run.items[at].glyph))
            replace(run, at, *glyph);
    };
    const auto acts = [&](const Entry &entry) {
        return entry.flags & set_mark || table.u16(entry.data) != none || table.u16(entry.data + 2) != none;
    };
    machine.run(run, acts, [&](const Entry &entry, std::size_t at) {
        // As in CoreText, the end of the text changes nothing without a mark.
        if (run.size() == 0 || (at == run.size() && !marked))
            return;
        substitute(table.u16(entry.data), mark);
        substitute(table.u16(entry.data + 2), std::min(at, run.size() - 1));
        if (entry.flags & set_mark) {
            marked = true;
            mark = at;
        }
    });
}

void join(GlyphRun &run, Bytes table) {
    constexpr std::uint16_t set_component = 0x8000, perform_action = 0x2000;
    constexpr std::uint32_t last_action = 0x80000000, store = 0x40000000;
    constexpr std::size_t max_components = 64;
    const StateMachine machine(table, 2);
    const std::size_t actions = table.u32(16);
    const auto components = table.tail(table.u32(20)), ligatures = table.tail(table.u32(24));
    std::vector<std::size_t> stack;
    const auto acts = [](const Entry &entry) { return entry.flags & (set_component | perform_action); };
    machine.run(run, acts, [&](const Entry &entry, std::size_t at) {
        if (entry.flags & set_component) {
            // A machine that stays on a glyph may name it again.
            if (!stack.empty() && stack.back() == at)
                stack.pop_back();
            if (stack.size() == max_components)
                stack.erase(stack.begin());
            stack.push_back(at);
        }
        if (!(entry.flags & perform_action) || stack.empty() || at >= run.size())
            return;
        std::size_t next = stack.size(), ligature = 0;
        for (std::size_t action_at = actions + 4 * std::size_t{table.u16(entry.data)};; action_at += 4) {
            if (next == 0) {
                stack.clear();
                return;
            }
            const auto position = stack[--next];
            if (position >= run.size())
                return;
            const auto action = table.u32(action_at);
            // 30 bits with a sign, counted in components from the glyph.
            auto offset = static_cast<std::int64_t>(action & 0x3FFFFFFF);
            if (offset & 0x20000000)
                offset -= 0x40000000;
            // A glyph that is no component ends the ligature.
            const auto component = 2 * (offset + run.items[position].glyph);
            if (component < 0 || static_cast<std::size_t>(component) + 2 > components.size())
                return;
            ligature += components.u16(static_cast<std::size_t>(component));
            if (action & (store | last_action)) {
                if (2 * ligature + 2 > ligatures.size())
                    return;
                replace(run, position, ligatures.u16(2 * ligature));
                merge_clusters(run.items, position, stack.back() + 1);
                for (; stack.size() > next + 1; stack.pop_back())
                    replace(run, stack.back(), deleted);
            }
            if (action & last_action)
                return;
        }
    });
}

void replace_each(GlyphRun &run, Bytes table) {
    const Lookup lookup(table);
    for (std::size_t i = 0; i < run.size(); ++i)
        if (const auto glyph = run.items[i].glyph != deleted ? lookup.value(run.items[i].glyph) : std::nullopt)
            replace(run, i, *glyph);
}

void insert(GlyphRun &run, Bytes table) {
    constexpr std::uint16_t set_mark = 0x8000, current_before = 0x0800, marked_before = 0x0400;
    const StateMachine machine(table, 4);
    const auto inserted = table.tail(table.u32(16));
    const std::size_t limit = 64 * run.size() + 1024;
    std::size_t mark = 0;
    // Puts glyphs before or after one, which they share the cluster with.
    const auto add = [&](std::size_t at, bool before, std::size_t list, std::size_t count) {
        std::vector<Item> items;
        const bool beyond = at >= run.size();
        for (std::size_t i = 0; i < count; ++i) {
            Item item;
            if (run.size()) {
                const auto &near = run.items[beyond ? run.size() - 1 : at];
                item.cluster = near.cluster;
                item.mask = near.mask;
                item.ignorable = near.ignorable;
            }
            item.glyph = inserted.u16(2 * (list + i));
            run.classify(item);
            items.push_back(item);
        }
        if (run.size() + count > limit)
            invalid("morx inserts too many glyphs");
        const auto place = std::min(at + (before || beyond ? 0 : 1), run.size());
        run.items.insert(iterator_at(run.items, place), items.begin(), items.end());
    };
    const auto acts = [&](const Entry &entry) {
        return entry.flags & set_mark || table.u16(entry.data) != none || table.u16(entry.data + 2) != none;
    };
    machine.run(run, acts, [&](const Entry &entry, std::size_t &at) {
        const auto here = at;
        if (const auto list = table.u16(entry.data + 2); list != none) {
            const std::size_t count = entry.flags & 0x1F;
            add(mark, entry.flags & marked_before, list, count);
            at += count;
        }
        if (entry.flags & set_mark)
            mark = here;
        if (const auto list = table.u16(entry.data); list != none) {
            const std::size_t count = entry.flags >> 5 & 0x1F;
            add(at, entry.flags & current_before, list, count);
            // Without an advance the machine goes on with what it inserted.
            if (!(entry.flags & StateMachine::do_not_advance))
                at += count;
        }
    });
}

} // namespace

Morx::Morx(std::span<const std::uint8_t> table) : table_{table}, chains_(table_.u32(4)) {
    const auto version = table_.u16(0);
    if (version != 2 && version != 3)
        throw Unsupported("Unsupported morx table version");
}

void Morx::apply(GlyphRun &run, Direction direction, std::span<const FeatureSetting> features) const {
    std::vector<std::pair<std::uint16_t, std::uint16_t>> wanted;
    for (const auto &feature : features) {
        const auto found = std::find_if(std::begin(settings), std::end(settings),
                                        [&](const Setting &s) { return s.tag == feature.tag; });
        if (found != std::end(settings))
            wanted.emplace_back(found->type, feature.value ? found->on : found->off);
    }
    const auto asked = [&](std::uint16_t type, std::uint16_t selector) {
        // Small capitals had another name before.
        const bool old = type == 3 && selector == 3;
        return std::any_of(wanted.begin(), wanted.end(), [&](const auto &w) {
            return w == std::pair(type, selector) || (old && w == std::pair<std::uint16_t, std::uint16_t>(37, 1));
        });
    };

    constexpr std::uint32_t vertical = 0x80000000, descending = 0x40000000, both = 0x20000000, logical = 0x10000000;
    std::size_t at = 8;
    for (unsigned i = 0; i < chains_; ++i) {
        const auto chain = table_.slice(at, table_.u32(at + 4));
        if (chain.size() < 16)
            invalid("morx chain length");
        at += chain.size();
        auto flags = chain.u32(0);
        const std::size_t feature_count = chain.u32(8), subtables = chain.u32(12);
        chain.require(16, 12 * std::min(feature_count, chain.size()));
        for (std::size_t k = 0; k < feature_count; ++k) {
            const auto feature = 16 + 12 * k;
            if (asked(chain.u16(feature), chain.u16(feature + 2)))
                flags = (flags & chain.u32(feature + 8)) | chain.u32(feature + 4);
        }
        std::size_t start = 16 + 12 * feature_count;
        for (std::size_t k = 0; k < subtables; ++k) {
            const auto subtable = chain.slice(start, chain.u32(start));
            if (subtable.size() < 12)
                invalid("morx subtable length");
            start += subtable.size();
            const auto coverage = subtable.u32(4);
            if (!(subtable.u32(8) & flags) ||
                (!(coverage & both) && horizontal(direction) == static_cast<bool>(coverage & vertical)))
                continue;
            const bool reversed = static_cast<bool>(coverage & descending) !=
                                  (!(coverage & logical) && backward(direction));
            if (reversed)
                std::reverse(run.items.begin(), run.items.end());
            const auto body = subtable.tail(12);
            switch (coverage & 0xFF) {
            case 0: rearrange(run, body); break;
            case 1: replace_in_context(run, body); break;
            case 2: join(run, body); break;
            case 4: replace_each(run, body); break;
            case 5: insert(run, body); break;
            default: throw Unsupported("Unsupported morx subtable type");
            }
            if (reversed)
                std::reverse(run.items.begin(), run.items.end());
        }
    }
    for (std::size_t i = 0; i < run.size();)
        run.items[i].glyph == deleted ? run.erase(i) : void(++i);
}

} // namespace glyphometry::layout
