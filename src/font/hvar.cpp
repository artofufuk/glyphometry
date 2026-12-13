#include "hvar.hpp"
#include "comparison_limits.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace glyphometry::sfnt {
namespace {

constexpr std::size_t max_region_axes = 262144;
constexpr std::size_t max_columns = 524288;

std::int32_t read_delta(Cursor &row, bool wide, bool word) {
    if (!wide)
        return word ? row.i16() : row.i8();
    if (!word)
        return row.i16();
    const auto value = row.bytes.u32(row.pos);
    row.skip(4);
    return static_cast<std::int32_t>(value);
}

// Offsets are relative to the store. Preserve the full size_t difference
// before adding, including for 32-bit hosts.
std::size_t subtable(Bytes table, std::size_t store, std::size_t header, std::size_t relative) {
    if (relative < header || relative > table.size() - store)
        invalid("invalid HVAR item store offset");
    return store + relative;
}

} // namespace

Hvar::Hvar(Bytes table, unsigned axes) : axes_(axes) {
    table.require(0, 20);
    if (table.u32(0) != 0x00010000)
        throw Unsupported("Unsupported HVAR version");
    const std::size_t store_at = table.u32(4), map_at = table.u32(8);
    if (store_at < 20)
        invalid("HVAR item store overlaps header");
    const auto store = table.tail(store_at);
    if (store.u16(0) != 1)
        throw Unsupported("Unsupported HVAR item store format");
    const unsigned count = store.u16(6);
    const std::size_t header = 8 + 4 * count;
    store.require(0, header);
    using Range = std::pair<std::size_t, std::size_t>;
    // Store header, optional map, region list and at most one range per set.
    std::vector<Range> ranges;
    ranges.reserve(3 + count);
    ranges.emplace_back(store_at, store_at + header);

    if (map_at) {
        if (map_at < 20)
            invalid("HVAR advance map overlaps header");
        const auto map = table.tail(map_at);
        const auto format = map.u8(0), flags = map.u8(1);
        if (format > 1)
            throw Unsupported("Unsupported HVAR advance map format");
        // HVAR normally uses format 0. The common format 1 widens only
        // the entry count. Keep it packed even for a sparse set of queries.
        const std::size_t n = format ? map.u32(2) : map.u16(2);
        const std::size_t start = format ? 6 : 4;
        entry_size_ = 1 + ((flags >> 4) & 3);
        inner_bits_ = 1 + (flags & 15);
        if ((flags & 0xc0) || !n || inner_bits_ > 8 * entry_size_ || n > (map.size() - start) / entry_size_)
            invalid("invalid HVAR advance map");
        mapping_ = map.slice(start, n * entry_size_);
        ranges.emplace_back(map_at, map_at + start + mapping_.size());
    }

    const auto region_at = subtable(table, store_at, header, store.u32(2));
    Cursor list{table.tail(region_at)};
    if (!axes || list.u16() != axes)
        invalid("HVAR axis count mismatch");
    const unsigned regions = list.u16();
    if (regions & 0x8000)
        invalid("invalid HVAR region count");
    if (regions > max_region_axes / axes)
        throw Unsupported("HVAR region list exceeds coordinate budget");
    coordinates_ = list.bytes.slice(list.pos, 6 * regions * axes);
    for (std::size_t i = 0; i < coordinates_.size(); i += 2) {
        const auto value = coordinates_.i16(i);
        if (value < -16384 || value > 16384)
            invalid("HVAR coordinate outside normalized range");
    }
    ranges.emplace_back(region_at, region_at + list.pos + coordinates_.size());

    std::size_t remaining = max_columns;
    sets_.resize(count);
    for (unsigned i = 0; i < count; ++i) {
        const auto offset = store.u32(8 + 4 * i);
        if (!offset)
            continue; // A null outer subtable means no variation.
        const auto pos = subtable(table, store_at, header, offset);
        if (pos == region_at || pos == map_at)
            invalid("HVAR delta rows overlap the region list or advance map");
        const auto block = table.tail(pos);
        const unsigned items = block.u16(0), packed = block.u16(2), columns = block.u16(4);
        const unsigned words = packed & 0x7fff;
        const bool wide = (packed & 0x8000) != 0;
        if (words > columns || columns > regions)
            invalid("invalid HVAR delta row width");
        if (columns > remaining)
            throw Unsupported("HVAR item store exceeds column budget");
        remaining -= columns;
        const auto indexes = block.slice(6, 2 * columns);
        for (unsigned j = 0; j < columns; ++j)
            if (indexes.u16(2 * j) >= regions)
                invalid("HVAR region index out of range");
        const std::size_t start = 6 + 2 * columns;
        const std::size_t stride = (columns + words) * (wide ? 2u : 1u);
        if (items && stride > (block.size() - start) / items)
            invalid("truncated HVAR delta rows");
        const auto rows = block.slice(start, items * stride);
        sets_[i] = Rows{indexes, rows, stride, items, words, wide};
        ranges.emplace_back(pos, pos + start + rows.size());
    }

    // Tables need not be ordered. Shared data blocks may repeat exactly.
    std::sort(ranges.begin(), ranges.end());
    for (std::size_t i = 1; i < ranges.size(); ++i)
        if (ranges[i].first < ranges[i - 1].second && ranges[i] != ranges[i - 1])
            invalid("overlapping HVAR data");
}

Rational Hvar::advance_delta(unsigned gid, std::span<const Rational> normalized) const {
    if (normalized.size() != axes_)
        throw std::invalid_argument("Expected one normalized coordinate per HVAR axis");
    Rational delta = 0;
    visit_deltas(gid, [&](auto support, std::int32_t value) {
        if (!value)
            return;
        delta += value * tuple_scalar(support, normalized);
        if (detail::bit_size(delta) > 16384)
            throw Unsupported("HVAR advance exceeds precision budget");
    });
    return delta;
}

void Hvar::visit_deltas(unsigned gid, const Visitor &visit) const {
    unsigned outer = 0, inner = gid;
    if (entry_size_) {
        const auto last = mapping_.size() / entry_size_ - 1;
        const auto pos = std::min<std::size_t>(gid, last) * entry_size_;
        std::uint32_t entry = 0;
        for (unsigned i = 0; i < entry_size_; ++i)
            entry = (entry << 8) | mapping_.u8(pos + i);
        inner = entry & ((1u << inner_bits_) - 1);
        outer = entry >> inner_bits_;
        if (outer == 0xffff && inner == 0xffff)
            return;
    }
    if (outer >= sets_.size())
        invalid("HVAR outer index out of range");
    if (!sets_[outer])
        return;
    const auto &rows = *sets_[outer];
    if (inner >= rows.count)
        invalid("HVAR inner index out of range");

    std::call_once(once_, [this] {
        Cursor cursor{coordinates_};
        std::vector<TupleAxis> regions;
        regions.reserve(coordinates_.size() / 6);
        while (cursor.pos < coordinates_.size())
            regions.push_back({Rational(cursor.i16(), 16384), Rational(cursor.i16(), 16384),
                               Rational(cursor.i16(), 16384)});
        regions_ = std::move(regions);
    });
    Cursor row{rows.data.slice(inner * rows.row_size, rows.row_size)};
    for (std::size_t j = 0; j < rows.columns.size() / 2; ++j) {
        const auto value = read_delta(row, rows.long_words, j < rows.words);
        const std::size_t first = rows.columns.u16(2 * j) * axes_;
        visit(std::span(regions_).subspan(first, axes_), value);
    }
}

} // namespace glyphometry::sfnt
