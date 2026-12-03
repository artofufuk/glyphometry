#pragma once
#include <glyphometry/verifier.hpp>

inline glyphometry::verification::VerifyLimits smoke_verify_limits() {
    glyphometry::verification::VerifyLimits limits;
    limits.bytes_per_document = 16384;
    limits.json_nodes = 4096;
    limits.segments = 128;
    limits.pieces = 256;
    limits.winding_visits = 8192;
    limits.input_bits = 64;
    return limits;
}
