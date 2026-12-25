#include "cff_subset.hpp"

#include "cff.hpp"
#include "table_writer.hpp"
#include "variation_store.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <utility>

namespace glyphometry::detail {
namespace {

using sfnt::Bytes;
using Data = std::vector<std::uint8_t>;

[[noreturn]] void malformed() { sfnt::invalid("CFF table"); }

// Cff and Cff2 have read the whole table before, so these readers only find
// the parts again. CFF counts an INDEX with 16 bits and CFF2 with 32.
struct Index {
    std::vector<Bytes> items;
    std::size_t end = 0; // the position after the INDEX
};

Index read_index(Bytes table, std::size_t at, unsigned count_size) {
    Index out;
    const std::size_t count = count_size == 4 ? table.u32(at) : table.u16(at);
    at += count_size;
    if (!count) {
        out.end = at;
        return out;
    }
    const unsigned width = table.u8(at++);
    const auto offset = [&](std::size_t i) {
        std::size_t value = 0;
        for (unsigned k = 0; k < width; ++k)
            value = value << 8 | table.u8(at + i * width + k);
        return value;
    };
    if (count > table.size())
        malformed();
    const auto data = at + (count + 1) * width - 1;
    out.items.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (offset(i) > offset(i + 1))
            malformed();
        out.items.push_back(table.slice(data + offset(i), offset(i + 1) - offset(i)));
    }
    out.end = data + offset(count);
    return out;
}

std::span<const std::uint8_t> view(Bytes item) { return item.data; }
std::span<const std::uint8_t> view(const Data &item) { return item; }

template <class Item> void write_index(TableWriter &out, const std::vector<Item> &items, unsigned count_size) {
    count_size == 4 ? out.u32(items.size()) : out.u16(items.size());
    if (items.empty())
        return;
    std::size_t total = 1;
    for (const auto &item : items)
        total += item.size();
    const unsigned width = total < 0x100 ? 1 : total < 0x10000 ? 2 : total < 0x1000000 ? 3 : 4;
    out.u8(width);
    const auto offset = [&](std::size_t value) {
        for (unsigned k = width; k-- > 0;)
            out.u8(value >> (8 * k) & 0xFF);
    };
    std::size_t at = 1;
    offset(at);
    for (const auto &item : items)
        offset(at += item.size());
    for (const auto &item : items)
        out.bytes(view(item));
}

// A DICT with its operands left as stored. Offsets take five bytes, so the
// size of a DICT is known before they are.
class Dict {
  public:
    static constexpr unsigned charset = 15, encoding = 16, char_strings = 17, private_dict = 18, subroutines = 19,
                              variation_store = 24, font_array = 0x0C24, font_select = 0x0C25, ros = 0x0C1E;

    Dict(Bytes data, bool cff2) {
        std::size_t start = 0;
        for (std::size_t at = 0; at < data.size();) {
            unsigned byte = data.u8(at++);
            if (byte <= 21 || (cff2 && (byte == 22 || byte == 24))) {
                const auto operands = data.slice(start, at - 1 - start).data;
                if (byte == 12)
                    byte = 0x0C00 | data.u8(at++);
                entries_.push_back({byte, Data(operands.begin(), operands.end())});
                start = at;
            } else if (byte == 28) {
                at += 2;
            } else if (byte == 29) {
                at += 4;
            } else if (byte == 30) {
                while ((data.u8(at) & 0xF) != 0xF && data.u8(at) >> 4 != 0xF)
                    ++at;
                ++at;
            } else if (byte >= 247 && byte <= 254) {
                ++at;
            }
        }
    }

    bool has(unsigned op) const { return find(op) != nullptr; }
    // The integer operands of an entry.
    std::vector<std::size_t> numbers(unsigned op) const {
        std::vector<std::size_t> out;
        const auto *stored = find(op);
        if (!stored)
            return out;
        const Bytes data{*stored};
        for (std::size_t at = 0; at < data.size();) {
            const unsigned byte = data.u8(at++);
            if (byte == 28) {
                out.push_back(data.u16(at));
                at += 2;
            } else if (byte == 29) {
                out.push_back(data.u32(at));
                at += 4;
            } else if (byte >= 247 && byte <= 250) {
                out.push_back((byte - 247) * 256 + data.u8(at++) + 108);
            } else if (byte >= 139 && byte <= 246) {
                out.push_back(byte - 139);
            } else {
                malformed();
            }
        }
        return out;
    }
    std::size_t number(unsigned op, std::size_t fallback) const {
        const auto all = numbers(op);
        return all.empty() ? fallback : all.front();
    }

    void set(unsigned op, std::initializer_list<std::size_t> values) {
        TableWriter out;
        for (const auto value : values) {
            out.u8(29);
            out.u32(value);
        }
        auto *stored = find(op);
        if (!stored)
            stored = &entries_.emplace_back(op, Data{}).second;
        *stored = out.take();
    }
    void erase(unsigned op) {
        std::erase_if(entries_, [&](const auto &entry) { return entry.first == op; });
    }
    Data write() const {
        TableWriter out;
        for (const auto &[op, operands] : entries_) {
            out.bytes(operands);
            op >= 0x0C00 ? out.u16(op) : out.u8(op);
        }
        return out.take();
    }

  private:
    const Data *find(unsigned op) const {
        const auto entry = std::find_if(entries_.begin(), entries_.end(), [&](const auto &e) { return e.first == op; });
        return entry == entries_.end() ? nullptr : &entry->second;
    }
    Data *find(unsigned op) { return const_cast<Data *>(std::as_const(*this).find(op)); }

    std::vector<std::pair<unsigned, Data>> entries_;
};

// A Private DICT and its subroutines, written together.
struct Private {
    std::optional<Dict> dict;
    std::vector<Bytes> subroutines;

    Private(Bytes table, const Dict &owner, bool cff2) {
        const auto entry = owner.numbers(Dict::private_dict);
        if (entry.size() != 2)
            return;
        dict.emplace(table.slice(entry[1], entry[0]), cff2);
        if (const auto at = dict->number(Dict::subroutines, 0))
            subroutines = read_index(table, entry[1] + at, cff2 ? 4 : 2).items;
    }
    // Returns the size of the DICT itself.
    std::size_t write(TableWriter &out, unsigned count_size) {
        if (!subroutines.empty())
            dict->set(Dict::subroutines, {0});
        else
            dict->erase(Dict::subroutines);
        const auto size = dict->write().size();
        if (!subroutines.empty())
            dict->set(Dict::subroutines, {size});
        out.bytes(dict->write());
        if (!subroutines.empty())
            write_index(out, subroutines, count_size);
        return size;
    }
};

// Empty subroutines still have to end in CFF.
void clear_unused(std::vector<Bytes> &subroutines, const std::vector<bool> &used, bool cff2) {
    static constexpr std::uint8_t done[] = {11}; // return
    for (std::size_t i = 0; i < subroutines.size(); ++i)
        if (!used[i])
            subroutines[i] = cff2 ? Bytes{} : Bytes{done};
}

// String or character identifiers of the glyphs.
std::vector<unsigned> read_charset(Bytes table, std::size_t at, std::size_t count) {
    std::vector<unsigned> ids{0};
    if (at == 0) {
        for (unsigned id = 1; id < count; ++id)
            ids.push_back(id);
    } else if (at <= 2) {
        const auto listed = predefined_charset(static_cast<unsigned>(at));
        ids.assign(listed.begin(), listed.end());
    } else {
        const auto format = table.u8(at++);
        while (ids.size() < count) {
            const unsigned first = table.u16(at);
            const unsigned more = format == 0 ? 0 : format == 1 ? table.u8(at + 2) : table.u16(at + 2);
            at += format == 0 ? 2 : format == 1 ? 3 : 4;
            for (unsigned k = 0; k <= more; ++k)
                ids.push_back(first + k);
        }
    }
    ids.resize(count);
    return ids;
}

void write_charset(TableWriter &out, const std::vector<unsigned> &ids) {
    out.u8(2); // ranges
    for (std::size_t i = 1, next; i < ids.size(); i = next) {
        for (next = i + 1; next < ids.size() && ids[next] == ids[next - 1] + 1;)
            ++next;
        out.u16(ids[i]);
        out.u16(next - i - 1);
    }
}

// Glyph names and the strings of the Top DICT keep their numbers.
void clear_unused_strings(std::vector<Bytes> &strings, const Dict &top, const std::vector<unsigned> &ids) {
    constexpr std::size_t standard = 391;
    std::vector<bool> used(strings.size());
    const auto use = [&](std::size_t id) {
        if (id >= standard && id - standard < used.size())
            used[id - standard] = true;
    };
    std::for_each(ids.begin(), ids.end(), use);
    for (const unsigned op : {0, 1, 2, 3, 4, 0x0C00, 0x0C15, 0x0C16, 0x0C26})
        if (top.has(op))
            use(top.number(op, 0));
    for (std::size_t i = 0; i < strings.size(); ++i)
        if (!used[i])
            strings[i] = {};
    while (!strings.empty() && !used[strings.size() - 1])
        strings.pop_back();
}

template <class Font>
void write_font_select(TableWriter &out, const Font &font, const GlyphPlan &plan) {
    std::vector<std::pair<std::size_t, unsigned>> ranges;
    unsigned current = 0;
    for (std::size_t i = 0; i < plan.size(); ++i) {
        // Empty glyphs go on with the font before them.
        if (plan.sources[i] != GlyphPlan::empty)
            current = font.font_dict(static_cast<std::uint16_t>(plan.sources[i]));
        if (ranges.empty() || ranges.back().second != current)
            ranges.emplace_back(i, current);
    }
    out.u8(3);
    out.u16(ranges.size());
    for (const auto &[first, dict] : ranges) {
        out.u16(first);
        out.u8(dict);
    }
    out.u16(plan.size());
}

template <class Font> SubroutineUse trace(const Font &font, const GlyphPlan &plan) {
    SubroutineUse use;
    for (const auto source : plan.sources)
        if (source != GlyphPlan::empty)
            font.trace(static_cast<std::uint16_t>(source), use);
    if (use.local.empty())
        font.trace(0, use);
    return use;
}

std::vector<Bytes> char_strings(const Index &stored, const GlyphPlan &plan, bool cff2) {
    static constexpr std::uint8_t nothing[] = {14}; // endchar
    std::vector<Bytes> out;
    for (const auto source : plan.sources)
        out.push_back(source != GlyphPlan::empty ? stored.items.at(source) : cff2 ? Bytes{} : Bytes{nothing});
    return out;
}

// The parts that follow the DICTs of CFF and CFF2 alike. Every part notes
// its position in the Top DICT, whose size does not depend on them.
void write_fonts(TableWriter &out, Bytes table, const Index &stored, const SubroutineUse &use, Dict &top, bool cff2) {
    const unsigned count_size = cff2 ? 4 : 2;
    std::vector<Data> dicts;
    for (std::size_t i = 0; i < stored.items.size(); ++i) {
        Dict dict(stored.items[i], cff2);
        Private own(table, dict, cff2);
        if (own.dict) {
            clear_unused(own.subroutines, use.local.at(i), cff2);
            const auto at = out.size();
            const auto size = own.write(out, count_size);
            dict.set(Dict::private_dict, {size, at});
        }
        dicts.push_back(dict.write());
    }
    top.set(Dict::font_array, {out.size()});
    write_index(out, dicts, count_size);
}

} // namespace

std::vector<std::uint8_t> subset_cff(Bytes table, const GlyphPlan &plan, unsigned upem, std::size_t glyph_count) {
    const Cff font(table.data, upem, glyph_count);
    const auto use = trace(font, plan);
    const auto names = read_index(table, table.u8(2), 2), tops = read_index(table, names.end, 2);
    auto strings = read_index(table, tops.end, 2);
    auto global = read_index(table, strings.end, 2);
    clear_unused(global.items, use.global, false);
    Dict top(tops.items.at(0), false);
    const auto glyphs = read_index(table, top.number(Dict::char_strings, 0), 2);
    const auto stored_ids = read_charset(table, top.number(Dict::charset, 0), glyph_count);
    std::vector<unsigned> ids;
    for (std::size_t i = 0; i < plan.size(); ++i)
        ids.push_back(stored_ids[plan.sources[i] != GlyphPlan::empty ? plan.sources[i] : i]);
    const bool keyed = top.has(Dict::ros);
    if (!keyed)
        clear_unused_strings(strings.items, top, ids);
    const auto fonts = keyed ? read_index(table, top.number(Dict::font_array, 0), 2) : Index{};
    std::optional<Private> own;
    if (!keyed)
        own.emplace(table, top, false);

    top.erase(Dict::encoding); // cmap maps characters in OpenType
    // Reserve room for every offset; the values come once the parts are placed.
    for (const auto op : {Dict::charset, Dict::char_strings})
        top.set(op, {0});
    if (keyed)
        for (const auto op : {Dict::font_array, Dict::font_select})
            top.set(op, {0});
    else if (own->dict)
        top.set(Dict::private_dict, {0, 0});

    const auto start = [&](TableWriter &out) {
        out.u32(0x01000404);
        write_index(out, names.items, 2);
        write_index(out, std::vector<Data>{top.write()}, 2);
        write_index(out, strings.items, 2);
        write_index(out, global.items, 2);
    };
    TableWriter out;
    start(out);
    const auto head = out.size();

    top.set(Dict::charset, {out.size()});
    write_charset(out, ids);
    top.set(Dict::char_strings, {out.size()});
    if (keyed) {
        top.set(Dict::font_select, {out.size()});
        write_font_select(out, font, plan);
        top.set(Dict::char_strings, {out.size()});
    }
    write_index(out, char_strings(glyphs, plan, false), 2);
    if (keyed) {
        write_fonts(out, table, fonts, use, top, false);
    } else if (own->dict) {
        clear_unused(own->subroutines, use.local.at(0), false);
        const auto at = out.size();
        const auto size = own->write(out, 2);
        top.set(Dict::private_dict, {size, at});
    }

    TableWriter final_head;
    start(final_head);
    if (final_head.size() != head)
        malformed();
    auto result = out.take();
    const auto bytes = final_head.take();
    std::copy(bytes.begin(), bytes.end(), result.begin());
    return result;
}

std::vector<std::uint8_t> subset_cff2(Bytes table, const GlyphPlan &plan, unsigned upem, std::size_t glyph_count,
                                      unsigned axes) {
    const Cff2 font(table.data, upem, glyph_count, axes);
    const auto use = trace(font, plan);
    const std::size_t header = table.u8(2), top_size = table.u16(3);
    Dict top(table.slice(header, top_size), true);
    auto global = read_index(table, header + top_size, 4);
    clear_unused(global.items, use.global, true);
    const auto glyphs = read_index(table, top.number(Dict::char_strings, 0), 4),
               fonts = read_index(table, top.number(Dict::font_array, 0), 4);
    const auto store = top.number(Dict::variation_store, 0);
    const bool selects = top.has(Dict::font_select);

    top.set(Dict::char_strings, {0});
    top.set(Dict::font_array, {0});
    if (store)
        top.set(Dict::variation_store, {0});
    if (selects)
        top.set(Dict::font_select, {0});
    const auto start = [&](TableWriter &out) {
        const auto dict = top.write();
        out.u16(0x0200);
        out.u8(5);
        out.u16(dict.size());
        out.bytes(dict);
        write_index(out, global.items, 4);
    };
    TableWriter out;
    start(out);
    const auto head = out.size();
    if (store) {
        // The 16-bit size before the store is too short for large ones.
        const sfnt::VariationStore read(table.tail(store + 2), axes, "CFF2");
        std::size_t size = 0;
        for (const auto &range : read.ranges())
            size = std::max(size, range.second);
        top.set(Dict::variation_store, {out.size()});
        out.bytes(table.slice(store, 2 + size).data);
    }
    if (selects) {
        top.set(Dict::font_select, {out.size()});
        write_font_select(out, font, plan);
    }
    top.set(Dict::char_strings, {out.size()});
    write_index(out, char_strings(glyphs, plan, true), 4);
    write_fonts(out, table, fonts, use, top, true);

    TableWriter final_head;
    start(final_head);
    if (final_head.size() != head)
        malformed();
    auto result = out.take();
    const auto bytes = final_head.take();
    std::copy(bytes.begin(), bytes.end(), result.begin());
    return result;
}

} // namespace glyphometry::detail
