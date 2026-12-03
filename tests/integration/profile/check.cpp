#include <algorithm>
#include <boost/json.hpp>
#include <fstream>
#include <glyphometry/profile.hpp>
#include <iostream>
#include <map>

namespace j = boost::json;
namespace {
void require(bool condition, const char *why) {
  if (!condition)
    throw std::runtime_error(why);
}
std::string read_file(const char *path) {
  std::ifstream stream(path);
  if (!stream)
    throw std::runtime_error("Missing profile output");
  return {std::istreambuf_iterator<char>(stream), {}};
}
} // namespace
int main(int argc, char **argv) try {
  using namespace glyphometry;
  using namespace glyphometry::profile;
  if (argc != 3)
    return 2;
  auto csv = read_file(argv[2]);
  auto json = j::parse(read_file(argv[1]));
  const auto &rows = json.at("rows").as_array();
  require(rows.size() == 67, "Profile denominator");
  require(std::count(csv.begin(), csv.end(), '\n') ==
              static_cast<int>(rows.size() + 1),
          "CSV denominator");
  std::map<std::string, j::object> by_id;
  std::size_t observed = 0;
  for (const auto &v : rows) {
    auto row = v.as_object();
    auto status = row.at("status");
    if (status == "bounded" || status == "exact") {
      ++observed;
      require(!row.at("lower").is_null() && !row.at("upper").is_null(),
              "Missing observed value");
    } else
      require(row.at("lower").is_null() && row.at("upper").is_null(),
              "Missing observed as zero");
    auto key = std::string(row.at("definition").as_string());
    by_id.emplace(key, std::move(row));
  }
  require(observed == json.at("observed").to_number<std::size_t>(),
          "Observed count");
  require(by_id.at("ö.inner_spacing").at("lower") == "104",
          "Pinned dot spacing");
  require(by_id.at("capital_small_dot_area").at("status") == "missing_glyph",
          "Absent Turkish capital I");
  require(by_id.at("ö.base_minus_i_base").at("lower") == "0",
          "Measured zero baseline delta");
  require(by_id.at("dotless_i_body_height").at("lower") == "1",
          "Analytic stem height ratio");
  require(by_id.at("ğ.slope_corrected_section").at("lower").is_null(),
          "Unimplemented section");
  Outline curve;
  Point a{0, 0}, b{4, 0};
  curve.contours = {{{a, {2, 10}, b}, {b, a}}};
  auto e = trace_extents(curve);
  require(e && e->ymax.lower <= 5 && e->ymax.upper >= 5,
          "Bezier interior maximum");
  require(!positive_ratio({1, 1}, {0, 2}), "Zero denominator");
  require(!positive_ratio({1, 1}, {1, 0}), "Malformed denominator interval");
  require(depth_below_baseline({4,6}).upper==0 && depth_below_baseline({-2,4}).upper==2,
          "Depth relative to baseline");
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
