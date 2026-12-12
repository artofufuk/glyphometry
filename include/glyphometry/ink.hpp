#pragma once

#include <glyphometry/measure.hpp>
#include <glyphometry/representation.hpp>
#include <cstdint>

namespace glyphometry {

// All distances use the left outline's design grid, including the optional
// clipping window. The right outline is rescaled by the exact UPM ratio.
struct InkWindow {
    Rational xmin{}, ymin{}, xmax{}, ymax{};
    friend bool operator==(const InkWindow &, const InkWindow &) = default;
};

struct InkOptions {
    std::optional<InkWindow> window;
    Rational max_area_width{1, 1024};
    unsigned max_depth = 24;
};

enum class InkStatus { bounded, invalid_input, incompatible_frame, limit, cancelled };
enum class InkDecision { pass, fail, undecided };

// An in-order dyadic partition of each original segment, left outline first.
// The three disjoint areas are measured after replacing only unresolved arcs
// by chords. Error bounds count each distinct uncertain patch at most once.
struct InkCertificate {
    std::string left_sha256, right_sha256;
    std::optional<InkWindow> window;
    std::vector<std::uint8_t> depths;
    Rational removed{}, shared{}, added{};
    Rational left_error{}, right_error{}, joint_error{};
    bool same_chain{};

    MeasureInterval area(RegionOp region) const;
    MeasureInterval iou() const;
    MeasureInterval dice() const;
    InkDecision min_iou(const Rational &threshold) const;
    friend bool operator==(const InkCertificate &, const InkCertificate &) = default;
};

struct InkResult {
    InkStatus status = InkStatus::invalid_input;
    std::optional<InkCertificate> certificate;
    bool target_met{};
    WorkStats stats{};
};

// Nonzero fill. A depth or piece ceiling may return a wider valid certificate.
// Hard work, arithmetic and cancellation stops return no certificate.
[[nodiscard]] InkResult compare_ink(const Outline &left, const Outline &right, const InkOptions &options = {},
                                    const ComparisonLimits &limits = {}, std::stop_token stop = {});

// Canonical JSON with exact rational strings, including a final newline.
std::string encode_ink(const InkCertificate &certificate);

} // namespace glyphometry
