#include <glyphometry/anchors.h>
#include <glyphometry/glyph_math.hpp>
#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace {
using namespace glyphometry;
using binding::invoke;

const Contour &path(const gm_outline_t *outline, size_t index) {
    if (!outline || outline->open_contour)
        throw std::invalid_argument("expected a closed outline");
    const auto &contours = outline->outline.contours;
    if (index >= contours.size() || contours[index].empty())
        throw std::out_of_range("expected a nonempty contour at this index");
    return contours[index];
}

Point import_point(gm_xy_t p) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y))
        throw std::invalid_argument("nonfinite anchor coordinate");
    return {Rational(p.x), Rational(p.y)};
}

gm_xy_t export_point(const Point &p, bool exact) {
    const gm_xy_t xy{binding::finite_value(p.x), binding::finite_value(p.y)};
    if (exact && (Rational(xy.x) != p.x || Rational(xy.y) != p.y))
        throw std::range_error("anchor coordinate cannot be represented exactly in binary64");
    return xy;
}

void handles(const Segment &s, gm_anchor_t &from, gm_anchor_t &to, bool exact) {
    from.degree = static_cast<uint32_t>(s.size() - 1);
    if (from.degree == 1) {
        from.outgoing = from.position;
        to.incoming = to.position;
    } else {
        from.outgoing = export_point(s[1], exact);
        to.incoming = from.degree == 2 ? from.outgoing : export_point(s[2], exact);
    }
}
} // namespace

extern "C" {
int gm_outline_append_anchors(gm_outline_t *outline, const gm_anchor_t *anchors, size_t count) {
    return invoke<int>([&] {
        if (!outline || outline->open_contour)
            throw std::invalid_argument("expected a closed outline");
        if (!anchors || !count || count > SIZE_MAX / sizeof(*anchors))
            throw std::invalid_argument("invalid anchor array");
        Contour contour;
        contour.reserve(count);
        auto position = import_point(anchors[0].position);
        for (size_t i = 0; i < count; ++i) {
            const auto &from = anchors[i];
            const auto &to = anchors[i + 1 == count ? 0 : i + 1];
            if (from.degree < 1 || from.degree > 3)
                throw std::invalid_argument("anchor degree must be 1, 2 or 3");
            auto &s = contour.emplace_back();
            s.reserve(from.degree + 1);
            s.push_back(std::move(position));
            if (from.degree == 2 && (from.outgoing.x != to.incoming.x || from.outgoing.y != to.incoming.y))
                throw std::invalid_argument("quadratic handles must coincide");
            if (from.degree >= 2)
                s.push_back(import_point(from.outgoing));
            if (from.degree == 3)
                s.push_back(import_point(to.incoming));
            position = i + 1 == count ? contour.front().front() : import_point(to.position);
            s.push_back(position);
        }
        outline->outline.contours.push_back(std::move(contour));
        return 1;
    });
}

size_t gm_outline_anchor_count(const gm_outline_t *outline, size_t contour) {
    return invoke<size_t>([&] { return path(outline, contour).size(); });
}

int gm_outline_read_anchors(const gm_outline_t *outline, size_t contour, uint32_t flags,
                            gm_anchor_t *out, size_t capacity) {
    return invoke<int>([&] {
        const auto &segments = path(outline, contour);
        if (!out || capacity < segments.size())
            throw std::invalid_argument("insufficient anchor buffer");
        if (flags & ~(GM_ANCHORS_CUBIC | GM_ANCHORS_EXACT))
            throw std::invalid_argument("unknown anchor flag");
        // A late handle, including the one closing the contour, may fail
        // exact conversion. Release the whole buffer only after that check.
        const bool exact = flags & GM_ANCHORS_EXACT;
        std::vector<gm_anchor_t> result(segments.size());
        for (size_t i = 0; i < segments.size(); ++i)
            result[i].position = export_point(segments[i].front(), exact);
        for (size_t i = 0; i < segments.size(); ++i) {
            const auto &s = segments[i];
            auto &to = result[i + 1 == segments.size() ? 0 : i + 1];
            if ((flags & GM_ANCHORS_CUBIC) && s.size() < 4)
                handles(s.size() == 2 ? elevate(elevate(s)) : elevate(s), result[i], to, exact);
            else
                handles(s, result[i], to, exact);
        }
        std::copy(result.begin(), result.end(), out);
        return 1;
    });
}
} // extern "C"
