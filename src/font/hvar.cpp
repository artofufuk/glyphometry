#include "hvar.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <stdexcept>

namespace glyphometry::sfnt {
namespace {

constexpr std::size_t header = 20;

Bytes store_of(Bytes table, const std::string &name) {
    table.require(0, header);
    if (table.u32(0) != 0x00010000)
        throw Unsupported("Unsupported " + name + " version");
    if (table.u32(4) < header)
        invalid(name + " item store overlaps header");
    return table.tail(table.u32(4));
}

} // namespace

Hvar::Hvar(Bytes table, unsigned axes, const std::string &name) : store_(store_of(table, name), axes, name) {
    const std::size_t store_at = table.u32(4), map_at = table.u32(8);
    std::vector<VariationStore::Range> ranges;
    ranges.reserve(store_.ranges().size() + 1);
    for (const auto &[begin, end] : store_.ranges())
        ranges.emplace_back(store_at + begin, store_at + end);
    if (map_at) {
        if (map_at < header)
            invalid(name + " advance map overlaps header");
        map_.emplace(table.tail(map_at), name);
        ranges.emplace_back(map_at, map_at + map_->extent());
    }
    // Tables need not be ordered. Shared data blocks may repeat exactly.
    std::sort(ranges.begin(), ranges.end());
    for (std::size_t i = 1; i < ranges.size(); ++i)
        if (ranges[i].first < ranges[i - 1].second && ranges[i] != ranges[i - 1])
            invalid("overlapping " + name + " data");
}

Rational Hvar::advance_delta(unsigned gid, std::span<const Rational> normalized) const {
    if (normalized.size() != store_.axes())
        throw std::invalid_argument("Expected one normalized coordinate per HVAR axis");
    return store_.delta(index(gid), normalized);
}

void Hvar::visit_deltas(unsigned gid, const VariationStore::Visitor &visit) const { store_.visit(index(gid), visit); }

} // namespace glyphometry::sfnt
