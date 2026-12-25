#pragma once

#include <glyphometry/grid_bounds.hpp>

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
    // The single-axis forms throw Unsupported when avar version 2 moves axes
    // by the positions of others. Give the whole location then.
    [[nodiscard]] std::int16_t normalize(std::size_t axis, std::int32_t user) const;
    [[nodiscard]] std::vector<std::int16_t> normalize(std::span<const std::int32_t> user) const;
    // Largest closed interval of representable in-range user values
    // whose normalized ticks fall in [first, last]. Empty if unreachable.
    [[nodiscard]] std::optional<FixedRange> preimage(std::size_t axis, std::int16_t first,
                                                      std::int16_t last) const;
    [[nodiscard]] FixedGlyph fixed_glyph(GlyphId id, unsigned ppem_scale = 1) const;
    // Single-location query. Only active tuple payloads are decoded.
    [[nodiscard]] FixedDrawing draw(GlyphId id, std::span<const std::int16_t> ticks, unsigned ppem_scale = 1) const;
    // One location, one result per ID in input order. Empty outlines
    // return nullopt. Both methods share work storage within the batch.
    // On a decoding failure earlier elements may already have been written.
    void control_boxes(std::span<const GlyphId> ids, std::span<const std::int16_t> ticks,
                       std::span<std::optional<GridBox>> output, unsigned ppem_scale = 1) const;
    void trace_boxes(std::span<const GlyphId> ids, std::span<const std::int16_t> ticks,
                     std::span<std::optional<GridBox>> output, unsigned ppem_scale = 1) const;
    // Read the original glyf drawing directly, without applying gvar.
    [[nodiscard]] FixedDrawing default_drawing(GlyphId id, unsigned ppem_scale = 1) const;

private:
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};

} // namespace glyphometry
