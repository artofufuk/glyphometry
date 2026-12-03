#include "common.hpp"
#include <algorithm>
#include <glyphometry/representation.hpp>
#include <iostream>
namespace {
using namespace nc;
struct Shape {
  std::set<Point> contour_centers;
  std::vector<Point> starts;
  std::set<Rational> xs, ys;
};
Shape describe_shape(const Outline &outline) {
  Shape shape;
  for (const auto &contour : outline.contours) {
    const auto &first = contour.front().front();
    Rational x0 = first.x, x1 = first.x, y0 = first.y, y1 = first.y;
    for (const auto &segment : contour) {
      shape.starts.push_back(segment.front());
      for (const auto &p : segment) {
        shape.xs.insert(p.x);
        shape.ys.insert(p.y);
        x0 = std::min(x0, p.x);
        x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y);
        y1 = std::max(y1, p.y);
      }
    }
    shape.contour_centers.insert({(x0 + x1) / 2, (y0 + y1) / 2});
  }
  return shape;
}
void diagnose(const fs::path &source, const fs::path &panel,
              const fs::path &dest) {
  Sources frozen(source, "bangers", panel);
  j::array rows;
  unsigned classified_only = 0, ambiguous_pairs = 0, total_queries = 0,
           total_ambiguous = 0;
  for (const auto &row : frozen.scan.at("pairs").as_array()) {
    if (row.at("decision") != "inconclusive")
      continue;
    auto [l, r] = scan_key(row);
    auto in = frozen.inputs(row);
    auto a = describe_shape(in.left.raw), b = describe_shape(in.right.raw);
    auto candidates = a.contour_centers;
    candidates.insert(b.contour_centers.begin(), b.contour_centers.end());
    for (bool horizontal : {true, false}) {
      if (a.starts.empty() || b.starts.empty())
        break;
      auto axis_order = [horizontal](const Point &x, const Point &y) {
        return horizontal ? x < y : x.y < y.y || (x.y == y.y && x.x < y.x);
      };
      auto [amin, amax] =
          std::minmax_element(a.starts.begin(), a.starts.end(), axis_order);
      auto [bmin, bmax] =
          std::minmax_element(b.starts.begin(), b.starts.end(), axis_order);
      auto mid = [&](const Point &x, const Point &y) {
        if (x != y)
          candidates.insert({(x.x + y.x) / 2, (x.y + y.y) / 2});
      };
      mid(*amin, *bmin);
      mid(*amax, *bmax);
    }
    a.xs.insert(b.xs.begin(), b.xs.end());
    a.ys.insert(b.ys.begin(), b.ys.end());
    const auto grid = (a.xs.size() - 1) * (a.ys.size() - 1);
    require(grid > 100 && candidates.size() <= 32,
            "Reconstructed old admission does not match diagnostic");
    unsigned ambiguous = 0, equal_memberships = 0;
    for (const auto &p : candidates) {
      auto x = winding_at(in.left.raw, p), y = winding_at(in.right.raw, p);
      if (!x || !y)
        ++ambiguous;
      else if ((*x == 0) == (*y == 0))
        ++equal_memberships;
      else
        throw std::runtime_error(
            "A legacy candidate already witnesses this frozen survivor");
    }
    auto repr = compare_representation(in.left.raw, in.right.raw);
    require(repr.decision == Decision::inconclusive &&
                repr.stop_reason == StopReason::unresolved_representation,
            "Representation search unexpectedly returned a claim or a resource "
            "stop");
    const std::string expected =
        "grid_skipped_size;candidate_set_exhausted;" +
        std::string(ambiguous ? "some_queries_ambiguous"
                              : "all_memberships_classified");
    require(str(row.at("reason")) == expected,
            "Reconstructed membership evidence disagrees with frozen scan");
    if (ambiguous)
      ++ambiguous_pairs;
    else
      ++classified_only;
    total_queries += candidates.size();
    total_ambiguous += ambiguous;
    rows.emplace_back(
        j::object{{"left_gid", l},
                  {"right_gid", r},
                  {"representative", frozen.panel.contains({l, r})},
                  {"old_diagnostic", expected},
                  {"grid_cells_proposed", grid},
                  {"grid_admission_limit", 100},
                  {"sparse_queries", candidates.size()},
                  {"same_nonzero_membership", equal_memberships},
                  {"ambiguous_queries", ambiguous},
                  {"representation", "unresolved_representation"},
                  {"representation_only_charged_work", repr.stats.work}});
  }
  require(classified_only == 417 && ambiguous_pairs == 6 && rows.size() == 423,
          "Mismatched diagnosis strata");
  save(dest, j::object{{"schema", "glyphometry.old-search-diagnosis/1"},
                       {"denominator", 423},
                       {"sparse_queries", total_queries},
                       {"ambiguous_queries", total_ambiguous},
                       {"all_sparse_queries_classified", classified_only},
                       {"some_queries_ambiguous", ambiguous_pairs},
                       {"old_representation_search_no_proof", 423},
                       {"grid_skipped_by_100_cell_rule", 423},
                       {"outer_resource_stop", 0},
                       {"unsupported", 0},
                       {"rows", std::move(rows)}});
}
} // namespace
int main(int argc, char **argv) try {
  if (argc != 4)
    throw std::invalid_argument("FROZEN_SOURCE PANEL OUTPUT");
  diagnose(argv[1], argv[2], argv[3]);
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
