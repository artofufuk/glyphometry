#pragma once

#include <glyphometry/geometry.hpp>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace glyphometry::detail {

// The string identifiers of the Expert (1) and ExpertSubset (2) charsets.
std::span<const std::uint16_t> predefined_charset(unsigned id);

// The subroutines that charstrings call, by number, and for local ones by
// the Font DICT they belong to (one in a font that is not keyed by CID).
struct SubroutineUse {
    std::vector<bool> global;
    std::vector<std::vector<bool>> local;
};

// Static outlines of a CFF table, with glyph names or keyed by CID.
class Cff {
public:
    explicit Cff(std::span<const std::uint8_t> table, unsigned upem, std::size_t glyph_count);
    const std::vector<std::string>& names() const;
    bool has_stored_names() const; // false in CID-keyed fonts
    Outline outline(std::uint16_t gid) const;
    // Adds the subroutines of a glyph, and tells the Font DICT it takes them from.
    void trace(std::uint16_t gid, SubroutineUse& use) const;
    unsigned font_dict(std::uint16_t gid) const;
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
    void trace(std::uint16_t gid, SubroutineUse& use) const;
    unsigned font_dict(std::uint16_t gid) const;
private:
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};
}
