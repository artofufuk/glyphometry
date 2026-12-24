#include "sfnt_writer.hpp"

#include "glyf_writer.hpp"
#include "pair_positioning.hpp"
#include "sfnt_layout.hpp"
#include "table_writer.hpp"
#include "unicode.hpp"
#include "unicode_ranges.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace glyphometry::detail {
namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::size_t max_letters = 4096;
constexpr std::size_t max_font_points = 262144;
constexpr std::size_t max_glyph_points = 32767;
constexpr std::size_t max_glyph_contours = 32767;
constexpr std::size_t max_family_bytes = 120;
constexpr std::size_t max_postscript_bytes = 63;

constexpr std::uint32_t truetype_version = 0x00010000;
constexpr std::uint32_t head_magic = 0x5F0F3CF5;

// 2025-01-01T00:00:00Z in seconds since 1904, so equal designs give equal files.
constexpr std::int64_t fixed_timestamp = 3818534400;

Bytes utf16be(std::string_view text) {
    Bytes out;
    out.reserve(text.size() * 2);
    for (std::size_t at = 0; at < text.size();) {
        const auto [c, error] = decode_utf8(text, at);
        if (error)
            throw std::invalid_argument(error);
        if (c <= 0xFFFF) {
            append_u16(out, c);
        } else {
            append_u16(out, 0xD800 + ((c - 0x10000) >> 10));
            append_u16(out, 0xDC00 + ((c - 0x10000) & 0x3FF));
        }
    }
    return out;
}

void validate_names(std::string_view family, std::string_view postscript) {
    if (family.empty())
        throw std::invalid_argument("family name must not be empty");
    if (family.size() > max_family_bytes)
        throw std::length_error("family name exceeds 120 UTF-8 bytes");
    for (std::size_t at = 0; at < family.size();) {
        const auto [c, error] = decode_utf8(family, at);
        if (error)
            throw std::invalid_argument(error);
        if (c < 0x20 || (c >= 0x7F && c <= 0x9F))
            throw std::invalid_argument("family name contains control character");
    }
    if (postscript.empty())
        throw std::invalid_argument("PostScript name must not be empty");
    if (postscript.size() > max_postscript_bytes)
        throw std::length_error("PostScript name exceeds 63 bytes");
    if (!std::all_of(postscript.begin(), postscript.end(), [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        }))
        throw std::invalid_argument("PostScript name allows only ASCII alphanumerics and hyphen");
}

void validate_metrics(unsigned upem, int ascent, int descent) {
    if (upem < 16 || upem > 16384)
        throw std::invalid_argument("unitsPerEm must be in 16..16384");
    if (ascent <= 0 || ascent > 32767)
        throw std::invalid_argument("ascent must be in 1..32767");
    if (descent > 0 || descent < -32768)
        throw std::invalid_argument("descent must be in -32768..0");
}

// Checks every count before the outlines are encoded.
void validate_letters(std::span<const GridLetter> letters) {
    if (letters.size() > max_letters)
        throw std::length_error("glyph count exceeds 4096");
    std::size_t font_points = 0;
    for (std::size_t i = 0; i < letters.size(); ++i) {
        const auto &letter = letters[i];
        if (!is_mappable(letter.scalar))
            throw std::invalid_argument("invalid Unicode scalar");
        if (i > 0 && letter.scalar <= letters[i - 1].scalar)
            throw std::invalid_argument("scalars must be strictly sorted and unique");
        if (letter.advance > 0xFFFF)
            throw std::invalid_argument("advance width exceeds uint16 range");
        if (letter.contours.size() > max_glyph_contours)
            throw std::length_error("glyph exceeds 32767 contours");
        std::size_t glyph_points = 0;
        for (const auto &contour : letter.contours) {
            if (contour.empty())
                throw std::invalid_argument("contour must not be empty");
            if (contour.size() > max_glyph_points - glyph_points)
                throw std::length_error("glyph exceeds 32767 points");
            glyph_points += contour.size();
            if (contour.size() > max_font_points - font_points)
                throw std::length_error("font exceeds 262144 total points");
            font_points += contour.size();
        }
    }
}

struct Glyph {
    std::uint16_t advance = 0;
    std::uint16_t contours = 0, points = 0;
    std::array<std::int16_t, 4> box{}; // xMin, yMin, xMax, yMax
    Bytes description;

    bool empty() const { return contours == 0; }
    std::int16_t left_bearing() const { return box[0]; }
};

using GlyfContour = std::vector<GlyfPoint>;

Glyph encode(unsigned advance, std::span<const GlyfContour> contours) {
    Glyph glyph;
    glyph.advance = static_cast<std::uint16_t>(advance);
    if (contours.empty())
        return glyph;
    SimpleGlyph simple;
    std::int32_t x_min = 32767, y_min = 32767, x_max = -32768, y_max = -32768;
    for (const auto &contour : contours) {
        for (const auto &p : contour) {
            x_min = std::min(x_min, p.x);
            y_min = std::min(y_min, p.y);
            x_max = std::max(x_max, p.x);
            y_max = std::max(y_max, p.y);
            simple.points.push_back(p);
        }
        simple.ends.push_back(static_cast<std::uint16_t>(simple.points.size() - 1));
    }
    const auto narrow = [](std::int32_t v) { return static_cast<std::int16_t>(v); };
    glyph.contours = static_cast<std::uint16_t>(simple.ends.size());
    glyph.points = static_cast<std::uint16_t>(simple.points.size());
    glyph.box = simple.box = {narrow(x_min), narrow(y_min), narrow(x_max), narrow(y_max)};
    if (!append_simple_glyph(glyph.description, simple, 3))
        throw std::invalid_argument("glyf coordinate delta overflows int16");
    glyph.description.resize(sfnt_padded(glyph.description.size()));
    return glyph;
}

std::int32_t grid_coordinate(const Rational &r) {
    if (denominator(r) != 1)
        throw std::invalid_argument("glyph coordinate must be integral");
    if (r < -32768 || r > 32767)
        throw std::invalid_argument("glyph coordinate out of int16 range");
    return r.convert_to<std::int32_t>();
}

Glyph encode(const GridLetter &letter) {
    std::vector<GlyfContour> contours;
    contours.reserve(letter.contours.size());
    for (const auto &source : letter.contours) {
        auto &contour = contours.emplace_back();
        contour.reserve(source.size());
        for (const auto &p : source)
            contour.push_back({grid_coordinate(p.point.x), grid_coordinate(p.point.y), p.on_curve});
    }
    return encode(letter.advance, contours);
}

// A box three fifths of an em wide with side bearings of a tenth of its width.
Glyph missing_glyph(unsigned upem, int ascent) {
    const int advance = std::max(1, static_cast<int>((upem * 3 + 2) / 5));
    const int left = std::max(1, advance / 10), right = advance - left;
    const int top = std::min(ascent, std::max(1, static_cast<int>((upem * 7 + 5) / 10)));
    const GlyfContour box{{left, 0, true}, {left, top, true}, {right, top, true}, {right, 0, true}};
    return encode(static_cast<unsigned>(advance), {&box, 1});
}

// Values that several tables derive from all glyphs.
struct FontExtent {
    std::int16_t x_min = 32767, y_min = 32767, x_max = -32768, y_max = -32768;
    std::uint16_t max_advance = 0, max_points = 0, max_contours = 0;
    std::int64_t min_left_bearing = std::numeric_limits<std::int64_t>::max();
    std::int64_t min_right_bearing = std::numeric_limits<std::int64_t>::max();
    std::int64_t max_extent = std::numeric_limits<std::int64_t>::min();
    std::uint64_t average_advance = 0; // of the glyphs with an advance, rounded
    bool monospaced = true;
};

FontExtent measure(std::span<const Glyph> glyphs) {
    FontExtent e;
    std::uint64_t sum = 0, wide = 0;
    for (const auto &g : glyphs) {
        e.max_advance = std::max(e.max_advance, g.advance);
        e.monospaced = e.monospaced && g.advance == glyphs.front().advance;
        sum += g.advance;
        wide += g.advance > 0;
        if (g.empty())
            continue;
        const auto [x_min, y_min, x_max, y_max] = g.box;
        e.x_min = std::min(e.x_min, x_min);
        e.y_min = std::min(e.y_min, y_min);
        e.x_max = std::max(e.x_max, x_max);
        e.y_max = std::max(e.y_max, y_max);
        e.max_points = std::max(e.max_points, g.points);
        e.max_contours = std::max(e.max_contours, g.contours);
        // The left bearing is xMin, so the extent of a glyph is its xMax.
        e.min_left_bearing = std::min<std::int64_t>(e.min_left_bearing, x_min);
        e.min_right_bearing = std::min<std::int64_t>(e.min_right_bearing, g.advance - x_max);
        e.max_extent = std::max<std::int64_t>(e.max_extent, x_max);
    }
    if (wide)
        e.average_advance = (sum + wide / 2) / wide;
    if (e.average_advance > 32767)
        throw std::invalid_argument("OS/2 xAvgCharWidth overflows int16");
    return e;
}

Bytes head_table(unsigned upem, const FontExtent &extent) {
    TableWriter t;
    t.u16(1); // majorVersion
    t.u16(0); // minorVersion
    t.u32(0x00010000); // fontRevision 1.0
    t.u32(0); // checkSumAdjustment, set once the file is complete
    t.u32(head_magic);
    t.u16(0x000B); // baseline at y=0, left sidebearing at x=0, integer ppem
    t.u16(upem);
    t.i64(fixed_timestamp); // created
    t.i64(fixed_timestamp); // modified
    t.i16(extent.x_min);
    t.i16(extent.y_min);
    t.i16(extent.x_max);
    t.i16(extent.y_max);
    t.u16(0); // macStyle, regular upright
    t.u16(8); // lowestRecPPEM
    t.i16(2); // fontDirectionHint
    t.i16(1); // indexToLocFormat, long offsets
    t.i16(0); // glyphDataFormat
    return t.take();
}

Bytes hhea_table(int ascent, int descent, const FontExtent &extent, std::size_t glyphs) {
    TableWriter t;
    t.u16(1); // majorVersion
    t.u16(0); // minorVersion
    t.i16(ascent);
    t.i16(descent);
    t.i16(0); // lineGap
    t.u16(extent.max_advance);
    t.i16(extent.min_left_bearing);
    t.i16(extent.min_right_bearing);
    t.i16(extent.max_extent);
    t.i16(1); // caretSlopeRise, upright
    t.i16(0); // caretSlopeRun
    t.i16(0); // caretOffset
    for (int reserved = 0; reserved < 4; ++reserved)
        t.i16(0);
    t.i16(0); // metricDataFormat
    t.u16(glyphs); // numberOfHMetrics
    return t.take();
}

Bytes maxp_table(const FontExtent &extent, std::size_t glyphs) {
    TableWriter t;
    t.u32(0x00010000); // version 1.0
    t.u16(glyphs);
    t.u16(extent.max_points);
    t.u16(extent.max_contours);
    t.u16(0); // maxCompositePoints
    t.u16(0); // maxCompositeContours
    t.u16(1); // maxZones
    t.u16(0); // maxTwilightPoints
    t.u16(0); // maxStorage
    t.u16(0); // maxFunctionDefs
    t.u16(0); // maxInstructionDefs
    t.u16(0); // maxStackElements
    t.u16(0); // maxSizeOfInstructions
    t.u16(0); // maxComponentElements
    t.u16(0); // maxComponentDepth
    return t.take();
}

Bytes post_table(unsigned upem, bool monospaced) {
    TableWriter t;
    t.u32(0x00030000); // version 3.0, no glyph names
    t.i32(0); // italicAngle
    t.i16(-std::max(1, static_cast<int>(upem / 10))); // underlinePosition
    t.i16(std::max(1, static_cast<int>(upem / 20))); // underlineThickness
    t.u32(monospaced); // isFixedPitch
    t.u32(0); // minMemType42
    t.u32(0); // maxMemType42
    t.u32(0); // minMemType1
    t.u32(0); // maxMemType1
    return t.take();
}

// The height of the letter when the font has it, or a usual share of the em.
int letter_height(std::span<const GridLetter> letters, std::span<const Glyph> glyphs, char letter, unsigned usual,
                  int ascent) {
    for (std::size_t i = 0; i < letters.size(); ++i)
        if (letters[i].scalar == static_cast<unsigned char>(letter) && glyphs[i + 1].box[3] > 0)
            return glyphs[i + 1].box[3];
    return std::clamp(static_cast<int>(usual), 1, ascent);
}

Bytes os2_table(unsigned upem, int ascent, int descent, const FontExtent &extent, std::span<const GridLetter> letters,
                std::span<const Glyph> glyphs, bool kerned) {
    UnicodeRanges ranges{};
    for (const auto &letter : letters)
        mark_unicode_range(ranges, letter.scalar);
    const auto share = [&](unsigned percent) { return static_cast<int>((upem * percent + 50) / 100); };
    const auto character = [](std::uint32_t scalar) { return std::min<std::uint32_t>(scalar, 0xFFFF); };

    TableWriter t;
    t.u16(4); // version
    t.i16(static_cast<std::int64_t>(extent.average_advance)); // xAvgCharWidth
    t.u16(400); // usWeightClass, regular
    t.u16(5); // usWidthClass, medium
    t.u16(0); // fsType, installable
    t.i16(std::max(1, share(65))); // ySubscriptXSize
    t.i16(std::max(1, share(60))); // ySubscriptYSize
    t.i16(0); // ySubscriptXOffset
    t.i16((upem * 75 + 500) / 1000); // ySubscriptYOffset
    t.i16(std::max(1, share(65))); // ySuperscriptXSize
    t.i16(std::max(1, share(60))); // ySuperscriptYSize
    t.i16(0); // ySuperscriptXOffset
    t.i16(share(35)); // ySuperscriptYOffset
    t.i16(std::max(1, share(5))); // yStrikeoutSize
    t.i16((ascent * 3 + 5) / 10); // yStrikeoutPosition
    t.i16(0); // sFamilyClass
    for (int panose = 0; panose < 10; ++panose)
        t.u8(0);
    for (const auto word : ranges)
        t.u32(word);
    t.tag("NONE"); // achVendID
    t.u16(0x00C0); // fsSelection, REGULAR and USE_TYPO_METRICS
    t.u16(letters.empty() ? 0 : character(letters.front().scalar)); // usFirstCharIndex
    t.u16(letters.empty() ? 0 : character(letters.back().scalar)); // usLastCharIndex
    t.i16(ascent); // sTypoAscender
    t.i16(descent); // sTypoDescender
    t.i16(0); // sTypoLineGap
    t.u16(static_cast<unsigned>(std::max<int>(ascent, extent.y_max))); // usWinAscent
    t.u16(static_cast<unsigned>(std::max<int>(-descent, -extent.y_min))); // usWinDescent
    t.u32(0); // ulCodePageRange1: a few mapped characters do not cover a code page
    t.u32(0); // ulCodePageRange2
    t.i16(letter_height(letters, glyphs, 'x', (upem + 1) / 2, ascent)); // sxHeight
    t.i16(letter_height(letters, glyphs, 'H', (upem * 7 + 5) / 10, ascent)); // sCapHeight
    t.u16(0); // usDefaultChar, .notdef
    t.u16(0x20); // usBreakChar, space
    t.u16(kerned ? 2 : 0); // usMaxContext
    return t.take();
}

// Characters mapped to consecutive glyphs.
struct CharacterRun {
    std::uint32_t first, last, glyph;
};

void extend(std::vector<CharacterRun> &runs, std::uint32_t scalar, std::uint32_t glyph) {
    if (!runs.empty() && runs.back().last + 1 == scalar)
        runs.back().last = scalar;
    else
        runs.push_back({scalar, scalar, glyph});
}

Bytes cmap_format4(std::vector<CharacterRun> runs) {
    runs.push_back({0xFFFF, 0xFFFF, 0}); // the required last segment
    const auto count = static_cast<std::uint32_t>(runs.size());
    const std::uint32_t power = std::bit_floor(count);
    TableWriter t;
    t.u16(4); // format
    t.u16(16 + 8 * count); // length
    t.u16(0); // language
    t.u16(2 * count); // segCountX2
    t.u16(2 * power); // searchRange
    t.u16(static_cast<unsigned>(std::bit_width(power) - 1)); // entrySelector
    t.u16(2 * (count - power)); // rangeShift
    for (const auto &run : runs)
        t.u16(run.last);
    t.u16(0); // reservedPad
    for (const auto &run : runs)
        t.u16(run.first);
    for (const auto &run : runs)
        t.u16((run.glyph - run.first) & 0xFFFF); // idDelta
    for (std::uint32_t i = 0; i < count; ++i)
        t.u16(0); // idRangeOffset
    return t.take();
}

Bytes cmap_format12(std::span<const CharacterRun> runs) {
    TableWriter t;
    t.u16(12); // format
    t.u16(0); // reserved
    t.u32(16 + 12 * runs.size()); // length
    t.u32(0); // language
    t.u32(runs.size());
    for (const auto &run : runs) {
        t.u32(run.first);
        t.u32(run.last);
        t.u32(run.glyph);
    }
    return t.take();
}

Bytes cmap_table(std::span<const GridLetter> letters) {
    std::vector<CharacterRun> plane0, all;
    for (std::size_t i = 0; i < letters.size(); ++i) {
        const auto scalar = letters[i].scalar, glyph = static_cast<std::uint32_t>(i + 1);
        if (scalar <= 0xFFFF)
            extend(plane0, scalar, glyph);
        extend(all, scalar, glyph);
    }
    const auto format4 = cmap_format4(std::move(plane0));

    // Platform and encoding of each record in order, and whether it uses format 12.
    struct Record {
        unsigned platform, encoding;
        bool full;
    };
    std::vector<Record> records{{0, 3, false}, {0, 4, true}, {3, 1, false}, {3, 10, true}};
    if (all.empty())
        std::erase_if(records, [](const Record &r) { return r.full; });
    const std::size_t start = 4 + 8 * records.size();

    TableWriter t;
    t.u16(0); // version
    t.u16(records.size());
    for (const auto &record : records) {
        t.u16(record.platform);
        t.u16(record.encoding);
        t.u32(record.full ? start + format4.size() : start);
    }
    t.bytes(format4);
    if (!all.empty())
        t.bytes(cmap_format12(all));
    return t.take();
}

Bytes name_table(std::string_view family, std::string_view postscript) {
    const std::array<Bytes, 6> names{
        utf16be(family), // 1 family
        utf16be("Regular"), // 2 subfamily
        utf16be("1.000;NONE;" + std::string(postscript)), // 3 unique identifier
        utf16be(family), // 4 full name
        utf16be("Version 1.000"), // 5 version
        utf16be(postscript), // 6 PostScript name
    };
    TableWriter t;
    t.u16(0); // version
    t.u16(names.size());
    t.u16(6 + 12 * names.size()); // storageOffset
    std::size_t offset = 0;
    for (std::size_t i = 0; i < names.size(); ++i) {
        t.u16(3); // Windows
        t.u16(1); // Unicode BMP
        t.u16(0x0409); // English, United States
        t.u16(i + 1); // nameID
        t.u16(names[i].size());
        t.u16(offset);
        offset += names[i].size();
    }
    for (const auto &name : names)
        t.bytes(name);
    return t.take();
}

struct Table {
    std::string_view tag;
    Bytes data;
};

// Lays out the tables, which are in tag order, behind their directory.
Bytes assemble(std::span<const Table> tables) {
    const std::size_t header = sfnt_header_size + sfnt_record_size * tables.size();
    std::size_t size = header;
    for (const auto &table : tables) {
        if (sfnt_padded(table.data.size()) > 0xFFFFFFFF - size)
            throw std::length_error("SFNT file exceeds 32-bit offset limit");
        size += sfnt_padded(table.data.size());
    }
    Bytes file(size);
    store_sfnt_header(file, 0, truetype_version, static_cast<unsigned>(tables.size()));
    std::size_t record = sfnt_header_size, offset = header, head = 0;
    for (const auto &[tag, data] : tables) {
        if (tag == "head")
            head = offset;
        std::copy(data.begin(), data.end(), file.begin() + static_cast<std::ptrdiff_t>(offset));
        const std::array<std::uint8_t, 4> name{std::uint8_t(tag[0]), std::uint8_t(tag[1]), std::uint8_t(tag[2]),
                                               std::uint8_t(tag[3])};
        store_sfnt_record(file, record,
                          {load_u32(name, 0), sfnt_checksum(data), static_cast<std::uint32_t>(offset),
                           static_cast<std::uint32_t>(data.size())});
        record += sfnt_record_size;
        offset += sfnt_padded(data.size());
    }
    store_u32(file, head + 8, sfnt_checksum_target - sfnt_checksum(file));
    return file;
}

} // namespace

Bytes write_truetype(const std::string &family, const std::string &postscript, unsigned upem, int ascent, int descent,
                     std::span<const GridLetter> letters, std::span<const KerningPair> pairs) {
    validate_names(family, postscript);
    validate_metrics(upem, ascent, descent);
    validate_letters(letters);

    std::vector<Glyph> glyphs;
    glyphs.reserve(letters.size() + 1);
    glyphs.push_back(missing_glyph(upem, ascent));
    for (const auto &letter : letters)
        glyphs.push_back(encode(letter));
    const auto extent = measure(glyphs);

    TableWriter glyf, loca, hmtx;
    for (const auto &glyph : glyphs) {
        loca.u32(glyf.size());
        glyf.bytes(glyph.description);
        hmtx.u16(glyph.advance);
        hmtx.i16(glyph.left_bearing());
    }
    loca.u32(glyf.size());

    std::vector<Table> tables;
    if (!pairs.empty())
        tables.push_back({"GPOS", pair_positioning(letters, pairs)});
    tables.push_back({"OS/2", os2_table(upem, ascent, descent, extent, letters, glyphs, !pairs.empty())});
    tables.push_back({"cmap", cmap_table(letters)});
    tables.push_back({"glyf", glyf.take()});
    tables.push_back({"head", head_table(upem, extent)});
    tables.push_back({"hhea", hhea_table(ascent, descent, extent, glyphs.size())});
    tables.push_back({"hmtx", hmtx.take()});
    tables.push_back({"loca", loca.take()});
    tables.push_back({"maxp", maxp_table(extent, glyphs.size())});
    tables.push_back({"name", name_table(family, postscript)});
    tables.push_back({"post", post_table(upem, extent.monospaced)});
    return assemble(tables);
}

} // namespace glyphometry::detail
