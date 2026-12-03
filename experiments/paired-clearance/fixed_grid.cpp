#include <glyphometry/font.hpp>
#include <glyphometry/gap_verifier.hpp>

#include <algorithm>
#include <iostream>
#include <optional>
#include <stdexcept>

// Uses only the scalar clearance interface available in glyphometry 0.8.
namespace {
using namespace glyphometry;
namespace v = glyphometry::verification;

std::optional<GapInterval> measure(const Outline &body, const Outline &dot, const Rational &dx,
                                   const std::string &font_hash, unsigned contour) {
    v::Inputs in;
    in.comparison_upm = body.units_per_em;
    in.left.raw = body;
    in.right.raw = dot;
    in.left.source_sha256 = in.right.source_sha256 = font_hash;
    in.left.glyph = "gid 152 contours 0,1";
    in.right.glyph = "gid 152 contour " + std::to_string(contour);
    in.right.transform[4] = dx;
    auto effective = v::prepare(in);
    GapLimits limits;
    limits.vertical_tolerance = Rational(1, 131072);
    limits.max_depth = 48;
    const auto r = local_vertical_clearance(effective[0], effective[1], limits);
    if (!r.certificate || !r.bounds)
        return {};
    const auto proof = v::encode_vertical_gap(in, *r.certificate);
    const auto verdict = v::verify_serialized(v::encode_inputs(in), proof);
    if (!verdict.accepted)
        throw std::runtime_error(verdict.reason);
    return r.bounds;
}
} // namespace

int main(int argc, char **argv) try {
    using namespace glyphometry;
    if (argc != 2)
        throw std::invalid_argument("expected the dejavu sans 2.35 font path");
    const Font font{std::filesystem::path(argv[1])};
    if (font.sha256() != "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22" ||
        font.mappings().at({0x00d6}) != 152)
        throw std::invalid_argument("unexpected font or glyph");
    const auto glyph = font.outline(152);
    if (glyph.contours.size() != 4)
        throw std::invalid_argument("unexpected contour partition");
    auto body = glyph, left = glyph, right = glyph;
    body.contours.resize(2);
    left.contours = {glyph.contours[3]};
    right.contours = {glyph.contours[2]};

    std::cout << "dx\tminimum_lower\tminimum_upper\tthreshold_152\n";
    for (int k = -256; k <= 256; ++k) {
        const Rational dx(k, 8);
        const auto a = measure(body, left, dx, font.sha256(), 3);
        const auto b = measure(body, right, dx, font.sha256(), 2);
        std::cout << dx.str() << '\t';
        if (!a || !b) {
            std::cout << "na\tna\tundetermined\n";
            continue;
        }
        const auto lo = std::min(a->lower, b->lower), hi = std::min(a->upper, b->upper);
        std::cout << lo.str() << '\t' << hi.str() << '\t'
                  << (lo >= 152 ? "meets" : hi < 152 ? "below" : "undetermined") << '\n';
    }
    return std::cout ? 0 : 2;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
