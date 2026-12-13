#pragma once

#include <glyphometry/geometry.hpp>
#include <cstdint>
#include <span>
#include <stop_token>
#include <string>

namespace glyphometry {

struct Letter {
    std::uint32_t scalar{};
    unsigned advance{};
    Outline outline;
};

struct TypefaceOptions {
    std::string family, postscript_name;
    unsigned units_per_em = 1000;
    int ascent = 800, descent = -200;
    Rational tolerance = 1; // Corresponding-parameter distance, in design units.
};

// Bounds enclose the maximum squared distance over all source segments.
// The lower bound is attained at (contour, segment, parameter). mean2
// integrates squared distance with equal weight for each source segment.
struct TransferError {
    Rational lower2{}, upper2{}, mean2{};
    std::size_t contour{}, segment{};
    Rational parameter{};
};

struct LetterReport {
    std::uint32_t scalar{};
    unsigned advance{};
    std::size_t segments{}, pieces{}, stored{}, implied{};
    Rational source_area{}, output_area{}; // Signed algebraic areas.
    // Upper bound on the area of the symmetric difference of the
    // nonzero fills, even when contours intersect or overlap.
    Rational fill_change_upper{};
    TransferError error;
};

struct Typeface {
    std::vector<std::uint8_t> bytes;
    std::string sha256;
    std::vector<LetterReport> letters; // Increasing scalar order. Glyph IDs start at 1.
};

// Compile original closed outlines into an unhinted, static TrueType font.
// Empty outlines are allowed for space characters. The result is returned
// only after the encoded bytes have been reopened and checked. Invalid
// designs, exhausted budgets and cancellation raise an exception.
[[nodiscard]] Typeface compile_typeface(const TypefaceOptions &options, std::span<const Letter> letters,
                                         std::stop_token stop = {});
} // namespace glyphometry
