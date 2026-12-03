#include <boost/json.hpp>
#include <fstream>
#include <ft2build.h>
#include <glyphometry/font.hpp>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

#include <array>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace glyphometry;
using Path = std::filesystem::path;

void checked(FT_Error error, std::string_view operation) {
  if (error)
    throw std::runtime_error(std::string(operation) +
                             " returned FreeType error " +
                             std::to_string(error));
}
struct Library {
  FT_Library lib{};
  Library() { checked(FT_Init_FreeType(&lib), "FT_Init_FreeType"); }
  ~Library() { FT_Done_FreeType(lib); }
};
struct Face {
  FT_Face face{};
  Face(const Library &library, const Path &path) {
    checked(FT_New_Face(library.lib, path.string().c_str(), 0, &face),
            "FT_New_Face");
  }
  ~Face() { FT_Done_Face(face); }
};
struct Paths {
  std::vector<Contour> contours;
  Point here{};
  static Point convert(const FT_Vector *p) {
    return {Rational(p->x) / 2, Rational(p->y) / 2};
  }
  static int move(const FT_Vector *to, void *output) {
    auto &p = *static_cast<Paths *>(output);
    p.here = convert(to);
    p.contours.emplace_back();
    return 0;
  }
  static int line(const FT_Vector *to, void *output) {
    auto &p = *static_cast<Paths *>(output);
    auto next = convert(to);
    if (next != p.here)
      p.contours.back().push_back({p.here, next});
    p.here = next;
    return 0;
  }
  static int conic(const FT_Vector *control, const FT_Vector *to,
                   void *output) {
    auto &p = *static_cast<Paths *>(output);
    auto next = convert(to);
    p.contours.back().push_back({p.here, convert(control), next});
    p.here = next;
    return 0;
  }
  static int cubic(const FT_Vector *a, const FT_Vector *b, const FT_Vector *to,
                   void *output) {
    auto &p = *static_cast<Paths *>(output);
    auto next = convert(to);
    p.contours.back().push_back({p.here, convert(a), convert(b), next});
    p.here = next;
    return 0;
  }
};
constexpr FT_Int32 flags = FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING |
                           FT_LOAD_NO_BITMAP | FT_LOAD_IGNORE_TRANSFORM |
                           FT_LOAD_NO_SVG;

} // namespace
int main(int argc, char **argv) try {
  if (argc != 4)
    throw std::invalid_argument(
        "usage: export-outline FONT.ttf HEX_SCALAR OUT.json");
  namespace j = boost::json;
  Library lib;
  Face ref(lib, argv[1]);
  auto cp = std::stoul(argv[2], nullptr, 16);
  auto gid = FT_Get_Char_Index(ref.face, cp);
  if (!gid)
    throw std::runtime_error("Unmapped scalar");
  checked(FT_Load_Glyph(ref.face, gid, flags), "FT_Load_Glyph");
  if (ref.face->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
    throw std::runtime_error("Expected unhinted outline");
  checked(FT_Outline_Check(&ref.face->glyph->outline), "FT_Outline_Check");
  Paths paths;
  const FT_Outline_Funcs ops{Paths::move,  Paths::line, Paths::conic,
                             Paths::cubic, 1,           0};
  checked(FT_Outline_Decompose(&ref.face->glyph->outline, &ops, &paths),
          "FT_Outline_Decompose");
  j::array contours;
  for (const auto &c : paths.contours) {
    if (c.empty())
      continue;
    j::array segments;
    for (const auto &s : c) {
      j::array points;
      for (const auto &p : s)
        points.emplace_back(j::array{p.x.str(), p.y.str()});
      segments.emplace_back(std::move(points));
    }
    contours.emplace_back(std::move(segments));
  }
  std::ofstream out(argv[3]);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out << j::serialize(j::object{{"schema", 1},
                                {"units_per_em", ref.face->units_per_EM},
                                {"contours", std::move(contours)}})
      << '\n';
  int major, minor, patch;
  FT_Library_Version(lib.lib, &major, &minor, &patch);
  std::cout << "FreeType=" << major << '.' << minor << '.' << patch << " U+"
            << argv[2] << " gid=" << gid << '\n';
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
