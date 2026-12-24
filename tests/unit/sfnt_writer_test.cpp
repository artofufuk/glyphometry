#include "../../src/font/sfnt_writer.hpp"
#include "../../src/font/unicode_ranges.hpp"

#include <glyphometry/font.hpp>
#include <glyphometry/glyph_math.hpp>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using glyphometry::Contour;
using glyphometry::Decision;
using glyphometry::Font;
using glyphometry::FontFace;
using glyphometry::GlyphId;
using glyphometry::Outline;
using glyphometry::OutlinePoint;
using glyphometry::Point;
using glyphometry::Rational;
using glyphometry::detail::GridLetter;
using glyphometry::detail::write_truetype;

void check(bool cond, const char *expr, int line) {
    if (!cond) {
        std::cerr << "Check failed at line " << line << ": " << expr << '\n';
        std::exit(1);
    }
}

#define CHECK(expr) check(static_cast<bool>(expr), #expr, __LINE__)

template <class Exc, class Fn>
void expect_throw(Fn &&fn, const char *desc, int line) {
    try {
        fn();
    } catch (const Exc &) {
        return;
    } catch (const std::exception &e) {
        std::cerr << "Unexpected exception at line " << line << " (" << desc << "): " << e.what() << '\n';
        std::exit(1);
    }
    std::cerr << "Expected exception not thrown at line " << line << ": " << desc << '\n';
    std::exit(1);
}

#define EXPECT_INVALID(fn) expect_throw<std::invalid_argument>((fn), #fn, __LINE__)
#define EXPECT_LENGTH(fn) expect_throw<std::length_error>((fn), #fn, __LINE__)

std::uint16_t read_u16(std::span<const std::uint8_t> b, std::size_t off) {
    CHECK(off + 2u <= b.size());
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(b[off]) << 8) |
                                      static_cast<std::uint16_t>(b[off + 1u]));
}

std::int16_t read_i16(std::span<const std::uint8_t> b, std::size_t off) {
    return static_cast<std::int16_t>(read_u16(b, off));
}

std::uint32_t read_u32(std::span<const std::uint8_t> b, std::size_t off) {
    CHECK(off + 4u <= b.size());
    return (static_cast<std::uint32_t>(b[off]) << 24) |
           (static_cast<std::uint32_t>(b[off + 1u]) << 16) |
           (static_cast<std::uint32_t>(b[off + 2u]) << 8) |
           static_cast<std::uint32_t>(b[off + 3u]);
}

std::int64_t read_i64(std::span<const std::uint8_t> b, std::size_t off) {
    const std::uint64_t hi = read_u32(b, off);
    const std::uint64_t lo = read_u32(b, off + 4u);
    return static_cast<std::int64_t>((hi << 32) | lo);
}

std::uint32_t checksum_padded(std::span<const std::uint8_t> data) {
    std::uint32_t sum = 0;
    std::size_t i = 0;
    for (; i + 4u <= data.size(); i += 4u)
        sum += read_u32(data, i);
    if (i < data.size()) {
        std::uint32_t word = 0;
        for (std::size_t j = 0; i + j < data.size(); ++j)
            word |= static_cast<std::uint32_t>(data[i + j]) << (24u - 8u * j);
        sum += word;
    }
    return sum;
}

OutlinePoint pt(int x, int y, bool on_curve = true) {
    return OutlinePoint{Point{Rational(x), Rational(y)}, on_curve};
}

std::vector<OutlinePoint> cw_rect(int x0, int y0, int x1, int y1) {
    return {pt(x0, y0), pt(x0, y1), pt(x1, y1), pt(x1, y0)};
}

std::vector<OutlinePoint> ccw_rect(int x0, int y0, int x1, int y1) {
    return {pt(x0, y0), pt(x1, y0), pt(x1, y1), pt(x0, y1)};
}

void verify_sfnt_directory_and_checksums(std::span<const std::uint8_t> bytes) {
    CHECK(bytes.size() >= 12u);
    CHECK((bytes.size() & 3u) == 0u);
    CHECK(read_u32(bytes, 0u) == 0x00010000u);

    const std::uint16_t num_tables = read_u16(bytes, 4u);
    CHECK(num_tables == 10u);
    CHECK(read_u16(bytes, 6u) == 128u); // searchRange
    CHECK(read_u16(bytes, 8u) == 3u);   // entrySelector
    CHECK(read_u16(bytes, 10u) == 32u); // rangeShift

    CHECK(12u + 16u * static_cast<std::size_t>(num_tables) <= bytes.size());

    const std::vector<std::string> expected_tags = {
        "OS/2", "cmap", "glyf", "head", "hhea", "hmtx", "loca", "maxp", "name", "post"};

    std::string prev_tag;
    std::size_t prev_end = 12u + 16u * static_cast<std::size_t>(num_tables);
    for (std::uint16_t i = 0; i < num_tables; ++i) {
        const std::size_t rec = 12u + 16u * static_cast<std::size_t>(i);
        const std::string tag(reinterpret_cast<const char *>(bytes.data() + rec), 4u);
        const std::uint32_t csum = read_u32(bytes, rec + 4u);
        const std::uint32_t offset = read_u32(bytes, rec + 8u);
        const std::uint32_t length = read_u32(bytes, rec + 12u);

        CHECK(tag == expected_tags[i]);
        if (i > 0u)
            CHECK(prev_tag < tag);
        prev_tag = tag;

        CHECK((offset & 3u) == 0u);
        CHECK(offset >= prev_end);
        CHECK(static_cast<std::size_t>(offset) + static_cast<std::size_t>(length) <= bytes.size());

        const auto table = bytes.subspan(offset, length);
        std::uint32_t actual_csum = checksum_padded(table);
        if (tag == "head") {
            CHECK(length == 54u);
            actual_csum -= read_u32(table, 8u);
        }
        CHECK(actual_csum == csum);

        const std::size_t padded_end = (static_cast<std::size_t>(offset) + length + 3u) & ~std::size_t{3u};
        for (std::size_t p = static_cast<std::size_t>(offset) + length; p < padded_end; ++p)
            CHECK(bytes[p] == 0u);
        prev_end = padded_end;
    }

    CHECK(prev_end == bytes.size());
    CHECK(checksum_padded(bytes) == 0xB1B0AFBAu);
}

struct DecodedSimpleGlyph {
    std::int16_t x_min{};
    std::int16_t y_min{};
    std::int16_t x_max{};
    std::int16_t y_max{};
    std::vector<std::vector<OutlinePoint>> contours;
};

DecodedSimpleGlyph decode_raw_simple_glyph(std::span<const std::uint8_t> g) {
    CHECK(g.size() >= 12u);
    DecodedSimpleGlyph out;
    const std::int16_t num_contours = read_i16(g, 0u);
    CHECK(num_contours >= 1);
    out.x_min = read_i16(g, 2u);
    out.y_min = read_i16(g, 4u);
    out.x_max = read_i16(g, 6u);
    out.y_max = read_i16(g, 8u);

    std::size_t pos = 10u;
    std::vector<std::uint16_t> end_pts;
    end_pts.reserve(static_cast<std::size_t>(num_contours));
    for (int c = 0; c < num_contours; ++c) {
        end_pts.push_back(read_u16(g, pos));
        pos += 2u;
    }
    const std::uint16_t inst_len = read_u16(g, pos);
    CHECK(inst_len == 0u);
    pos += 2u;

    const std::size_t total_pts = static_cast<std::size_t>(end_pts.back()) + 1u;
    std::vector<std::uint8_t> flags;
    flags.reserve(total_pts);
    while (flags.size() < total_pts) {
        CHECK(pos < g.size());
        const std::uint8_t f = g[pos++];
        flags.push_back(f);
        if ((f & 0x08u) != 0u) {
            CHECK(pos < g.size());
            const std::uint8_t rep = g[pos++];
            for (unsigned r = 0; r < rep; ++r)
                flags.push_back(f);
        }
    }
    CHECK(flags.size() == total_pts);

    std::vector<std::int32_t> xs(total_pts);
    std::int32_t cur_x = 0;
    for (std::size_t i = 0; i < total_pts; ++i) {
        const std::uint8_t f = flags[i];
        if ((f & 0x02u) != 0u) {
            CHECK(pos < g.size());
            const std::int32_t mag = g[pos++];
            cur_x += ((f & 0x10u) != 0u) ? mag : -mag;
        } else if ((f & 0x10u) == 0u) {
            cur_x += read_i16(g, pos);
            pos += 2u;
        }
        xs[i] = cur_x;
    }

    std::vector<std::int32_t> ys(total_pts);
    std::int32_t cur_y = 0;
    for (std::size_t i = 0; i < total_pts; ++i) {
        const std::uint8_t f = flags[i];
        if ((f & 0x04u) != 0u) {
            CHECK(pos < g.size());
            const std::int32_t mag = g[pos++];
            cur_y += ((f & 0x20u) != 0u) ? mag : -mag;
        } else if ((f & 0x20u) == 0u) {
            cur_y += read_i16(g, pos);
            pos += 2u;
        }
        ys[i] = cur_y;
    }

    std::size_t start = 0;
    for (std::uint16_t end : end_pts) {
        std::vector<OutlinePoint> c;
        for (std::size_t i = start; i <= end; ++i)
            c.push_back(OutlinePoint{Point{Rational(xs[i]), Rational(ys[i])}, (flags[i] & 0x01u) != 0u});
        out.contours.push_back(std::move(c));
        start = static_cast<std::size_t>(end) + 1u;
    }
    return out;
}

std::map<std::uint16_t, std::vector<std::uint16_t>> read_windows_names(std::span<const std::uint8_t> name_tbl) {
    CHECK(name_tbl.size() >= 6u);
    CHECK(read_u16(name_tbl, 0u) == 0u);
    const std::uint16_t count = read_u16(name_tbl, 2u);
    const std::uint16_t storage = read_u16(name_tbl, 4u);
    CHECK(storage == static_cast<std::uint16_t>(6u + 12u * count));

    std::map<std::uint16_t, std::vector<std::uint16_t>> out;
    for (std::uint16_t i = 0; i < count; ++i) {
        const std::size_t rec = 6u + 12u * static_cast<std::size_t>(i);
        const std::uint16_t pid = read_u16(name_tbl, rec);
        const std::uint16_t eid = read_u16(name_tbl, rec + 2u);
        const std::uint16_t lid = read_u16(name_tbl, rec + 4u);
        const std::uint16_t nid = read_u16(name_tbl, rec + 6u);
        const std::uint16_t len = read_u16(name_tbl, rec + 8u);
        const std::uint16_t off = read_u16(name_tbl, rec + 10u);
        CHECK(pid == 3u && eid == 1u && lid == 0x0409u);
        CHECK((len & 1u) == 0u);
        CHECK(static_cast<std::size_t>(storage) + off + len <= name_tbl.size());
        std::vector<std::uint16_t> units;
        units.reserve(len / 2u);
        for (std::size_t k = 0; k < len; k += 2u)
            units.push_back(read_u16(name_tbl, static_cast<std::size_t>(storage) + off + k));
        out[nid] = std::move(units);
    }
    return out;
}

std::vector<std::uint16_t> ascii_u16(std::string_view s) {
    std::vector<std::uint16_t> out;
    out.reserve(s.size());
    for (char c : s)
        out.push_back(static_cast<std::uint8_t>(c));
    return out;
}

void test_bmp_supplementary_roundtrip_and_tables() {
    // Turkish family name: "Şehir Işığı ĞÜÖÇ"
    const std::string family =
        "\xC5\x9E" "ehir I" "\xC5\x9F\xC4\xB1\xC4\x9F\xC4\xB1" " " "\xC4\x9E\xC3\x9C\xC3\x96\xC3\x87";
    const std::string postscript = "SehirIsigi-Regular";

    // Build letters covering space (blank), BMP ASCII ('H', 'x'), Turkish BMP, high BMP,
    // supplementary scalars, curved contours with implied midpoints, multi-contour hole,
    // and short/large signed deltas.
    std::vector<GridLetter> letters;

    // GID 1: U+0020 space (blank glyph)
    letters.push_back(GridLetter{0x0020u, 320u, {}});

    // GID 2: U+0048 'H' (multi-contour: outer CW + inner CCW hole, negative xMin for lsb test)
    letters.push_back(GridLetter{
        0x0048u,
        700u,
        {
            cw_rect(-20, 0, 620, 720),
            ccw_rect(120, 120, 500, 600),
        },
    });

    // GID 3: U+0078 'x' (quadratic curve with off-curve & consecutive off-curve implied midpoints)
    letters.push_back(GridLetter{
        0x0078u,
        540u,
        {{
            pt(20, 0, true),
            pt(20, 260, false),
            pt(150, 510, false),
            pt(270, 510, true),
            pt(500, 510, false),
            pt(500, 0, true),
        }},
    });

    // GID 4: U+015E Turkish 'Ş' (tests repeated identical flags for RLE and zero deltas)
    letters.push_back(GridLetter{
        0x015Eu,
        600u,
        {{
            pt(50, -150, true),
            pt(50, 0, true),
            pt(50, 100, true),
            pt(50, 200, true),
            pt(50, 300, true),
            pt(50, 700, true),
            pt(550, 700, true),
            pt(550, -150, true),
        }},
    });

    // GID 5: U+FFFE highest valid BMP scalar
    letters.push_back(GridLetter{0xFFFEu, 500u, {cw_rect(0, 0, 400, 400)}});

    // GID 6: U+10000 supplementary scalar 1 (contiguous run start)
    letters.push_back(GridLetter{0x10000u, 650u, {cw_rect(10, 10, 510, 610)}});

    // GID 7: U+10001 supplementary scalar 2 (contiguous run end)
    letters.push_back(GridLetter{0x10001u, 650u, {cw_rect(20, 20, 520, 620)}});

    // GID 8: U+1F600 supplementary emoji scalar
    letters.push_back(GridLetter{0x1F600u, 800u, {cw_rect(50, -100, 750, 750)}});

    // GID 9: U+10FFFF maximum Unicode scalar
    letters.push_back(GridLetter{0x10FFFFu, 450u, {cw_rect(0, 0, 300, 300)}});

    const auto bytes = write_truetype(family, postscript, 1000u, 800, -200, letters);
    // Determinism check
    const auto bytes2 = write_truetype(family, postscript, 1000u, 800, -200, letters);
    CHECK(bytes == bytes2);

    verify_sfnt_directory_and_checksums(bytes);

    // Open with FontFace and Font
    FontFace face(bytes);
    CHECK(face.face_count() == 1u);
    CHECK(face.units_per_em() == 1000u);
    CHECK(face.glyph_count() == letters.size() + 1u);

    Font font(bytes);
    CHECK(font.units_per_em() == 1000u);
    CHECK(font.glyph_count() == letters.size() + 1u);
    CHECK(!font.is_variable());
    CHECK(!font.has_stored_names());
    CHECK(font.limitation().empty());

    // Check FontFace::font() roundtrip as well
    Font font_from_face = face.font();
    CHECK(font_from_face.glyph_count() == font.glyph_count());

    // Verify .notdef at GID 0
    CHECK(font.default_advance(0u) == 600u);
    CHECK(face.default_advance(0u) == 600u);
    const Outline notdef = font.outline(0u);
    CHECK(notdef.units_per_em == 1000u);
    CHECK(notdef.contours.size() == 1u);
    CHECK(glyphometry::orientation(notdef.contours[0]) == -1); // clockwise

    // Verify cmap lookup via both Font and FontFace::coverage()
    const auto cov = face.coverage();
    for (std::size_t i = 0; i < letters.size(); ++i) {
        const auto expected_gid = static_cast<GlyphId>(i + 1u);
        const auto g1 = font.glyph_id(letters[i].scalar);
        const auto g2 = cov.glyph_id(letters[i].scalar);
        CHECK(g1.has_value() && *g1 == expected_gid);
        CHECK(g2.has_value() && *g2 == expected_gid);
        CHECK(font.default_advance(expected_gid) == letters[i].advance);
        CHECK(face.default_advance(expected_gid) == letters[i].advance);
    }
    CHECK(!font.glyph_id(0x001Fu).has_value());
    CHECK(!font.glyph_id(0x0041u).has_value());
    CHECK(!font.glyph_id(0xD800u).has_value());
    CHECK(!font.glyph_id(0xFFFFu).has_value());
    CHECK(!font.glyph_id(0x110000u).has_value());

    // Verify cmap table has both Format 4 and Format 12 records
    const auto cmap_opt = face.table("cmap");
    CHECK(cmap_opt.has_value());
    const auto cmap = *cmap_opt;
    CHECK(read_u16(cmap, 0u) == 0u);
    CHECK(read_u16(cmap, 2u) == 4u);
    CHECK(read_u16(cmap, 4u) == 0u && read_u16(cmap, 6u) == 3u);
    CHECK(read_u16(cmap, 12u) == 0u && read_u16(cmap, 14u) == 4u);
    CHECK(read_u16(cmap, 20u) == 3u && read_u16(cmap, 22u) == 1u);
    CHECK(read_u16(cmap, 28u) == 3u && read_u16(cmap, 30u) == 10u);
    const std::uint32_t f4_off = read_u32(cmap, 8u);
    const std::uint32_t f12_off = read_u32(cmap, 16u);
    CHECK(read_u32(cmap, 24u) == f4_off);
    CHECK(read_u32(cmap, 32u) == f12_off);
    CHECK(read_u16(cmap, f4_off) == 4u);
    CHECK(read_u16(cmap, f12_off) == 12u);

    // Verify head
    const auto head = *face.table("head");
    CHECK(head.size() == 54u);
    CHECK(read_u32(head, 12u) == 0x5F0F3CF5u);
    CHECK(read_u16(head, 18u) == 1000u);
    CHECK(read_i64(head, 20u) == read_i64(head, 28u));
    CHECK(read_i64(head, 20u) > 0);
    CHECK(read_i16(head, 36u) == -20);  // xMin ('H')
    CHECK(read_i16(head, 38u) == -150); // yMin ('Ş')
    CHECK(read_i16(head, 40u) == 750);  // xMax (U+1F600)
    CHECK(read_i16(head, 42u) == 750);  // yMax (U+1F600)
    CHECK(read_u16(head, 44u) == 0u);   // macStyle
    CHECK(read_i16(head, 50u) == 1);    // long loca

    // Verify hhea
    const auto hhea = *face.table("hhea");
    CHECK(hhea.size() == 36u);
    CHECK(read_i16(hhea, 4u) == 800);  // ascender
    CHECK(read_i16(hhea, 6u) == -200); // descender
    CHECK(read_i16(hhea, 8u) == 0);    // lineGap
    CHECK(read_u16(hhea, 10u) == 800u); // advanceWidthMax
    CHECK(read_i16(hhea, 12u) == -20); // minLeftSideBearing
    CHECK(read_i16(hhea, 14u) == 40);  // minRightSideBearing ('x': 540 - 500 = 40)
    CHECK(read_i16(hhea, 16u) == 750); // xMaxExtent
    CHECK(read_u16(hhea, 34u) == static_cast<std::uint16_t>(letters.size() + 1u));

    // Verify maxp 1.0
    const auto maxp = *face.table("maxp");
    CHECK(maxp.size() == 32u);
    CHECK(read_u32(maxp, 0u) == 0x00010000u);
    CHECK(read_u16(maxp, 4u) == static_cast<std::uint16_t>(letters.size() + 1u));
    CHECK(read_u16(maxp, 6u) == 8u); // maxPoints ('H' and 'Ş' have 8)
    CHECK(read_u16(maxp, 8u) == 2u); // maxContours ('H' has 2)

    // Verify post 3.0
    const auto post = *face.table("post");
    CHECK(post.size() == 32u);
    CHECK(read_u32(post, 0u) == 0x00030000u);
    CHECK(read_u32(post, 4u) == 0u); // italicAngle

    // Verify OS/2 v4
    const auto os2 = *face.table("OS/2");
    CHECK(os2.size() == 96u);
    CHECK(read_u16(os2, 0u) == 4u);
    CHECK(read_u16(os2, 4u) == 400u);
    CHECK(read_u16(os2, 6u) == 5u);
    CHECK(read_u16(os2, 62u) == 0x00C0u); // REGULAR | USE_TYPO_METRICS
    CHECK(read_u16(os2, 64u) == 0x0020u); // usFirstCharIndex
    CHECK(read_u16(os2, 66u) == 0xFFFFu); // usLastCharIndex clamped for supplementary
    CHECK(read_i16(os2, 68u) == 800);     // sTypoAscender
    CHECK(read_i16(os2, 70u) == -200);    // sTypoDescender
    CHECK(read_u16(os2, 74u) == 800u);    // usWinAscent
    CHECK(read_u16(os2, 76u) == 200u);    // usWinDescent
    CHECK(read_u32(os2, 78u) == 0u); // No full code page is claimed.
    CHECK(read_i16(os2, 86u) == 510);     // sxHeight from 'x'
    CHECK(read_i16(os2, 88u) == 720);     // sCapHeight from 'H'
    // Unicode range bits: Basic Latin (bit 0), Latin Ext-A (bit 2), Non-Plane 0 (bit 57 -> range2 bit 25)
    CHECK((read_u32(os2, 42u) & (1u << 0)) != 0u);
    CHECK((read_u32(os2, 42u) & (1u << 2)) != 0u);
    CHECK((read_u32(os2, 46u) & (1u << 25)) != 0u);

    // Verify name table UTF-16BE Turkish family & PostScript verbatim
    const auto names = read_windows_names(*face.table("name"));
    const std::vector<std::uint16_t> expected_family = {
        0x015Eu, 'e', 'h', 'i', 'r', ' ', 'I',
        0x015Fu, 0x0131u, 0x011Fu, 0x0131u, ' ',
        0x011Eu, 0x00DCu, 0x00D6u, 0x00C7u,
    };
    CHECK(names.at(1u) == expected_family);
    CHECK(names.at(2u) == ascii_u16("Regular"));
    CHECK(names.at(3u) == ascii_u16("1.000;NONE;SehirIsigi-Regular"));
    CHECK(names.at(4u) == expected_family);
    CHECK(names.at(5u) == ascii_u16("Version 1.000"));
    CHECK(names.at(6u) == ascii_u16("SehirIsigi-Regular"));

    // Verify hmtx, loca, raw glyf exact points/flags/order, and Font::outline exact geometry
    const auto hmtx = *face.table("hmtx");
    const auto loca = *face.table("loca");
    const auto glyf = *face.table("glyf");
    CHECK(hmtx.size() == (letters.size() + 1u) * 4u);
    CHECK(loca.size() == (letters.size() + 2u) * 4u);

    // Space (GID 1) must be empty in glyf with lsb == 0
    CHECK(read_u32(loca, 4u) == read_u32(loca, 8u));
    CHECK(read_u16(hmtx, 4u) == 320u);
    CHECK(read_i16(hmtx, 6u) == 0);
    CHECK(font.outline(1u).contours.empty());

    // Verify every non-empty user letter bit-for-bit in raw glyf AND geometrically via Font::outline
    for (std::size_t i = 0; i < letters.size(); ++i) {
        const auto gid = static_cast<GlyphId>(i + 1u);
        const std::uint32_t off0 = read_u32(loca, static_cast<std::size_t>(gid) * 4u);
        const std::uint32_t off1 = read_u32(loca, static_cast<std::size_t>(gid + 1u) * 4u);
        if (letters[i].contours.empty()) {
            CHECK(off0 == off1);
            CHECK(read_i16(hmtx, static_cast<std::size_t>(gid) * 4u + 2u) == 0);
            continue;
        }
        const auto decoded = decode_raw_simple_glyph(glyf.subspan(off0, off1 - off0));
        CHECK(decoded.contours == letters[i].contours);
        CHECK(read_i16(hmtx, static_cast<std::size_t>(gid) * 4u + 2u) == decoded.x_min);

        Outline expected;
        expected.units_per_em = 1000u;
        for (const auto &c : letters[i].contours)
            expected.contours.push_back(glyphometry::from_truetype_points(c));
        const Outline actual = font.outline(gid);
        CHECK(actual.contours == expected.contours);
        CHECK(glyphometry::compare(actual, expected).outcome == Decision::proved_equal);
    }
}

void test_unicode_ranges() {
    // One character from the first and last places of blocks that share a bit,
    // sit between assigned blocks or lie beyond plane 0.
    const std::pair<char32_t, std::vector<unsigned>> cases[] = {
        {0x0020, {0}},      {0x007F, {0}},      {0x0080, {1}},      {0x024F, {3}},       {0x0250, {4}},
        {0x0501, {9}},      {0x052F, {9}},      {0x0530, {10}},     {0x0870, {}},        {0x1D80, {4}},
        {0x2074, {32}},     {0x2153, {36}},     {0x2500, {43}},     {0x3042, {49}},      {0x30A2, {50}},
        {0xAC00, {56}},     {0xD7A3, {56}},     {0xE000, {60}},     {0xFB01, {62}},      {0xFFFD, {69}},
        {0x10900, {57, 58}}, {0x1D49C, {57, 89}}, {0x1F600, {57}},  {0x20000, {57, 59}}, {0x10FFFD, {57, 90}},
    };
    for (const auto &[scalar, bits] : cases) {
        glyphometry::detail::UnicodeRanges expected{}, ranges{};
        for (const auto bit : bits)
            expected[bit / 32] |= std::uint32_t{1} << bit % 32;
        glyphometry::detail::mark_unicode_range(ranges, scalar);
        CHECK(ranges == expected);
    }
}

void test_short_and_large_signed_deltas() {
    // Exercise every TrueType delta category:
    // 0, +1, -1, +255, -255, +256, -256, +32767, -32768.
    const std::vector<OutlinePoint> contour = {
        pt(0, 0, true),           // dx = 0, dy = 0
        pt(1, -1, true),          // dx = +1, dy = -1
        pt(256, -256, false),     // dx = +255, dy = -255 (short max)
        pt(512, -512, true),      // dx = +256, dy = -256 (16-bit boundary)
        pt(256, -256, true),      // dx = -256, dy = +256
        pt(-16384, -16384, true), // dx = -16640, dy = -16128
        pt(16383, 16383, false),  // dx = +32767, dy = +32767 (int16 max delta)
        pt(-16385, -16385, true), // dx = -32768, dy = -32768 (int16 min delta)
    };
    const std::vector<GridLetter> letters = {
        GridLetter{0x0041u, 1200u, {contour}},
    };

    const auto bytes = write_truetype("DeltaFont", "DeltaFont-Regular", 2048u, 1800, -400, letters);
    verify_sfnt_directory_and_checksums(bytes);

    FontFace face(bytes);
    const auto loca = *face.table("loca");
    const auto glyf = *face.table("glyf");
    const std::uint32_t off0 = read_u32(loca, 4u);
    const std::uint32_t off1 = read_u32(loca, 8u);
    const auto decoded = decode_raw_simple_glyph(glyf.subspan(off0, off1 - off0));
    CHECK(decoded.contours.size() == 1u);
    CHECK(decoded.contours[0] == contour);
    CHECK(decoded.x_min == -16385);
    CHECK(decoded.y_min == -16385);
    CHECK(decoded.x_max == 16383);
    CHECK(decoded.y_max == 16383);

    Font font(bytes);
    Outline expected;
    expected.units_per_em = 2048u;
    expected.contours.push_back(glyphometry::from_truetype_points(contour));
    CHECK(font.outline(1u).contours == expected.contours);
}

void test_upem_extremes_and_edge_cases() {
    // UPEM = 16, minimal ascent = 1, descent = 0, supplementary-only letters
    {
        const std::vector<GridLetter> letters = {
            GridLetter{0x10400u, 10u, {cw_rect(1, 0, 9, 1)}},
        };
        const auto bytes = write_truetype("Tiny \xF0\x9F\x98\x80", "Tiny16", 16u, 1, 0, letters);
        verify_sfnt_directory_and_checksums(bytes);
        FontFace face(bytes);
        Font font(bytes);
        CHECK(font.units_per_em() == 16u);
        CHECK(font.glyph_count() == 2u);
        CHECK(font.default_advance(0u) == 10u);
        CHECK(glyphometry::orientation(font.outline(0u).contours.at(0)) == -1);
        CHECK(font.glyph_id(0x10400u) == std::optional<GlyphId>{1u});

        // Verify supplementary surrogate pair in family name (U+1F600 -> 0xD83D, 0xDE00)
        const auto names = read_windows_names(*face.table("name"));
        const std::vector<std::uint16_t> expected_name = {'T', 'i', 'n', 'y', ' ', 0xD83Du, 0xDE00u};
        CHECK(names.at(1u) == expected_name);
    }

    // UPEM = 16384, extreme int16 ascent/descent, empty letters (only .notdef)
    {
        const std::vector<GridLetter> empty_letters;
        const auto bytes = write_truetype("HugeFont", "Huge16384", 16384u, 32767, -32768, empty_letters);
        verify_sfnt_directory_and_checksums(bytes);
        FontFace face(bytes);
        Font font(bytes);
        CHECK(font.units_per_em() == 16384u);
        CHECK(font.glyph_count() == 1u);
        CHECK(font.default_advance(0u) == 9830u);
        CHECK(glyphometry::orientation(font.outline(0u).contours.at(0)) == -1);
        const auto os2 = *face.table("OS/2");
        CHECK(read_u16(os2, 74u) == 32767u);
        CHECK(read_u16(os2, 76u) == 32768u);
    CHECK(read_u32(os2, 78u) == 0u); // No full code page is claimed.
    }
}

void test_bad_inputs_and_limits() {
    const std::vector<GridLetter> valid_letters = {
        GridLetter{0x0041u, 600u, {cw_rect(50, 0, 550, 700)}},
    };

    // Family name errors
    EXPECT_INVALID([&] { write_truetype("", "ValidPS", 1000u, 800, -200, valid_letters); });
    EXPECT_LENGTH([&] { write_truetype(std::string(121u, 'A'), "ValidPS", 1000u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype(std::string("A\0B", 3u), "ValidPS", 1000u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Line\nBreak", "ValidPS", 1000u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Del\x7F" "Char", "ValidPS", 1000u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("C1\xC2\x85" "Ctrl", "ValidPS", 1000u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("\xC0\xAF", "ValidPS", 1000u, 800, -200, valid_letters); });       // overlong
    EXPECT_INVALID([&] { write_truetype("\xE0\x80\xAF", "ValidPS", 1000u, 800, -200, valid_letters); });   // overlong 3B
    EXPECT_INVALID([&] { write_truetype("\xED\xA0\x80", "ValidPS", 1000u, 800, -200, valid_letters); });   // surrogate
    EXPECT_INVALID([&] { write_truetype("\xF4\x90\x80\x80", "ValidPS", 1000u, 800, -200, valid_letters); }); // > 10FFFF
    EXPECT_INVALID([&] { write_truetype("\xC5", "ValidPS", 1000u, 800, -200, valid_letters); });           // truncated
    EXPECT_INVALID([&] { write_truetype("\x80", "ValidPS", 1000u, 800, -200, valid_letters); });           // stray cont

    // PostScript name errors
    EXPECT_INVALID([&] { write_truetype("Valid", "", 1000u, 800, -200, valid_letters); });
    EXPECT_LENGTH([&] { write_truetype("Valid", std::string(64u, 'A'), 1000u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Valid", "Bad Space", 1000u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Valid", "Bad_Under", 1000u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Valid", "Bad.Dot", 1000u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Valid", "\xC5\x9E" "ehir", 1000u, 800, -200, valid_letters); });

    // UPEM, ascent, descent errors
    EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 0u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 15u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 16385u, 800, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 0, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, -10, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 32768, -200, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, 1, valid_letters); });
    EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -32769, valid_letters); });

    // Scalar errors: out of range, surrogates, U+FFFF, duplicates, unsorted
    for (std::uint32_t bad_cp : {0x0000u, 0x001Fu, 0xD800u, 0xDFFFu, 0xFFFFu, 0x110000u}) {
        const std::vector<GridLetter> bad = {GridLetter{bad_cp, 500u, {}}};
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, bad); });
    }
    {
        const std::vector<GridLetter> dup = {
            GridLetter{0x0041u, 500u, {}},
            GridLetter{0x0041u, 500u, {}},
        };
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, dup); });
    }
    {
        const std::vector<GridLetter> unsorted = {
            GridLetter{0x0042u, 500u, {}},
            GridLetter{0x0041u, 500u, {}},
        };
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, unsorted); });
    }

    // Advance width & xAvgCharWidth overflow
    {
        const std::vector<GridLetter> bad_adv = {GridLetter{0x0041u, 65536u, {}}};
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, bad_adv); });
    }
    {
        // Average of .notdef (600) and 65535 exceeds int16 max (32767)
        const std::vector<GridLetter> bad_avg = {GridLetter{0x0041u, 65535u, {}}};
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, bad_avg); });
    }

    // Empty contour inside non-empty contours list
    {
        const std::vector<GridLetter> empty_c = {GridLetter{0x0041u, 500u, {{}}}};
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, empty_c); });
    }

    // Non-integral coordinates
    {
        const std::vector<GridLetter> frac_x = {
            GridLetter{0x0041u, 500u, {{{OutlinePoint{Point{Rational(1, 2), Rational(0)}, true}}}}},
        };
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, frac_x); });
        const std::vector<GridLetter> frac_y = {
            GridLetter{0x0041u, 500u, {{{OutlinePoint{Point{Rational(0), Rational(3, 4)}, true}}}}},
        };
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, frac_y); });
    }

    // Out-of-range coordinates
    {
        const std::vector<GridLetter> oob_hi = {GridLetter{0x0041u, 500u, {{pt(32768, 0)}}}};
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, oob_hi); });
        const std::vector<GridLetter> oob_lo = {GridLetter{0x0041u, 500u, {{pt(0, -32769)}}}};
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, oob_lo); });
    }

    // Overflowing deltas within a contour and across contours
    {
        const std::vector<GridLetter> big_dx = {
            GridLetter{0x0041u, 500u, {{pt(-20000, 0), pt(20000, 0)}}},
        };
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, big_dx); });

        const std::vector<GridLetter> big_dy = {
            GridLetter{0x0041u, 500u, {{pt(0, 20000), pt(0, -20000)}}},
        };
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, big_dy); });

        const std::vector<GridLetter> cross_contour = {
            GridLetter{0x0041u, 500u, {{pt(-20000, 0)}, {pt(20000, 0)}}},
        };
        EXPECT_INVALID([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, cross_contour); });
    }

    // Glyph count limit (> 4096 mapped glyphs)
    {
        std::vector<GridLetter> too_many;
        too_many.reserve(4097u);
        for (std::uint32_t i = 0; i < 4097u; ++i)
            too_many.push_back(GridLetter{0x0020u + i, 500u, {}});
        EXPECT_LENGTH([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, too_many); });
    }

    // Per-glyph point limit (> 32767 points)
    {
        std::vector<OutlinePoint> pts(32768u, pt(0, 0));
        const std::vector<GridLetter> too_many_pts = {GridLetter{0x0041u, 500u, {pts}}};
        EXPECT_LENGTH([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, too_many_pts); });
    }

    // Total font point limit (> 262144 points)
    {
        std::vector<OutlinePoint> pts(30000u, pt(0, 0));
        std::vector<GridLetter> too_many_total;
        for (std::uint32_t i = 0; i < 9u; ++i)
            too_many_total.push_back(GridLetter{0x0041u + i, 500u, {pts}});
        EXPECT_LENGTH([&] { write_truetype("Valid", "Valid", 1000u, 800, -200, too_many_total); });
    }
}

} // namespace

int main() {
    test_bmp_supplementary_roundtrip_and_tables();
    test_unicode_ranges();
    test_short_and_large_signed_deltas();
    test_upem_extremes_and_edge_cases();
    test_bad_inputs_and_limits();
    return 0;
}
