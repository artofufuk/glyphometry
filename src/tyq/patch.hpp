#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace glyphometry::tyq {

// Keep the offsets and the exact bytes they refer to together. The GPOS
// writer provides adjustment positions only after its encoded table matches.
class PairTemplate {
public:
    using View = std::span<const std::uint8_t>;
    explicit PairTemplate(std::vector<std::uint8_t> sfnt);
    [[nodiscard]] View bytes() const noexcept { return bytes_; }
    [[nodiscard]] View pairs() const noexcept { return bytes().subspan(gpos_, length_); }
    void expect_pairs(View expected) const;
    [[nodiscard]] std::vector<std::uint8_t> replace(View replacement) const;

private:
    std::vector<std::uint8_t> bytes_;
    std::size_t gpos_{}, length_{}, adjustment_{};
};
} // namespace glyphometry::tyq
