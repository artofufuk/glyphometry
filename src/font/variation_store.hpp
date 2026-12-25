#pragma once

#include "gvar.hpp"

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace glyphometry::sfnt {

// Names a delta set of an ItemVariationStore.
struct DeltaIndex {
    unsigned outer = 0xFFFF, inner = 0xFFFF;
    // Items without variation use this pair.
    bool none() const { return outer == 0xFFFF && inner == 0xFFFF; }
    friend bool operator==(const DeltaIndex &, const DeltaIndex &) = default;
};

// DeltaSetIndexMap, formats 0 and 1.
class DeltaIndexMap {
  public:
    DeltaIndexMap(Bytes map, const std::string &owner);

    // Items beyond the map share its last entry.
    DeltaIndex at(std::size_t item) const;
    // Bytes that the map takes from its start.
    std::size_t extent() const { return entries_.data.data() - start_ + entries_.size(); }

  private:
    const std::uint8_t *start_;
    Bytes entries_;
    unsigned entry_size_, inner_bits_;
};

// ItemVariationStore, which HVAR, VVAR, MVAR, GDEF, avar, COLR and CFF2 share.
// The font owns the bytes. The structure is checked once and region
// coordinates turn into fractions when a query first needs them.
class VariationStore {
  public:
    // `store` starts at the store and may go on behind it. `owner` names the
    // table in errors.
    VariationStore(Bytes store, unsigned axes, std::string owner);

    unsigned axes() const { return axes_; }
    std::size_t region_count() const { return coordinates_.size() / (6 * axes_); }

    // Whether the store has a delta set with this index.
    [[nodiscard]] bool contains(DeltaIndex index) const;

    using Visitor = std::function<void(std::span<const TupleAxis> support, std::int32_t delta)>;
    // Calls back for each region of a delta set. A null subtable has none.
    void visit(DeltaIndex index, const Visitor &visit) const;
    [[nodiscard]] Rational delta(DeltaIndex index, std::span<const Rational> normalized) const;

    // Regions that the subtable `outer` blends, as CFF2 uses them.
    [[nodiscard]] std::vector<unsigned> regions_of(unsigned outer) const;
    [[nodiscard]] std::span<const TupleAxis> support(unsigned region) const;

    using Range = std::pair<std::size_t, std::size_t>;
    // The bytes in use, counted from the store: its header, the region list
    // and the subtables, which may repeat and are not sorted.
    [[nodiscard]] const std::vector<Range> &ranges() const { return ranges_; }

  private:
    struct Rows {
        Bytes columns, data;
        std::size_t row_size;
        unsigned count, words;
        bool long_words;
    };
    const Rows *rows(DeltaIndex index) const;
    template <class F> void for_columns(const Rows &rows, unsigned inner, const F &visit) const;
    friend class StoreInstance;

    std::string owner_;
    unsigned axes_;
    Bytes coordinates_{};
    std::vector<std::optional<Rows>> sets_;
    std::vector<Range> ranges_;
    mutable std::once_flag once_;
    mutable std::vector<TupleAxis> regions_;
};

// A store at one location, for the many small lookups of text layout. The
// contribution of each region is worked out exactly once and then rounded to
// binary64, so a delta is far closer to the exact value than a design unit.
class StoreInstance {
  public:
    StoreInstance(const VariationStore &store, std::span<const Rational> normalized);

    // An index outside the store gives no delta, as text engines treat it.
    [[nodiscard]] double delta(DeltaIndex index) const;
    // Rounded to the nearest design unit, halves away from zero.
    [[nodiscard]] std::int32_t rounded(DeltaIndex index) const;

  private:
    const VariationStore &store_;
    std::vector<double> scalars_;
};

} // namespace glyphometry::sfnt
