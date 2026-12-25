#pragma once

#include <glyphometry/axes.hpp>
#include <glyphometry/font.hpp>
#include <glyphometry/representation.hpp>

#include <array>

namespace glyphometry {
namespace sfnt { struct GridGlyph; }

// Finite precision applies to instances only. Rounding can introduce
// jumps between variation knots, even on an otherwise affine interval.
enum class OutlinePrecision { exact, fixed_26_6, binary32 };

struct OutlineSampling {
    OutlinePrecision precision = OutlinePrecision::fixed_26_6;
    // Integer pixels-per-em multiplier for fixed-point component transforms.
    // Output always stays in design units. Other modes require 1.
    unsigned ppem_scale = 1;
};

// A compiled glyph owns its tuple deltas and can outlive its source font.
// Calls are independent and do not mutate a global variation location.
class VariableGlyph {
public:
    [[nodiscard]] GlyphId glyph_id() const noexcept;
    [[nodiscard]] std::size_t axis_count() const noexcept;
    // Number of stored point, component and tuple entries visited by at().
    [[nodiscard]] std::size_t evaluation_work() const noexcept;

    // Coordinates are normalized, post-avar and in fvar axis order.
    // Keep exact unhinted control positions and stored point identities.
    [[nodiscard]] Outline at(std::span<const Rational> normalized) const;

    // As for at(), use post-avar coordinates in fvar order. Round stored
    // points before constructing implied points. Output is in font units.
    [[nodiscard]] Outline sample(std::span<const Rational> normalized, OutlineSampling sampling) const;

    // Sorted unique knots of all contributing component programs, including
    // zero and the reachable endpoints of the selected normalized axis.
    [[nodiscard]] std::vector<Rational> breaks(std::size_t axis) const;

    // Split a normalized box at active tuple knots. Each axis is sorted.
    // A fixed axis has one entry. Reject any active one-sided jump.
    [[nodiscard]] std::vector<std::vector<Rational>> partition(std::span<const MeasureInterval> box) const;

    // Conservative check on every tuple on one axis. A false result can
    // come from a tuple that is inactive on a more restricted slice.
    [[nodiscard]] bool continuous(std::size_t axis, const Rational &lower, const Rational &upper) const;

private:
    struct Impl;
    std::shared_ptr<const Impl> impl_;
    explicit VariableGlyph(std::shared_ptr<const Impl> impl);
    friend class VariableFont;
    friend class FixedGlyph;
};

struct FixedPoint {
    std::int64_t x{}, y{};
    bool operator==(const FixedPoint &) const = default;
};

// Repeated unhinted 26.6 evaluations on the post-avar F2DOT14 grid.
// Coordinates are raw ticks in fvar order. Divide output by scale() for
// font units. The immutable program owns its data and may be shared.
class FixedGlyph {
public:
    explicit FixedGlyph(const VariableGlyph &glyph, unsigned ppem_scale = 1);
    [[nodiscard]] GlyphId glyph_id() const noexcept;
    [[nodiscard]] unsigned units_per_em() const noexcept;
    [[nodiscard]] unsigned scale() const noexcept;
    [[nodiscard]] std::size_t axis_count() const noexcept;
    [[nodiscard]] std::size_t point_count() const noexcept;
    [[nodiscard]] std::size_t evaluation_work() const noexcept;
    // End indices are inclusive. Bit zero marks stored on-curve points.
    [[nodiscard]] std::span<const unsigned> ends() const noexcept;
    [[nodiscard]] std::span<const std::uint8_t> flags() const noexcept;
    // Supply exactly point_count() positions. No allocation on success.
    void evaluate(std::span<const std::int16_t> ticks, std::span<FixedPoint> output) const;

private:
    FixedGlyph(sfnt::GridGlyph &&source, unsigned ppem_scale);
    friend class FixedFont;
    friend class VariableFont;
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};

struct AdvanceFitOptions {
    std::string axis;                         // fvar tag
    MeasureInterval range;                    // closed user coordinate interval
    MeasureInterval target;                   // closed advance interval in font units
    std::map<std::string, Rational> fixed;     // other axes in user coordinates
};

struct AdvanceKnot {
    Rational normalized, advance;
};

struct AdvanceFit {
    MeasureInterval extent;                   // attained minimum and maximum advance
    std::vector<AdvanceKnot> profile;          // linear between successive normalized positions
    std::vector<MeasureInterval> solutions;    // maximal closed intervals in user coordinates
};

struct AdvanceFitResult {
    std::optional<AdvanceFit> fit;
    StopReason stop_reason = StopReason::none;
    WorkStats stats{};
};

class VariableFont {
public:
    explicit VariableFont(const std::filesystem::path &path);
    explicit VariableFont(std::span<const std::uint8_t> bytes);
    explicit VariableFont(const Font &font);
    // Transfer a standalone font without copying the bytes. Pointers
    // into the old vector must no longer be used to modify the data.
    [[nodiscard]] static VariableFont adopt(std::vector<std::uint8_t> &&bytes);
    // Full readers for a standalone font, with the same table checks as
    // the owning constructors. Bytes must remain alive and immutable.
    // A mapped file must not be edited or truncated while in use.
    [[nodiscard]] static VariableFont borrow(std::span<const std::uint8_t> bytes);
    [[nodiscard]] static VariableFont map_immutable(const std::filesystem::path &path);

    [[nodiscard]] const Font &font() const noexcept;
    [[nodiscard]] const AxisSpace &space() const noexcept;
    // Programs exist for gvar outlines. With CFF2 outlines these two throw
    // Unsupported; use outline() or outline_at().
    [[nodiscard]] VariableGlyph glyph(GlyphId id) const;
    // Compile directly for the grid when no rational outline is needed.
    [[nodiscard]] FixedGlyph fixed_glyph(GlyphId id, unsigned ppem_scale = 1) const;

    // User coordinates by axis tag. Missing axes take their defaults.
    [[nodiscard]] Outline outline(GlyphId id, const std::map<std::string, Rational> &coordinates = {}) const;
    // At normalized, post-avar coordinates in fvar order. Exact for gvar and CFF2.
    // As the font stores it, also for a glyph that has color. The others that
    // give outlines reject such glyphs, as Font does.
    [[nodiscard]] Outline outline_at(GlyphId id, std::span<const Rational> normalized) const;
    // Horizontal advance from HVAR if present, otherwise from gvar phantom points.
    [[nodiscard]] Rational advance(GlyphId id, const std::map<std::string, Rational> &coordinates = {}) const;
    [[nodiscard]] Rational advance_at(GlyphId id, std::span<const Rational> normalized) const;
    // How far a location moves the phantom points of a gvar glyph: left, right,
    // top and bottom. Zero for CFF2 outlines, which have none.
    [[nodiscard]] std::array<Point, 4> phantom_deltas(GlyphId id, std::span<const Rational> normalized) const;

    // Solve for every axis position at which the sum of unpositioned
    // advances is in target. Glyph IDs remain fixed. No shaping or GPOS.
    [[nodiscard]] AdvanceFitResult fit_advances(std::span<const GlyphId> run, const AdvanceFitOptions &options,
                                                 const ComparisonLimits &limits = {}, std::stop_token stop = {}) const;

private:
    struct Impl;
    VariableGlyph compile(GlyphId id) const;
    std::shared_ptr<const Impl> impl_;
};

} // namespace glyphometry
