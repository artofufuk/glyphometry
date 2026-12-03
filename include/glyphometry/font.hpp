#pragma once

#include "components.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <span>
#include <stdexcept>

namespace glyphometry {

class Unsupported : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Font {
public:
    explicit Font(const std::filesystem::path& path);
    // Copies a single uncompressed sfnt after checking its 128 MiB limit.
    explicit Font(std::span<const std::uint8_t> bytes);
    unsigned units_per_em() const;
    std::size_t glyph_count() const;
    const std::map<Mapping, GlyphId>& mappings() const;
    const std::vector<std::string>& names() const;
    bool has_stored_names() const;
    const std::string& limitation() const;
    const std::string& sha256() const;
    Outline outline(GlyphId glyph) const;
    SourcedOutline sourced_outline(GlyphId glyph, SelectionContext selection = {}) const;
private:
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};
}
