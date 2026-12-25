#pragma once

#include <glyphometry/measure.hpp>

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace glyphometry {

struct AxisMapPoint {
    Rational from, to;
};

struct VariationAxis {
    std::string tag;
    Rational minimum, default_value, maximum;
    bool hidden{};
    unsigned name_id{};
    // Inputs strictly increase. Outputs may be flat, never decreasing.
    // An empty map is the identity.
    std::vector<AxisMapPoint> avar;
};

struct NamedInstance {
    unsigned name_id{};
    std::vector<Rational> coordinates; // User coordinates in fvar axis order.
    std::optional<unsigned> postscript_name_id;
    bool implicit{};
};

namespace sfnt {
struct AxisReader;
class CrossAxisMap;
}

class AxisSpace {
public:
    [[nodiscard]] const std::vector<VariationAxis> &axes() const noexcept { return axes_; }

    // Stored records in order, followed by the default if no record defines it.
    [[nodiscard]] const std::vector<NamedInstance> &instances() const noexcept { return instances_; }

    // False when avar version 2 moves an axis by the positions of others.
    // A user range on one axis is then no box of normalized coordinates.
    [[nodiscard]] bool independent() const noexcept { return !cross_axis_; }

    // Clamp each user value, normalize on its side of the default, then
    // apply avar. Exact rational output is in fvar order. The dense form
    // requires one coordinate per axis. Omitted tags use axis defaults.
    [[nodiscard]] std::vector<Rational> normalize(std::span<const Rational> coordinates) const;
    [[nodiscard]] std::vector<Rational> normalize_tags(const std::map<std::string, Rational> &coordinates) const;

    // Full in-range user interval that normalizes exactly to this value.
    // Flat avar segments can give two distinct endpoints. Throws
    // std::invalid_argument for an unreachable value or an invalid axis
    // and Unsupported unless the axes are independent.
    [[nodiscard]] MeasureInterval preimage(std::size_t axis, const Rational &normalized) const;

    // Evaluate the fixed-point alternative. Round the input, default
    // normalization magnitude and avar segment increment to 16.16. Round
    // the final value to 2.14. Ties at each rounding go toward +infinity.
    // Cross-axis deltas apply to the 2.14 values and round once more.
    [[nodiscard]] std::vector<Rational> normalize_f2dot14(std::span<const Rational> coordinates) const;

private:
    friend struct sfnt::AxisReader;
    std::vector<VariationAxis> axes_;
    std::vector<NamedInstance> instances_;
    std::shared_ptr<const sfnt::CrossAxisMap> cross_axis_;
};

} // namespace glyphometry
