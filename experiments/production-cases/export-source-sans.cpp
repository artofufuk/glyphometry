// Optional source reconstruction for the pinned Source Sans 3 default master.
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
namespace {
void check(bool ok, const char *message) {
  if (!ok)
    throw std::runtime_error(message);
}
std::ofstream glif(const fs::path &dir, const std::string &name, FT_Pos width) {
  std::ofstream out(dir / (name + ".glif"));
  out.exceptions(std::ios::failbit | std::ios::badbit);
  out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      << "<glyph name=\"" << name << "\" format=\"2\">\n  <advance width=\""
      << width << "\"/>\n";
  return out;
}
void simple(FT_Face face, FT_UInt gid, const fs::path &dir,
            const std::string &name) {
  check(
      !FT_Load_Glyph(face, gid,
                     FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP),
      "simple component load");
  auto &outline = face->glyph->outline;
  check(face->glyph->format == FT_GLYPH_FORMAT_OUTLINE &&
            outline.n_contours > 0,
        "empty component");
  FT_Outline_Reverse(
      &outline); // Convert TT direction to conventional UFO orientation.
  auto out = glif(dir, name, face->glyph->metrics.horiAdvance);
  out << "  <outline>\n";
  int first = 0;
  for (int c = 0; c < outline.n_contours; ++c) {
    out << "    <contour>\n";
    int last = outline.contours[c];
    for (int i = first; i <= last; ++i) {
      int tag = FT_CURVE_TAG(outline.tags[i]);
      check(tag == FT_CURVE_TAG_ON || tag == FT_CURVE_TAG_CONIC,
            "expected quadratic");
      out << "      <point x=\"" << outline.points[i].x << "\" y=\""
          << outline.points[i].y << "\"";
      if (tag == FT_CURVE_TAG_ON) {
        int prev = i == first ? last : i - 1;
        out << (FT_CURVE_TAG(outline.tags[prev]) == FT_CURVE_TAG_ON
                    ? " type=\"line\""
                    : " type=\"qcurve\"");
      }
      out << "/>\n";
    }
    out << "    </contour>\n";
    first = last + 1;
  }
  out << "  </outline>\n</glyph>\n";
}
} // namespace

int main(int argc, char **argv) try {
  check(argc == 3,
        "usage: export-source-sans PINNED.ttf OUTPUT_GLIF_DIRECTORY");
  FT_Library library{};
  FT_Face face{};
  check(!FT_Init_FreeType(&library) && !FT_New_Face(library, argv[1], 0, &face),
        "open Source Sans 3");
  auto gid = FT_Get_Char_Index(face, 0x130);
  check(gid == 150 && face->units_per_EM == 1000, "unexpected font");
  check(!FT_Load_Glyph(face, gid,
                       FT_LOAD_NO_SCALE | FT_LOAD_NO_RECURSE |
                           FT_LOAD_NO_HINTING),
        "load Idotaccent");
  check(face->glyph->num_subglyphs == 2, "two expected components");
  std::array<FT_Int, 2> refs;
  auto out = glif(argv[2], "Idotaccent", face->glyph->metrics.horiAdvance);
  out << "  <unicode hex=\"0130\"/>\n  <outline>\n";
  const std::array<std::string, 2> names{"body", "dot"};
  for (unsigned i = 0; i < 2; ++i) {
    FT_UInt flags;
    FT_Int x, y;
    FT_Matrix m;
    check(!FT_Get_SubGlyph_Info(face->glyph, i, &refs[i], &flags, &x, &y, &m),
          "read component");
    check((flags & FT_SUBGLYPH_FLAG_ARGS_ARE_XY_VALUES) && m.xx == 65536 &&
              m.yy == 65536 && m.xy == 0 && m.yx == 0,
          "expected translation only");
    out << "    <component base=\"" << names[i] << "\" xOffset=\"" << x
        << "\" yOffset=\"" << y << "\"/>\n";
  }
  out << "  </outline>\n</glyph>\n";
  for (unsigned i = 0; i < 2; ++i)
    simple(face, refs[i], argv[2], names[i]);
  FT_Done_Face(face);
  FT_Done_FreeType(library);
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
