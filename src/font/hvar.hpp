#pragma once

#include "variation_store.hpp"

namespace glyphometry::sfnt {

// The advance deltas of HVAR or VVAR, which start alike.
class Hvar {
  public:
    Hvar(Bytes table, unsigned axes, const std::string &name = "HVAR");
    [[nodiscard]] Rational advance_delta(unsigned gid, std::span<const Rational> normalized) const;
    void visit_deltas(unsigned gid, const VariationStore::Visitor &visit) const;
    [[nodiscard]] const VariationStore &store() const { return store_; }
    // Glyphs without a map use the first subtable by their id.
    [[nodiscard]] DeltaIndex index(unsigned gid) const { return map_ ? map_->at(gid) : DeltaIndex{0, gid}; }

  private:
    VariationStore store_;
    std::optional<DeltaIndexMap> map_;
};

} // namespace glyphometry::sfnt
