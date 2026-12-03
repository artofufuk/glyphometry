#include <chrono>
#include <glyphometry/font.hpp>
#include <glyphometry/gaps.hpp>
#include <iostream>
#if defined(__unix__) || defined(__APPLE__)
#include <sys/resource.h>
#endif
namespace {
void peak_rss() {
#if defined(__unix__) || defined(__APPLE__)
  struct rusage r{};
  if (getrusage(RUSAGE_SELF, &r) == 0) {
#ifdef __APPLE__
    std::cout << r.ru_maxrss;
#else
    std::cout << r.ru_maxrss * 1024LL;
#endif
  }
#endif
}
} // namespace
int main(int argc, char **argv) try {
  using namespace glyphometry;
  if (argc != 2)
    return 2;
  std::cout << "font_sha256,gid,body_contours,mark_contour,depth_limit,node_"
               "limit,status,observed_work,measurement_ns,peak_process_rss_"
               "bytes,lower,upper,width\n";
  for (auto version : {"2.35", "2.36"}) {
    auto f = Font(std::filesystem::path(argv[1]) / "historical" /
                  (std::string("DejaVuSans-") + version + ".ttf"));
    const auto expected =
        std::string(version) == "2.35"
            ? "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22"
            : "511f7641ba7f59b2fc6bef4a53e4cc7ee1b0fbe8aae4a097a875d32af07b7d2"
              "d";
    if (f.sha256() != expected || f.mappings().at({0xD6}) != 152)
      return 3;
    auto glyph = f.outline(152);
    if (glyph.contours.size() != 4)
      return 3;
    auto body = select_contours(glyph, {0, 1});
    for (std::size_t i : {3u, 2u}) {
      auto mark = select_contours(glyph, {i});
      for (unsigned depth : {0u, 4u, 10u, 16u, 24u}) {
        GapLimits lim;
        lim.max_depth = depth;
        lim.max_nodes = 8192;
        auto start = std::chrono::steady_clock::now();
        auto r = local_vertical_clearance(body, mark, lim);
        auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                      std::chrono::steady_clock::now() - start)
                      .count();
        std::cout << f.sha256() << ",152,0+1," << i << ',' << depth << ','
                  << lim.max_nodes << ',' << gap_status_name(r.status) << ','
                  << r.visited << ',' << ns << ',';
        peak_rss();
        if (r.bounds)
          std::cout << ',' << r.bounds->lower << ',' << r.bounds->upper << ','
                    << r.bounds->upper - r.bounds->lower;
        else
          std::cout << ",,,";
        std::cout << '\n';
      }
    }
  }
  return std::cout ? 0 : 2;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
