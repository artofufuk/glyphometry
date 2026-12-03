#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <algorithm>
#include <boost/json.hpp>
#include <cmath>
#include <fstream>
#include <glyphometry/font.hpp>
#include <glyphometry/verifier.hpp>
#include <iostream>
#include <numeric>

namespace {
using namespace glyphometry;
namespace j = boost::json;
namespace fs = std::filesystem;
using Assignment = std::vector<unsigned>;
using XY = CGPoint;

void require(bool ok, const char *why) {
  if (!ok)
    throw std::runtime_error(why);
}
std::string read(const fs::path &file) {
  std::ifstream in(file, std::ios::binary);
  require(bool(in), "cannot read input");
  return {std::istreambuf_iterator<char>(in), {}};
}
std::string str(const j::value &v) { return std::string(v.as_string()); }
double number(const Rational &x) { return x.convert_to<double>(); }
std::string grouped(const Rational &x) {
  std::string s = x.str();
  if (s.find_first_not_of("0123456789") != std::string::npos)
    return s;
  for (int i = int(s.size()) - 3; i > 0; i -= 3)
    s.insert(i, ",");
  return s;
}

class Figure {
  CGContextRef c;

public:
  explicit Figure(const fs::path &file) {
    auto name = file.string();
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        nullptr, reinterpret_cast<const UInt8 *>(name.data()), name.size(),
        false);
    require(url != nullptr, "could not form output URL");
    CGRect page = CGRectMake(0, 0, 720, 570);
    const void *keys[] = {kCGPDFContextTitle, kCGPDFContextSubject};
    const void *values[] = {
        CFSTR("Contour motion in DejaVu Sans"),
        CFSTR("Initial form of U+06BD, DejaVu Sans 2.35 and 2.36")};
    CFDictionaryRef info = CFDictionaryCreate(nullptr, keys, values, 2,
                                              &kCFTypeDictionaryKeyCallBacks,
                                              &kCFTypeDictionaryValueCallBacks);
    c = CGPDFContextCreateWithURL(url, &page, info);
    CFRelease(info);
    CFRelease(url);
    require(c != nullptr, "could not open PDF");
    CGPDFContextBeginPage(c, nullptr);
    CGContextSetTextMatrix(c, CGAffineTransformIdentity);
  }
  ~Figure() {
    CGPDFContextEndPage(c);
    CGPDFContextClose(c);
    CGContextRelease(c);
  }
  void label(double x, double y, const std::string &s, double size,
             bool centered = false, double gray = 0.08,
             CFStringRef face = CFSTR("TimesNewRomanPSMT")) {
    auto content = CFStringCreateWithBytes(
        nullptr, reinterpret_cast<const UInt8 *>(s.data()), s.size(),
        kCFStringEncodingUTF8, false);
    auto font = CTFontCreateWithName(face, size, nullptr);
    auto color = CGColorCreateGenericGray(gray, 1);
    const void *keys[] = {kCTFontAttributeName,
                          kCTForegroundColorAttributeName};
    const void *values[] = {font, color};
    auto attrs = CFDictionaryCreate(nullptr, keys, values, 2,
                                    &kCFTypeDictionaryKeyCallBacks,
                                    &kCFTypeDictionaryValueCallBacks);
    auto styled = CFAttributedStringCreate(nullptr, content, attrs);
    auto line = CTLineCreateWithAttributedString(styled);
    double width = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);
    CGContextSetTextPosition(c, centered ? x - width / 2 : x, y);
    CTLineDraw(line, c);
    CFRelease(line);
    CFRelease(styled);
    CFRelease(attrs);
    CFRelease(color);
    CFRelease(font);
    CFRelease(content);
  }
  void rule(double x, double y, double x2, double y2, double gray,
            double width) {
    CGContextSetGrayStrokeColor(c, gray, 1);
    CGContextSetLineWidth(c, width);
    CGContextBeginPath(c);
    CGContextMoveToPoint(c, x, y);
    CGContextAddLineToPoint(c, x2, y2);
    CGContextStrokePath(c);
  }
  void contour(const Contour &ct, double ox, double oy, double k, double fill,
               double stroke, double weight) {
    auto map = [=](glyphometry::Point p) {
      return CGPointMake(ox + number(p.x) * k, oy + number(p.y) * k);
    };
    const auto start = map(ct.front().front());
    CGContextBeginPath(c);
    CGContextMoveToPoint(c, start.x, start.y);
    for (const auto &segment : ct) {
      const auto p = map(segment.back());
      if (segment.size() == 2)
        CGContextAddLineToPoint(c, p.x, p.y);
      else if (segment.size() == 3) {
        const auto q = map(segment[1]);
        CGContextAddQuadCurveToPoint(c, q.x, q.y, p.x, p.y);
      } else if (segment.size() == 4) {
        const auto q = map(segment[1]), r = map(segment[2]);
        CGContextAddCurveToPoint(c, q.x, q.y, r.x, r.y, p.x, p.y);
      } else
        throw std::runtime_error("unexpected curve degree");
    }
    CGContextClosePath(c);
    CGContextSetGrayFillColor(c, fill, 1);
    CGContextSetGrayStrokeColor(c, stroke, 1);
    CGContextSetLineWidth(c, weight);
    CGContextDrawPath(c, kCGPathFillStroke);
  }
  void square(double x, double y, double fill, double border) {
    auto r = CGRectMake(x, y, 8, 8);
    CGContextSetGrayFillColor(c, fill, 1);
    CGContextFillRect(c, r);
    CGContextSetGrayStrokeColor(c, border, 1);
    CGContextSetLineWidth(c, 0.8);
    CGContextStrokeRect(c, r);
  }
  void arrow(XY a, XY b, double half) {
    const double x = b.x - a.x, y = b.y - a.y, length = std::hypot(x, y);
    const double ux = x / length, uy = y / length;
    const double edge = half / std::max(std::abs(ux), std::abs(uy));
    const XY from{a.x + (edge + 1) * ux, a.y + (edge + 1) * uy};
    const XY tip{b.x - (edge + 2) * ux, b.y - (edge + 2) * uy};
    const XY base{tip.x - 4.8 * ux, tip.y - 4.8 * uy};
    rule(from.x, from.y, tip.x, tip.y, .24, .8);
    CGContextSetGrayFillColor(c, .24, 1);
    CGContextBeginPath(c);
    CGContextMoveToPoint(c, tip.x, tip.y);
    CGContextAddLineToPoint(c, base.x - 2 * uy, base.y + 2 * ux);
    CGContextAddLineToPoint(c, base.x + 2 * uy, base.y - 2 * ux);
    CGContextClosePath(c);
    CGContextFillPath(c);
  }
};

glyphometry::Point square_center(const Contour &ct) {
  require(ct.size() == 4, "expected one four-sided dot");
  Rational x = 0, y = 0;
  for (const auto &s : ct) {
    require(s.size() == 2, "dot is not a line polygon");
    x += s.front().x;
    y += s.front().y;
  }
  return {x / 4, y / 4};
}
struct Regime {
  Rational from, x2, y2;
  std::optional<Rational> through;
  std::vector<Assignment> assignments;
  bool contains(const Rational &x) const {
    return from <= x && (!through || x <= *through);
  }
};

void render(const fs::path &output, const Outline &before, const Outline &after,
            const std::vector<Regime> &regimes, const Rational &isotropic) {
  Figure page(output);
  auto bold = CFSTR("TimesNewRomanPS-BoldMT");
  const double left = 40;
  page.label(left, 526, "Contour motion in DejaVu Sans", 27);
  page.label(left, 504,
             "Initial form of U+06BD in releases 2.35 and 2.36, at 2048 font "
             "units per em",
             12);
  page.square(left, 477, 1, .10);
  page.label(left + 14, 477, "Before", 10.5);
  page.square(104, 477, .12, .12);
  page.label(118, 477, "After", 10.5);
  page.square(165, 477, .81, .73);
  page.label(179, 477, "Unchanged body", 10.5);
  page.label(
      282, 477,
      "Numbers track earlier contours. The three costs use equal axis weights.",
      10.5);
  page.rule(left, 464, 680, 464, .40, .6);

  std::vector<Assignment> iso;
  const Regime *vertical = nullptr;
  for (const auto &r : regimes) {
    if (r.contains(1))
      iso.insert(iso.end(), r.assignments.begin(), r.assignments.end());
    if (r.x2 == 0 && !r.through)
      vertical = &r;
  }
  require(iso.size() == 2 && vertical && vertical->assignments.size() == 1,
          "unexpected case regimes");
  std::sort(iso.begin(), iso.end());
  iso.push_back(vertical->assignments.front());
  const std::array<double, 3> centers{144, 360, 576};
  const std::array<std::string, 3> titles{"First minimum", "Second minimum",
                                          "Vertical assignment"};
  const double k = .141, oy = 233;
  for (unsigned panel = 0; panel < 3; ++panel) {
    const auto &choice = iso[panel];
    require(choice.size() == 4 && choice[0] == 0,
            "unexpected body correspondence");
    const auto center = centers[panel];
    const auto ox = center - 240 * k;
    const auto mapped = [=](const glyphometry::Point &p) {
      return XY{ox + k * number(p.x), oy + k * number(p.y)};
    };
    page.label(center, 442, titles[panel], 15, true, .08, bold);
    page.label(center, 425,
               grouped(panel < 2 ? isotropic : vertical->y2) +
                   " squared font units",
               11, true);
    page.contour(before.contours[0], ox, oy, k, .82, .74, .45);
    for (unsigned i = 1; i < 4; ++i) {
      const auto start = mapped(square_center(before.contours[i]));
      const auto end = mapped(square_center(after.contours.at(choice.at(i))));
      const auto half = std::abs(k * number(before.contours[i][0].front().x -
                                            before.contours[i][0].back().x)) /
                        2;
      require(half > 0, "unexpected square seam");
      page.arrow(start, end, half);
    }
    for (unsigned i = 1; i < 4; ++i) {
      const auto &a = before.contours[i], &b = after.contours.at(choice[i]);
      const auto p = mapped(square_center(a)), q = mapped(square_center(b));
      page.contour(a, ox, oy, k, 1, .12, 1.05);
      page.contour(b, ox, oy, k, .14, .14, .9);
      page.label(p.x, p.y - 3.7, std::to_string(i), 11, true, .12, bold);
      page.label(q.x, q.y - 3.7, std::to_string(i), 11, true, 1, bold);
    }
  }
  page.rule(left, 147, 680, 147, .4, .6);
  page.label(left, 124, "Sensitivity to horizontal motion", 15, false, .08,
             bold);
  page.label(left, 106,
             "λ multiplies the squared horizontal displacement. Vertical "
             "displacement keeps a weight of one.",
             11);
  const std::array<std::string, 4> labels{"λ = 0", "0 < λ < 4", "λ = 4",
                                          "λ > 4"};
  const std::array<Rational, 4> sample{0, 1, 4, 5};
  for (unsigned i = 0; i < 4; ++i) {
    unsigned total = 0;
    for (const auto &r : regimes)
      if (r.contains(sample[i]))
        total += r.assignments.size();
    const double x = left + 80 + 160 * i;
    page.label(x, 80, labels[i], 12, true, .10, bold);
    page.label(x, 63,
               std::to_string(total) + (total == 1 ? " optimum" : " optima"),
               11, true);
  }
  page.rule(left, 49, 680, 49, .70, .45);
  page.label(left, 30,
             "Arrows connect corresponding endpoints. Both symmetric pairings "
             "fit the released outlines.",
             10.5);
}
} // namespace

int main(int argc, char **argv) {
  try {
    require(
        argc == 4,
        "expected fixtures directory, verified case directory and output PDF");
    fs::path fix = argv[1], packet = argv[2], out = argv[3];
    const auto inputs = read(packet / "inputs.json"),
               proof = read(packet / "proof.json"),
               weight = read(packet / "weights.json");
    require(verification::verify_serialized(inputs, proof).accepted,
            "unweighted proof rejected");
    require(verification::verify_serialized(inputs, weight).accepted,
            "sensitivity proof rejected");
    const auto in = j::parse(inputs);
    const auto before = Font(fix / "historical/DejaVuSans-2.35.ttf");
    const auto after = Font(fix / "historical/DejaVuSans-2.36.ttf");
    auto select = [&](const Font &font, const char *side, GlyphId gid,
                      const char *digest) {
      const auto &id = in.at(side).at("identity");
      require(font.sha256() == digest &&
                  str(id.at("source_sha256")) == digest &&
                  str(id.at("glyph")) == std::to_string(gid),
              "font/GID mismatch");
      auto o = font.outline(gid);
      require(o.units_per_em == 2048 && o.contours.size() == 4 &&
                  verification::canonical_outline_hash(o) ==
                      str(id.at("raw_sha256")),
              "outline mismatch");
      return o;
    };
    const auto a = select(
        before, "left", 6199,
        "3fdf69cabf06049ea70a00b5919340e2ce1e6d02b0cc3c4b44fb6801bd1e0d22");
    const auto b = select(
        after, "right", 6211,
        "511f7641ba7f59b2fc6bef4a53e4cc7ee1b0fbe8aae4a097a875d32af07b7d2d");
    require(a.contours[0] == b.contours[0], "body changed");
    std::vector<Regime> regimes;
    const auto sensitivity = j::parse(weight);
    for (const auto &v : sensitivity.at("proof").at("regimes").as_array()) {
      Regime r;
      r.from = Rational(str(v.at("from")));
      r.x2 = Rational(str(v.at("x2")));
      r.y2 = Rational(str(v.at("y2")));
      if (!v.at("through").is_null())
        r.through = Rational(str(v.at("through")));
      for (const auto &entry : v.at("assignments").as_array()) {
        Assignment idx;
        for (const auto &i : entry.as_array())
          idx.push_back(i.to_number<unsigned>());
        r.assignments.push_back(std::move(idx));
      }
      regimes.push_back(std::move(r));
    }
    render(out, a, b, regimes,
           Rational(str(j::parse(proof).at("proof").at("cost"))));
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
