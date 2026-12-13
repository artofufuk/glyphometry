#pragma once
#include <glyphometry/tyq.hpp>

namespace glyphometry::ownership {
using View = std::span<const std::uint8_t>;
inline constexpr std::size_t record_size = 240;

struct Claim {
    std::string owner;
    std::string copy_id;
    std::string source_sha256;
};

// An assertion by a pinned publisher about an exact standalone font.
// The name is public. Resolve the publisher independently of both inputs.
[[nodiscard]] tyq::Bytes issue(View font, std::string_view owner, const tyq::PublicKey &, const tyq::Signer &);
[[nodiscard]] Claim verify(View font, View record, const tyq::PublicKey &trusted);

// Embed a verified record into an unsigned, aligned sfnt, or authenticate
// the embedded record against the byte-exact reconstruction of its source.
[[nodiscard]] tyq::Bytes embed(View font, View record, const tyq::PublicKey &trusted);
[[nodiscard]] Claim verify_embedded(View font, const tyq::PublicKey &trusted);
} // namespace glyphometry::ownership
