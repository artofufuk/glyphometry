#include <glyphometry/area.hpp>
#include <glyphometry/deviation.hpp>
#include <glyphometry/support.hpp>
#include <glyphometry/joins.hpp>
#include <glyphometry/measure.hpp>
#include <glyphometry/ink.hpp>
#include <glyphometry/shape.hpp>
#include <glyphometry/sweep.hpp>
#include <glyphometry/paired_clearance.hpp>
#include <glyphometry/section.hpp>
#include <glyphometry/motion.hpp>
#include <glyphometry/representation.hpp>
#ifdef GLYPHOMETRY_CHECK_MOTION_WEIGHTS
#include <glyphometry/area_verifier.hpp>
#include <glyphometry/ink_verifier.hpp>
#include <glyphometry/shape_verifier.hpp>
#include <glyphometry/sweep_verifier.hpp>
#include <glyphometry/motion_weights.hpp>
#include <glyphometry/paired_clearance_verifier.hpp>
#endif
#include <iostream>

int main() {
  using namespace glyphometry;
  const Point a{0, 0}, b{2, 0}, c{2, 2}, d{0, 2};
  Outline box;
  box.contours = {{{a, b}, {b, c}, {c, d}, {d, a}}};
  const AreaCell cell{box, box, box, box};
  const auto support = directional_support(box, {1, -1});
  if (!support.range || support.range->compare_width(4) != 0)
    return 1;
  const auto nodes = audit_joins(cell);
  if (!nodes.audit || nodes.audit->outside_corners != 4 || !nodes.audit->findings.empty())
    return 1;
  const auto areas = area_model(cell);
  if (!areas.model || areas.model->total.classify(4) != AreaRelation::equal ||
      areas.model->total.extrema().minimum != MeasureInterval{4, 4})
    return 1;
  const auto shapes = match_shapes(box, box);
  if (shapes.matches.size() != 8 || !shape_key(box).key)
    return 1;
  const auto sweep = sweep_clearance({box, box}, {box, box});
  if (!sweep.certificate || sweep.certificate->compare(0) != SweepDecision::within)
    return 1;
  const auto contact = first_contact({box, box}, {box, box});
  if (!contact.certificate || !contact.target_met ||
      contact.certificate->first_axis() != MeasureInterval{0, 0})
    return 1;
  const auto ink = compare_ink(box, box);
  if (!ink.certificate || !ink.target_met || ink.certificate->shared != 4)
    return 1;
  const auto slice = compare_section(box, {}, {0, 1}, {1, 0});
  if (!slice.section || slice.section->length(RegionOp::left) != MeasureInterval{2, 2})
    return 1;
  const auto motion = minimum_contour_motion(box, box);
  if (motion.status != MotionStatus::certified || motion.minimum_cost != 0)
    return 1;
#ifdef GLYPHOMETRY_CHECK_MOTION_WEIGHTS
  if (!verification::verify_area_model(cell, *areas.model).accepted)
    return 1;
  if (!verification::verify_ink_json(box, box, encode_ink(*ink.certificate)).accepted)
    return 1;
  if (!verification::verify_shape(box, box, shapes.matches.front()).accepted)
    return 1;
  if (!verification::verify_sweep({box, box}, {box, box}, *sweep.certificate).accepted)
    return 1;
  if (!verification::verify_contact({box, box}, {box, box}, 0, *contact.certificate).accepted)
    return 1;
  verification::Inputs in;
  in.left.raw = box;
  in.right.raw = box;
  in.comparison_upm = box.units_per_em;
  const auto weights = contour_motion_weights_certificate(in);
  if (!verification::verify_serialized(verification::encode_inputs(in), weights).accepted)
    return 1;
#endif
  const auto comparison = compare_representation(box, box);
  const auto measured = measure_regions(box, box);
  if (!comparison.proof || !measured.certificate)
    return 1;
  auto area =
      measured.certificate->regions[static_cast<std::size_t>(RegionOp::left)]
          .area;
  std::cout << "Square area lies in [" << area.lower << ", " << area.upper
            << "]\n";
  return area.lower <= 4 && area.upper >= 4 ? 0 : 1;
}
