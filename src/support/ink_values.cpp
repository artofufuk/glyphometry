#include <glyphometry/ink.hpp>
#include "ink_format.hpp"
#include <algorithm>
#include <stdexcept>

namespace glyphometry {
namespace {

MeasureInterval similarity(const InkCertificate &proof, int weight) {
    const auto common = proof.area(RegionOp::intersection);
    const auto changed = proof.area(RegionOp::symmetric_difference);
    if (changed.upper == 0)
        return {1, 1};
    // f(i,d) = k i / (k i + d) increases with i and decreases with d.
    // Both empty sets have score one, also when emptiness is only possible.
    MeasureInterval result{0, 1};
    result.lower = weight * common.lower / (weight * common.lower + changed.upper);
    if (changed.lower != 0)
        result.upper = weight * common.upper / (weight * common.upper + changed.lower);
    return result;
}

} // namespace

MeasureInterval InkCertificate::area(RegionOp region) const {
    auto enclose = [&](const Rational &value, const Rational &error) {
        MeasureInterval result{value - error, value + error};
        if (result.lower < 0)
            result.lower = 0;
        if (window) {
            const Rational maximum = (window->xmax - window->xmin) * (window->ymax - window->ymin);
            result.upper = std::min(result.upper, maximum);
        }
        return result;
    };
    const auto a = enclose(removed + shared, left_error);
    const auto b = enclose(added + shared, right_error);
    // A set cannot contain more ink than either of its supersets.
    // These constraints stay useful when one input is exactly empty.
    auto restrict_to = [](MeasureInterval m, const Rational &lo, const Rational &hi) {
        return MeasureInterval{std::max(m.lower, lo), std::min(m.upper, hi)};
    };
    switch (region) {
    case RegionOp::left:
        return a;
    case RegionOp::right:
        return b;
    case RegionOp::set_union:
        return restrict_to(enclose(removed + shared + added, joint_error), std::max(a.lower, b.lower),
                           a.upper + b.upper);
    case RegionOp::intersection:
        return restrict_to(enclose(shared, joint_error), 0, std::min(a.upper, b.upper));
    case RegionOp::added:
        return same_chain ? MeasureInterval{}
                          : restrict_to(enclose(added, joint_error), b.lower - a.upper, b.upper);
    case RegionOp::removed:
        return same_chain ? MeasureInterval{}
                          : restrict_to(enclose(removed, joint_error), a.lower - b.upper, a.upper);
    case RegionOp::symmetric_difference:
        return same_chain ? MeasureInterval{}
                          : restrict_to(enclose(removed + added, joint_error),
                                        std::max(a.lower - b.upper, b.lower - a.upper), a.upper + b.upper);
    }
    throw std::invalid_argument("Invalid region operation");
}

MeasureInterval InkCertificate::iou() const {
    return similarity(*this, 1);
}
MeasureInterval InkCertificate::dice() const {
    return similarity(*this, 2);
}

InkDecision InkCertificate::min_iou(const Rational &threshold) const {
    if (threshold < 0 || threshold > 1)
        throw std::invalid_argument("IoU threshold outside [0,1]");
    const auto bounds = iou();
    if (bounds.lower >= threshold)
        return InkDecision::pass;
    return bounds.upper < threshold ? InkDecision::fail : InkDecision::undecided;
}

std::string encode_ink(const InkCertificate &proof) {
    for (const auto *hash : {&proof.left_sha256, &proof.right_sha256})
        if (hash->size() != 64 || hash->find_first_not_of(detail::ink_digits) != std::string::npos)
            throw std::invalid_argument("Invalid outline digest");
    std::string out(detail::ink_prefix);
    for (auto depth : proof.depths) {
        out += detail::ink_digits[depth >> 4];
        out += detail::ink_digits[depth & 15];
    }
    out += R"(","left":")" + proof.left_sha256 + R"(","right":")" + proof.right_sha256 + R"(","window":)";
    auto quote = [](const Rational &x) { return "\"" + x.str() + "\""; };
    if (proof.window) {
        const auto &w = *proof.window;
        out += "[" + quote(w.xmin) + "," + quote(w.ymin) + "," + quote(w.xmax) + "," + quote(w.ymax) + "]";
    } else {
        out += "null";
    }
    out += R"(,"removed":)" + quote(proof.removed) + R"(,"shared":)" + quote(proof.shared) + R"(,"added":)" +
           quote(proof.added) + R"(,"left_error":)" + quote(proof.left_error) + R"(,"right_error":)" +
           quote(proof.right_error) + R"(,"joint_error":)" + quote(proof.joint_error);
    out += proof.same_chain ? ",\"same_chain\":true}\n" : ",\"same_chain\":false}\n";
    return out;
}

} // namespace glyphometry
