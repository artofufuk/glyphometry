#pragma once

#include <glyphometry/fixed_font.hpp>
#include "sfnt_reader.hpp"

namespace glyphometry::sfnt {

struct EncodedAxis {
    FixedAxis axis;
    Bytes map{};
    std::int16_t normalize(std::int32_t user) const;
};

struct AxisRecords {
    std::vector<EncodedAxis> axes;
    Bytes instances;
    std::size_t stride;
    AxisRecords(Bytes fvar, std::optional<Bytes> avar);
};

[[nodiscard]] AxisSpace read_axes(Bytes fvar, std::optional<Bytes> avar = std::nullopt);

} // namespace glyphometry::sfnt
