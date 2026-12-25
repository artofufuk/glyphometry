#include "cmap_writer.hpp"

#include "table_writer.hpp"

#include <algorithm>
#include <bit>
#include <utility>

namespace glyphometry::detail {
namespace {

using Bytes = std::vector<std::uint8_t>;

// Characters mapped to consecutive glyphs.
struct CharacterRun {
    std::uint32_t first, last, glyph;
};

void extend(std::vector<CharacterRun> &runs, std::uint32_t scalar, std::uint32_t glyph) {
    if (!runs.empty() && runs.back().last + 1 == scalar &&
        runs.back().glyph + (scalar - runs.back().first) == glyph)
        runs.back().last = scalar;
    else
        runs.push_back({scalar, scalar, glyph});
}

Bytes cmap_format4(std::vector<CharacterRun> runs) {
    runs.push_back({0xFFFF, 0xFFFF, 0}); // the required last segment
    const auto count = static_cast<std::uint32_t>(runs.size());
    const std::uint32_t power = std::bit_floor(count);
    TableWriter t;
    t.u16(4); // format
    t.u16(16 + 8 * count); // length
    t.u16(0); // language
    t.u16(2 * count); // segCountX2
    t.u16(2 * power); // searchRange
    t.u16(static_cast<unsigned>(std::bit_width(power) - 1)); // entrySelector
    t.u16(2 * (count - power)); // rangeShift
    for (const auto &run : runs)
        t.u16(run.last);
    t.u16(0); // reservedPad
    for (const auto &run : runs)
        t.u16(run.first);
    for (const auto &run : runs)
        t.u16((run.glyph - run.first) & 0xFFFF); // idDelta
    for (std::uint32_t i = 0; i < count; ++i)
        t.u16(0); // idRangeOffset
    return t.take();
}

Bytes cmap_format12(std::span<const CharacterRun> runs) {
    TableWriter t;
    t.u16(12); // format
    t.u16(0); // reserved
    t.u32(16 + 12 * runs.size()); // length
    t.u32(0); // language
    t.u32(runs.size());
    for (const auto &run : runs) {
        t.u32(run.first);
        t.u32(run.last);
        t.u32(run.glyph);
    }
    return t.take();
}

// Every sequence names its glyph, also where the character alone would do.
Bytes cmap_format14(std::span<const SequenceMapping> sequences) {
    std::vector<std::span<const SequenceMapping>> selectors;
    for (std::size_t i = 0, next; i < sequences.size(); i = next) {
        for (next = i + 1; next < sequences.size() && sequences[next].selector == sequences[i].selector;)
            ++next;
        selectors.push_back(sequences.subspan(i, next - i));
    }
    const auto u24 = [](TableWriter &t, std::uint32_t value) {
        t.u8(value >> 16);
        t.u16(value & 0xFFFF);
    };
    TableWriter records, tables;
    const std::size_t start = 10 + 11 * selectors.size();
    for (const auto &group : selectors) {
        u24(records, group[0].selector);
        records.u32(0);
        records.u32(start + tables.size());
        tables.u32(group.size());
        for (const auto &sequence : group) {
            u24(tables, sequence.character);
            tables.u16(sequence.glyph);
        }
    }
    TableWriter t;
    t.u16(14); // format
    t.u32(start + tables.size()); // length
    t.u32(selectors.size());
    t.bytes(records.take());
    t.bytes(tables.take());
    return t.take();
}

} // namespace

std::vector<std::uint8_t> write_cmap(std::span<const CharacterMapping> characters,
                                     std::span<const SequenceMapping> sequences) {
    std::vector<CharacterRun> plane0, all;
    for (const auto &[character, glyph] : characters) {
        if (character <= 0xFFFF)
            extend(plane0, character, glyph);
        extend(all, character, glyph);
    }
    constexpr std::size_t max_runs = 8000; // the length of format 4 has 16 bits
    const auto format4 = plane0.size() > max_runs ? Bytes{} : cmap_format4(std::move(plane0));
    const auto format12 = all.empty() ? Bytes{} : cmap_format12(all);
    const auto format14 = sequences.empty() ? Bytes{} : cmap_format14(sequences);

    // Platform and encoding of each record in order, with the subtable it uses.
    struct Record {
        unsigned platform, encoding;
        const Bytes *subtable;
    };
    std::vector<Record> records{
        {0, 3, &format4}, {0, 4, &format12}, {0, 5, &format14}, {3, 1, &format4}, {3, 10, &format12}};
    std::erase_if(records, [](const Record &r) { return r.subtable->empty(); });
    const std::size_t start = 4 + 8 * records.size();

    TableWriter t;
    t.u16(0); // version
    t.u16(records.size());
    for (const auto &record : records) {
        t.u16(record.platform);
        t.u16(record.encoding);
        t.u32(start + (record.subtable == &format4 ? 0
                       : record.subtable == &format12 ? format4.size()
                                                      : format4.size() + format12.size()));
    }
    for (const auto *subtable : {&format4, &format12, &format14})
        t.bytes(*subtable);
    return t.take();
}

} // namespace glyphometry::detail
