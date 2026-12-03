#include "evidence_selection.hpp"
#include <glyphometry/gap_verifier.hpp>
#include <glyphometry/polygon_verifier.hpp>
#include <glyphometry/representation.hpp>
#include <iostream>

namespace v = glyphometry::verification;
using namespace glyphometry;
int main(int argc, char **argv) try {
  if (argc < 4)
    throw std::invalid_argument(
        "Usage: glyphometry-certify inputs|fill|distance-squared|vertical|vertical-location OLD "
        "NEW [--gid L R] [--witness X Y]\n"
        "vertical-location accepts --x-tolerance R (nonnegative font units).");
  const std::string_view op = argv[1];
  std::optional<GlyphId> left, right;
  std::optional<Rational> x_tolerance;
  std::vector<Point> witnesses;
  for (int i = 4; i < argc;) {
    const std::string_view arg = argv[i];
    if (arg == "--x-tolerance") {
      if (op != "vertical-location" || x_tolerance || i + 1 >= argc)
        throw std::invalid_argument("Use --x-tolerance R once with vertical-location");
      x_tolerance = cli::parse_rational(argv[i + 1]);
      if (*x_tolerance < 0)
        throw std::invalid_argument("Expected a nonnegative x tolerance");
      i += 2;
      continue;
    }
    if (i + 2 >= argc)
      throw std::invalid_argument("Missing option values");
    if (arg == "--gid" && !left) {
      left = cli::parse_gid(argv[i + 1]);
      right = cli::parse_gid(argv[i + 2]);
    } else if (arg == "--witness" && witnesses.size() < 32)
      witnesses.push_back(
          {cli::parse_rational(argv[i + 1]), cli::parse_rational(argv[i + 2])});
    else
      throw std::invalid_argument("Invalid option or witness limit");
    i += 3;
  }
  v::Inputs in;
  in.left = cli::select_outline(argv[2], left);
  in.right = cli::select_outline(argv[3], right);
  auto &a = in.left.raw;
  auto &b = in.right.raw;
  if (a.units_per_em != b.units_per_em || a.frame != b.frame)
    throw std::invalid_argument("Raw inputs must share frame and units per em");
  in.comparison_upm = a.units_per_em;
  in.mapping = left ? "explicit-gid-pair" : "whole-outlines-in-input-order";
  std::string out, reason;
  if (op == "inputs")
    out = v::encode_inputs(in);
  else if (op == "fill") {
    auto r = compare_region(a, b, {}, {}, witnesses);
    if (r.proof)
      out = v::encode_representation(in, *r.proof);
    else if (r.detail.witness && r.detail.winding &&
             r.decision == Decision::proved_different)
      out = v::encode_difference(in, *r.detail.witness, *r.detail.winding);
    else if (r.decision == Decision::proved_equal) {
      auto exact = compare_representation(a, b);
      if (exact.proof)
        out = v::encode_representation(in, *exact.proof);
      else if (r.detail.method == "complete_polygon_slabs") {
        try { out = v::encode_polygon_equality(in); }
        catch (const std::length_error&) { reason = "polygon_certificate_budget"; }
      }
    }
    if (reason.empty()) reason = r.detail.method;
  } else if (op == "distance-squared") {
    auto r = raw_trace_distance_squared(a, b);
    if (r.certificate)
      out = v::encode_raw_distance(in, *r.certificate);
    reason = gap_status_name(r.status);
  } else if (op == "vertical") {
    auto r = local_vertical_clearance(a, b);
    if (r.certificate)
      out = v::encode_vertical_gap(in, *r.certificate);
    reason = gap_status_name(r.status);
  } else if (op == "vertical-location") {
    auto r = local_vertical_clearance_location(a, b, {}, x_tolerance);
    if (r.clearance.certificate && !r.possible_x.empty())
      out = v::encode_clearance_location(in, {*r.clearance.certificate, r.possible_x});
    reason = gap_status_name(r.location_status);
    if (x_tolerance) {
      boost::json::object refinement{{"requested_x_tolerance", x_tolerance->str()},
                                    {"location_status", reason}, {"x_tolerance_met", nullptr}};
      if (r.x_tolerance_met.has_value())
        refinement["x_tolerance_met"] = *r.x_tolerance_met;
      std::cerr << boost::json::serialize(refinement) << '\n';
    }
  } else
    throw std::invalid_argument("Unknown proposition");
  if (out.empty()) {
    boost::json::object state{{"status", "no_replayable_certificate"},
                              {"method_or_stop", reason}};
    std::cout << boost::json::serialize(state) << '\n';
    return 3;
  }
  std::cout << out << '\n';
  return std::cout ? 0 : 2;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 2;
}
