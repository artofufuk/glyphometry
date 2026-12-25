#pragma once

#include <glyphometry/geometry.hpp>
#include <array>
#include <chrono>
#include <cstddef>
#include <stop_token>
#include <string_view>

namespace glyphometry {
struct RepresentationProof;
}

namespace glyphometry::verification {

// raw uses the stated input UPM. Normalize to comparison_upm first, then apply
// (xx*x + xy*y + dx, yx*x + yy*y + dy) in the common frame.
struct Selection {
    Outline raw;
    std::string source_sha256{};  // Empty selects the canonical raw snapshot digest.
    std::string glyph = "selected-outline";
    std::string script = "unspecified";
    std::string language = "unspecified";
    std::string features = "unspecified";
    std::string snapshot_method = "caller-supplied";
    std::array<Rational, 6> transform{1, 0, 0, 1, 0, 0};
};

struct Inputs {
    Selection left, right;
    unsigned comparison_upm = 1000;
    std::string mapping = "caller-selected-pair";
};

struct VerifyLimits {
    std::size_t bytes_per_document = 4 * 1024 * 1024;
    std::size_t json_nodes = 450000;
    std::size_t segments = 16384;
    std::size_t pieces = 65536;
    std::size_t winding_visits = 262144;
    unsigned input_bits = 192;
    std::chrono::milliseconds wall_time{10000};
    std::stop_token cancel;
};
struct Verdict {
    bool accepted;
    std::string reason;
};

std::string canonical_outline_hash(const Outline& outline);
std::array<Outline, 2> prepare(const Inputs& inputs);
std::string encode_inputs(const Inputs& inputs);
std::string wrap_evidence(const Inputs& inputs, std::string_view family, std::string_view payload_json);
std::string encode_representation(const Inputs& inputs, const RepresentationProof& proof);
std::string encode_difference(const Inputs& inputs, const Point& witness, const std::array<int, 2>& winding);
Verdict verify_serialized(std::string_view inputs_json, std::string_view evidence_json,
                          const VerifyLimits& limits = {});
}
