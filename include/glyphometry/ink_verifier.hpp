#pragma once

#include <glyphometry/ink.hpp>
#include <glyphometry/verifier.hpp>

namespace glyphometry::verification {

// Supply the expected clip separately. Verification binds the original
// unscaled outlines, the complete dyadic partition and every reported value.
[[nodiscard]] Verdict verify_ink(const Outline &left, const Outline &right, const InkCertificate &proof,
                                 const std::optional<InkWindow> &window = {}, const ComparisonLimits &limits = {},
                                 std::stop_token stop = {});

// Accept only the canonical encoding. Rebuild from the depth stream alone
// so no untrusted decimal or rational has to be parsed.
[[nodiscard]] Verdict verify_ink_json(const Outline &left, const Outline &right, std::string_view json,
                                      const std::optional<InkWindow> &window = {},
                                      const ComparisonLimits &limits = {}, std::stop_token stop = {});

} // namespace glyphometry::verification
