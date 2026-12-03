#pragma once
#include "internal.hpp"
#include <glyphometry/measure.hpp>

namespace glyphometry::verification {
boost::json::value measure_payload(const MeasureCertificate &cert);
void check_measure(const Outline &a, const Outline &b, const boost::json::value &payload,
                   internal::Budget &budget);
namespace internal {
std::array<RegionMeasures, 7> replay_measure_tree(const Outline &a, const Outline &b, unsigned curve_depth,
                                                  unsigned max_depth, const boost::json::value &box,
                                                  std::string_view tree, MomentRule rule, Budget &budget);
}
} // namespace glyphometry::verification
