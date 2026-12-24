#include <glyphometry/glyph_math.hpp>

#include "offset_math.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace glyphometry {

using namespace detail;

namespace {

// A circular arc around a corner, built from certified cubics.
class ArcFit {
  public:
    ArcFit(const Point &center, const Rational &radius, int turn, const Rational &tolerance, const OffsetGrid &grid)
        : center_(center), radius_(radius), turn_(turn), tolerance_(tolerance), grid_(grid) {}

    // Appends the arc between two points of the circle in the turning direction.
    bool append(const Point &from, const Point &to, std::vector<Segment> &out, unsigned splits = 12) const {
        if (from == to)
            return true;
        const Point a = minus(from, center_), b = minus(to, center_);
        if (is_zero(a) || is_zero(b))
            return false;
        const Rational turned = turn_ * cross(a, b), aligned = dot(a, b);
        if (turned >= 0 && aligned >= 0) { // at most a quarter
            if (const auto handle = quarter_handle(unit(a), unit(b))) {
                Segment curve{from, grid_.round(plus(from, scaled(forward(unit(a)), *handle))),
                              grid_.round(minus(to, scaled(forward(unit(b)), *handle))), to};
                if (certify(curve)) {
                    out.push_back(std::move(curve));
                    return true;
                }
            }
            Segment chord{from, to};
            if (certify(chord)) {
                out.push_back(std::move(chord));
                return true;
            }
        }
        if (splits == 0)
            return false;
        const auto middle = grid_.round(plus(center_, scaled(unit(bisector(a, b, turned, aligned)), radius_)));
        return append(from, middle, out, splits - 1) && append(middle, to, out, splits - 1);
    }

  private:
    const Point &center_;
    const Rational &radius_;
    int turn_;
    const Rational &tolerance_;
    const OffsetGrid &grid_;

    Point forward(const Point &spoke) const { return scaled(left_normal(spoke), turn_); }

    Point bisector(const Point &a, const Point &b, const Rational &turned, const Rational &aligned) const {
        if (turned == 0 && aligned < 0)
            return forward(a);
        const Point sum = plus(unit(a), unit(b));
        if (is_zero(sum))
            return forward(a);
        return turned < 0 ? scaled(sum, -1) : sum; // more than a half turn
    }

    // 4/3 r tan(angle / 4) through the half angle.
    std::optional<Rational> quarter_handle(const Point &a, const Point &b) const {
        const auto half_length = [](const Point &v) -> Rational {
            const Rational length2 = norm2(v);
            return length2 == 0 ? Rational(0) : Rational(length2 * inverse_sqrt(length2) / 2);
        };
        const Rational sine = half_length(minus(b, a)), cosine = half_length(plus(b, a));
        if (1 + cosine <= 0)
            return std::nullopt;
        return Rational(4, 3) * radius_ * sine / (1 + cosine);
    }

    // Every point stays within half the tolerance of the circle.
    bool certify(const Segment &curve) const {
        const auto dx = subtract(from_bezier(coordinates(curve, &Point::x)), {center_.x});
        const auto dy = subtract(from_bezier(coordinates(curve, &Point::y)), {center_.y});
        const auto distance2 = add(multiply(dx, dx), multiply(dy, dy));
        const Rational inner = std::max<Rational>(0, radius_ - tolerance_ / 2), outer = radius_ + tolerance_ / 2;
        return positive_on_01(subtract(distance2, {inner * inner})) &&
               positive_on_01(subtract({outer * outer}, distance2));
    }
};

// A contour under construction that merges lines in one direction.
class ContourBuilder {
  public:
    void add(Segment s) {
        if (is_zero(start_direction(s)))
            return;
        if (!contour_.empty() && continues_line(contour_.back(), s))
            contour_.back()[1] = s[1];
        else
            contour_.push_back(std::move(s));
    }
    void line(const Point &a, const Point &b) { add({a, b}); }

    Contour close() {
        while (contour_.size() >= 2 && continues_line(contour_.back(), contour_.front())) {
            contour_.front()[0] = contour_.back()[0];
            contour_.pop_back();
        }
        return std::move(contour_);
    }

  private:
    Contour contour_;
};

struct OffsetSettings {
    Rational distance; // outward when positive
    OffsetJoin join;
    Rational tolerance, miter_limit;
};

// Offsets the contours of an outline with the fill on their left.
class ContourOffset {
  public:
    explicit ContourOffset(const OffsetSettings &settings)
        : settings_(settings), grid_(settings.tolerance, settings.distance) {}

    std::optional<Contour> run(const Contour &source) const {
        struct Side {
            Point corner;
            Point start_tangent, end_tangent;
            std::vector<Segment> curves;
        };
        std::vector<Side> sides;
        for (const auto &s : source) {
            auto curves = offset_curve(s, -settings_.distance, settings_.tolerance);
            const Hodograph h(s);
            const Point start = h.at(0), end = h.at(1);
            if (!curves || curves->empty() || is_zero(start) || is_zero(end))
                return std::nullopt;
            sides.push_back({s.back(), start, end, std::move(*curves)});
        }
        ContourBuilder out;
        for (std::size_t i = 0; i < sides.size(); ++i) {
            const auto &side = sides[i], &next = sides[(i + 1) % sides.size()];
            for (const auto &curve : side.curves)
                out.add(curve);
            const Corner corner{side.corner, side.end_tangent, next.start_tangent, side.curves.back().back(),
                                next.curves.front().front()};
            if (!join(corner, out))
                return std::nullopt;
        }
        return out.close();
    }

  private:
    struct Corner {
        Point at;
        Point arriving, leaving; // tangents
        Point from, to;          // offsets of the corner along both sides
    };

    OffsetSettings settings_;
    OffsetGrid grid_;

    bool join(const Corner &c, ContourBuilder &out) const {
        const Rational turn = cross(c.arriving, c.leaving);
        const bool reversal = turn == 0 && dot(c.arriving, c.leaving) < 0;
        if (turn == 0 && !reversal)
            return true;
        const bool gap = settings_.distance > 0 ? turn > 0 : turn < 0;
        if (!gap && !reversal) {
            // The sides overlap here. Passing through the corner keeps the
            // winding right and the overlap is removed afterwards.
            out.line(c.from, c.at);
            out.line(c.at, c.to);
            return true;
        }
        if (settings_.join == OffsetJoin::round)
            return round(c, out);
        if (settings_.join == OffsetJoin::miter && !reversal)
            if (const auto tip = miter_tip(c, turn)) {
                out.line(c.from, *tip);
                out.line(*tip, c.to);
                return true;
            }
        out.line(c.from, c.to);
        return true;
    }

    bool round(const Corner &c, ContourBuilder &out) const {
        const Rational radius = absolute(settings_.distance);
        std::vector<Segment> arc;
        if (!ArcFit(c.at, radius, sign(settings_.distance), settings_.tolerance, grid_).append(c.from, c.to, arc))
            return false;
        for (auto &curve : arc)
            out.add(std::move(curve));
        return true;
    }

    std::optional<Point> miter_tip(const Corner &c, const Rational &turn) const {
        const Rational along = cross(minus(c.to, c.from), c.leaving) / turn;
        if (along <= 0)
            return std::nullopt;
        const Point tip = plus(c.from, scaled(c.arriving, along));
        const Rational limit = settings_.miter_limit * settings_.distance;
        return norm2(minus(tip, c.at)) <= limit * limit ? std::optional(tip) : std::nullopt;
    }
};

// Cusps have no normal, so the pieces around them become sides of their own.
Contour split_at_cusps(const Contour &contour) {
    Contour result;
    for (const auto &s : contour)
        for (auto &piece : split_at(s, s.size() == 2 ? std::vector<Rational>{} : offset_cuts(s, false)))
            result.push_back(std::move(piece));
    return result;
}

} // namespace

std::optional<Outline> offset_outline(const Outline &outline, const Rational &distance, OffsetJoin join,
                                      Direction direction, const Rational &tolerance,
                                      const Rational &miter_limit) {
    if (tolerance <= 0)
        throw std::invalid_argument("Offset tolerance must be positive");
    if (miter_limit < 1)
        throw std::invalid_argument("Miter limit must be at least 1");
    for (const auto &contour : outline.contours)
        for (const auto &s : contour)
            require_segment(s);
    if (distance == 0)
        return with_direction(outline, direction);
    const auto source = with_direction(outline, Direction::postscript);
    if (!source || source->contours.empty())
        return source;

    const ContourOffset offset({distance, join, tolerance, miter_limit});
    std::vector<std::pair<Contour, Contour>> contours; // as divided at cusps, and its offset
    for (const auto &contour : source->contours) {
        if (contour.empty())
            continue;
        auto divided = split_at_cusps(contour);
        auto moved = offset.run(divided);
        if (!moved)
            return std::nullopt;
        contours.emplace_back(std::move(divided), std::move(*moved));
    }

    const Rational fine =
        std::min<Rational>({Rational(tolerance / 4), Rational(absolute(distance) / 8), Rational(1, 1024)});
    if (distance > 0) {
        Outline raw{source->units_per_em, source->frame, {}};
        for (auto &[original, moved] : contours)
            if (!moved.empty())
                raw.contours.push_back(std::move(moved));
        return remove_overlaps(raw, direction, fine);
    }

    // Inward, cut away the band between each contour and its offset.
    Outline rest = *source;
    for (const auto &[original, moved] : contours) {
        if (rest.contours.empty())
            break;
        Outline band{source->units_per_em, source->frame, {original}};
        if (!moved.empty())
            band.contours.push_back(reversed(moved));
        auto next = combine(rest, band, BooleanOp::subtract, Direction::postscript, fine);
        if (!next)
            return std::nullopt;
        rest = std::move(*next);
    }
    if (direction != Direction::postscript)
        for (auto &contour : rest.contours)
            contour = reversed(contour);
    return rest;
}

} // namespace glyphometry
