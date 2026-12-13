#include "proof.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace {

using glyphometry::Contour;
using glyphometry::DesignAnchor;
using glyphometry::FontDesign;
using glyphometry::KerningPair;
using glyphometry::Letter;
using glyphometry::Outline;
using glyphometry::Point;
using glyphometry::Rational;
using glyphometry::Segment;
using glyphometry::mcp::Proof;
using glyphometry::mcp::proof;

void check(int &failures, bool cond, const char *msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << '\n';
        ++failures;
    }
}

template <class Fn>
void check_throws(int &failures, Fn &&fn, const char *msg) {
    bool threw = false;
    try {
        fn();
    } catch (const std::exception &) {
        threw = true;
    }
    check(failures, threw, msg);
}

Point pt(int x, int y) { return Point{Rational{x}, Rational{y}}; }

Contour rect_ccw(int x0, int y0, int x1, int y1) {
    return Contour{
        Segment{pt(x0, y0), pt(x1, y0)},
        Segment{pt(x1, y0), pt(x1, y1)},
        Segment{pt(x1, y1), pt(x0, y1)},
        Segment{pt(x0, y1), pt(x0, y0)},
    };
}

Contour rect_cw(int x0, int y0, int x1, int y1) {
    return Contour{
        Segment{pt(x0, y0), pt(x0, y1)},
        Segment{pt(x0, y1), pt(x1, y1)},
        Segment{pt(x1, y1), pt(x1, y0)},
        Segment{pt(x1, y0), pt(x0, y0)},
    };
}

struct DecodedPng {
    bool ok{};
    std::uint32_t w{}, h{};
    std::vector<std::uint8_t> pixels;
};

std::uint32_t read_be32(const std::uint8_t *p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

std::uint32_t calc_crc32(const std::uint8_t *data, std::size_t n) {
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) {
        c ^= data[i];
        for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    }
    return c ^ 0xFFFFFFFFu;
}

DecodedPng decode_png(const std::vector<std::uint8_t> &bytes) {
    DecodedPng out;
    constexpr std::array<std::uint8_t, 8> kSig = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    if (bytes.size() < 8 || !std::equal(kSig.begin(), kSig.end(), bytes.begin())) return out;

    std::size_t pos = 8;
    bool seen_ihdr = false, seen_iend = false;
    std::vector<std::uint8_t> idat;
    while (pos + 12 <= bytes.size()) {
        const std::uint32_t len = read_be32(bytes.data() + pos);
        if (len > bytes.size() - pos - 12u) return out;
        const std::uint8_t *type = bytes.data() + pos + 4;
        const std::uint8_t *payload = bytes.data() + pos + 8;
        const std::uint32_t stored_crc = read_be32(payload + len);
        if (calc_crc32(type, static_cast<std::size_t>(len) + 4u) != stored_crc) return out;
        const std::string tag(reinterpret_cast<const char *>(type), 4);
        if (tag == "IHDR") {
            if (seen_ihdr || len != 13) return out;
            out.w = read_be32(payload);
            out.h = read_be32(payload + 4);
            if (out.w == 0 || out.h == 0 || payload[8] != 8 || payload[9] != 0 ||
                payload[10] != 0 || payload[11] != 0 || payload[12] != 0) {
                return out;
            }
            seen_ihdr = true;
        } else if (tag == "IDAT") {
            if (!seen_ihdr) return out;
            idat.insert(idat.end(), payload, payload + len);
        } else if (tag == "IEND") {
            if (!seen_ihdr || len != 0) return out;
            seen_iend = true;
            pos += 12;
            break;
        }
        pos += 12u + len;
    }
    if (!seen_ihdr || !seen_iend || pos != bytes.size() || idat.size() < 6) return out;

    const std::uint32_t cmf = idat[0], flg = idat[1];
    if ((cmf & 0x0Fu) != 8u || ((cmf * 256u + flg) % 31u) != 0u || (flg & 0x20u) != 0u) return out;

    std::size_t zp = 2;
    std::vector<std::uint8_t> raw;
    bool bfinal = false;
    while (!bfinal) {
        if (zp + 5 > idat.size() - 4) return out;
        const std::uint8_t hdr = idat[zp++];
        bfinal = (hdr & 0x01u) != 0u;
        if ((hdr & 0x06u) != 0u) return out; // expect stored block
        const auto len = static_cast<std::uint16_t>(idat[zp] | (static_cast<std::uint16_t>(idat[zp + 1]) << 8));
        const auto nlen = static_cast<std::uint16_t>(idat[zp + 2] | (static_cast<std::uint16_t>(idat[zp + 3]) << 8));
        zp += 4;
        if (static_cast<std::uint16_t>(~len) != nlen || zp + len > idat.size() - 4) return out;
        raw.insert(raw.end(), idat.begin() + static_cast<std::ptrdiff_t>(zp),
                   idat.begin() + static_cast<std::ptrdiff_t>(zp + len));
        zp += len;
    }
    if (zp + 4 != idat.size()) return out;

    std::uint32_t s1 = 1, s2 = 0;
    for (std::uint8_t b : raw) {
        s1 = (s1 + b) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    if (((s2 << 16) | s1) != read_be32(idat.data() + zp)) return out;

    const std::size_t expected = static_cast<std::size_t>(out.h) * (static_cast<std::size_t>(out.w) + 1u);
    if (raw.size() != expected) return out;
    out.pixels.reserve(static_cast<std::size_t>(out.w) * static_cast<std::size_t>(out.h));
    for (std::uint32_t y = 0; y < out.h; ++y) {
        const std::size_t row = static_cast<std::size_t>(y) * (static_cast<std::size_t>(out.w) + 1u);
        if (raw[row] != 0u) return out;
        out.pixels.insert(out.pixels.end(), raw.begin() + static_cast<std::ptrdiff_t>(row + 1u),
                          raw.begin() + static_cast<std::ptrdiff_t>(row + 1u + out.w));
    }
    out.ok = true;
    return out;
}

FontDesign make_sample_design() {
    FontDesign d;
    d.options.family = "SECRET_FAMILY_SENTINEL";
    d.options.postscript_name = "SECRET_PS_SENTINEL";
    d.options.units_per_em = 1000;
    d.options.ascent = 800;
    d.options.descent = -200;
    d.anchors.push_back(DesignAnchor{'A', "SECRET_ANCHOR_SENTINEL", pt(300, 700)});

    // Intentionally unordered scalars.
    Letter v_glyph{'V', 600, Outline{1000, "glyph-origin-x-right-y-up", {
        Contour{
            Segment{pt(50, 700), pt(300, 0)},
            Segment{pt(300, 0), pt(420, 220), pt(510, 480), pt(550, 700)},
            Segment{pt(550, 700), pt(50, 700)},
        }
    }}};
    Letter space_glyph{' ', 250, Outline{1000, "glyph-origin-x-right-y-up", {}}};
    Letter a_glyph{'A', 600, Outline{1000, "glyph-origin-x-right-y-up", {
        Contour{
            Segment{pt(100, 0), pt(500, 0)},
            Segment{pt(500, 0), pt(560, 350), pt(300, 700)},
            Segment{pt(300, 700), pt(100, 0)},
        }
    }}};
    Letter o_glyph{'O', 800, Outline{1000, "glyph-origin-x-right-y-up", {
        rect_ccw(100, 0, 700, 700),
        rect_cw(250, 150, 550, 550),
    }}};
    Letter s_glyph{'S', 800, Outline{1000, "glyph-origin-x-right-y-up", {
        rect_ccw(100, 0, 700, 700),
        rect_ccw(250, 150, 550, 550),
    }}};
    Letter overhang_glyph{'J', 400, Outline{1000, "glyph-origin-x-right-y-up", {
        rect_ccw(-200, -350, 550, 980),
    }}};

    d.letters = {v_glyph, space_glyph, overhang_glyph, s_glyph, o_glyph, a_glyph};
    d.kerning = {
        KerningPair{'A', 'V', -80},
        KerningPair{'V', 'A', -60},
    };
    return d;
}

void test_kerning_svg_and_png(int &failures) {
    const FontDesign d = make_sample_design();
    const std::array<std::uint32_t, 3> text = {'A', 'V', 'A'};
    const Proof res = proof(d, text, 64, true);

    check(failures, res.slots.size() == 3, "slots size == 3");
    check(failures, res.slots[0].scalar == 'A' && res.slots[0].x == 0 && res.slots[0].advance == 600 && res.slots[0].kerning == -80, "slot 0");
    check(failures, res.slots[1].scalar == 'V' && res.slots[1].x == 520 && res.slots[1].advance == 600 && res.slots[1].kerning == -60, "slot 1");
    check(failures, res.slots[2].scalar == 'A' && res.slots[2].x == 1060 && res.slots[2].advance == 600 && res.slots[2].kerning == 0, "slot 2");
    check(failures, res.advance == 1660, "total kerned advance == 1660");

    check(failures, res.svg.find("<svg ") == 0, "svg root");
    check(failures, res.svg.find("viewBox=") != std::string::npos, "svg viewBox");
    check(failures, res.svg.find("fill=\"#ffffff\"") != std::string::npos, "svg white bg");
    check(failures, res.svg.find("<path d=\"") != std::string::npos, "svg paths");
    check(failures, res.svg.find(" L") != std::string::npos, "svg line cmd");
    check(failures, res.svg.find(" Q") != std::string::npos, "svg quad cmd");
    check(failures, res.svg.find(" C") != std::string::npos, "svg cubic cmd");
    check(failures, res.svg.find(" Z") != std::string::npos, "svg close cmd");
    check(failures, res.svg.find("-700") != std::string::npos, "svg y-inversion");
    check(failures, res.svg.find("<line ") != std::string::npos, "svg guide lines present");
    check(failures, res.svg.find("SECRET_FAMILY_SENTINEL") == std::string::npos, "no family string in svg");
    check(failures, res.svg.find("SECRET_PS_SENTINEL") == std::string::npos, "no ps string in svg");
    check(failures, res.svg.find("SECRET_ANCHOR_SENTINEL") == std::string::npos, "no anchor string in svg");

    const DecodedPng img = decode_png(res.png);
    check(failures, img.ok, "AVA png decodes cleanly");
    check(failures, static_cast<std::uint64_t>(img.w) * img.h <= 500000u, "AVA png pixel cap");
    bool has_black = false, has_white = false, has_aa = false;
    for (std::uint8_t p : img.pixels) {
        if (p < 16u) has_black = true;
        else if (p > 240u) has_white = true;
        else if (p >= 32u && p <= 170u) has_aa = true;
    }
    check(failures, has_black && has_white && has_aa, "AVA png has black, white, and anti-aliased pixels");
}

void test_nonzero_counters_and_guides(int &failures) {
    const FontDesign d = make_sample_design();
    const std::array<std::uint32_t, 1> o_text = {'O'};
    const Proof po = proof(d, o_text, 80, false);
    check(failures, po.svg.find("<line ") == std::string::npos, "no guides when guides=false");

    const DecodedPng io = decode_png(po.png);
    check(failures, io.ok, "O png decodes cleanly");
    const std::uint32_t mid_y = io.h * 46u / 100u;
    const std::uint32_t mid_x = io.w / 2u;
    check(failures, io.pixels[static_cast<std::size_t>(mid_y) * io.w + mid_x] == 255u, "O counter center is white");
    check(failures, io.pixels[0] == 255u, "O top-left corner is white");

    // Count black runs across mid_y: O must have 2 runs (left and right walls).
    int o_runs = 0;
    bool in_ink = false;
    for (std::uint32_t x = 0; x < io.w; ++x) {
        const bool dark = io.pixels[static_cast<std::size_t>(mid_y) * io.w + x] < 32u;
        if (dark && !in_ink) ++o_runs;
        in_ink = dark;
    }
    check(failures, o_runs == 2, "O has 2 wall runs across counter");

    // Same-orientation nested contours S must fill solid (nonzero, not even-odd).
    const std::array<std::uint32_t, 1> s_text = {'S'};
    const Proof ps = proof(d, s_text, 80, false);
    const DecodedPng is = decode_png(ps.png);
    check(failures, is.ok, "S png decodes cleanly");
    const std::uint32_t smy = is.h * 46u / 100u;
    const std::uint32_t smx = is.w / 2u;
    check(failures, is.pixels[static_cast<std::size_t>(smy) * is.w + smx] == 0u, "S nonzero center is black");
}

void test_empty_space_overhangs_and_cap(int &failures) {
    const FontDesign d = make_sample_design();
    const std::array<std::uint32_t, 2> spaces = {' ', ' '};
    const Proof psp = proof(d, spaces, 48, false);
    check(failures, psp.advance == 500 && psp.slots.size() == 2, "blank space advance");
    const DecodedPng isp = decode_png(psp.png);
    check(failures, isp.ok, "space png valid");
    const bool all_white = std::all_of(isp.pixels.begin(), isp.pixels.end(), [](std::uint8_t v) { return v == 255u; });
    check(failures, all_white, "blank space png is pure white");

    const std::array<std::uint32_t, 1> ov = {'J'};
    const Proof pov = proof(d, ov, 64, false);
    const DecodedPng iov = decode_png(pov.png);
    check(failures, iov.ok, "overhang png valid");
    bool border_white = true, has_ink = false;
    for (std::uint32_t x = 0; x < iov.w; ++x) {
        if (iov.pixels[x] != 255u || iov.pixels[static_cast<std::size_t>(iov.h - 1u) * iov.w + x] != 255u) {
            border_white = false;
        }
    }
    for (std::uint32_t y = 0; y < iov.h; ++y) {
        if (iov.pixels[static_cast<std::size_t>(y) * iov.w] != 255u ||
            iov.pixels[static_cast<std::size_t>(y) * iov.w + iov.w - 1u] != 255u) {
            border_white = false;
        }
    }
    for (std::uint8_t v : iov.pixels) if (v == 0u) has_ink = true;
    check(failures, border_white && has_ink, "overhang unclipped with ink");

    std::vector<std::uint32_t> long_line(96, 'O');
    const Proof plong = proof(d, long_line, 192, true);
    const DecodedPng ilong = decode_png(plong.png);
    check(failures, ilong.ok, "96x192ppem png valid");
    check(failures, ilong.w <= 2048u && ilong.h <= 2048u && static_cast<std::uint64_t>(ilong.w) * ilong.h <= 500000u,
          "96x192ppem respects pixel caps");
}

void test_cancellation_and_invalids(int &failures) {
    const FontDesign base = make_sample_design();
    const std::array<std::uint32_t, 1> ok_text = {'A'};

    std::stop_source ss;
    ss.request_stop();
    check_throws(failures, [&] { (void)proof(base, ok_text, 64, false, ss.get_token()); }, "cancelled throws");

    std::vector<std::uint32_t> empty_text;
    check_throws(failures, [&] { (void)proof(base, empty_text, 64, false); }, "empty scalars throws");

    std::vector<std::uint32_t> too_many(97, 'A');
    check_throws(failures, [&] { (void)proof(base, too_many, 64, false); }, "97 scalars throws");

    const std::array<std::uint32_t, 1> missing = {'Z'};
    check_throws(failures, [&] { (void)proof(base, missing, 64, false); }, "missing scalar throws");

    check_throws(failures, [&] { (void)proof(base, ok_text, 11, false); }, "ppem 11 throws");
    check_throws(failures, [&] { (void)proof(base, ok_text, 193, false); }, "ppem 193 throws");

    {
        FontDesign bad = base;
        bad.options.units_per_em = 0;
        check_throws(failures, [&] { (void)proof(bad, ok_text, 64, false); }, "upm 0 throws");
    }
    {
        FontDesign bad = base;
        bad.options.ascent = 200;
        bad.options.descent = 200;
        check_throws(failures, [&] { (void)proof(bad, ok_text, 64, false); }, "ascent <= descent throws");
    }
    {
        FontDesign bad = base;
        bad.letters.push_back(bad.letters.front());
        check_throws(failures, [&] { (void)proof(bad, ok_text, 64, false); }, "duplicate letter throws");
    }
    {
        FontDesign bad = base;
        bad.letters[0].advance = 65536u;
        check_throws(failures, [&] { (void)proof(bad, ok_text, 64, false); }, "advance > uint16 throws");
    }
    {
        FontDesign bad = base;
        bad.kerning.push_back(KerningPair{'A', 'O', 32768});
        check_throws(failures, [&] { (void)proof(bad, ok_text, 64, false); }, "kerning > int16 max throws");
    }
    {
        FontDesign bad = base;
        bad.kerning.push_back(KerningPair{'A', 'O', -32769});
        check_throws(failures, [&] { (void)proof(bad, ok_text, 64, false); }, "kerning < int16 min throws");
    }
    {
        FontDesign bad = base;
        bad.kerning.push_back(KerningPair{'A', 'V', -10});
        check_throws(failures, [&] { (void)proof(bad, ok_text, 64, false); }, "duplicate kerning throws");
    }
    {
        FontDesign bad = base;
        bad.letters.push_back(Letter{'X', 500, Outline{1000, "glyph-origin-x-right-y-up", {
            rect_ccw(0, 0, 32769, 500)
        }}});
        const std::array<std::uint32_t, 1> x = {'X'};
        check_throws(failures, [&] { (void)proof(bad, x, 64, false); }, "coord > 32768 throws");
    }
    {
        FontDesign bad = base;
        bad.letters.push_back(Letter{'X', 500, Outline{1000, "glyph-origin-x-right-y-up", {
            Contour{Segment{pt(0, 0), pt(100, 0)}, Segment{pt(100, 0), pt(100, 100)}}
        }}});
        const std::array<std::uint32_t, 1> x = {'X'};
        check_throws(failures, [&] { (void)proof(bad, x, 64, false); }, "open contour throws");
    }
    {
        FontDesign bad = base;
        bad.letters.push_back(Letter{'X', 500, Outline{1000, "glyph-origin-x-right-y-up", {
            Contour{Segment{pt(0, 0)}}
        }}});
        const std::array<std::uint32_t, 1> x = {'X'};
        check_throws(failures, [&] { (void)proof(bad, x, 64, false); }, "1-point segment throws");
    }
    {
        FontDesign bad = base;
        bad.letters.push_back(Letter{'X', 500, Outline{2048, "glyph-origin-x-right-y-up", {
            rect_ccw(0, 0, 500, 500)
        }}});
        const std::array<std::uint32_t, 1> x = {'X'};
        check_throws(failures, [&] { (void)proof(bad, x, 64, false); }, "mismatched outline upm throws");
    }
    {
        FontDesign bad = base;
        bad.letters.push_back(Letter{'X', 500, Outline{1000, "y-down", {
            rect_ccw(0, 0, 500, 500)
        }}});
        const std::array<std::uint32_t, 1> x = {'X'};
        check_throws(failures, [&] { (void)proof(bad, x, 64, false); }, "wrong outline frame throws");
    }
    {
        // Pathological repeated complex glyph exceeding total segment cap (96 * 400 = 38400 > 32768).
        FontDesign heavy = base;
        Outline o{1000, "glyph-origin-x-right-y-up", {}};
        for (int i = 0; i < 100; ++i) o.contours.push_back(rect_ccw(i * 4, 0, i * 4 + 2, 500));
        heavy.letters.push_back(Letter{'H', 500, std::move(o)});
        std::vector<std::uint32_t> rep(96, 'H');
        check_throws(failures, [&] { (void)proof(heavy, rep, 64, false); }, "repeated complex glyph hits cap");
    }
}

} // namespace

int main() {
    int failures = 0;
    test_kerning_svg_and_png(failures);
    test_nonzero_counters_and_guides(failures);
    test_empty_space_overhangs_and_cap(failures);
    test_cancellation_and_invalids(failures);
    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    return 0;
}
