#pragma once

#include <glyphometry/axes.hpp>
#include "sfnt_reader.hpp"

namespace glyphometry::sfnt {

[[nodiscard]] AxisSpace read_axes(Bytes fvar, std::optional<Bytes> avar = std::nullopt);

} // namespace glyphometry::sfnt
