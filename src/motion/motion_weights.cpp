#include <glyphometry/motion_weights.hpp>

#include <boost/json.hpp>
#include <algorithm>
#include <map>
#include <numeric>
#include <tuple>

namespace glyphometry {
namespace {
namespace json = boost::json;
using Assignment = std::vector<std::size_t>;
struct AxisCosts {
    Rational horizontal{}, vertical{};

    bool operator<(const AxisCosts& other) const {
        return std::tie(horizontal, vertical) < std::tie(other.horizontal, other.vertical);
    }
};
using AssignmentsByCost = std::map<AxisCosts, std::vector<Assignment>>;

void require(bool condition, const char* reason) {
    if (!condition)
        throw MotionWeightsUnavailable(reason);
}

void check_coordinate(const Rational& q) {
    const auto d = denominator(q);
    require(d <= 65536 && (d & (d - 1)) == 0, "weights grid exceeds 1/65536");
    static const Rational bound = boost::multiprecision::cpp_int(1) << 40;
    require(q >= -bound && q <= bound, "weights coordinate magnitude exceeds 2^40");
}

void check_outline(const Outline& outline, std::size_t& segments) {
    require(outline.contours.size() <= 6, "weights limit is six contours per selection");
    for (const auto& contour : outline.contours) {
        require(!contour.empty() && contour.size() <= 64, "weights contour length outside 1..64");
        segments += contour.size();
        require(segments <= 256, "weights limit is 256 segments across both selections");
        for (const auto& segment : contour) {
            require(segment.size() >= 2 && segment.size() <= 4, "invalid Bezier control count");
            for (const Point& p : segment) {
                check_coordinate(p.x);
                check_coordinate(p.y);
            }
        }
        for (std::size_t i = 0; i < contour.size(); ++i)
            require(contour[i].back() == contour[(i + 1) % contour.size()].front(), "unclosed contour");
    }
}

// Use the first junction as a trial correspondence and check every directed control.
std::optional<Point> displacement(const Contour& a, const Contour& b) {
    if (a.size() != b.size())
        return {};
    for (std::size_t offset = 0; offset < a.size(); ++offset) {
        const Point t{b[offset].front().x - a.front().front().x, b[offset].front().y - a.front().front().y};
        bool same = true;
        for (std::size_t s = 0; same && s < a.size(); ++s) {
            const auto& before = a[s];
            const auto& after = b[(s + offset) % b.size()];
            same = before.size() == after.size();
            for (std::size_t p = 0; same && p < before.size(); ++p)
                same = before[p].x + t.x == after[p].x && before[p].y + t.y == after[p].y;
        }
        if (same)
            return t;
    }
    return {};
}

struct EnvelopePiece {
    AssignmentsByCost::const_iterator group;
    std::optional<Rational> first_weight; // Unbounded below on the first piece.
};

json::array lower_envelope(const AssignmentsByCost& groups) {
    // Each line costs horizontal * weight + vertical. Within a slope, the
    // map places the lowest vertical cost first. It dominates all parallel lines.
    std::vector<AssignmentsByCost::const_iterator> least_intercepts;
    for (auto candidate = groups.begin(); candidate != groups.end(); ++candidate) {
        if (least_intercepts.empty() ||
            candidate->first.horizontal != least_intercepts.back()->first.horizontal) {
            least_intercepts.push_back(candidate);
        }
    }

    std::vector<EnvelopePiece> hull;
    for (auto it = least_intercepts.rbegin(); it != least_intercepts.rend(); ++it) {
        const auto group = *it;
        const auto& cost = group->first;
        std::optional<Rational> crossing;
        while (!hull.empty()) {
            const auto& previous = hull.back();
            const auto& previous_cost = previous.group->first;
            crossing = (cost.vertical - previous_cost.vertical) /
                       (previous_cost.horizontal - cost.horizontal);
            // At equality the previous line wins precisely at the crossing.
            if (!previous.first_weight || *crossing >= *previous.first_weight) {
                break;
            }
            hull.pop_back();
        }
        hull.push_back({group, crossing});
    }

    // Emit in ascending horizontal cost. Two neighbours share their crossing,
    // so even a piece that ends at weight zero belongs in the certificate.
    json::array regimes;
    std::optional<Rational> through;
    for (auto piece = hull.rbegin(); piece != hull.rend(); ++piece) {
        if (through && *through < 0) {
            break;
        }
        const auto& [cost, permutations] = *piece->group;
        const Rational from = std::max(Rational(0), piece->first_weight.value_or(0));
        json::array assignments;
        for (const auto& permutation : permutations) {
            json::array indices;
            for (auto target : permutation) {
                indices.emplace_back(target);
            }
            assignments.emplace_back(std::move(indices));
        }
        regimes.emplace_back(json::object{{"x2", cost.horizontal.str()}, {"y2", cost.vertical.str()},
            {"from", from.str()}, {"through", through ? json::value(through->str()) : json::value(nullptr)},
            {"assignments", std::move(assignments)}});
        through = piece->first_weight;
    }
    return regimes;
}
}

std::string contour_motion_weights_certificate(const verification::Inputs& in) {
    const auto& a = in.left.raw;
    const auto& b = in.right.raw;
    const std::array<Rational, 6> identity{1, 0, 0, 1, 0, 0};
    require(in.left.transform == identity && in.right.transform == identity, "weights require raw coordinates");
    require(!a.frame.empty() && a.frame == b.frame && in.comparison_upm > 0 &&
            in.comparison_upm == a.units_per_em && in.comparison_upm == b.units_per_em, "weights frame or units differ");
    std::size_t segments = 0;
    check_outline(a, segments);
    check_outline(b, segments);
    const auto n = a.contours.size();
    require(n == b.contours.size(), "different contour counts");
    std::vector<std::vector<std::optional<Point>>> edges(n, std::vector<std::optional<Point>>(n));
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = 0; j < n; ++j)
            edges[i][j] = displacement(a.contours[i], b.contours[j]);

    Assignment permutation(n);
    std::iota(permutation.begin(), permutation.end(), std::size_t{0});
    AssignmentsByCost groups;
    std::size_t admissible = 0;
    do {
        AxisCosts cost;
        bool legal = true;
        for (std::size_t i = 0; i < n; ++i) {
            const auto& delta = edges[i][permutation[i]];
            if (!delta) {
                legal = false;
                break;
            }
            cost.horizontal += delta->x * delta->x;
            cost.vertical += delta->y * delta->y;
        }
        if (legal) {
            groups[cost].push_back(permutation);
            ++admissible;
        }
    } while (std::next_permutation(permutation.begin(), permutation.end()));
    require(admissible > 0, "no directed cycle bijection");
    const json::object data{{"model", "directed-control-cycles/1"}, {"objective", "lambda-x2-plus-y2/1"},
        {"admissible", admissible}, {"regimes", lower_envelope(groups)}};
    return verification::wrap_evidence(in, "contour-motion-sensitivity-v1", json::serialize(data));
}
}
