#pragma once

#include <glyphometry/variable.hpp>

namespace glyphometry {

// User coordinates are signed 16.16 integers. Normalized coordinates
// are signed F2DOT14 ticks after avar, in fvar order.
struct FixedAxis {
    std::string tag;
    std::int32_t minimum, default_value, maximum;
    bool hidden;
    unsigned name_id;
};

struct FixedRange {
    std::int32_t first, last;
    bool operator==(const FixedRange &) const = default;
};

struct FixedDrawing {
    std::vector<FixedPoint> points;
    std::vector<unsigned> ends;
    std::vector<std::uint8_t> flags;
    unsigned scale{};
};

// A by-ID TrueType reader. File and span constructors take snapshots.
// When given a borrowed face the caller must keep its bytes immutable
// and alive. Compiled glyphs are independent of the reader.
class FixedFont {
public:
    explicit FixedFont(const std::filesystem::path &path);
    explicit FixedFont(std::span<const std::uint8_t> bytes);
    explicit FixedFont(FontFace face);
    [[nodiscard]] static FixedFont borrow(std::span<const std::uint8_t> bytes);
    [[nodiscard]] const FontFace &face() const noexcept;
    [[nodiscard]] std::size_t axis_count() const noexcept;
    [[nodiscard]] const FixedAxis &axis(std::size_t index) const;
    [[nodiscard]] std::int16_t normalize(std::size_t axis, std::int32_t user) const;
    // Largest closed interval of representable in-range user values
    // whose normalized ticks fall in [first, last]. Empty if unreachable.
    [[nodiscard]] std::optional<FixedRange> preimage(std::size_t axis, std::int16_t first,
                                                      std::int16_t last) const;
    [[nodiscard]] FixedGlyph fixed_glyph(GlyphId id, unsigned ppem_scale = 1) const;
    // Single-location query. Only active tuple payloads are decoded.
    [[nodiscard]] FixedDrawing draw(GlyphId id, std::span<const std::int16_t> ticks, unsigned ppem_scale = 1) const;
    // Read the original glyf drawing directly, without applying gvar.
    [[nodiscard]] FixedDrawing default_drawing(GlyphId id, unsigned ppem_scale = 1) const;

private:
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};

} // namespace glyphometry
