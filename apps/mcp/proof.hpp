#pragma once
#include <glyphometry/design.hpp>
#include <span>

namespace glyphometry::mcp {
struct ProofSlot {
    std::uint32_t scalar{};
    std::int64_t x{};
    unsigned advance{};
    int kerning{}; // consumed after this glyph
};
struct Proof {
    std::vector<ProofSlot> slots;
    std::int64_t advance{};
    std::string svg;
    std::vector<std::uint8_t> png;
};
// Left-to-right nominal design-space preview, not shaping or hinting.
Proof proof(const FontDesign &design, std::span<const std::uint32_t> scalars, unsigned ppem, bool guides,
            std::stop_token stop = {});
}
