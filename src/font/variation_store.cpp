#include "variation_store.hpp"

#include "comparison_limits.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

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

} // namespace

DeltaIndexMap::DeltaIndexMap(Bytes map, const std::string &owner) : start_(map.data.data()) {
    const auto format = map.u8(0), flags = map.u8(1);
    if (format > 1)
        throw Unsupported("Unsupported " + owner + " index map format");
    // Format 1 widens only the entry count. The entries stay packed even for
    // a sparse set of queries.
    const std::size_t count = format ? map.u32(2) : map.u16(2);
    const std::size_t first = format ? 6 : 4;
    entry_size_ = 1 + ((flags >> 4) & 3);
    inner_bits_ = 1 + (flags & 15);
    if ((flags & 0xc0) || !count || inner_bits_ > 8 * entry_size_ || count > (map.size() - first) / entry_size_)
        invalid(owner + " index map");
    entries_ = map.slice(first, count * entry_size_);
}

DeltaIndex DeltaIndexMap::at(std::size_t item) const {
    const auto last = entries_.size() / entry_size_ - 1;
    const auto pos = std::min(item, last) * entry_size_;
    std::uint32_t entry = 0;
    for (unsigned i = 0; i < entry_size_; ++i)
        entry = (entry << 8) | entries_.u8(pos + i);
    return {entry >> inner_bits_, entry & ((1u << inner_bits_) - 1)};
}

VariationStore::VariationStore(Bytes store, unsigned axes, std::string owner) : owner_(std::move(owner)), axes_(axes) {
    if (store.u16(0) != 1)
        throw Unsupported("Unsupported " + owner_ + " item store format");
    const unsigned count = store.u16(6);
    const std::size_t header = 8 + 4 * count;
    store.require(0, header);
    ranges_.reserve(2 + count);
    ranges_.emplace_back(0, header);
    // Offsets are relative to the store.
    const auto subtable = [&](std::size_t offset) {
        if (offset < header || offset > store.size())
            invalid(owner_ + " item store offset");
        return offset;
    };

    const auto region_at = subtable(store.u32(2));
    Cursor list{store.tail(region_at)};
    if (!axes || list.u16() != axes)
        invalid(owner_ + " axis count mismatch");
    const unsigned regions = list.u16();
    if (regions & 0x8000)
        invalid(owner_ + " region count");
    if (regions > max_region_axes / axes)
        throw Unsupported(owner_ + " region list exceeds coordinate budget");
    coordinates_ = list.bytes.slice(list.pos, 6 * regions * axes);
    for (std::size_t i = 0; i < coordinates_.size(); i += 2) {
        const auto value = coordinates_.i16(i);
        if (value < -16384 || value > 16384)
            invalid(owner_ + " coordinate outside normalized range");
    }
    ranges_.emplace_back(region_at, region_at + list.pos + coordinates_.size());

    std::size_t remaining = max_columns;
    sets_.resize(count);
    for (unsigned i = 0; i < count; ++i) {
        const auto offset = store.u32(8 + 4 * i);
        if (!offset)
            continue; // A null outer subtable means no variation.
        const auto pos = subtable(offset);
        if (pos == region_at)
            invalid(owner_ + " delta rows overlap the region list");
        const auto block = store.tail(pos);
        const unsigned items = block.u16(0), packed = block.u16(2), columns = block.u16(4);
        const unsigned words = packed & 0x7fff;
        const bool wide = (packed & 0x8000) != 0;
        if (words > columns || columns > regions)
            invalid(owner_ + " delta row width");
        if (columns > remaining)
            throw Unsupported(owner_ + " item store exceeds column budget");
        remaining -= columns;
        const auto indexes = block.slice(6, 2 * columns);
        for (unsigned j = 0; j < columns; ++j)
            if (indexes.u16(2 * j) >= regions)
                invalid(owner_ + " region index out of range");
        const std::size_t start = 6 + 2 * columns;
        const std::size_t stride = (columns + words) * (wide ? 2u : 1u);
        if (items && stride > (block.size() - start) / items)
            invalid("truncated " + owner_ + " delta rows");
        const auto rows = block.slice(start, items * stride);
        sets_[i] = Rows{indexes, rows, stride, items, words, wide};
        ranges_.emplace_back(pos, pos + start + rows.size());
    }
}

bool VariationStore::contains(DeltaIndex index) const {
    return index.outer < sets_.size() && sets_[index.outer] && index.inner < sets_[index.outer]->count;
}

const VariationStore::Rows *VariationStore::rows(DeltaIndex index) const {
    if (index.outer >= sets_.size())
        invalid(owner_ + " outer index out of range");
    if (!sets_[index.outer])
        return nullptr;
    const auto &rows = *sets_[index.outer];
    if (index.inner >= rows.count)
        invalid(owner_ + " inner index out of range");
    return &rows;
}

template <class F> void VariationStore::for_columns(const Rows &rows, unsigned inner, const F &visit) const {
    Cursor row{rows.data.slice(inner * rows.row_size, rows.row_size)};
    for (std::size_t j = 0; j < rows.columns.size() / 2; ++j) {
        const auto value = read_delta(row, rows.long_words, j < rows.words);
        visit(rows.columns.u16(2 * j), value);
    }
}

std::span<const TupleAxis> VariationStore::support(unsigned region) const {
    std::call_once(once_, [this] {
        Cursor cursor{coordinates_};
        std::vector<TupleAxis> regions;
        regions.reserve(coordinates_.size() / 6);
        while (cursor.pos < coordinates_.size())
            regions.push_back({Rational(cursor.i16(), 16384), Rational(cursor.i16(), 16384),
                               Rational(cursor.i16(), 16384)});
        regions_ = std::move(regions);
    });
    return std::span(regions_).subspan(std::size_t{region} * axes_, axes_);
}

void VariationStore::visit(DeltaIndex index, const Visitor &visit) const {
    if (index.none())
        return;
    if (const auto *found = rows(index))
        for_columns(*found, index.inner, [&](unsigned region, std::int32_t value) { visit(support(region), value); });
}

Rational VariationStore::delta(DeltaIndex index, std::span<const Rational> normalized) const {
    Rational sum = 0;
    visit(index, [&](auto support, std::int32_t value) {
        if (!value)
            return;
        sum += value * tuple_scalar(support, normalized);
        if (detail::bit_size(sum) > 16384)
            throw Unsupported(owner_ + " delta exceeds precision budget");
    });
    return sum;
}

std::vector<unsigned> VariationStore::regions_of(unsigned outer) const {
    if (outer >= sets_.size())
        invalid(owner_ + " outer index out of range");
    std::vector<unsigned> out;
    if (sets_[outer])
        for (std::size_t j = 0; j < sets_[outer]->columns.size(); j += 2)
            out.push_back(sets_[outer]->columns.u16(j));
    return out;
}

StoreInstance::StoreInstance(const VariationStore &store, std::span<const Rational> normalized) : store_(store) {
    if (normalized.size() != store.axes())
        throw std::invalid_argument("Expected one normalized coordinate per variation axis");
    scalars_.reserve(store.region_count());
    for (unsigned r = 0; r < store.region_count(); ++r)
        scalars_.push_back(tuple_scalar(store.support(r), normalized).convert_to<double>());
}

double StoreInstance::delta(DeltaIndex index) const {
    double sum = 0;
    if (store_.contains(index))
        store_.for_columns(*store_.sets_[index.outer], index.inner,
                           [&](unsigned region, std::int32_t value) { sum += value * scalars_[region]; });
    return sum;
}

std::int32_t StoreInstance::rounded(DeltaIndex index) const {
    const auto value = std::round(delta(index));
    if (std::abs(value) > 0x3FFFFFFF)
        throw Unsupported("Variation delta exceeds the coordinate range");
    return static_cast<std::int32_t>(value);
}

} // namespace glyphometry::sfnt
