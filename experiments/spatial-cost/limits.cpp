#include <glyphometry/representation.hpp>
#include <chrono>
#include <iostream>
#include <thread>
using namespace glyphometry;
using namespace std::chrono_literals;
int main() {
  Outline a, b;
  const Contour arch{{{0,0},{6,12},{12,0}},{{12,0},{0,0}}};
  a.contours.assign(30, arch); b.contours.assign(31, arch);
  auto measure = [&](const char *label, const ComparisonLimits &limits, std::stop_token token = {}) {
    const auto start = std::chrono::steady_clock::now();
    const auto result = compare_region(a,b,limits,token);
    const double ms = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    std::cout << label << ' ' << result.detail.method << ' ' << result.detail.reason
              << " work=" << result.stats.work << " spatial_work=" << result.stats.spatial_work
              << " milliseconds=" << ms << '\n';
    return result;
  };
  ComparisonLimits l;
  l.enable_spatial_witness = false;
  auto legacy = measure("disabled",l);
  l.enable_spatial_witness = true;
  auto bounded = measure("fixed_bound",l);
  l.wall_time = 5ms;
  auto timed = measure("deadline_5ms",l);
  l.wall_time = 0ms;
  std::stop_source source;
  std::jthread interrupt([&]{ std::this_thread::sleep_for(5ms); source.request_stop(); });
  auto cancelled = measure("cancel_after_5ms",l,source.get_token());
  l.max_coordinate_bits = 3;
  auto coordinates = measure("three_input_bits",l);
  l = {};
  l.max_intermediate_bits = 1024;
  auto intermediate = measure("1024_intermediate_bits",l);
  return !(legacy.decision == Decision::inconclusive && bounded.decision == Decision::inconclusive &&
           timed.stop_reason == StopReason::time_limit && cancelled.stop_reason == StopReason::cancelled &&
           coordinates.stop_reason == StopReason::coordinate_bits &&
           intermediate.stop_reason == StopReason::intermediate_bits);
}
