#include <glyphometry/design.hpp>

#include "unicode.hpp"
#include "zip_writer.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace glyphometry {
namespace {

constexpr unsigned kMinUpem = 16;
constexpr unsigned kMaxUpem = 16384;
constexpr std::size_t kMaxFamilyBytes = 120;
constexpr std::size_t kMaxPostScriptBytes = 63;
constexpr std::size_t kMaxAnchorNameBytes = 48;
constexpr std::size_t kMaxGlyphs = 4096;
constexpr std::size_t kMaxTotalSegments = 32768;
constexpr std::size_t kMaxKerningPairs = 4096;
constexpr std::size_t kMaxAnchors = 4096;
constexpr int kGridScale = 64;
constexpr int kMaxCoordUnits = 32768;
constexpr int kMaxScaledCoord = kMaxCoordUnits * kGridScale;

constexpr std::string_view kExpectedFrame = "glyph-origin-x-right-y-up";
constexpr std::string_view kPlistHeader =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
    "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\">\n";

struct ScaledPoint {
    std::int64_t x{};
    std::int64_t y{};
    friend bool operator==(const ScaledPoint &, const ScaledPoint &) = default;
};

struct ValidatedSegment {
    std::uint8_t count{};
    std::array<ScaledPoint, 4> pts{};
};

struct ValidatedGlyph {
    std::uint32_t scalar{};
    unsigned advance{};
    std::string name;
    std::string filename;
    std::vector<std::vector<ValidatedSegment>> contours;
    std::map<std::string, ScaledPoint> anchors;
};

void check_stop(const std::stop_token &stop) {
    if (stop.stop_requested()) {
        throw std::runtime_error("UFO export cancelled");
    }
}

bool is_ascii_alnum(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

void validate_family(std::string_view family) {
    if (family.empty() || family.size() > kMaxFamilyBytes) {
        throw std::invalid_argument("invalid family name length");
    }
    bool has_non_space = false;
    for (std::size_t at = 0; at < family.size();) {
        const auto [c, error] = detail::decode_utf8(family, at);
        if (error) {
            throw std::invalid_argument("invalid UTF-8 in family name");
        }
        if (c < 0x20 || (c >= 0x7F && c <= 0x9F) || c == 0xFFFE || c == 0xFFFF) {
            throw std::invalid_argument("invalid control or noncharacter codepoint in family name");
        }
        has_non_space = has_non_space || c != 0x20;
    }
    if (!has_non_space) {
        throw std::invalid_argument("family name must contain non-space characters");
    }
}

void validate_postscript_name(std::string_view name) {
    if (name.empty() || name.size() > kMaxPostScriptBytes) {
        throw std::invalid_argument("invalid PostScript name length");
    }
    for (char ch : name) {
        const auto c = static_cast<unsigned char>(ch);
        if (!is_ascii_alnum(c) && c != '-') {
            throw std::invalid_argument("invalid character in PostScript name");
        }
    }
}

void validate_anchor_name(std::string_view name) {
    if (name.empty() || name.size() > kMaxAnchorNameBytes) {
        throw std::invalid_argument("invalid anchor name length");
    }
    for (char ch : name) {
        const auto c = static_cast<unsigned char>(ch);
        if (!is_ascii_alnum(c) && c != '_' && c != '.' && c != '-') {
            throw std::invalid_argument("invalid character in anchor name");
        }
    }
}

std::int64_t validate_and_scale_coord(const Rational &r) {
    const boost::multiprecision::cpp_int den = boost::multiprecision::denominator(r);
    if (den <= 0 || den > kGridScale) {
        throw std::invalid_argument("coordinate is not on the 1/64 grid");
    }
    const int d = den.convert_to<int>();
    if (kGridScale % d != 0) {
        throw std::invalid_argument("coordinate is not on the 1/64 grid");
    }
    const boost::multiprecision::cpp_int num = boost::multiprecision::numerator(r);
    const boost::multiprecision::cpp_int scaled_big = num * (kGridScale / d);
    if (scaled_big < -kMaxScaledCoord || scaled_big > kMaxScaledCoord) {
        throw std::invalid_argument("coordinate out of +/-32768 range");
    }
    return scaled_big.convert_to<std::int64_t>();
}

std::string format_scaled_coord(std::int64_t scaled) {
    if (scaled == 0) {
        return "0";
    }
    std::string out;
    std::uint64_t mag = 0;
    if (scaled < 0) {
        out.push_back('-');
        mag = static_cast<std::uint64_t>(-scaled);
    } else {
        mag = static_cast<std::uint64_t>(scaled);
    }
    const std::uint64_t whole = mag / 64u;
    const std::uint64_t rem = mag % 64u;
    out += std::to_string(whole);
    if (rem != 0) {
        out.push_back('.');
        std::uint64_t frac = rem * 15625u; // rem / 64 == (rem * 15625) / 1000000
        std::array<char, 6> digits{};
        for (std::size_t idx = 6; idx > 0; --idx) {
            digits[idx - 1] = static_cast<char>('0' + (frac % 10u));
            frac /= 10u;
        }
        std::size_t end = 6;
        while (end > 0 && digits[end - 1] == '0') {
            --end;
        }
        out.append(digits.data(), end);
    }
    return out;
}

std::string format_hex(std::uint32_t value, std::size_t min_digits, bool uppercase) {
    const char *digits = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";
    std::string rev;
    do {
        rev.push_back(digits[value & 0xFu]);
        value >>= 4;
    } while (value != 0);
    while (rev.size() < min_digits) {
        rev.push_back('0');
    }
    std::reverse(rev.begin(), rev.end());
    return rev;
}

std::string glyph_name_for_scalar(std::uint32_t scalar) {
    if (scalar <= 0xFFFFu) {
        return "uni" + format_hex(scalar, 4, true);
    }
    return "u" + format_hex(scalar, 5, true);
}

std::string glyph_filename_for_scalar(std::uint32_t scalar) {
    if (scalar <= 0xFFFFu) {
        return "uni" + format_hex(scalar, 4, false) + ".glif";
    }
    return "u" + format_hex(scalar, 5, false) + ".glif";
}

std::string xml_escape_text(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        switch (ch) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            default: out.push_back(ch); break;
        }
    }
    return out;
}

std::string xml_escape_attr(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        switch (ch) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default: out.push_back(ch); break;
        }
    }
    return out;
}

std::string_view segment_type_name(std::uint8_t count) {
    switch (count) {
        case 2: return "line";
        case 3: return "qcurve";
        case 4: return "curve";
        default: throw std::logic_error("invalid validated segment degree");
    }
}

void append_glif_point(std::string &out, const ScaledPoint &pt, std::string_view type) {
    out += "      <point x=\"";
    out += format_scaled_coord(pt.x);
    out += "\" y=\"";
    out += format_scaled_coord(pt.y);
    if (!type.empty()) {
        out += "\" type=\"";
        out += type;
    }
    out += "\"/>\n";
}

std::string build_metainfo_plist() {
    std::string out(kPlistHeader);
    out += "<dict>\n";
    out += "  <key>creator</key>\n";
    out += "  <string>org.glyphometry</string>\n";
    out += "  <key>formatVersion</key>\n";
    out += "  <integer>3</integer>\n";
    out += "</dict>\n";
    out += "</plist>\n";
    return out;
}

std::string build_layercontents_plist() {
    std::string out(kPlistHeader);
    out += "<array>\n";
    out += "  <array>\n";
    out += "    <string>public.default</string>\n";
    out += "    <string>glyphs</string>\n";
    out += "  </array>\n";
    out += "</array>\n";
    out += "</plist>\n";
    return out;
}

std::string build_fontinfo_plist(const TypefaceOptions &options) {
    std::string out(kPlistHeader);
    out += "<dict>\n";
    out += "  <key>ascender</key>\n";
    out += "  <integer>" + std::to_string(options.ascent) + "</integer>\n";
    out += "  <key>descender</key>\n";
    out += "  <integer>" + std::to_string(options.descent) + "</integer>\n";
    out += "  <key>familyName</key>\n";
    out += "  <string>" + xml_escape_text(options.family) + "</string>\n";
    out += "  <key>postscriptFontName</key>\n";
    out += "  <string>" + xml_escape_text(options.postscript_name) + "</string>\n";
    out += "  <key>styleName</key>\n";
    out += "  <string>Regular</string>\n";
    out += "  <key>unitsPerEm</key>\n";
    out += "  <integer>" + std::to_string(options.units_per_em) + "</integer>\n";
    out += "</dict>\n";
    out += "</plist>\n";
    return out;
}

std::string build_lib_plist(const std::map<std::uint32_t, ValidatedGlyph> &glyphs) {
    std::string out(kPlistHeader);
    out += "<dict>\n";
    out += "  <key>public.glyphOrder</key>\n";
    out += "  <array>\n";
    for (const auto &kv : glyphs) {
        out += "    <string>" + kv.second.name + "</string>\n";
    }
    out += "  </array>\n";
    out += "</dict>\n";
    out += "</plist>\n";
    return out;
}

std::string build_contents_plist(const std::map<std::string, std::string> &name_to_file) {
    std::string out(kPlistHeader);
    out += "<dict>\n";
    for (const auto &[name, filename] : name_to_file) {
        out += "  <key>" + name + "</key>\n";
        out += "  <string>" + filename + "</string>\n";
    }
    out += "</dict>\n";
    out += "</plist>\n";
    return out;
}

std::string build_kerning_plist(const std::map<std::string, std::map<std::string, int>> &kerning) {
    std::string out(kPlistHeader);
    out += "<dict>\n";
    for (const auto &[left, rights] : kerning) {
        out += "  <key>" + left + "</key>\n";
        out += "  <dict>\n";
        for (const auto &[right, adj] : rights) {
            out += "    <key>" + right + "</key>\n";
            out += "    <integer>" + std::to_string(adj) + "</integer>\n";
        }
        out += "  </dict>\n";
    }
    out += "</dict>\n";
    out += "</plist>\n";
    return out;
}

std::string build_glif(const ValidatedGlyph &glyph) {
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out += "<glyph name=\"" + glyph.name + "\" format=\"2\">\n";
    out += "  <advance width=\"" + std::to_string(glyph.advance) + "\"/>\n";
    out += "  <unicode hex=\"" + format_hex(glyph.scalar, 4, true) + "\"/>\n";
    for (const auto &[anchor_name, pt] : glyph.anchors) {
        out += "  <anchor x=\"";
        out += format_scaled_coord(pt.x);
        out += "\" y=\"";
        out += format_scaled_coord(pt.y);
        out += "\" name=\"";
        out += xml_escape_attr(anchor_name);
        out += "\"/>\n";
    }
    if (!glyph.contours.empty()) {
        out += "  <outline>\n";
        for (const auto &contour : glyph.contours) {
            out += "    <contour>\n";
            const auto &closing = contour.back();
            append_glif_point(out, contour.front().pts[0], segment_type_name(closing.count));
            for (std::size_t i = 0; i < contour.size(); ++i) {
                const auto &seg = contour[i];
                for (std::size_t k = 1; k + 1 < seg.count; ++k) {
                    append_glif_point(out, seg.pts[k], {});
                }
                if (i + 1 < contour.size()) {
                    append_glif_point(out, seg.pts[seg.count - 1], segment_type_name(seg.count));
                }
            }
            out += "    </contour>\n";
        }
        out += "  </outline>\n";
    }
    out += "</glyph>\n";
    return out;
}

struct Source {
    std::map<std::uint32_t, ValidatedGlyph> glyphs;
    std::map<std::string, std::map<std::string, int>> kerning;
};

void validate_options(const TypefaceOptions &options) {
    validate_family(options.family);
    validate_postscript_name(options.postscript_name);
    if (options.units_per_em < kMinUpem || options.units_per_em > kMaxUpem) {
        throw std::invalid_argument("units_per_em out of range 16..16384");
    }
    if (options.ascent <= 0 || options.ascent > std::numeric_limits<std::int16_t>::max()) {
        throw std::invalid_argument("ascent must be a positive int16");
    }
    if (options.descent > 0 || options.descent < std::numeric_limits<std::int16_t>::min()) {
        throw std::invalid_argument("descent must be a nonpositive int16");
    }
}

ScaledPoint validate_and_scale_point(const Point &p) {
    return {validate_and_scale_coord(p.x), validate_and_scale_coord(p.y)};
}

std::vector<ValidatedSegment> prepare_contour(const Contour &contour) {
    std::vector<ValidatedSegment> out;
    out.reserve(contour.size());
    for (const auto &seg : contour) {
        if (seg.size() < 2 || seg.size() > 4) {
            throw std::invalid_argument("segment must have 2, 3, or 4 points");
        }
        auto &copy = out.emplace_back();
        copy.count = static_cast<std::uint8_t>(seg.size());
        std::transform(seg.begin(), seg.end(), copy.pts.begin(), validate_and_scale_point);
    }

    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto &next = out[(i + 1) % out.size()];
        if (out[i].pts[out[i].count - 1] != next.pts[0]) {
            throw std::invalid_argument("contour is not closed");
        }
    }

    if (out.size() == 1) {
        const auto &seg = out.front();
        if (seg.count == 2) {
            throw std::invalid_argument("degenerate single-line contour");
        }
        if (std::all_of(seg.pts.begin(), seg.pts.begin() + seg.count,
                        [&](const ScaledPoint &p) { return p == seg.pts[0]; })) {
            throw std::invalid_argument("degenerate single-point contour");
        }
    }
    return out;
}

ValidatedGlyph prepare_glyph(const Letter &letter, unsigned units_per_em, std::size_t &total_segments,
                             const std::stop_token &stop) {
    if (!detail::is_mappable(letter.scalar)) {
        throw std::invalid_argument("invalid Unicode scalar");
    }
    if (letter.advance > std::numeric_limits<std::uint16_t>::max()) {
        throw std::invalid_argument("glyph advance exceeds uint16");
    }
    if (letter.outline.frame != kExpectedFrame) {
        throw std::invalid_argument("unsupported outline coordinate frame");
    }
    if (!letter.outline.contours.empty() && letter.outline.units_per_em != units_per_em) {
        throw std::invalid_argument("outline units_per_em mismatch");
    }

    ValidatedGlyph glyph;
    glyph.scalar = letter.scalar;
    glyph.advance = letter.advance;
    glyph.name = glyph_name_for_scalar(letter.scalar);
    glyph.filename = glyph_filename_for_scalar(letter.scalar);
    glyph.contours.reserve(letter.outline.contours.size());
    for (const auto &contour : letter.outline.contours) {
        check_stop(stop);
        if (contour.empty()) {
            throw std::invalid_argument("empty contour");
        }
        if (contour.size() > kMaxTotalSegments - total_segments) {
            throw std::invalid_argument("total segment count exceeds 32768");
        }
        total_segments += contour.size();
        glyph.contours.push_back(prepare_contour(contour));
    }
    return glyph;
}

void add_anchors(Source &source, std::span<const DesignAnchor> anchors, const std::stop_token &stop) {
    if (anchors.size() > kMaxAnchors) {
        throw std::invalid_argument("anchor count exceeds 4096");
    }
    for (const auto &anchor : anchors) {
        check_stop(stop);
        const auto it = source.glyphs.find(anchor.scalar);
        if (it == source.glyphs.end()) {
            throw std::invalid_argument("anchor references unknown glyph");
        }
        validate_anchor_name(anchor.name);
        if (!it->second.anchors.emplace(anchor.name, validate_and_scale_point(anchor.position)).second) {
            throw std::invalid_argument("duplicate anchor name on glyph");
        }
    }
}

void add_kerning(Source &source, std::span<const KerningPair> pairs, const std::stop_token &stop) {
    if (pairs.size() > kMaxKerningPairs) {
        throw std::invalid_argument("kerning pair count exceeds 4096");
    }
    for (const auto &pair : pairs) {
        check_stop(stop);
        const auto left = source.glyphs.find(pair.left), right = source.glyphs.find(pair.right);
        if (left == source.glyphs.end() || right == source.glyphs.end()) {
            throw std::invalid_argument("kerning pair references unknown glyph");
        }
        if (pair.adjustment < std::numeric_limits<std::int16_t>::min() ||
            pair.adjustment > std::numeric_limits<std::int16_t>::max()) {
            throw std::invalid_argument("kerning adjustment out of int16 range");
        }
        if (!source.kerning[left->second.name].emplace(right->second.name, pair.adjustment).second) {
            throw std::invalid_argument("duplicate kerning pair");
        }
    }
}

Source prepare_source(const FontDesign &design, const std::stop_token &stop) {
    check_stop(stop);
    validate_options(design.options);
    if (design.letters.size() > kMaxGlyphs) {
        throw std::invalid_argument("glyph count must be in 1..4096");
    }
    Source source;
    std::size_t total_segments = 0;
    for (const auto &letter : design.letters) {
        check_stop(stop);
        auto glyph = prepare_glyph(letter, design.options.units_per_em, total_segments, stop);
        if (!source.glyphs.emplace(letter.scalar, std::move(glyph)).second) {
            throw std::invalid_argument("duplicate glyph scalar");
        }
    }
    add_anchors(source, design.anchors, stop);
    add_kerning(source, design.kerning, stop);
    return source;
}

} // namespace

void validate_source(const FontDesign &design, std::stop_token stop) {
    (void)prepare_source(design, stop);
}

std::vector<std::uint8_t> write_ufo(const FontDesign &design, std::stop_token stop) {
    const auto [glyphs, kerning] = prepare_source(design, stop);
    if (glyphs.empty())
        throw std::invalid_argument("Cannot export a UFO without glyphs");

    // The archive lists its files in path order.
    std::map<std::string, std::string> files{
        {"metainfo.plist", build_metainfo_plist()},
        {"layercontents.plist", build_layercontents_plist()},
        {"fontinfo.plist", build_fontinfo_plist(design.options)},
        {"lib.plist", build_lib_plist(glyphs)},
    };
    if (!kerning.empty())
        files.emplace("kerning.plist", build_kerning_plist(kerning));
    std::map<std::string, std::string> contents;
    for (const auto &[scalar, glyph] : glyphs) {
        check_stop(stop);
        contents.emplace(glyph.name, glyph.filename);
        files.emplace("glyphs/" + glyph.filename, build_glif(glyph));
    }
    files.emplace("glyphs/contents.plist", build_contents_plist(contents));

    detail::ZipWriter archive;
    for (const auto &[path, data] : files) {
        check_stop(stop);
        archive.add("source.ufo/" + path, data);
    }
    return archive.finish();
}

} // namespace glyphometry
