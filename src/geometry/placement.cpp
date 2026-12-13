#include <glyphometry/placement.hpp>

#include <algorithm>
#include <functional>
#include <limits>
#include <stdexcept>

namespace glyphometry {
namespace {
using I = std::int64_t;
#if defined(__SIZEOF_INT128__)
using Wide = __int128_t;
#else
using Wide = boost::multiprecision::int128_t;
#endif

void validate(GridBox b) {
    if (b.xmin > b.xmax || b.ymin > b.ymax)
        throw std::invalid_argument("Inverted placement box");
}

I narrow(Wide value) {
    if (value < std::numeric_limits<I>::min() || value > std::numeric_limits<I>::max())
        throw std::overflow_error("Placement exceeds the signed grid range");
    return static_cast<I>(value);
}

Rational anchor(I lo, I hi, BoxAnchor which) {
    switch (which) {
    case BoxAnchor::minimum: return lo;
    case BoxAnchor::center: return (Rational(lo) + hi) / 2;
    case BoxAnchor::maximum: return hi;
    }
    throw std::invalid_argument("Unknown box anchor");
}
} // namespace

std::optional<RunPlacement> fit_run(std::span<const PlacedBox> run, GridBox viewport, FixedPoint preferred) {
    validate(viewport);
    RunPlacement result{};
    auto &b = result.bounds;
    bool empty = true;
    for (std::size_t i = 0; i < run.size(); ++i) {
        const auto &[box, origin] = run[i];
        if (!box)
            continue;
        validate(*box);
        const auto include = [&](Wide value, I &edge, PlacementEdge &witness, bool lower) {
            if (empty || (lower ? value < edge : value > edge)) {
                edge = narrow(value);
                witness.index = i;
            }
        };
        include(Wide{box->xmin} + origin.x, b.xmin, result.left, true);
        include(Wide{box->ymin} + origin.y, b.ymin, result.bottom, true);
        include(Wide{box->xmax} + origin.x, b.xmax, result.right, false);
        include(Wide{box->ymax} + origin.y, b.ymax, result.top, false);
        empty = false;
    }
    if (empty)
        return std::nullopt;

    // At padding p, dx must lie in [left - p, right + p]. Each unit
    // of padding closes two units of deficit on both axes at once.
    const Wide left = Wide{viewport.xmin} - b.xmin, right = Wide{viewport.xmax} - b.xmax;
    const Wide bottom = Wide{viewport.ymin} - b.ymin, top = Wide{viewport.ymax} - b.ymax;
    const Wide deficit = std::max<Wide>({0, left - right, bottom - top});
    const Wide p = (deficit + 1) / 2; // A box spans at most 2^64 - 1 units.
    result.overflow = static_cast<std::uint64_t>(p);
    result.translations = {narrow(left - p), narrow(bottom - p), narrow(right + p), narrow(top + p)};
    const auto &t = result.translations;
    result.translation = {std::clamp(preferred.x, t.xmin, t.xmax), std::clamp(preferred.y, t.ymin, t.ymax)};
    result.left.clearance = narrow(result.translation.x - left);
    result.bottom.clearance = narrow(result.translation.y - bottom);
    result.right.clearance = narrow(right - result.translation.x);
    result.top.clearance = narrow(top - result.translation.y);
    return result;
}

Point anchor_shift(GridBox current, GridBox reference, BoxAnchor horizontal, BoxAnchor vertical) {
    validate(current);
    validate(reference);
    return {anchor(reference.xmin, reference.xmax, horizontal) - anchor(current.xmin, current.xmax, horizontal),
            anchor(reference.ymin, reference.ymax, vertical) - anchor(current.ymin, current.ymax, vertical)};
}

namespace {
struct ShiftLimits {
    Wide left, bottom, right, top;

    Wide stationary() const { return std::max<Wide>({0, left, bottom, -right, -top}); }
    Wide movable() const { return (std::max<Wide>({0, left - right, bottom - top}) + 1) / 2; }
    FixedPoint nearest(Wide pad) const {
        const auto project = [pad](Wide lower, Wide upper) {
            return narrow(std::clamp<Wide>(0, lower - pad, upper + pad));
        };
        return {project(left, right), project(bottom, top)};
    }
};

ShiftLimits limits(const AtlasBounds &slot, SlotFitOptions options) {
    if (slot.frame)
        validate(*slot.frame);
    if (!slot.envelope)
        return {};
    if (!slot.frame)
        throw std::invalid_argument("A nonempty slot requires a frame");
    validate(*slot.envelope);
    // A 64-bit signed coordinate times a 32-bit scale needs at most
    // 96 bits. Negate only after widening, including for INT64_MIN.
    const auto floor_edge = [&](Wide edge) -> Wide {
        const Wide n = edge * options.numerator;
        return n / options.denominator - (n % options.denominator < 0);
    };
    const auto &f = *slot.frame;
    const auto &e = *slot.envelope;
    return {floor_edge(f.xmin) - floor_edge(e.xmin), floor_edge(f.ymin) - floor_edge(e.ymin),
            floor_edge(-Wide{e.xmax}) - floor_edge(-Wide{f.xmax}),
            floor_edge(-Wide{e.ymax}) - floor_edge(-Wide{f.ymax})};
}
} // namespace

SlotFit fit_slots(std::span<const AtlasBounds> slots, SlotFitOptions options) {
    if (!options.numerator || !options.denominator)
        throw std::invalid_argument("Expected a positive slot scale");
    std::vector<ShiftLimits> bounds;
    bounds.reserve(slots.size());
    Wide padding = 0;
    for (const auto &slot : slots) {
        const auto &entry = bounds.emplace_back(limits(slot, options));
        padding = std::max(padding, entry.movable());
    }
    // Every slot must fit with motion. At padding p, exactly the slots
    // whose stationary cost exceeds p require motion. With k moves the
    // (k+1)th largest stationary cost is therefore the other lower bound.
    if (options.max_moves < slots.size()) {
        std::vector<Wide> costs;
        costs.reserve(slots.size());
        for (const auto &entry : bounds)
            costs.push_back(entry.stationary());
        auto pivot = costs.begin() + options.max_moves;
        std::nth_element(costs.begin(), pivot, costs.end(), std::greater<Wide>{});
        padding = std::max(padding, *pivot);
    }
    if (padding > std::numeric_limits<std::uint64_t>::max())
        throw std::overflow_error("Slot padding exceeds the unsigned grid range");
    SlotFit result{static_cast<std::uint64_t>(padding), {}};
    for (std::size_t i = 0; i < slots.size(); ++i)
        if (bounds[i].stationary() > padding)
            result.moves.push_back({i, slots[i].glyph, bounds[i].nearest(padding)});
    return result;
}

} // namespace glyphometry
