#pragma once

#include <glyphometry/design.hpp>
#include "sfnt_writer.hpp"

namespace glyphometry::detail {
// Map scalar pairs against ordered letters. Empty input omits the table.
std::vector<std::uint8_t> pair_positioning(std::span<const GridLetter> letters,
                                           std::span<const KerningPair> pairs);
}
