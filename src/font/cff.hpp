#pragma once

#include <glyphometry/geometry.hpp>
#include <cstdint>
#include <memory>
#include <span>

namespace glyphometry::detail {

// Static outlines of a CFF table, with glyph names or keyed by CID.
class Cff {
public:
    explicit Cff(std::span<const std::uint8_t> table, unsigned upem, std::size_t glyph_count);
    const std::vector<std::string>& names() const;
    bool has_stored_names() const; // false in CID-keyed fonts
    Outline outline(std::uint16_t gid) const;
private:
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};

// Outlines of a CFF2 table at a location: normalized coordinates in fvar
// order, or none in a font without axes. Blended values stay exact.
class Cff2 {
public:
    Cff2(std::span<const std::uint8_t> table, unsigned upem, std::size_t glyph_count, unsigned axes);
    Outline outline(std::uint16_t gid, std::span<const Rational> normalized) const;
private:
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};
}
