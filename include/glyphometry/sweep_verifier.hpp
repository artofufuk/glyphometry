#pragma once

#include <glyphometry/sweep.hpp>
#include <glyphometry/verifier.hpp>

namespace glyphometry::verification {

// Reconstruct each restricted control net and test its separating plane.
// The witness is evaluated on the original masters in the Bernstein basis.
[[nodiscard]] Verdict verify_sweep(OutlineMotion left, OutlineMotion right, const SweepCertificate &certificate,
                                   const ComparisonLimits &limits = {}, std::stop_token stop = {});

// Check strict separation before the reported lower bound and, for a hit,
// evaluate the witness independently. Supply the expected threshold.
[[nodiscard]] Verdict verify_contact(OutlineMotion left, OutlineMotion right, const Rational &clearance,
                                     const ContactCertificate &certificate, const ComparisonLimits &limits = {},
                                     std::stop_token stop = {});

} // namespace glyphometry::verification
