#include <glyphometry/verifier.hpp>
#include "sha256.hpp"

namespace glyphometry::verification {

std::string canonical_outline_hash(const Outline& outline) {
    // Every field owns its length in octets. Sequence order, including contour
    // starts, is deliberately part of the snapshot's identity.
    std::string data = "glyphometry-outline-v1";
    auto append = [&](const std::string& text) {
        data += std::to_string(text.size());
        data += ':';
        data += text;
    };
    append(std::to_string(outline.units_per_em));
    append(outline.frame);
    append(std::to_string(outline.contours.size()));
    for (const auto& contour : outline.contours) {
        append(std::to_string(contour.size()));
        for (const auto& curve : contour) {
            append(std::to_string(curve.size()));
            for (const auto& p : curve) {
                append(p.x.str());
                append(p.y.str());
            }
        }
    }
    return glyphometry::detail::sha256({reinterpret_cast<const std::uint8_t*>(data.data()), data.size()});
}
}
