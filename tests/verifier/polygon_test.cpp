#include <glyphometry/polygon_verifier.hpp>
#include <boost/json.hpp>
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace glyphometry;
using namespace verification;
namespace json = boost::json;

void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

Contour polygon(std::vector<Point> p) {
    Contour c;
    for (std::size_t i = 0; i < p.size(); ++i)
        c.push_back({p[i], p[(i + 1) % p.size()]});
    return c;
}

Outline shape(std::initializer_list<Contour> contours) {
    Outline o;
    o.contours = contours;
    return o;
}

Inputs inputs(Outline a, Outline b) {
    Inputs i;
    i.left.raw = std::move(a);
    i.right.raw = std::move(b);
    return i;
}

std::string accepted(const Inputs &i) {
    auto proof = encode_polygon_equality(i);
    auto verdict = verify_serialized(encode_inputs(i), proof);
    if (!verdict.accepted)
        throw std::runtime_error(verdict.reason);
    return proof;
}

Contour reversed(Contour c) {
    std::reverse(c.begin(), c.end());
    for (auto &e : c)
        std::reverse(e.begin(), e.end());
    return c;
}

void polygon_cases() {
    auto square = polygon({{0, 0}, {4, 0}, {4, 4}, {0, 4}});
    auto left = polygon({{0, 0}, {2, 0}, {2, 4}, {0, 4}});
    auto right = polygon({{2, 0}, {4, 0}, {4, 4}, {2, 4}});
    auto hole = polygon({{1, 1}, {1, 3}, {3, 3}, {3, 1}});
    auto seam = polygon({{4, 2}, {7, 3}, {4, 2}});
    auto point = polygon({{-1, -1}});
    accepted(inputs(shape({square}), shape({left, right})));
    accepted(inputs(shape({square, seam, point}), shape({square, square})));
    accepted(inputs(shape({square, hole}), shape({reversed(square), reversed(hole)})));
    accepted(inputs(shape({square, reversed(square), point}), {}));
    accepted(inputs(shape({polygon({{1, -3}, {1, 5}, {1, 8}})}), {}));

    // Non-dyadic proper crossing. Neither polygon has a vertex there.
    auto bow = polygon({{0, 0}, {5, 4}, {0, 4}, {3, 0}});
    auto i = inputs(shape({bow}), shape({reversed(bow)}));
    auto original = accepted(i);
    auto doc = json::parse(original);
    auto &critical = doc.as_object().at("proof").as_object().at("critical_x").as_array();
    auto intersection = std::find(critical.begin(), critical.end(), json::value("15/8"));
    check(intersection != critical.end(), "missing exact proper crossing");
    critical.erase(intersection);
    check(!verify_serialized(encode_inputs(i), json::serialize(doc)).accepted, "missing crossing accepted");
    critical.emplace_back("99");
    check(!verify_serialized(encode_inputs(i), json::serialize(doc)).accepted, "forged section accepted");
    critical[0] = "3/2";
    check(!verify_serialized(encode_inputs(i), json::serialize(doc)).accepted, "altered section accepted");
    auto positive = inputs(shape({square, hole}), shape({square}));
    auto different = encode_polygon_equality(positive);
    check(!verify_serialized(encode_inputs(positive), different).accepted, "filled hole accepted");
    auto moved = inputs(shape({square}), shape({square}));
    moved.right.transform[5] = Rational(1) / 65537;
    check(!verify_serialized(encode_inputs(moved), encode_polygon_equality(moved)).accepted,
          "translated fill accepted");
    check(!verify_serialized(encode_inputs(moved), original).accepted, "wrong input pair accepted");

    // The 4 affine endpoint functions agree pairwise only on a slice.
    auto skew = inputs(shape({square}), shape({polygon({{0, -1}, {4, 1}, {4, 5}, {0, 3}})}));
    check(!verify_serialized(encode_inputs(skew), encode_polygon_equality(skew)).accepted,
          "single slice mistaken for fill");
    VerifyLimits lim;
    lim.winding_visits = 1;
    check(!verify_serialized(encode_inputs(i), original, lim).accepted, "visit budget ignored");
    moved.right.raw.contours[0][0].insert(moved.right.raw.contours[0][0].begin(), Point{0, 0});
    bool unsupported = false;
    try {
        (void)encode_polygon_equality(moved);
    } catch (const std::invalid_argument &) {
        unsupported = true;
    }
    check(unsupported, "accepted curved polygon proof");
}
} // namespace
int main() {
    try {
        polygon_cases();
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
