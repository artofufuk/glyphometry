#pragma once

#include "internal.hpp"

namespace glyphometry::verification::internal {
void replay_polygon(const std::array<Outline, 2> &inputs, const json::value &payload, Budget &budget);
}
