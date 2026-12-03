#pragma once
#include "internal.hpp"
#include <glyphometry/gaps.hpp>

namespace glyphometry::verification {
namespace gap_detail { class LocationCover; }
boost::json::value gap_payload(const RawDistanceCertificate &);
boost::json::value gap_payload(const VerticalGapCertificate &);
boost::json::value curve_gap_payload(const CurveEnvelopeCertificate &);
GapInterval replay_curve_gap(const Outline &, const Outline &,
                             const boost::json::value &, internal::Budget &,
                             gap_detail::LocationCover * = nullptr);
void check_gap(const Outline &, const Outline &, const boost::json::value &,
               internal::Budget &);
GapInterval check_clearance_location(const Outline &, const Outline &,
                                     const boost::json::value &, internal::Budget &,
                                     std::vector<GapInterval> *possible_x);
} // namespace glyphometry::verification
