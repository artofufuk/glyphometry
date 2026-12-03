#include <glyphometry/measure.hpp>
#include "bezier_split.hpp"

#include <algorithm>
#include <stdexcept>

namespace glyphometry {
namespace {
using Box = std::array<Rational, 4>;
using Labels = std::array<unsigned, 2>;

struct Piece {
    Point first, last;
    Box box;
    bool line;
};

struct Stopped {
    MeasureStatus status;
    MeasureStop reason;
};

void check_cancel(std::stop_token token) {
    if (token.stop_requested())
        throw Stopped{MeasureStatus::cancelled, MeasureStop::cancelled};
}

bool fits(const Rational &coordinate) {
    auto n = numerator(coordinate);
    if (n < 0)
        n = -n;
    return (n >> 128) == 0 && (denominator(coordinate) >> 128) == 0;
}

void extend(Box &box, const Point &p) {
    box[0] = std::min(box[0], p.x);
    box[1] = std::min(box[1], p.y);
    box[2] = std::max(box[2], p.x);
    box[3] = std::max(box[3], p.y);
}

void partition_curve(const Segment &s, unsigned depth, std::vector<Piece> &pieces) {
    if (s.size() == 2 || !depth) {
        const auto &p = s.front();
        Box box{p.x, p.y, p.x, p.y};
        for (const auto &q : s)
            extend(box, q);
        pieces.push_back({p, s.back(), std::move(box), s.size() == 2});
        return;
    }
    auto [left, right] = detail::halves(s);
    partition_curve(left, depth - 1, pieces);
    partition_curve(right, depth - 1, pieces);
}

struct Geometry {
    std::array<std::vector<Piece>, 2> pieces;
    std::optional<Box> bounds;
    std::size_t segments = 0, count = 0;

    void append(const Outline &shape, unsigned side, const MeasureLimits &limits, std::stop_token token) {
        for (const auto &contour : shape.contours) {
            if (contour.empty())
                throw Stopped{MeasureStatus::invalid_input, MeasureStop::invalid_outline};
            if (contour.size() > limits.max_segments - segments)
                throw Stopped{MeasureStatus::limit, MeasureStop::segment_limit};
            segments += contour.size();
            for (std::size_t i = 0; i < contour.size(); ++i) {
                check_cancel(token);
                const auto &segment = contour[i];
                if (segment.size() < 2 || segment.size() > 4)
                    throw Stopped{MeasureStatus::invalid_input, MeasureStop::invalid_outline};
                for (const auto &p : segment) {
                    if (!fits(p.x) || !fits(p.y))
                        throw Stopped{MeasureStatus::limit, MeasureStop::coordinate_bits};
                    if (!bounds)
                        bounds = Box{p.x, p.y, p.x, p.y};
                    extend(*bounds, p);
                }
            }
            for (std::size_t i = 0; i < contour.size(); ++i) {
                const auto &segment = contour[i];
                if (segment.back() != contour[(i + 1) % contour.size()].front())
                    throw Stopped{MeasureStatus::invalid_input, MeasureStop::invalid_outline};
                const auto n = segment.size() == 2 ? 1u : 1u << limits.curve_depth;
                if (n > limits.max_pieces - count)
                    throw Stopped{MeasureStatus::limit, MeasureStop::piece_limit};
                count += n;
                partition_curve(segment, limits.curve_depth, pieces[side]);
            }
        }
    }
};

bool may_meet(const Piece &piece, const Box &box) {
    const auto &bounds = piece.box;
    if (bounds[2] <= box[0] || bounds[0] >= box[2] || bounds[3] <= box[1] || bounds[1] >= box[3])
        return false;
    if (!piece.line || piece.first == piece.last)
        return true;
    Rational dx = piece.last.x - piece.first.x, dy = piece.last.y - piece.first.y;
    // Extremize cross(direction, corner-first) over the rectangle.
    Rational low = dx * (box[dx < 0 ? 3 : 1] - piece.first.y) - dy * (box[dy < 0 ? 0 : 2] - piece.first.x);
    Rational high = dx * (box[dx < 0 ? 1 : 3] - piece.first.y) - dy * (box[dy < 0 ? 2 : 0] - piece.first.x);
    return low < 0 && high > 0;
}

unsigned classify(const std::vector<Piece> &pieces, const Box &box, const Point &center) {
    int winding = 0;
    for (const auto &piece : pieces) {
        if (may_meet(piece, box))
            return 2;
        const auto &a = piece.first;
        const auto &b = piece.last;
        const bool up = a.y <= center.y && center.y < b.y;
        const bool down = b.y <= center.y && center.y < a.y;
        if (!up && !down)
            continue;
        Rational cross = (b.x - a.x) * (center.y - a.y) - (b.y - a.y) * (center.x - a.x);
        if (up && cross > 0)
            ++winding;
        if (down && cross < 0)
            --winding;
    }
    return winding != 0;
}

MeasureInterval unknown_moment(const Rational &lo, const Rational &hi,
                               const Rational &cross_extent, const Rational &full_moment) {
    if (lo >= 0) return {0, full_moment};
    if (hi <= 0) return {full_moment, 0};
    // The most negative contribution occupies the entire negative half of the cell.
    const Rational negative = -cross_extent * lo * lo / 2;
    return {negative, full_moment - negative};
}

void accumulate(MeasureCertificate &cert, const Box &b, Labels labels) {
    const Rational width = b[2] - b[0], height = b[3] - b[1];
    const Rational area = width * height;
    const Rational mx = area * (b[0] + b[2]) / 2, my = area * (b[1] + b[3]) / 2;
    MeasureInterval partial_x, partial_y;
    if (labels[0] == 2 || labels[1] == 2) {
        partial_x = unknown_moment(b[0], b[2], height, mx);
        partial_y = unknown_moment(b[1], b[3], width, my);
    }
    std::array<bool, 7> guaranteed, possible{};
    guaranteed.fill(true);
    for (unsigned x = 0; x < 2; ++x)
        for (unsigned y = 0; y < 2; ++y) {
            if ((labels[0] != 2 && labels[0] != x) || (labels[1] != 2 && labels[1] != y))
                continue;
            const std::array<bool, 7> ops{bool(x), bool(y), x || y, x && y, y && !x, x && !y, x != y};
            for (std::size_t i = 0; i < ops.size(); ++i) {
                guaranteed[i] = guaranteed[i] && ops[i];
                possible[i] = possible[i] || ops[i];
            }
        }
    for (std::size_t i = 0; i < cert.regions.size(); ++i) {
        if (!possible[i])
            continue;
        auto &r = cert.regions[i];
        r.area.upper += area;
        if (guaranteed[i]) {
            r.area.lower += area;
            r.moment_x.lower += mx;
            r.moment_x.upper += mx;
            r.moment_y.lower += my;
            r.moment_y.upper += my;
        } else {
            r.moment_x.lower += partial_x.lower;
            r.moment_x.upper += partial_x.upper;
            r.moment_y.lower += partial_y.lower;
            r.moment_y.upper += partial_y.upper;
        }
    }
}

MeasureInterval centroid_range(const MeasureInterval &m, const MeasureInterval &a,
                               const Rational &axis_min, const Rational &axis_max) {
    std::array<Rational, 4> ends{m.lower / a.lower, m.upper / a.lower, m.lower / a.upper,
                                 m.upper / a.upper};
    auto [lo, hi] = std::minmax_element(ends.begin(), ends.end());
    return {std::max(*lo, axis_min), std::min(*hi, axis_max)};
}

struct Walker {
    const Geometry &geometry;
    const MeasureLimits &limits;
    std::stop_token token;
    MeasureResult &result;
    MeasureCertificate &cert;

    void visit(const Box &box, unsigned depth, Labels labels) {
        check_cancel(token);
        const Rational xm = (box[0] + box[2]) / 2, ym = (box[1] + box[3]) / 2;
        bool can_classify = true;
        for (unsigned side = 0; side != 2; ++side) {
            if (labels[side] != 2)
                continue;
            const auto &pieces = geometry.pieces[side];
            if (pieces.size() > limits.max_work - result.work) {
                result.stop = MeasureStop::work_limit;
                can_classify = false;
                continue;
            }
            result.work += pieces.size();
            labels[side] = classify(pieces, box, {xm, ym});
        }
        if ((labels[0] == 2 || labels[1] == 2) && can_classify) {
            if (depth == limits.max_depth) {
                if (result.stop == MeasureStop::complete)
                    result.stop = MeasureStop::depth_limit;
            } else if (limits.max_cells - result.cells < 4) {
                if (result.stop != MeasureStop::work_limit)
                    result.stop = MeasureStop::cell_limit;
            } else {
                result.cells += 4;
                cert.tree.push_back('#');
                visit({box[0], box[1], xm, ym}, depth + 1, labels);
                visit({xm, box[1], box[2], ym}, depth + 1, labels);
                visit({box[0], ym, xm, box[3]}, depth + 1, labels);
                visit({xm, ym, box[2], box[3]}, depth + 1, labels);
                return;
            }
        }
        cert.tree.push_back(static_cast<char>('0' + 3 * labels[0] + labels[1]));
        accumulate(cert, box, labels);
    }
};
} // namespace

MeasureResult measure_regions(const Outline &left, const Outline &right, const MeasureLimits &limits,
                              std::stop_token cancel) {
    MeasureResult result;
    try {
        check_cancel(cancel);
        if (!left.units_per_em || !right.units_per_em || left.frame.empty() || right.frame.empty())
            throw Stopped{MeasureStatus::invalid_input, MeasureStop::invalid_outline};
        if (left.frame != right.frame || left.units_per_em != right.units_per_em)
            throw Stopped{MeasureStatus::unsupported, MeasureStop::incompatible_frame};
        if (!limits.max_cells || limits.max_cells > 65533 || limits.max_depth > 12 ||
            limits.curve_depth > 5 || limits.max_work > 4'000'000 || limits.max_segments > 4096 ||
            limits.max_pieces > 16384)
            throw Stopped{MeasureStatus::limit, MeasureStop::invalid_limits};
        Geometry geometry;
        geometry.append(left, 0, limits, cancel);
        geometry.append(right, 1, limits, cancel);
        auto &cert = result.certificate.emplace();
        cert.moment_rule = MomentRule::signed_integral;
        cert.curve_depth = limits.curve_depth;
        cert.max_depth = limits.max_depth;
        cert.box = geometry.bounds.value_or(Box{0, 0, 1, 1});
        if (cert.box[0] == cert.box[2])
            cert.box[2] += 1;
        if (cert.box[1] == cert.box[3])
            cert.box[3] += 1;
        result.pieces = geometry.count;
        result.cells = 1;
        Walker{geometry, limits, cancel, result, cert}.visit(cert.box, 0, {2, 2});
        for (auto &region : cert.regions)
            if (region.area.lower > 0) {
                region.centroid_x = centroid_range(region.moment_x, region.area, cert.box[0], cert.box[2]);
                region.centroid_y = centroid_range(region.moment_y, region.area, cert.box[1], cert.box[3]);
            }
    } catch (const Stopped &stopped) {
        result.status = stopped.status;
        result.stop = stopped.reason;
        result.certificate.reset();
    }
    return result;
}
} // namespace glyphometry
