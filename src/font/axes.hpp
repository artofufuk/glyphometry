#pragma once

#include <glyphometry/fixed_font.hpp>
#include "variation_store.hpp"

#include <memory>

namespace glyphometry::sfnt {

struct EncodedAxis {
    FixedAxis axis;
    Bytes map{};
    std::int16_t normalize(std::int32_t user) const;
};

// The item store of avar version 2, which moves axes by where the others are.
class CrossAxisMap {
  public:
    CrossAxisMap(Bytes avar, std::size_t tail, unsigned axes);
    // Takes the coordinates after the segment maps, one per axis.
    [[nodiscard]] std::vector<Rational> apply(std::span<const Rational> mapped, bool fixed) const;

  private:
    std::vector<std::uint8_t> bytes_;
    std::optional<DeltaIndexMap> map_;
    std::optional<VariationStore> store_;
};

struct AxisRecords {
    std::vector<EncodedAxis> axes;
    std::shared_ptr<const CrossAxisMap> cross_axis;
    Bytes instances;
    std::size_t stride;
    AxisRecords(Bytes fvar, std::optional<Bytes> avar);
};

[[nodiscard]] AxisSpace read_axes(Bytes fvar, std::optional<Bytes> avar = std::nullopt);

} // namespace glyphometry::sfnt
