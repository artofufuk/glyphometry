#pragma once

#include <glyphometry/font.hpp>
#include <stop_token>

namespace glyphometry::tyq {
void validate_profile(const FontFace &, std::stop_token);
} // namespace glyphometry::tyq
