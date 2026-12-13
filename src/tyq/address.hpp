#pragma once

#include <glyphometry/tyq.hpp>

namespace glyphometry::tyq {
// Both address profiles encode exactly 32 bytes. The prefix is checksummed.
std::string encode_address(std::string_view prefix, const PublicKey &);
PublicKey decode_address(std::string_view prefix, std::string_view text);
} // namespace glyphometry::tyq
