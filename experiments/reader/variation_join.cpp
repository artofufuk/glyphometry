#include <glyphometry/variation_join.hpp>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace glyphometry;

// Treat lines as quadratics. At a split t, the incident controls A and
// B satisfy M = (1-t)A + tB. Recover the parent's control separately
// from both ends. This check never calls the polynomial join solver.
Point handle(const Segment &s) {
    if (s.size() == 3)
        return s[1];
    if (s.size() != 2)
        throw std::runtime_error("expected a TrueType segment");
    return {(s[0].x + s[1].x) / 2, (s[0].y + s[1].y) / 2};
}

struct Cut {
    bool allowed;
    std::optional<Rational> t;
};

Cut recover(const Contour &path, std::size_t seam) {
    const auto &left = path.at(seam ? seam - 1 : path.size() - 1);
    const auto &right = path.at(seam);
    const auto &p = left.front(), &m = right.front(), &q = right.back();
    const Point a = handle(left), b = handle(right);
    Rational t;
    if (a != b) {
        t = a.x != b.x ? (m.x - a.x) / (b.x - a.x) : (m.y - a.y) / (b.y - a.y);
    } else {
        if (m != a)
            return {false, {}};
        if (q == m)
            return {p == m, {}};
        // At a stationary join (P-M)/(Q-M) = (t/(1-t))^2.
        const Rational ratio = q.x != m.x ? (p.x - m.x) / (q.x - m.x) : (p.y - m.y) / (q.y - m.y);
        if (ratio <= 0)
            return {false, {}};
        const Rational root(sqrt(numerator(ratio)), sqrt(denominator(ratio)));
        if (root * root != ratio)
            return {false, {}};
        t = root / (1 + root);
    }
    if (t <= 0 || t >= 1)
        return {false, {}};
    const auto agrees = [&](auto axis) {
        return m.*axis == (1 - t) * (a.*axis) + t * (b.*axis) &&
               p.*axis + (a.*axis - p.*axis) / t == q.*axis + (b.*axis - q.*axis) / (1 - t);
    };
    if (!agrees(&Point::x) || !agrees(&Point::y))
        return {false, {}};
    return {true, t};
}

void verify(const VariableGlyph &glyph, const VariationJoin &answer, std::size_t c, std::size_t j) {
    auto at = [&](const auto &point) { return recover(glyph.at(point).contours.at(c), j); };
    if (answer.decision == JoinDecision::not_subdivision && !at(answer.witness).allowed)
        return;
    if (answer.decision == JoinDecision::parameter_mismatch) {
        const auto a = at(answer.reference), b = at(answer.witness);
        if (a.t && b.t && a.t != b.t)
            return;
    }
    if (answer.decision == JoinDecision::mergeable && answer.parameter) {
        // Generate the full-domain product independently using breaks(),
        // including any redundant knots. Also replay one interior point.
        std::vector<std::vector<Rational>> grid;
        std::vector<Rational> position;
        std::size_t total = 1;
        for (std::size_t i = 0; i < glyph.axis_count(); ++i) {
            const auto &axis = grid.emplace_back(glyph.breaks(i));
            if (total > 65536 / axis.size())
                throw std::runtime_error("independent replay too large");
            total *= axis.size();
            position.push_back((axis.front() + 2 * axis.back()) / 3);
        }
        for (std::size_t i = 0; i <= total; ++i) {
            if (i) {
                auto index = i - 1;
                for (std::size_t k = 0; k < grid.size(); ++k) {
                    position[k] = grid[k][index % grid[k].size()];
                    index /= grid[k].size();
                }
            }
            const auto cut = at(position);
            if (!cut.allowed || (cut.t && cut.t != answer.parameter))
                throw std::runtime_error("invalid merge");
        }
        return;
    }
    throw std::runtime_error("missing or invalid witness");
}

void run(const std::filesystem::path &path, bool exhaustive) {
    const VariableFont font(path);
    std::vector<MeasureInterval> box;
    for (const auto &a : font.space().axes())
        box.push_back({a.minimum < a.default_value ? -1 : 0, a.maximum > a.default_value ? 1 : 0});
    const std::vector<Rational> origin(box.size());
    std::size_t seen = 0, tested = 0, merges = 0, conflicts = 0, limited = 0;
    for (std::size_t id = 0; id < font.font().glyph_count(); ++id) {
        const auto glyph = font.glyph(static_cast<GlyphId>(id));
        const auto outline = glyph.at(origin);
        bool picked = false;
        for (std::size_t c = 0; c < outline.contours.size(); ++c) {
            const auto &p = outline.contours[c];
            if (p.size() < 2)
                continue;
            for (std::size_t j = 0; j < p.size(); ++j) {
                ++seen;
                // All candidates at the default and one unfiltered seam
                // per glyph. Every full-domain merge must work at default.
                const bool sample = !picked && j == id % p.size();
                if (!exhaustive && !sample && !recover(p, j).allowed)
                    continue;
                picked = picked || sample;
                const auto answer = variation_join(glyph, box, c, j);
                if (answer.stop_reason == StopReason::work_limit) {
                    ++limited;
                    continue;
                }
                verify(glyph, answer, c, j);
                ++tested;
                conflicts += answer.decision == JoinDecision::parameter_mismatch;
                if (answer.decision == JoinDecision::mergeable) {
                    ++merges;
                    std::cout << path.filename().string() << " gid=" << id << " contour=" << c
                              << " seam=" << j << " cut=" << *answer.parameter << '\n';
                }
            }
        }
    }
    std::cout << path.filename().string() << " seams=" << seen << " replayed=" << tested << " merges=" << merges
              << " conflicts=" << conflicts << " limited=" << limited << std::endl;
}
} // namespace

int main(int argc, char **argv) try {
    const bool all = argc > 1 && std::string_view(argv[1]) == "--all";
    if (argc < (all ? 3 : 2))
        return 2;
    for (int i = all ? 2 : 1; i < argc; ++i)
        run(argv[i], all);
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
