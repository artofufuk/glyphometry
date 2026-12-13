#pragma once

#include "components.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>

namespace glyphometry {

class Unsupported : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

namespace sfnt { struct VariableReader; struct CmapIndex; }

// Standalone Unicode coverage for font selection. Checks the directory,
// glyph count and selected cmap, without decoding outlines or names.
// Missing mappings return nullopt. Variation sequences require an
// explicit default or alternate entry in cmap format 14.
class FontCoverage {
public:
    explicit FontCoverage(const std::filesystem::path &path);
    explicit FontCoverage(std::span<const std::uint8_t> bytes);
    [[nodiscard]] std::optional<GlyphId> glyph_id(std::uint32_t scalar) const noexcept;
    [[nodiscard]] std::optional<GlyphId> glyph_id(std::uint32_t scalar, std::uint32_t selector) const noexcept;

private:
    std::shared_ptr<const sfnt::CmapIndex> index_;
};

class Font {
public:
    explicit Font(const std::filesystem::path& path);
    // Copies a single uncompressed sfnt after checking its 128 MiB limit.
    explicit Font(std::span<const std::uint8_t> bytes);
    unsigned units_per_em() const;
    // Stored hmtx advance at the default location, in design units.
    unsigned default_advance(GlyphId glyph) const;
    std::size_t glyph_count() const;
    // Look up a single Unicode scalar without building the full mapping tree.
    [[nodiscard]] std::optional<GlyphId> glyph_id(std::uint32_t scalar) const noexcept;
    const std::map<Mapping, GlyphId>& mappings() const;
    const std::vector<std::string>& names() const;
    bool has_stored_names() const;
    bool is_variable() const noexcept;
    const std::string& limitation() const;
    const std::string& sha256() const;
    Outline outline(GlyphId glyph) const;
    SourcedOutline sourced_outline(GlyphId glyph, SelectionContext selection = {}) const;
private:
    friend struct sfnt::VariableReader;
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};
}
