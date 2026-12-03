#pragma once
#include "internal.hpp"
#include <glyphometry/gaps.hpp>

namespace glyphometry::verification {
boost::json::value gap_payload(const RawDistanceCertificate &);
boost::json::value gap_payload(const VerticalGapCertificate &);
boost::json::value curve_gap_payload(const CurveEnvelopeCertificate &);
void replay_curve_gap(const Outline &, const Outline &,
                      const boost::json::value &, internal::Budget &);
void check_gap(const Outline &, const Outline &, const boost::json::value &,
               internal::Budget &);
} // namespace glyphometry::verification
