#include <glyphometry/design.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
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

constexpr std::uint16_t kZipVersionNeeded = 20;
constexpr std::uint16_t kZipVersionMadeBy = (3u << 8) | 20u; // UNIX, 2.0
constexpr std::uint16_t kZipFlagUtf8 = 0x0800u;
constexpr std::uint16_t kZipMethodStore = 0;
constexpr std::uint16_t kZipFixedDosTime = 0x0000u; // 00:00:00
constexpr std::uint16_t kZipFixedDosDate = 0x0021u; // 1980-01-01
constexpr std::uint32_t kZipExternalAttrFile = 0100644u << 16;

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

struct ZipEntry {
    std::string path;
    std::string data;
};

void check_stop(const std::stop_token &stop) {
    if (stop.stop_requested()) {
        throw std::runtime_error("UFO export cancelled");
    }
}

bool is_valid_scalar(std::uint32_t scalar) {
    if (scalar < 0x20u || scalar > 0x10FFFFu) {
        return false;
    }
    if (scalar >= 0xD800u && scalar <= 0xDFFFu) {
        return false;
    }
    if (scalar == 0xFFFFu) {
        return false;
    }
    return true;
}

bool is_ascii_alnum(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

void validate_family(std::string_view family) {
    if (family.empty() || family.size() > kMaxFamilyBytes) {
        throw std::invalid_argument("invalid family name length");
    }
    bool has_non_space = false;
    std::size_t i = 0;
    while (i < family.size()) {
        const auto b0 = static_cast<unsigned char>(family[i]);
        std::uint32_t cp = 0;
        std::size_t len = 0;
        if (b0 < 0x80u) {
            cp = b0;
            len = 1;
        } else if ((b0 & 0xE0u) == 0xC0u) {
            if (b0 < 0xC2u || i + 1 >= family.size()) {
                throw std::invalid_argument("invalid UTF-8 in family name");
            }
            const auto b1 = static_cast<unsigned char>(family[i + 1]);
            if ((b1 & 0xC0u) != 0x80u) {
                throw std::invalid_argument("invalid UTF-8 in family name");
            }
            cp = (static_cast<std::uint32_t>(b0 & 0x1Fu) << 6) | static_cast<std::uint32_t>(b1 & 0x3Fu);
            len = 2;
        } else if ((b0 & 0xF0u) == 0xE0u) {
            if (i + 2 >= family.size()) {
                throw std::invalid_argument("invalid UTF-8 in family name");
            }
            const auto b1 = static_cast<unsigned char>(family[i + 1]);
            const auto b2 = static_cast<unsigned char>(family[i + 2]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) {
                throw std::invalid_argument("invalid UTF-8 in family name");
            }
            if ((b0 == 0xE0u && b1 < 0xA0u) || (b0 == 0xEDu && b1 >= 0xA0u)) {
                throw std::invalid_argument("invalid UTF-8 in family name");
            }
            cp = (static_cast<std::uint32_t>(b0 & 0x0Fu) << 12) |
                 (static_cast<std::uint32_t>(b1 & 0x3Fu) << 6) |
                 static_cast<std::uint32_t>(b2 & 0x3Fu);
            len = 3;
        } else if ((b0 & 0xF8u) == 0xF0u) {
            if (b0 > 0xF4u || i + 3 >= family.size()) {
                throw std::invalid_argument("invalid UTF-8 in family name");
            }
            const auto b1 = static_cast<unsigned char>(family[i + 1]);
            const auto b2 = static_cast<unsigned char>(family[i + 2]);
            const auto b3 = static_cast<unsigned char>(family[i + 3]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) {
                throw std::invalid_argument("invalid UTF-8 in family name");
            }
            if ((b0 == 0xF0u && b1 < 0x90u) || (b0 == 0xF4u && b1 >= 0x90u)) {
                throw std::invalid_argument("invalid UTF-8 in family name");
            }
            cp = (static_cast<std::uint32_t>(b0 & 0x07u) << 18) |
                 (static_cast<std::uint32_t>(b1 & 0x3Fu) << 12) |
                 (static_cast<std::uint32_t>(b2 & 0x3Fu) << 6) |
                 static_cast<std::uint32_t>(b3 & 0x3Fu);
            len = 4;
        } else {
            throw std::invalid_argument("invalid UTF-8 in family name");
        }

        if (cp < 0x20u || cp == 0x7Fu || (cp >= 0x80u && cp <= 0x9Fu) ||
            cp == 0xFFFEu || cp == 0xFFFFu) {
            throw std::invalid_argument("invalid control or noncharacter codepoint in family name");
        }
        if (cp != 0x20u) {
            has_non_space = true;
        }
        i += len;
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

constexpr std::array<std::uint32_t, 256> make_crc32_table() {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256u; ++i) {
        std::uint32_t c = i;
        for (int bit = 0; bit < 8; ++bit) {
            if ((c & 1u) != 0u) {
                c = 0xEDB88320u ^ (c >> 1);
            } else {
                c >>= 1;
            }
        }
        table[i] = c;
    }
    return table;
}

std::uint32_t compute_crc32(std::string_view data) {
    static constexpr std::array<std::uint32_t, 256> kTable = make_crc32_table();
    std::uint32_t crc = 0xFFFFFFFFu;
    for (char ch : data) {
        const auto byte = static_cast<unsigned char>(ch);
        crc = kTable[(crc ^ byte) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

void append_le16(std::vector<std::uint8_t> &buf, std::uint16_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
}

void append_le32(std::vector<std::uint8_t> &buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

void append_bytes(std::vector<std::uint8_t> &buf, std::string_view s) {
    for (char ch : s) {
        buf.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
}

std::vector<std::uint8_t> build_stored_zip(const std::vector<ZipEntry> &entries, const std::stop_token &stop) {
    if (entries.size() > std::numeric_limits<std::uint16_t>::max()) {
        throw std::runtime_error("ZIP32 entry count limit exceeded");
    }

    struct CentralRecord {
        std::uint32_t crc{};
        std::uint32_t size{};
        std::uint32_t offset{};
        std::uint16_t name_len{};
    };

    std::vector<CentralRecord> records;
    records.reserve(entries.size());
    std::vector<std::uint8_t> out;

    for (const auto &entry : entries) {
        check_stop(stop);
        if (entry.path.size() > std::numeric_limits<std::uint16_t>::max() ||
            entry.data.size() > std::numeric_limits<std::uint32_t>::max() ||
            out.size() > std::numeric_limits<std::uint32_t>::max()) {
            throw std::runtime_error("ZIP32 size limit exceeded");
        }

        const auto offset = static_cast<std::uint32_t>(out.size());
        const auto name_len = static_cast<std::uint16_t>(entry.path.size());
        const auto data_size = static_cast<std::uint32_t>(entry.data.size());
        const std::uint32_t crc = compute_crc32(entry.data);

        // Local file header
        append_le32(out, 0x04034B50u);
        append_le16(out, kZipVersionNeeded);
        append_le16(out, kZipFlagUtf8);
        append_le16(out, kZipMethodStore);
        append_le16(out, kZipFixedDosTime);
        append_le16(out, kZipFixedDosDate);
        append_le32(out, crc);
        append_le32(out, data_size);
        append_le32(out, data_size);
        append_le16(out, name_len);
        append_le16(out, 0u); // extra field length
        append_bytes(out, entry.path);
        append_bytes(out, entry.data);

        records.push_back(CentralRecord{crc, data_size, offset, name_len});
    }

    if (out.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("ZIP32 central directory offset overflow");
    }
    const auto cd_offset = static_cast<std::uint32_t>(out.size());

    for (std::size_t i = 0; i < entries.size(); ++i) {
        check_stop(stop);
        const auto &rec = records[i];
        // Central directory file header
        append_le32(out, 0x02014B50u);
        append_le16(out, kZipVersionMadeBy);
        append_le16(out, kZipVersionNeeded);
        append_le16(out, kZipFlagUtf8);
        append_le16(out, kZipMethodStore);
        append_le16(out, kZipFixedDosTime);
        append_le16(out, kZipFixedDosDate);
        append_le32(out, rec.crc);
        append_le32(out, rec.size);
        append_le32(out, rec.size);
        append_le16(out, rec.name_len);
        append_le16(out, 0u); // extra field length
        append_le16(out, 0u); // file comment length
        append_le16(out, 0u); // disk number start
        append_le16(out, 0u); // internal file attributes
        append_le32(out, kZipExternalAttrFile);
        append_le32(out, rec.offset);
        append_bytes(out, entries[i].path);
    }

    const std::size_t cd_size_wide = out.size() - cd_offset;
    if (cd_size_wide > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("ZIP32 central directory size overflow");
    }
    const auto cd_size = static_cast<std::uint32_t>(cd_size_wide);
    const auto count = static_cast<std::uint16_t>(entries.size());

    // End of central directory record
    append_le32(out, 0x06054B50u);
    append_le16(out, 0u); // disk number
    append_le16(out, 0u); // central directory start disk
    append_le16(out, count);
    append_le16(out, count);
    append_le32(out, cd_size);
    append_le32(out, cd_offset);
    append_le16(out, 0u); // comment length

    return out;
}

struct Source {
    std::map<std::uint32_t, ValidatedGlyph> glyphs;
    std::map<std::string, std::map<std::string, int>> kerning;
};

Source prepare_source(const FontDesign &design, std::stop_token stop) {
    check_stop(stop);

    // 1. Validate font options
    validate_family(design.options.family);
    validate_postscript_name(design.options.postscript_name);
    if (design.options.units_per_em < kMinUpem || design.options.units_per_em > kMaxUpem) {
        throw std::invalid_argument("units_per_em out of range 16..16384");
    }
    if (design.options.ascent <= 0 ||
        design.options.ascent > std::numeric_limits<std::int16_t>::max()) {
        throw std::invalid_argument("ascent must be a positive int16");
    }
    if (design.options.descent > 0 ||
        design.options.descent < std::numeric_limits<std::int16_t>::min()) {
        throw std::invalid_argument("descent must be a nonpositive int16");
    }

    // 2. Validate letters & outlines
    if (design.letters.size() > kMaxGlyphs) {
        throw std::invalid_argument("glyph count must be in 1..4096");
    }

    std::map<std::uint32_t, ValidatedGlyph> glyphs;
    std::size_t total_segments = 0;

    for (const auto &letter : design.letters) {
        check_stop(stop);
        if (!is_valid_scalar(letter.scalar)) {
            throw std::invalid_argument("invalid Unicode scalar");
        }
        if (letter.advance > std::numeric_limits<std::uint16_t>::max()) {
            throw std::invalid_argument("glyph advance exceeds uint16");
        }
        if (letter.outline.frame != kExpectedFrame) {
            throw std::invalid_argument("unsupported outline coordinate frame");
        }
        if (!letter.outline.contours.empty() &&
            letter.outline.units_per_em != design.options.units_per_em) {
            throw std::invalid_argument("outline units_per_em mismatch");
        }

        ValidatedGlyph vglyph;
        vglyph.scalar = letter.scalar;
        vglyph.advance = letter.advance;
        vglyph.name = glyph_name_for_scalar(letter.scalar);
        vglyph.filename = glyph_filename_for_scalar(letter.scalar);
        vglyph.contours.reserve(letter.outline.contours.size());

        for (const auto &contour : letter.outline.contours) {
            check_stop(stop);
            if (contour.empty()) {
                throw std::invalid_argument("empty contour");
            }
            if (contour.size() > kMaxTotalSegments - total_segments) {
                throw std::invalid_argument("total segment count exceeds 32768");
            }
            total_segments += contour.size();

            std::vector<ValidatedSegment> vcontour;
            vcontour.reserve(contour.size());
            for (const auto &seg : contour) {
                if (seg.size() < 2 || seg.size() > 4) {
                    throw std::invalid_argument("segment must have 2, 3, or 4 points");
                }
                ValidatedSegment vseg{};
                vseg.count = static_cast<std::uint8_t>(seg.size());
                for (std::size_t k = 0; k < seg.size(); ++k) {
                    vseg.pts[k] = ScaledPoint{
                        validate_and_scale_coord(seg[k].x),
                        validate_and_scale_coord(seg[k].y),
                    };
                }
                vcontour.push_back(vseg);
            }

            for (std::size_t i = 0; i < vcontour.size(); ++i) {
                const auto &cur = vcontour[i];
                const auto &next = vcontour[(i + 1) % vcontour.size()];
                if (cur.pts[cur.count - 1] != next.pts[0]) {
                    throw std::invalid_argument("contour is not closed");
                }
            }

            if (vcontour.size() == 1) {
                const auto &seg = vcontour[0];
                if (seg.count == 2) {
                    throw std::invalid_argument("degenerate single-line contour");
                }
                bool all_equal = true;
                for (std::size_t k = 1; k < seg.count; ++k) {
                    if (seg.pts[k] != seg.pts[0]) {
                        all_equal = false;
                        break;
                    }
                }
                if (all_equal) {
                    throw std::invalid_argument("degenerate single-point contour");
                }
            }

            vglyph.contours.push_back(std::move(vcontour));
        }

        if (!glyphs.emplace(letter.scalar, std::move(vglyph)).second) {
            throw std::invalid_argument("duplicate glyph scalar");
        }
    }

    // 3. Validate anchors
    if (design.anchors.size() > kMaxAnchors) {
        throw std::invalid_argument("anchor count exceeds 4096");
    }
    for (const auto &anchor : design.anchors) {
        check_stop(stop);
        auto it = glyphs.find(anchor.scalar);
        if (it == glyphs.end()) {
            throw std::invalid_argument("anchor references unknown glyph");
        }
        validate_anchor_name(anchor.name);
        const ScaledPoint pos{
            validate_and_scale_coord(anchor.position.x),
            validate_and_scale_coord(anchor.position.y),
        };
        if (!it->second.anchors.emplace(anchor.name, pos).second) {
            throw std::invalid_argument("duplicate anchor name on glyph");
        }
    }

    // 4. Validate kerning pairs
    if (design.kerning.size() > kMaxKerningPairs) {
        throw std::invalid_argument("kerning pair count exceeds 4096");
    }
    std::map<std::string, std::map<std::string, int>> kerning_map;
    for (const auto &pair : design.kerning) {
        check_stop(stop);
        const auto lit = glyphs.find(pair.left);
        const auto rit = glyphs.find(pair.right);
        if (lit == glyphs.end() || rit == glyphs.end()) {
            throw std::invalid_argument("kerning pair references unknown glyph");
        }
        if (pair.adjustment < std::numeric_limits<std::int16_t>::min() ||
            pair.adjustment > std::numeric_limits<std::int16_t>::max()) {
            throw std::invalid_argument("kerning adjustment out of int16 range");
        }
        if (!kerning_map[lit->second.name].emplace(rit->second.name, pair.adjustment).second) {
            throw std::invalid_argument("duplicate kerning pair");
        }
    }

    return {std::move(glyphs), std::move(kerning_map)};
}
} // namespace

void validate_source(const FontDesign &design, std::stop_token stop) {
    (void)prepare_source(design, stop);
}

std::vector<std::uint8_t> write_ufo(const FontDesign &design, std::stop_token stop) {
    auto [glyphs, kerning_map] = prepare_source(design, stop);
    if (glyphs.empty())
        throw std::invalid_argument("Cannot export a UFO without glyphs");
    std::vector<ZipEntry> entries;
    entries.reserve(glyphs.size() + (kerning_map.empty() ? 5u : 6u));

    entries.push_back(ZipEntry{"source.ufo/metainfo.plist", build_metainfo_plist()});
    entries.push_back(ZipEntry{"source.ufo/layercontents.plist", build_layercontents_plist()});
    entries.push_back(ZipEntry{"source.ufo/fontinfo.plist", build_fontinfo_plist(design.options)});
    entries.push_back(ZipEntry{"source.ufo/lib.plist", build_lib_plist(glyphs)});

    if (!kerning_map.empty()) {
        entries.push_back(ZipEntry{"source.ufo/kerning.plist", build_kerning_plist(kerning_map)});
    }

    std::map<std::string, std::string> name_to_file;
    for (const auto &kv : glyphs) {
        check_stop(stop);
        const auto &glyph = kv.second;
        name_to_file.emplace(glyph.name, glyph.filename);
        entries.push_back(ZipEntry{"source.ufo/glyphs/" + glyph.filename, build_glif(glyph)});
    }
    entries.push_back(ZipEntry{"source.ufo/glyphs/contents.plist", build_contents_plist(name_to_file)});

    std::sort(entries.begin(), entries.end(),
              [](const ZipEntry &a, const ZipEntry &b) { return a.path < b.path; });

    return build_stored_zip(entries, stop);
}

} // namespace glyphometry
