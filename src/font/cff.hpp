#pragma once

#include <glyphometry/geometry.hpp>
#include <cstdint>
#include <memory>
#include <span>

namespace glyphometry::detail {
class Cff {
public:
    explicit Cff(std::span<const std::uint8_t> table, unsigned upem, std::size_t glyph_count);
    const std::vector<std::string>& names() const;
    bool has_stored_names() const;
    Outline outline(std::uint16_t gid) const;
private:
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};
}
