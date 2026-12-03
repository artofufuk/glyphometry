#include "internal.hpp"
#include "polygon_wire.hpp"
#include <glyphometry/gap_verifier.hpp>
#include <glyphometry/representation.hpp>
#include "measure_wire.hpp"
#include "gap_wire.hpp"
#include <algorithm>
#include <limits>

namespace glyphometry::verification {
namespace {
using namespace internal;
namespace json = boost::json;
constexpr auto fill = "regularized-nonzero";
constexpr auto evidence_schema = "glyphometry.evidence/1";
constexpr auto input_schema = "glyphometry.selected-outlines/1";

json::array matrix_value(const Selection& s) {
    json::array matrix;
    for (const Rational& v : s.transform) matrix.emplace_back(v.str());
    return matrix;
}
json::value contours_value(const Outline& outline) {
    json::array contours;
    for (const auto& contour : outline.contours) {
        json::array segments;
        for (const auto& segment : contour) {
            json::array points;
            for (const auto& p : segment) points.push_back(point_value(p));
            segments.emplace_back(std::move(points));
        }
        contours.emplace_back(std::move(segments));
    }
    return contours;
}
std::string source_digest(const Selection& s, const std::string& raw_hash) {
    return s.source_sha256.empty() ? raw_hash : s.source_sha256;
}
json::object metadata(const Selection& s) {
    const auto hash = canonical_outline_hash(s.raw);
    return {{"source_kind", s.source_sha256.empty() ? "outline" : "external"},
            {"source_sha256",source_digest(s,hash)}, {"raw_sha256",hash},
            {"glyph",s.glyph},{"script",s.script},{"language",s.language},{"features",s.features},
            {"snapshot_method",s.snapshot_method},{"upm",s.raw.units_per_em},{"frame",s.raw.frame},
            {"after_upm_affine",matrix_value(s)}};
}
bool is_hash(const std::string& text) {
    return text.size() == 64 && std::all_of(text.begin(),text.end(),[](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}
Selection read_selection(const json::value& v, Budget& budget) {
    const auto& side = object(v, {"identity","contours"});
    const auto& m = object(side.at("identity"), {"source_kind","source_sha256","raw_sha256","glyph","script",
                           "language","features","snapshot_method","upm","frame","after_upm_affine"});
    Selection s;
    s.glyph = string(m.at("glyph"));
    s.script = string(m.at("script"));
    s.language = string(m.at("language"));
    s.features = string(m.at("features"));
    s.snapshot_method = string(m.at("snapshot_method"));
    s.raw.frame = string(m.at("frame"));
    s.raw.units_per_em = static_cast<unsigned>(index(m.at("upm"), 1000000));
    need(s.raw.units_per_em > 0, "zero input UPM");
    const auto& transform = array(m.at("after_upm_affine"),6);
    for (unsigned i=0;i<6;++i) s.transform[i] = rational(transform[i],budget);
    const auto& contours = side.at("contours").as_array();
    std::size_t count = 0;
    for (const auto& contour : contours) {
        budget.poll();
        const auto& segs = contour.as_array();
        need(!segs.empty() && segs.size() <= budget.limits.segments - count, "empty contour or segment limit");
        count += segs.size();
        Contour c;
        for (const auto& segment : segs) {
            budget.poll();
            const auto& points = segment.as_array();
            need(points.size() >= 2 && points.size() <= 4, "invalid degree");
            Segment curve;
            for (const auto& p : points) curve.push_back(point(p,budget));
            if (!c.empty()) need(c.back().back() == curve.front(), "discontinuous contour");
            c.push_back(std::move(curve));
        }
        need(c.front().front() == c.back().back(), "open contour");
        s.raw.contours.push_back(std::move(c));
    }
    const auto actual = canonical_outline_hash(s.raw);
    need(actual == string(m.at("raw_sha256")), "canonical raw outline digest mismatch");
    const auto kind = string(m.at("source_kind"));
    auto claimed = string(m.at("source_sha256"));
    need(is_hash(claimed), "invalid source SHA-256");
    if (kind == "outline") need(actual == claimed, "input outline source digest mismatch");
    else {
        need(kind == "external", "unsupported source kind");
        s.source_sha256 = std::move(claimed);
    }
    return s;
}
json::value binding(const Inputs& inputs, const std::array<Outline,2>& aligned) {
    auto left = metadata(inputs.left), right = metadata(inputs.right);
    left.emplace("effective_sha256",canonical_outline_hash(aligned[0]));
    right.emplace("effective_sha256",canonical_outline_hash(aligned[1]));
    return json::object{{"fill",fill},{"comparison_upm",inputs.comparison_upm},{"mapping",inputs.mapping},
                        {"left",std::move(left)},{"right",std::move(right)}};
}
Outline aligned(const Selection& s, unsigned upm, Budget* budget = nullptr) {
    need(upm && s.raw.units_per_em, "zero UPM");
    const auto& m = s.transform;
    need(m[0]*m[3] != m[1]*m[2], "singular comparison transform");
    Outline out = s.raw;
    out.units_per_em = upm;
    const Rational scale = Rational(upm) / s.raw.units_per_em;
    if (scale == 1 && m == std::array<Rational,6>{1,0,0,1,0,0}) return out;
    for (auto& c : out.contours) for (auto& curve : c) {
        if (budget) budget->poll();
        for (auto& p : curve) {
            p = {(m[0]*p.x + m[1]*p.y)*scale + m[4], (m[2]*p.x + m[3]*p.y)*scale + m[5]};
            // Bound the coefficients entering polynomial/ray replay separately
            // from source rationals. Large affine products may exceed this cap.
            if (budget) for (const auto* value : {&p.x,&p.y})
                need((abs(numerator(*value)) >> 512) == 0 && (denominator(*value) >> 512) == 0,
                     "effective coordinate bit budget");
        }
    }
    return out;
}
}

std::array<Outline,2> prepare(const Inputs& inputs) {
    internal::need(!inputs.left.raw.frame.empty() && inputs.left.raw.frame == inputs.right.raw.frame,
                   "incompatible source frames");
    return {aligned(inputs.left,inputs.comparison_upm),aligned(inputs.right,inputs.comparison_upm)};
}
std::string encode_inputs(const Inputs& in) {
    auto side = [](const Selection& s) {
        return json::object{{"identity",metadata(s)}, {"contours",contours_value(s.raw)}};
    };
    return json::serialize(json::object{{"schema",input_schema},{"fill",fill},{"comparison_upm",in.comparison_upm},
                           {"mapping",in.mapping},{"left",side(in.left)},{"right",side(in.right)}});
}
std::string wrap_evidence(const Inputs& inputs, std::string_view family, std::string_view payload) {
    VerifyLimits limits;
    internal::Budget budget{limits};
    return json::serialize(json::object{{"schema",evidence_schema},{"family",family},
                {"binding",binding(inputs,prepare(inputs))},{"proof",internal::parse(payload,budget)}});
}
std::string encode_representation(const Inputs& in, const RepresentationProof& proof) {
    auto interval = [](const PieceInterval& p){ return json::array{p.segment,p.begin.str(),p.end.str()}; };
    json::array contours;
    for (const auto& c : proof.contours) {
        json::array pieces;
        for (const auto& p : c.pieces) pieces.emplace_back(json::array{interval(p.left),interval(p.right)});
        contours.emplace_back(json::object{{"left",c.left},{"right",c.right},{"pieces",std::move(pieces)}});
    }
    return wrap_evidence(in,"representation-v1",json::serialize(json::object{
                        {"reversed",proof.reversed},{"contours",std::move(contours)}}));
}
std::string encode_difference(const Inputs& in, const Point& p, const std::array<int,2>& wind) {
    return wrap_evidence(in,"winding-difference-v1",json::serialize(json::object{
                          {"point",internal::point_value(p)},{"winding",json::array{wind[0],wind[1]}}}));
}
namespace {
Verdict replay(std::string_view input_text, std::string_view evidence_text, const VerifyLimits& limits,
               std::optional<VerifiedClearance>* measurement) {
    try {
        using namespace internal;
        Budget budget{limits};
        const auto inputs_value = parse(input_text,budget);
        const auto evidence_value = parse(evidence_text,budget);
        const auto& i = object(inputs_value,{"schema","fill","comparison_upm","mapping","left","right"});
        const auto& e = object(evidence_value,{"schema","binding","proof","family"});
        need(i.at("schema")==input_schema && e.at("schema")==evidence_schema, "unsupported schema");
        need(i.at("fill")==fill, "unsupported fill");
        Inputs in;
        in.left = read_selection(i.at("left"),budget);
        in.right = read_selection(i.at("right"),budget);
        in.mapping = string(i.at("mapping"));
        in.comparison_upm = static_cast<unsigned>(index(i.at("comparison_upm"),1000000));
        need(in.left.raw.frame == in.right.raw.frame, "incompatible source frames");
        std::array<Outline,2> effective{aligned(in.left,in.comparison_upm,&budget),
                                        aligned(in.right,in.comparison_upm,&budget)};
        need(e.at("binding") == binding(in,effective), "evidence binding mismatch");
        auto family = string(e.at("family"));
        const auto& p = e.at("proof");
        std::optional<GapInterval> signed_bounds;
        std::vector<GapInterval> possible_x;
        budget.poll();
        if (family == "representation-v1") replay_representation(effective,p,budget);
        else if (family == "polygon-fill-v1") replay_polygon(effective,p,budget);
        else if (family == "winding-difference-v1") replay_difference(effective,p,budget);
        else if (family == "filled-measure-v1") check_measure(effective[0],effective[1],p,budget);
        else if (family == "clearance-v1") check_gap(effective[0],effective[1],p,budget);
        else if (family == "clearance-location-v1")
            signed_bounds = check_clearance_location(effective[0],effective[1],p,budget,
                                                     measurement ? &possible_x : nullptr);
        else if (family == "contour-motion-v1" || family == "contour-motion-sensitivity-v1") {
            const std::array<Rational, 6> identity{1, 0, 0, 1, 0, 0};
            need(in.left.raw.units_per_em == in.comparison_upm &&
                 in.right.raw.units_per_em == in.comparison_upm &&
                 in.left.transform == identity && in.right.transform == identity,
                 "motion requires the original common coordinate frame and UPM");
            if (family == "contour-motion-v1")
                replay_motion(effective, p, budget);
            else
                replay_motion_weights(effective, p, budget);
        }
        else throw std::invalid_argument("unsupported evidence family");
        budget.poll();
        if (measurement) {
            need(signed_bounds.has_value(), "expected clearance-location-v1");
            measurement->emplace(VerifiedClearance{std::move(effective[0]), std::move(effective[1]),
                                                   std::move(*signed_bounds), std::move(possible_x)});
        }
        return {true,std::move(family)};
    } catch (const std::exception& error) {
        return {false,error.what()};
    }
}
} // namespace

Verdict verify_serialized(std::string_view inputs, std::string_view evidence, const VerifyLimits& limits) {
    return replay(inputs, evidence, limits, nullptr);
}

ClearanceReplay verify_clearance_location(std::string_view inputs, std::string_view evidence,
                                         const VerifyLimits& limits) {
    ClearanceReplay result;
    result.reason = replay(inputs, evidence, limits, &result.measurement).reason;
    return result;
}
}
