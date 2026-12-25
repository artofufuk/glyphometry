#pragma once

#include "components.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace glyphometry {

class Unsupported : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

namespace sfnt {
struct VariableReader;
class Directory;
struct CmapIndex;
std::vector<std::uint8_t> normalize_woff2(std::vector<std::uint8_t> decoded);
}

// Optional page index for repeated nominal lookups. Missing characters,
// surrogates and values beyond U+10FFFF map to glyph zero.
class GlyphMap {
public:
    [[nodiscard]] GlyphId lookup(std::uint32_t scalar) const noexcept;
    void lookup(std::span<const char32_t> text, std::span<GlyphId> output) const;
    [[nodiscard]] std::size_t storage_bytes() const noexcept;

private:
    struct Impl;
    std::shared_ptr<const Impl> impl_;
    explicit GlyphMap(const sfnt::CmapIndex &index);
    friend class FontCoverage;
    friend class Font;
};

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

    [[nodiscard]] GlyphMap compile() const;

private:
    explicit FontCoverage(std::shared_ptr<const sfnt::CmapIndex> index);
    friend class FontFace;
    std::shared_ptr<const sfnt::CmapIndex> index_;
};

class FontFace;

class Font {
public:
    explicit Font(const std::filesystem::path& path);
    // Copies a single sfnt after checking its 128 MiB limit. A WOFF2 file
    // is decoded first; the decoded font has the same limit.
    explicit Font(std::span<const std::uint8_t> bytes);
    // Share a standalone face with its original lifetime contract.
    // Borrowed bytes must outlive this reader and all of its copies.
    // Use FontFace::font() for collections or an independent snapshot.
    explicit Font(FontFace face);
    unsigned units_per_em() const;
    // Stored hmtx advance at the default location, in design units.
    unsigned default_advance(GlyphId glyph) const;
    std::size_t glyph_count() const;
    // Look up a single Unicode scalar without building the full mapping tree.
    [[nodiscard]] std::optional<GlyphId> glyph_id(std::uint32_t scalar) const noexcept;
    [[nodiscard]] GlyphMap compile_map() const;
    const std::map<Mapping, GlyphId>& mappings() const;
    const std::vector<std::string>& names() const;
    bool has_stored_names() const;
    bool is_variable() const noexcept;
    const std::string& limitation() const;
    const std::string& sha256() const;
    // Whether COLR, a picture or an SVG document draws the glyph in place of
    // its outline, see ColorFont.
    bool has_color(GlyphId glyph) const;
    // Rejects glyphs with color, whose outline is not what a reader sees.
    Outline outline(GlyphId glyph) const;
    // The outline as the font stores it. Color layers are made of these.
    Outline stored_outline(GlyphId glyph) const;
    SourcedOutline sourced_outline(GlyphId glyph, SelectionContext selection = {}) const;
private:
    friend struct sfnt::VariableReader;
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};

// A file owns its snapshot. borrow() requires immutable bytes that
// outlive every copy of the face and every returned table span.
// Use font() to obtain an owning outline reader.
class FontFace {
public:
    explicit FontFace(const std::filesystem::path &path, std::size_t index = 0);
    explicit FontFace(std::span<const std::uint8_t> data, std::size_t index = 0);
    // Opt in only for stable files. The underlying file must never
    // be modified or truncated while a mapped face is live.
    [[nodiscard]] static FontFace map_immutable(const std::filesystem::path &path, std::size_t index = 0);
    // Transfer an existing buffer. Never modify its bytes through old
    // pointers, even after the source vector has been moved from.
    [[nodiscard]] static FontFace adopt(std::vector<std::uint8_t> &&bytes, std::size_t index = 0);
    [[nodiscard]] static FontFace borrow(std::span<const std::uint8_t> bytes, std::size_t index = 0);
    [[nodiscard]] std::size_t face_count() const noexcept;
    [[nodiscard]] std::size_t face_index() const noexcept;
    [[nodiscard]] unsigned glyph_count() const noexcept;
    [[nodiscard]] unsigned units_per_em() const noexcept;
    [[nodiscard]] unsigned default_advance(GlyphId glyph) const;
    [[nodiscard]] std::optional<std::span<const std::uint8_t>> table(std::string_view tag) const;
    [[nodiscard]] FontFace select(std::size_t index) const;
    [[nodiscard]] FontCoverage coverage() const;
    [[nodiscard]] std::vector<std::uint8_t> standalone() const;
    [[nodiscard]] Font font() const;

private:
    struct Impl;
    friend class Font;
    [[nodiscard]] const sfnt::Directory &directory() const noexcept;
    [[nodiscard]] std::span<const std::uint8_t> single_bytes() const;
    explicit FontFace(std::shared_ptr<const Impl> impl);
    std::shared_ptr<const Impl> impl_;
};
}
