#include <glyphometry/shape_verifier.hpp>

#include <stdexcept>
#include <utility>

namespace glyphometry::verification {

Inputs shape_inputs(Selection left, Selection right, const Affine &m) {
    const std::array<Rational, 6> identity{1, 0, 0, 1, 0, 0};
    if (left.transform != identity || right.transform != identity)
        throw std::invalid_argument("Expected untransformed shape selections");
    if (m.xx * m.yy == m.xy * m.yx)
        throw std::invalid_argument("Singular shape map");
    left.transform = {m.xx, m.yx, m.xy, m.yy, m.dx, m.dy};
    const auto grid = left.raw.units_per_em;
    return {std::move(left), std::move(right), grid, "affine-shape"};
}

Verdict verify_shape(const Outline &left, const Outline &right, const ShapeMap &match,
                     const VerifyLimits &limits) {
    try {
        if (limits.cancel.stop_requested())
            return {false, "cancelled"};
        Selection a, b;
        a.raw = left;
        b.raw = right;
        const auto inputs = shape_inputs(std::move(a), std::move(b), match.transform);
        return verify_serialized(encode_inputs(inputs), encode_representation(inputs, match.proof), limits);
    } catch (const std::exception &e) {
        return {false, e.what()};
    }
}

} // namespace glyphometry::verification
