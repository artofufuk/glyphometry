#include <glyphometry/motion.hpp>
#include <glyphometry/representation.hpp>

#include <algorithm>
#include <iostream>
#include <map>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace glyphometry;
using Pair = std::pair<std::size_t, std::size_t>;
using Edges = std::map<Pair, Point>;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

Contour square(int side) {
    return {{{0, 0}, {side, 0}}, {{side, 0}, {side, side}},
            {{side, side}, {0, side}}, {{0, side}, {0, 0}}};
}

Contour cap() {
    return {{{0, 0}, {3, 7}, {6, 0}}, {{6, 0}, {0, 0}}};
}

Contour placed(Contour contour, const Point& displacement, std::size_t start = 0) {
    for (auto& segment : contour) {
        for (auto& point : segment) {
            point.x += displacement.x;
            point.y += displacement.y;
        }
    }
    std::rotate(contour.begin(), contour.begin() + start % contour.size(), contour.end());
    return contour;
}

Outline marks(const std::vector<Point>& origins) {
    Outline outline;
    for (std::size_t i = 0; i < origins.size(); ++i) {
        outline.contours.push_back(placed(cap(), origins[i], i));
    }
    return outline;
}

// Establish edge eligibility by comparing every actual point at each possible
// segment start. This oracle does not normalize a contour or choose an anchor.
std::optional<Point> displacement(const Contour& left, const Contour& right) {
    if (left.size() != right.size()) return std::nullopt;
    for (std::size_t start = 0; start < right.size(); ++start) {
        const auto& from = left.front().front();
        const auto& to = right[start].front();
        const Point delta{to.x - from.x, to.y - from.y};
        bool equal = true;
        for (std::size_t i = 0; i < left.size() && equal; ++i) {
            const auto& a = left[i];
            const auto& b = right[(start + i) % right.size()];
            equal = a.size() == b.size();
            for (std::size_t j = 0; j < a.size() && equal; ++j) {
                equal = (a[j].x + delta.x == b[j].x && a[j].y + delta.y == b[j].y);
            }
        }
        if (equal) return delta;
    }
    return std::nullopt;
}

Rational cost(const Point& delta) {
    return delta.x * delta.x + delta.y * delta.y;
}

// Enumerate every permutation, including distinctions between coincident
// contour indices. Keep all edges attained by a permutation of minimum cost.
struct Reference {
    Edges eligible;
    Edges optimal;
    std::optional<Rational> minimum;
};

Reference enumerate(const Outline& left, const Outline& right) {
    Reference reference;
    const auto count = left.contours.size();
    if (count != right.contours.size()) return reference;
    for (std::size_t i = 0; i < count; ++i) {
        for (std::size_t j = 0; j < count; ++j) {
            if (auto shift = displacement(left.contours[i], right.contours[j])) {
                reference.eligible.emplace(Pair{i, j}, *shift);
            }
        }
    }
    std::vector<std::size_t> permutation(count);
    std::iota(permutation.begin(), permutation.end(), std::size_t{0});
    do {
        Rational total = 0;
        Edges chosen;
        for (std::size_t i = 0; i < count; ++i) {
            auto edge = reference.eligible.find({i, permutation[i]});
            if (edge == reference.eligible.end()) break;
            total += cost(edge->second);
            chosen.insert(*edge);
        }
        if (chosen.size() != count) continue;
        if (!reference.minimum || total < *reference.minimum) {
            reference.minimum = total;
            reference.optimal.clear();
        }
        if (total == *reference.minimum) reference.optimal.insert(chosen.begin(), chosen.end());
    } while (std::next_permutation(permutation.begin(), permutation.end()));
    return reference;
}

MotionResult check_model(const Outline& left, const Outline& right) {
    const auto reference = enumerate(left, right);
    const auto result = minimum_contour_motion(left, right);
    if (!reference.minimum) {
        require(result.status == MotionStatus::incompatible, "ineligible pair acquired an assignment");
        return result;
    }
    require(result.status == MotionStatus::certified, "supported assignment was not certified");
    require(result.minimum_cost == *reference.minimum, "minimum differs from exhaustive permutations");
    const auto n = left.contours.size();
    require(result.assignment.size() == n && result.row_dual.size() == n &&
            result.column_dual.size() == n, "incomplete assignment or dual");
    std::vector<bool> used(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto j = result.assignment[i];
        require(j < n && !used[j], "assignment is not a bijection");
        used[j] = true;
        const auto edge = reference.eligible.find({i, j});
        require(edge != reference.eligible.end(), "returned assignment includes ineligible edge");
        if (result.row_dual[i] + result.column_dual[j] != cost(edge->second)) {
            std::cerr << "row " << i << " column " << j << " dual " << result.row_dual[i]
                      << " + " << result.column_dual[j] << " edge cost " << cost(edge->second)
                      << " certified minimum " << result.minimum_cost << "\n";
            throw std::runtime_error("selected edge has nonzero reduced cost");
        }
    }
    for (const auto& [indices, delta] : reference.eligible) {
        require(result.row_dual[indices.first] + result.column_dual[indices.second] <= cost(delta),
                "negative reduced cost");
    }
    Edges reported;
    for (const auto& edge : result.optimal_edges) {
        require(reported.emplace(Pair{edge.before, edge.after}, edge.delta).second,
                "duplicate optimal edge");
    }
    require(reported == reference.optimal, "optimal edge union differs from exhaustive permutations");
    return result;
}

std::vector<Outline> lattice_triples() {
    const std::vector<Point> lattice{{0, 0}, {2, 0}, {0, 2}, {2, 2}};
    std::vector<Outline> triples;
    for (std::size_t i = 0; i < lattice.size(); ++i) {
        for (std::size_t j = i; j < lattice.size(); ++j) {
            for (std::size_t k = j; k < lattice.size(); ++k) {
                triples.push_back(marks({lattice[i], lattice[j], lattice[k]}));
            }
        }
    }
    return triples;
}

void exhaustive_controls() {
    const auto triples = lattice_triples();
    require(triples.size() == 20, "lattice controls omitted");
    for (const auto& left : triples) {
        for (const auto& right : triples) check_model(left, right);
    }
    const Outline empty;
    require(check_model(empty, empty).minimum_cost == 0, "empty bijection must cost zero");
    check_model(empty, triples.front());
    const auto duplicates = marks(std::vector<Point>(6, Point{0, 0}));
    require(check_model(duplicates, duplicates).optimal_edges.size() == 36,
            "coincident contours lost distinct indices");
}

void ties_and_units() {
    const Outline left = marks({{-1, 0}, {1, 0}});
    const Outline right = marks({{0, -1}, {0, 1}});
    const auto tie = check_model(left, right);
    require(tie.minimum_cost == 4 && tie.optimal_edges.size() == 4,
            "orthogonal displacement tie must allow both bijections");
    const Rational epsilon(1, boost::multiprecision::cpp_int(1) << 90);
    const auto near = check_model(left, marks({{epsilon, -1}, {0, 1}}));
    require(near.optimal_edges.size() == 2 && near.assignment[0] == 1 && near.assignment[1] == 0,
            "a rational near-tie was rounded to a tie");
    require(near.minimum_cost == 4 - 2 * epsilon + epsilon * epsilon,
            "near-tie exact cost");
    const auto fractional_identity = marks({{epsilon, 0}, {0, 1}});
    require(check_model(fractional_identity, fractional_identity).minimum_cost == 0,
            "fractional anchor lattice must still produce a canonical zero cost");
    auto transformed = marks({{Rational(2, 3), Rational(-3, 4)}});
    auto origin = marks({{0, 0}});
    transformed.units_per_em = origin.units_per_em = 2048;
    const auto result = check_model(origin, transformed);
    require(result.minimum_cost == Rational(145, 144), "cost units must be squared font units");
    const auto& shift = result.optimal_edges.front().delta;
    require(shift == Point{Rational(2, 3), Rational(-3, 4)}, "translation must be before to after");
}

void periodic_cycles() {
    // All segments start and end at the same point. The sequence of the
    // intermediate controls is therefore the only way to distinguish starts.
    for (unsigned pattern = 0; pattern < 64; ++pattern) {
        Contour loop;
        for (unsigned bit = 0; bit < 6; ++bit) {
            const int height = 1 + static_cast<int>((pattern >> bit) & 1);
            loop.push_back({{0, 0}, {-1, height}, {0, 0}});
        }
        Outline left, right;
        left.contours.push_back(loop);
        for (std::size_t start = 0; start < loop.size(); ++start) {
            right.contours = {placed(loop, {3, -4}, start)};
            require(check_model(left, right).minimum_cost == 25,
                    "periodic directed cycle lost its translation");
        }
        std::swap(loop[1], loop[3]);
        right.contours = {loop};
        check_model(left, right);
    }
}

void record_scope() {
    const Outline plain = marks({{0, 0}});
    auto reversed = plain;
    std::reverse(reversed.contours[0].begin(), reversed.contours[0].end());
    for (auto& segment : reversed.contours[0]) std::reverse(segment.begin(), segment.end());
    check_model(plain, reversed);
    auto split = plain;
    split.contours[0] = {{{0, 0}, {Rational(3, 2), Rational(7, 2)}, {3, Rational(7, 2)}},
                         {{3, Rational(7, 2)}, {Rational(9, 2), Rational(7, 2)}, {6, 0}},
                         {{6, 0}, {0, 0}}};
    check_model(plain, split);
    require(compare_representation(plain, split).decision == Decision::proved_equal,
            "split control should remain exactly representable");
    auto edited = plain;
    edited.contours[0][0][1].x += Rational(1, 1024);
    check_model(plain, edited);

    // The small positive square stays strictly inside the equally oriented
    // large square. Moving it changes the records but keeps the nonzero fill.
    Outline nested;
    nested.contours = {square(100), placed(square(2), {5, 5})};
    Outline moved = nested;
    moved.contours = {placed(square(2), {9, 5}, 2), placed(square(100), {0, 0}, 3)};
    const auto motion = check_model(nested, moved);
    require(motion.minimum_cost == 16 && motion.optimal_edges.size() == 2,
            "nested square needs one translation of four units");
    require(compare(nested, moved).outcome == Decision::proved_equal,
            "changed contour records can keep the full nonzero fill");

    Outline visible;
    visible.contours = {square(2)};
    Outline shifted;
    shifted.contours = {placed(square(2), {4, 0})};
    require(check_model(visible, shifted).minimum_cost == motion.minimum_cost,
            "same displacement with a different filled-region decision");
    require(compare(visible, shifted, {{1, 1}}).outcome == Decision::proved_different,
            "translated isolated square must differ in fill");

    // Three contour types in two translated orders, followed by a change of
    // shape multiplicity for which no complete assignment can exist.
    const Contour cubic{{{1, 0}, {-3, 8}, {9, -4}, {6, 0}}, {{6, 0}, {1, 0}}};
    Outline mixed;
    mixed.contours = {cap(), cubic, square(3), placed(cubic, {8, 4})};
    Outline permuted;
    permuted.contours = {placed(cubic, {9, -2}, 1), placed(cap(), {6, 8}, 1),
                         placed(cubic, {2, 3}), placed(square(3), {0, 0}, 3)};
    check_model(mixed, permuted);
    permuted.contours[3] = cubic;
    check_model(mixed, permuted);
}

void limits_and_input() {
    const auto outline = marks({{0, 0}, {2, 3}, {1, -1}});
    std::stop_source request;
    request.request_stop();
    require(minimum_contour_motion(outline, outline, {}, request.get_token()).status == MotionStatus::cancelled,
            "pre-requested cancellation");
    const auto full = minimum_contour_motion(outline, outline);
    require(full.status == MotionStatus::certified && full.work > 0, "missing work count");
    MotionLimits limits;
    limits.max_work = full.work - 1;
    auto exhausted = minimum_contour_motion(outline, outline, limits);
    require(exhausted.status == MotionStatus::budget_exhausted && exhausted.optimal_edges.empty(),
            "insufficient work produced a final edge set");
    limits.max_work = full.work;
    require(minimum_contour_motion(outline, outline, limits).status == MotionStatus::certified,
            "identical work budget did not reproduce the assignment");
    limits = {};
    limits.max_coordinate_bits = 3;
    const auto fractional = marks({{Rational(1, 257), 0}});
    auto limited = minimum_contour_motion(fractional, fractional, limits);
    require(limited.status == MotionStatus::budget_exhausted,
            "precision limit became a geometric decision");
    limits = {};
    limits.max_contours = 2;
    require(minimum_contour_motion(outline, outline, limits).status == MotionStatus::budget_exhausted,
            "contour limit");
    limits = {};
    limits.max_segments = 2;
    require(minimum_contour_motion(outline, outline, limits).status == MotionStatus::budget_exhausted,
            "combined segment limit");
    auto other = outline;
    other.units_per_em *= 2;
    require(minimum_contour_motion(outline, other).status == MotionStatus::unsupported, "UPM mismatch");
    other = outline;
    other.frame = "other-origin";
    require(minimum_contour_motion(outline, other).status == MotionStatus::unsupported, "frame mismatch");
    other = outline;
    other.contours[0][0].back().x += 1;
    require(minimum_contour_motion(outline, other).status == MotionStatus::invalid_input, "open contour");
    other = outline;
    other.contours[0][0] = {{0, 0}};
    require(minimum_contour_motion(outline, other).status == MotionStatus::invalid_input, "invalid degree");
    // Some Boost versions retain 0/d when a rational zero is divided by an
    // integer expression. Input from a native caller represents zero either way.
    auto cap_at_origin = marks({{0, 0}});
    auto same = cap_at_origin;
    same.contours[0][0].front().x = Rational(0) / boost::multiprecision::cpp_int(36);
    const auto canonicalized = minimum_contour_motion(cap_at_origin, same);
    require(canonicalized.status == MotionStatus::certified && canonicalized.minimum_cost == 0,
            "equivalent native rational encodings changed contour continuity");
}

void denominator_limit() {
    // Integer powers of distinct primes are pairwise coprime. Each input
    // coordinate is small enough on its own, while their LCM exceeds 8192 bits.
    std::vector<Point> origins;
    for (unsigned prime = 2; origins.size() < 80; ++prime) {
        bool composite = false;
        for (unsigned factor = 2; factor * factor <= prime; ++factor)
            if (prime % factor == 0) composite = true;
        if (composite) continue;
        boost::multiprecision::cpp_int d = prime;
        while (boost::multiprecision::msb(d) < 110) d *= prime;
        origins.push_back({Rational(1, d), 0});
    }
    const auto outline = marks(origins);
    const auto result = minimum_contour_motion(outline, outline);
    require(result.status == MotionStatus::budget_exhausted &&
            result.reason == "anchor_lattice_bit_limit" && result.optimal_edges.empty(),
            "oversized combined anchor denominator produced a final decision");
}
} // namespace

int main() {
    try {
        exhaustive_controls();
        ties_and_units();
        periodic_cycles();
        record_scope();
        limits_and_input();
        denominator_limit();
        std::cout << "400 lattice comparisons checked against all contour permutations\n";
        std::cout << "64 repeated-control cycles checked at all 6 starts and after an exchange\n";
        std::cout << "Tie, unit, mixed-degree, representation, fill and budget controls passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
