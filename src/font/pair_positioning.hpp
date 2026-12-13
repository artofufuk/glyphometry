#pragma once

#include <glyphometry/design.hpp>
#include "sfnt_writer.hpp"

namespace glyphometry::detail {
// Optional byte offsets of XAdvance fields follow input order, even after GID sorting.
std::vector<std::uint8_t> pair_positioning(std::span<const GridLetter> letters,
                                           std::span<const KerningPair> pairs,
                                           std::span<std::size_t> adjustment_offsets = {});
}
