#include <glyphometry/design.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct TestFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void require(bool condition, const std::string &message) {
    if (!condition) {
        throw TestFailure(message);
    }
}

template <typename Fn>
void expect_throws(Fn &&fn, const std::string &message) {
    bool threw = false;
    try {
        (void)fn();
    } catch (const std::exception &) {
        threw = true;
    }
    require(threw, "Expected exception: " + message);
}

std::uint16_t read_le16(const std::vector<std::uint8_t> &buf, std::size_t off) {
    require(off + 2 <= buf.size(), "ZIP read_le16 out of bounds");
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(buf[off]) |
        (static_cast<std::uint16_t>(buf[off + 1]) << 8));
}

std::uint32_t read_le32(const std::vector<std::uint8_t> &buf, std::size_t off) {
    require(off + 4 <= buf.size(), "ZIP read_le32 out of bounds");
    return static_cast<std::uint32_t>(buf[off]) |
           (static_cast<std::uint32_t>(buf[off + 1]) << 8) |
           (static_cast<std::uint32_t>(buf[off + 2]) << 16) |
           (static_cast<std::uint32_t>(buf[off + 3]) << 24);
}

std::uint32_t ref_crc32(std::string_view data) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (char ch : data) {
        crc ^= static_cast<std::uint32_t>(static_cast<unsigned char>(ch));
        for (int bit = 0; bit < 8; ++bit) {
            if ((crc & 1u) != 0u) {
                crc = (crc >> 1) ^ 0xEDB88320u;
            } else {
                crc >>= 1;
            }
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

std::map<std::string, std::string> parse_and_verify_zip(const std::vector<std::uint8_t> &zip) {
    require(zip.size() >= 22, "ZIP smaller than EOCD");
    const std::size_t eocd_off = zip.size() - 22;
    require(read_le32(zip, eocd_off) == 0x06054B50u, "bad EOCD signature");
    require(read_le16(zip, eocd_off + 4) == 0u, "EOCD disk != 0");
    require(read_le16(zip, eocd_off + 6) == 0u, "EOCD cd disk != 0");
    const std::uint16_t entries_disk = read_le16(zip, eocd_off + 8);
    const std::uint16_t entries_total = read_le16(zip, eocd_off + 10);
    require(entries_disk == entries_total, "EOCD entry counts differ");
    const std::uint32_t cd_size = read_le32(zip, eocd_off + 12);
    const std::uint32_t cd_off = read_le32(zip, eocd_off + 16);
    require(read_le16(zip, eocd_off + 20) == 0u, "EOCD comment len != 0");
    require(static_cast<std::size_t>(cd_off) + static_cast<std::size_t>(cd_size) == eocd_off,
            "central directory does not end at EOCD");

    std::map<std::string, std::string> files;
    std::size_t cd_pos = cd_off;
    std::size_t expected_local_off = 0;

    for (std::uint16_t i = 0; i < entries_total; ++i) {
        require(cd_pos + 46 <= eocd_off, "CD header truncated");
        require(read_le32(zip, cd_pos) == 0x02014B50u, "bad CD signature");
        const std::uint16_t ver_need = read_le16(zip, cd_pos + 6);
        const std::uint16_t flags = read_le16(zip, cd_pos + 8);
        const std::uint16_t method = read_le16(zip, cd_pos + 10);
        const std::uint16_t dos_time = read_le16(zip, cd_pos + 12);
        const std::uint16_t dos_date = read_le16(zip, cd_pos + 14);
        const std::uint32_t crc = read_le32(zip, cd_pos + 16);
        const std::uint32_t csize = read_le32(zip, cd_pos + 20);
        const std::uint32_t usize = read_le32(zip, cd_pos + 24);
        const std::uint16_t name_len = read_le16(zip, cd_pos + 28);
        const std::uint16_t extra_len = read_le16(zip, cd_pos + 30);
        const std::uint16_t comment_len = read_le16(zip, cd_pos + 32);
        const std::uint16_t disk_start = read_le16(zip, cd_pos + 34);
        const std::uint32_t local_off = read_le32(zip, cd_pos + 42);

        require(ver_need == 20u, "unexpected version needed");
        require((flags & 0x0800u) != 0u, "missing UTF-8 flag in CD");
        require(method == 0u, "CD compression method != stored");
        require(dos_time == 0x0000u && dos_date == 0x0021u, "CD fixed DOS timestamp mismatch");
        require(csize == usize, "CD compressed size != uncompressed size");
        require(extra_len == 0u && comment_len == 0u && disk_start == 0u, "unexpected CD extra/comment/disk");
        require(cd_pos + 46u + name_len <= eocd_off, "CD filename truncated");

        std::string name(reinterpret_cast<const char *>(zip.data() + cd_pos + 46u), name_len);
        require(name.rfind("source.ufo/", 0) == 0, "entry outside single root source.ufo/: " + name);
        cd_pos += 46u + name_len;

        // Verify matching local file header and contiguous layout
        require(local_off == expected_local_off, "non-contiguous local header offset");
        require(static_cast<std::size_t>(local_off) + 30u <= cd_off, "local header truncated");
        require(read_le32(zip, local_off) == 0x04034B50u, "bad local signature");
        require(read_le16(zip, local_off + 4) == ver_need, "local version mismatch");
        require(read_le16(zip, local_off + 6) == flags, "local flags mismatch");
        require(read_le16(zip, local_off + 8) == method, "local method mismatch");
        require(read_le16(zip, local_off + 10) == dos_time, "local DOS time mismatch");
        require(read_le16(zip, local_off + 12) == dos_date, "local DOS date mismatch");
        require(read_le32(zip, local_off + 14) == crc, "local CRC mismatch");
        require(read_le32(zip, local_off + 18) == csize, "local csize mismatch");
        require(read_le32(zip, local_off + 22) == usize, "local usize mismatch");
        require(read_le16(zip, local_off + 26) == name_len, "local name_len mismatch");
        require(read_le16(zip, local_off + 28) == 0u, "local extra_len != 0");

        const std::size_t data_off = static_cast<std::size_t>(local_off) + 30u + name_len;
        require(data_off + usize <= cd_off, "local payload truncated");
        std::string local_name(reinterpret_cast<const char *>(zip.data() + local_off + 30u), name_len);
        require(local_name == name, "local filename != CD filename");

        std::string payload(reinterpret_cast<const char *>(zip.data() + data_off), usize);
        require(ref_crc32(payload) == crc, "CRC32 mismatch for " + name);

        require(files.emplace(std::move(name), std::move(payload)).second, "duplicate ZIP entry");
        expected_local_off = data_off + usize;
    }

    require(cd_pos == eocd_off, "trailing bytes in central directory");
    require(expected_local_off == cd_off, "gap between local data and central directory");
    return files;
}

glyphometry::Contour make_square(int x0, int y0, int x1, int y1) {
    using glyphometry::Point;
    Point a{x0, y0};
    Point b{x1, y0};
    Point c{x1, y1};
    Point d{x0, y1};
    return {{a, b}, {b, c}, {c, d}, {d, a}};
}

glyphometry::FontDesign make_base_design() {
    glyphometry::FontDesign d;
    d.options.family = "Test Family";
    d.options.postscript_name = "TestFamily-Regular";
    d.options.units_per_em = 1000;
    d.options.ascent = 800;
    d.options.descent = -200;

    glyphometry::Letter a;
    a.scalar = 'A';
    a.advance = 600;
    a.outline.units_per_em = 1000;
    a.outline.contours.push_back(make_square(0, 0, 500, 700));
    d.letters.push_back(std::move(a));
    return d;
}

void test_full_ufo_and_xml() {
    using glyphometry::DesignAnchor;
    using glyphometry::FontDesign;
    using glyphometry::KerningPair;
    using glyphometry::Letter;
    using glyphometry::Point;
    using glyphometry::Rational;

    require(ref_crc32("123456789") == 0xCBF43926u, "reference CRC32 self-check failed");

    FontDesign d;
    d.options.family = "Atelier & Co <Test> \xE2\x80\x94 Caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";
    d.options.postscript_name = "AtelierCo-Regular";
    d.options.units_per_em = 1000;
    d.options.ascent = 800;
    d.options.descent = -200;

    // Space glyph (empty outline)
    Letter space;
    space.scalar = 0x20u;
    space.advance = 250;
    d.letters.push_back(space);

    // 'A' with mixed line + quad + cubic contour (closing segment is cubic), 1/64 grid coords
    Letter a;
    a.scalar = 0x0041u;
    a.advance = 600;
    a.outline.units_per_em = 1000;
    {
        Point p0{Rational(1, 64), Rational(-3, 4)};        // 0.015625, -0.75
        Point p1{Rational(1, 2), Rational(0)};             // 0.5, 0
        Point q1{Rational(100), Rational(32768)};          // 100, 32768
        Point p2{Rational(-32768), Rational(65, 64)};      // -32768, 1.015625
        Point c1{Rational(1, 8), Rational(-1, 16)};        // 0.125, -0.0625
        Point c2{Rational(1, 32), Rational(1, 4)};         // 0.03125, 0.25
        a.outline.contours.push_back({
            {p0, p1},             // line
            {p1, q1, p2},         // quad
            {p2, c1, c2, p0},     // cubic (closing)
        });
    }
    d.letters.push_back(a);

    // U+00DF (uppercase name uni00DF, lowercase filename uni00df.glif), closing segment is quad
    Letter eszett;
    eszett.scalar = 0x00DFu;
    eszett.advance = 550;
    eszett.outline.units_per_em = 1000;
    {
        Point p0{0, 0};
        Point p1{100, 0};
        Point c1{120, 50};
        Point c2{80, 100};
        Point p2{50, 100};
        Point q1{-20, 50};
        eszett.outline.contours.push_back({
            {p0, p1},
            {p1, c1, c2, p2},
            {p2, q1, p0}, // quad closing
        });
    }
    d.letters.push_back(eszett);

    // Combining mark U+0301 with single-segment cubic loop and underscore anchor
    Letter acute;
    acute.scalar = 0x0301u;
    acute.advance = 0;
    acute.outline.units_per_em = 1000;
    acute.outline.contours.push_back({
        {Point{0, 500}, Point{50, 600}, Point{-50, 600}, Point{0, 500}}
    });
    d.letters.push_back(acute);

    // Supplementary 5-hex U+1F600 and 6-hex U+10ABCD
    Letter smile;
    smile.scalar = 0x1F600u;
    smile.advance = 1000;
    smile.outline.units_per_em = 1000;
    smile.outline.contours.push_back(make_square(0, 0, 800, 800));
    d.letters.push_back(smile);

    Letter sup6;
    sup6.scalar = 0x10ABCDu;
    sup6.advance = 65535;
    sup6.outline.units_per_em = 1000;
    sup6.outline.contours.push_back(make_square(10, 10, 20, 20));
    d.letters.push_back(sup6);

    // Anchors (inserted out of order to verify sorting)
    d.anchors.push_back(DesignAnchor{0x0041u, "top", Point{Rational(300), Rational(750)}});
    d.anchors.push_back(DesignAnchor{0x0041u, "bottom_1", Point{Rational(-1, 64), Rational(0)}});
    d.anchors.push_back(DesignAnchor{0x0041u, "mark.a-b", Point{Rational(65, 64), Rational(-1, 2)}});
    d.anchors.push_back(DesignAnchor{0x0301u, "_top", Point{Rational(0), Rational(500)}});

    // Kerning pairs
    d.kerning.push_back(KerningPair{0x0041u, 0x00DFu, -32768});
    d.kerning.push_back(KerningPair{0x0041u, 0x0041u, -10});
    d.kerning.push_back(KerningPair{0x1F600u, 0x0041u, 32767});

    const auto bytes = glyphometry::write_ufo(d);
    const auto files = parse_and_verify_zip(bytes);

    // 6 plist files + 6 glif files = 12 files
    require(files.size() == 12u, "expected 12 files in UFO ZIP");
    require(files.count("source.ufo/metainfo.plist") == 1u, "missing metainfo.plist");
    require(files.count("source.ufo/layercontents.plist") == 1u, "missing layercontents.plist");
    require(files.count("source.ufo/fontinfo.plist") == 1u, "missing fontinfo.plist");
    require(files.count("source.ufo/lib.plist") == 1u, "missing lib.plist");
    require(files.count("source.ufo/kerning.plist") == 1u, "missing kerning.plist");
    require(files.count("source.ufo/glyphs/contents.plist") == 1u, "missing glyphs/contents.plist");

    // Check metainfo.plist
    const auto &metainfo = files.at("source.ufo/metainfo.plist");
    require(metainfo.find("<key>formatVersion</key>\n  <integer>3</integer>") != std::string::npos,
            "metainfo formatVersion != 3");
    require(metainfo.find("<key>creator</key>") != std::string::npos, "metainfo missing creator");

    // Check layercontents.plist
    const auto &layercontents = files.at("source.ufo/layercontents.plist");
    require(layercontents.find("<string>public.default</string>\n    <string>glyphs</string>") != std::string::npos,
            "layercontents missing public.default/glyphs");

    // Check fontinfo.plist
    const auto &fontinfo = files.at("source.ufo/fontinfo.plist");
    require(fontinfo.find("<key>familyName</key>\n  <string>Atelier &amp; Co &lt;Test&gt; "
                          "\xE2\x80\x94 Caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E</string>") != std::string::npos,
            "fontinfo familyName mismatch or XML escaping failure");
    require(fontinfo.find("<key>styleName</key>\n  <string>Regular</string>") != std::string::npos,
            "fontinfo missing Regular styleName");
    require(fontinfo.find("<key>postscriptFontName</key>\n  <string>AtelierCo-Regular</string>") != std::string::npos,
            "fontinfo postscriptFontName mismatch");
    require(fontinfo.find("<key>unitsPerEm</key>\n  <integer>1000</integer>") != std::string::npos,
            "fontinfo unitsPerEm mismatch");
    require(fontinfo.find("<key>ascender</key>\n  <integer>800</integer>") != std::string::npos,
            "fontinfo ascender mismatch");
    require(fontinfo.find("<key>descender</key>\n  <integer>-200</integer>") != std::string::npos,
            "fontinfo descender mismatch");

    // Check contents.plist
    const auto &contents = files.at("source.ufo/glyphs/contents.plist");
    require(contents.find("<key>uni0020</key>\n  <string>uni0020.glif</string>") != std::string::npos, "contents uni0020");
    require(contents.find("<key>uni0041</key>\n  <string>uni0041.glif</string>") != std::string::npos, "contents uni0041");
    require(contents.find("<key>uni00DF</key>\n  <string>uni00df.glif</string>") != std::string::npos, "contents uni00DF");
    require(contents.find("<key>uni0301</key>\n  <string>uni0301.glif</string>") != std::string::npos, "contents uni0301");
    require(contents.find("<key>u1F600</key>\n  <string>u1f600.glif</string>") != std::string::npos, "contents u1F600");
    require(contents.find("<key>u10ABCD</key>\n  <string>u10abcd.glif</string>") != std::string::npos, "contents u10ABCD");

    // Check lib.plist public.glyphOrder (increasing scalar order)
    const auto &lib = files.at("source.ufo/lib.plist");
    const std::string expected_order =
        "  <key>public.glyphOrder</key>\n"
        "  <array>\n"
        "    <string>uni0020</string>\n"
        "    <string>uni0041</string>\n"
        "    <string>uni00DF</string>\n"
        "    <string>uni0301</string>\n"
        "    <string>u1F600</string>\n"
        "    <string>u10ABCD</string>\n"
        "  </array>";
    require(lib.find(expected_order) != std::string::npos, "lib.plist glyphOrder mismatch");

    // Check kerning.plist
    const auto &kern = files.at("source.ufo/kerning.plist");
    require(kern.find("<key>uni0041</key>\n  <dict>\n    <key>uni0041</key>\n    <integer>-10</integer>\n"
                      "    <key>uni00DF</key>\n    <integer>-32768</integer>\n  </dict>") != std::string::npos,
            "kerning uni0041 entries mismatch");
    require(kern.find("<key>u1F600</key>\n  <dict>\n    <key>uni0041</key>\n    <integer>32767</integer>\n  </dict>") !=
                std::string::npos,
            "kerning u1F600 entry mismatch");

    // Check space GLIF (no outline)
    const auto &space_glif = files.at("source.ufo/glyphs/uni0020.glif");
    require(space_glif.find("<glyph name=\"uni0020\" format=\"2\">") != std::string::npos, "space glyph header");
    require(space_glif.find("<advance width=\"250\"/>") != std::string::npos, "space advance");
    require(space_glif.find("<unicode hex=\"0020\"/>") != std::string::npos, "space unicode");
    require(space_glif.find("<outline>") == std::string::npos, "space glyph should omit outline");

    // Check 'A' GLIF exact contour wrapping, closing type="curve", anchors sorted, decimals exact
    const auto &a_glif = files.at("source.ufo/glyphs/uni0041.glif");
    const std::string expected_a_body =
        "  <advance width=\"600\"/>\n"
        "  <unicode hex=\"0041\"/>\n"
        "  <anchor x=\"-0.015625\" y=\"0\" name=\"bottom_1\"/>\n"
        "  <anchor x=\"1.015625\" y=\"-0.5\" name=\"mark.a-b\"/>\n"
        "  <anchor x=\"300\" y=\"750\" name=\"top\"/>\n"
        "  <outline>\n"
        "    <contour>\n"
        "      <point x=\"0.015625\" y=\"-0.75\" type=\"curve\"/>\n"
        "      <point x=\"0.5\" y=\"0\" type=\"line\"/>\n"
        "      <point x=\"100\" y=\"32768\"/>\n"
        "      <point x=\"-32768\" y=\"1.015625\" type=\"qcurve\"/>\n"
        "      <point x=\"0.125\" y=\"-0.0625\"/>\n"
        "      <point x=\"0.03125\" y=\"0.25\"/>\n"
        "    </contour>\n"
        "  </outline>\n";
    require(a_glif.find(expected_a_body) != std::string::npos, "uni0041.glif exact content mismatch:\n" + a_glif);

    // Check uni00df.glif closing quad wraps to start oncurve type="qcurve"
    const auto &df_glif = files.at("source.ufo/glyphs/uni00df.glif");
    const std::string expected_df_contour =
        "    <contour>\n"
        "      <point x=\"0\" y=\"0\" type=\"qcurve\"/>\n"
        "      <point x=\"100\" y=\"0\" type=\"line\"/>\n"
        "      <point x=\"120\" y=\"50\"/>\n"
        "      <point x=\"80\" y=\"100\"/>\n"
        "      <point x=\"50\" y=\"100\" type=\"curve\"/>\n"
        "      <point x=\"-20\" y=\"50\"/>\n"
        "    </contour>\n";
    require(df_glif.find(expected_df_contour) != std::string::npos, "uni00df.glif contour mismatch");

    // Check uni0301.glif single-segment cubic loop and _top anchor
    const auto &acute_glif = files.at("source.ufo/glyphs/uni0301.glif");
    require(acute_glif.find("<anchor x=\"0\" y=\"500\" name=\"_top\"/>") != std::string::npos,
            "uni0301 missing _top anchor");
    const std::string expected_acute_contour =
        "    <contour>\n"
        "      <point x=\"0\" y=\"500\" type=\"curve\"/>\n"
        "      <point x=\"50\" y=\"600\"/>\n"
        "      <point x=\"-50\" y=\"600\"/>\n"
        "    </contour>\n";
    require(acute_glif.find(expected_acute_contour) != std::string::npos, "uni0301 cubic loop mismatch");

    // Check supplementary GLIFs
    require(files.at("source.ufo/glyphs/u1f600.glif").find("<unicode hex=\"1F600\"/>") != std::string::npos,
            "u1f600 unicode hex mismatch");
    require(files.at("source.ufo/glyphs/u10abcd.glif").find("<unicode hex=\"10ABCD\"/>") != std::string::npos,
            "u10abcd unicode hex mismatch");
    require(files.at("source.ufo/glyphs/u10abcd.glif").find("<advance width=\"65535\"/>") != std::string::npos,
            "u10abcd advance mismatch");

    // Determinism regardless of insertion order
    FontDesign permuted = d;
    std::reverse(permuted.letters.begin(), permuted.letters.end());
    std::reverse(permuted.anchors.begin(), permuted.anchors.end());
    std::reverse(permuted.kerning.begin(), permuted.kerning.end());
    const auto bytes2 = glyphometry::write_ufo(permuted);
    require(bytes == bytes2, "write_ufo is not deterministic across insertion orders");
}

void test_omitted_kerning_and_boundary_valid() {
    auto d = make_base_design();
    // Boundary valid values
    d.options.family = std::string(120, 'F');
    d.options.postscript_name = std::string(63, 'P');
    d.options.units_per_em = 16;
    d.options.ascent = 1;
    d.options.descent = 0;
    d.letters[0].outline.units_per_em = 16;
    d.letters.push_back(glyphometry::Letter{0x20u, 100u, {}}); // space with default outline upem

    const auto bytes = glyphometry::write_ufo(d);
    const auto files = parse_and_verify_zip(bytes);
    require(files.count("source.ufo/kerning.plist") == 0u, "kerning.plist should be omitted when empty");

    // Upper boundaries
    d.options.units_per_em = 16384;
    d.options.ascent = 32767;
    d.options.descent = -32768;
    d.letters[0].outline.units_per_em = 16384;
    d.anchors.push_back(glyphometry::DesignAnchor{0x41u, std::string(48, 'a'), {32768, -32768}});
    const auto bytes_hi = glyphometry::write_ufo(d);
    (void)parse_and_verify_zip(bytes_hi);
}

void test_stop_token() {
    const auto d = make_base_design();
    std::stop_source src;
    src.request_stop();
    expect_throws([&] { return glyphometry::write_ufo(d, src.get_token()); }, "cancelled stop_token");
}

void test_invalid_inputs() {
    using glyphometry::DesignAnchor;
    using glyphometry::KerningPair;
    using glyphometry::Letter;
    using glyphometry::Point;
    using glyphometry::Rational;

    // Family validation
    {
        auto d = make_base_design();
        d.options.family.clear();
        expect_throws([&] { return glyphometry::write_ufo(d); }, "empty family");
    }
    {
        auto d = make_base_design();
        d.options.family = "   ";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "space-only family");
    }
    {
        auto d = make_base_design();
        d.options.family = std::string(121, 'A');
        expect_throws([&] { return glyphometry::write_ufo(d); }, "family > 120 bytes");
    }
    {
        auto d = make_base_design();
        d.options.family = std::string("Foo\0Bar", 7);
        expect_throws([&] { return glyphometry::write_ufo(d); }, "NUL byte in family");
    }
    {
        auto d = make_base_design();
        d.options.family = "Foo\nBar";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "LF control byte in family");
    }
    {
        auto d = make_base_design();
        d.options.family = "Foo\tBar";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "TAB control byte in family");
    }
    {
        auto d = make_base_design();
        d.options.family = "Foo\x7F" "Bar";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "DEL control byte in family");
    }
    {
        auto d = make_base_design();
        d.options.family = "Foo\xC2\x85" "Bar"; // C1 NEL
        expect_throws([&] { return glyphometry::write_ufo(d); }, "C1 control in family");
    }
    {
        auto d = make_base_design();
        d.options.family = "Bad\xFFUTF8";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "invalid UTF-8 0xFF");
    }
    {
        auto d = make_base_design();
        d.options.family = "Overlong\xC0\xAF";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "overlong UTF-8");
    }
    {
        auto d = make_base_design();
        d.options.family = "Surr\xED\xA0\x80";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "UTF-8 surrogate");
    }
    {
        auto d = make_base_design();
        d.options.family = "Trunc\xE2\x80";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "truncated UTF-8");
    }
    {
        auto d = make_base_design();
        d.options.family = "Nonchar\xEF\xBF\xBF";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "U+FFFF in family");
    }

    // PostScript name validation
    {
        auto d = make_base_design();
        d.options.postscript_name.clear();
        expect_throws([&] { return glyphometry::write_ufo(d); }, "empty postscript name");
    }
    {
        auto d = make_base_design();
        d.options.postscript_name = std::string(64, 'A');
        expect_throws([&] { return glyphometry::write_ufo(d); }, "postscript name > 63");
    }
    {
        auto d = make_base_design();
        d.options.postscript_name = "Bad_Name";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "underscore in postscript name");
    }
    {
        auto d = make_base_design();
        d.options.postscript_name = "Bad Name";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "space in postscript name");
    }

    // Metrics validation
    {
        auto d = make_base_design();
        d.options.units_per_em = 15;
        d.letters[0].outline.units_per_em = 15;
        expect_throws([&] { return glyphometry::write_ufo(d); }, "upem < 16");
    }
    {
        auto d = make_base_design();
        d.options.units_per_em = 16385;
        d.letters[0].outline.units_per_em = 16385;
        expect_throws([&] { return glyphometry::write_ufo(d); }, "upem > 16384");
    }
    {
        auto d = make_base_design();
        d.options.ascent = 0;
        expect_throws([&] { return glyphometry::write_ufo(d); }, "ascent <= 0");
    }
    {
        auto d = make_base_design();
        d.options.ascent = 32768;
        expect_throws([&] { return glyphometry::write_ufo(d); }, "ascent > int16 max");
    }
    {
        auto d = make_base_design();
        d.options.descent = 1;
        expect_throws([&] { return glyphometry::write_ufo(d); }, "descent > 0");
    }
    {
        auto d = make_base_design();
        d.options.descent = -32769;
        expect_throws([&] { return glyphometry::write_ufo(d); }, "descent < int16 min");
    }

    // Glyphs count, scalar, duplicate, advance, frame, units
    {
        auto d = make_base_design();
        d.letters.clear();
        expect_throws([&] { return glyphometry::write_ufo(d); }, "0 glyphs");
    }
    {
        auto d = make_base_design();
        d.letters.clear();
        for (std::uint32_t i = 0; i < 4097u; ++i) {
            d.letters.push_back(Letter{0x20u + i, 500u, {}});
        }
        expect_throws([&] { return glyphometry::write_ufo(d); }, "> 4096 glyphs");
    }
    {
        auto d = make_base_design();
        d.letters.push_back(d.letters[0]);
        expect_throws([&] { return glyphometry::write_ufo(d); }, "duplicate scalar");
    }
    for (std::uint32_t bad_scalar : {0x1Fu, 0xD800u, 0xDFFFu, 0xFFFFu, 0x110000u}) {
        auto d = make_base_design();
        d.letters[0].scalar = bad_scalar;
        expect_throws([&] { return glyphometry::write_ufo(d); }, "invalid scalar");
    }
    {
        auto d = make_base_design();
        d.letters[0].advance = 65536u;
        expect_throws([&] { return glyphometry::write_ufo(d); }, "advance > uint16");
    }
    {
        auto d = make_base_design();
        d.letters[0].outline.frame = "other-frame";
        expect_throws([&] { return glyphometry::write_ufo(d); }, "bad outline frame");
    }
    {
        auto d = make_base_design();
        d.letters[0].outline.units_per_em = 2048;
        expect_throws([&] { return glyphometry::write_ufo(d); }, "mismatched outline upem");
    }

    // Topology, coordinates, segment limit
    {
        auto d = make_base_design();
        d.letters[0].outline.contours = {glyphometry::Contour{}};
        expect_throws([&] { return glyphometry::write_ufo(d); }, "empty contour");
    }
    {
        auto d = make_base_design();
        d.letters[0].outline.contours = {glyphometry::Contour{glyphometry::Segment{Point{0, 0}}}};
        expect_throws([&] { return glyphometry::write_ufo(d); }, "1-point segment");
    }
    {
        auto d = make_base_design();
        d.letters[0].outline.contours = {glyphometry::Contour{
            glyphometry::Segment{Point{0, 0}, Point{1, 0}, Point{2, 0}, Point{3, 0}, Point{0, 0}}}};
        expect_throws([&] { return glyphometry::write_ufo(d); }, "5-point segment");
    }
    {
        auto d = make_base_design();
        d.letters[0].outline.contours = {glyphometry::Contour{
            glyphometry::Segment{Point{0, 0}, Point{10, 0}},
            glyphometry::Segment{Point{10, 0}, Point{10, 10}}}};
        expect_throws([&] { return glyphometry::write_ufo(d); }, "open contour");
    }
    {
        auto d = make_base_design();
        d.letters[0].outline.contours = {glyphometry::Contour{
            glyphometry::Segment{Point{0, 0}, Point{0, 0}}}};
        expect_throws([&] { return glyphometry::write_ufo(d); }, "degenerate single-line contour");
    }
    {
        auto d = make_base_design();
        d.letters[0].outline.contours[0][0][0].x = Rational(1, 3);
        d.letters[0].outline.contours[0][3][1].x = Rational(1, 3);
        expect_throws([&] { return glyphometry::write_ufo(d); }, "off-grid 1/3 coordinate");
    }
    {
        auto d = make_base_design();
        d.letters[0].outline.contours[0][0][0].x = Rational(1, 128);
        d.letters[0].outline.contours[0][3][1].x = Rational(1, 128);
        expect_throws([&] { return glyphometry::write_ufo(d); }, "off-grid 1/128 coordinate");
    }
    {
        auto d = make_base_design();
        const Rational too_big = Rational(32768) + Rational(1, 64);
        d.letters[0].outline.contours[0][1][1].x = too_big;
        d.letters[0].outline.contours[0][2][0].x = too_big;
        expect_throws([&] { return glyphometry::write_ufo(d); }, "coordinate > 32768");
    }
    {
        auto d = make_base_design();
        const auto sq = make_square(0, 0, 10, 10); // 4 segments each
        d.letters[0].outline.contours.assign(8193u, sq); // 32772 > 32768
        expect_throws([&] { return glyphometry::write_ufo(d); }, "total segments > 32768");
    }

    // Anchors validation
    {
        auto d = make_base_design();
        d.anchors.push_back(DesignAnchor{0x5Au, "top", {0, 0}});
        expect_throws([&] { return glyphometry::write_ufo(d); }, "anchor unknown glyph");
    }
    {
        auto d = make_base_design();
        d.anchors.push_back(DesignAnchor{0x41u, "top", {0, 0}});
        d.anchors.push_back(DesignAnchor{0x41u, "top", {10, 10}});
        expect_throws([&] { return glyphometry::write_ufo(d); }, "duplicate anchor");
    }
    for (const std::string &bad_name : {std::string(""), std::string(49, 'a'), std::string("a b"), std::string("a/b"), std::string("a\xC3\xA9")}) {
        auto d = make_base_design();
        d.anchors.push_back(DesignAnchor{0x41u, bad_name, {0, 0}});
        expect_throws([&] { return glyphometry::write_ufo(d); }, "invalid anchor name");
    }
    {
        auto d = make_base_design();
        d.anchors.push_back(DesignAnchor{0x41u, "top", {Rational(1, 3), 0}});
        expect_throws([&] { return glyphometry::write_ufo(d); }, "off-grid anchor");
    }
    {
        auto d = make_base_design();
        d.anchors.push_back(DesignAnchor{0x41u, "top", {0, -32769}});
        expect_throws([&] { return glyphometry::write_ufo(d); }, "anchor out of range");
    }
    {
        auto d = make_base_design();
        for (int i = 0; i < 4097; ++i) {
            d.anchors.push_back(DesignAnchor{0x41u, "a" + std::to_string(i), {0, 0}});
        }
        expect_throws([&] { return glyphometry::write_ufo(d); }, "> 4096 anchors");
    }

    // Kerning validation
    {
        auto d = make_base_design();
        d.kerning.push_back(KerningPair{0x5Au, 0x41u, -10});
        expect_throws([&] { return glyphometry::write_ufo(d); }, "kerning unknown left");
    }
    {
        auto d = make_base_design();
        d.kerning.push_back(KerningPair{0x41u, 0x5Au, -10});
        expect_throws([&] { return glyphometry::write_ufo(d); }, "kerning unknown right");
    }
    {
        auto d = make_base_design();
        d.kerning.push_back(KerningPair{0x41u, 0x41u, -10});
        d.kerning.push_back(KerningPair{0x41u, 0x41u, -20});
        expect_throws([&] { return glyphometry::write_ufo(d); }, "duplicate kerning pair");
    }
    {
        auto d = make_base_design();
        d.kerning.push_back(KerningPair{0x41u, 0x41u, -32769});
        expect_throws([&] { return glyphometry::write_ufo(d); }, "kerning < int16 min");
    }
    {
        auto d = make_base_design();
        d.kerning.push_back(KerningPair{0x41u, 0x41u, 32768});
        expect_throws([&] { return glyphometry::write_ufo(d); }, "kerning > int16 max");
    }
    {
        auto d = make_base_design();
        d.letters.clear();
        for (std::uint32_t i = 0; i < 65u; ++i) {
            d.letters.push_back(Letter{0x20u + i, 500u, {}});
        }
        for (std::uint32_t l = 0; l < 65u && d.kerning.size() < 4097u; ++l) {
            for (std::uint32_t r = 0; r < 65u && d.kerning.size() < 4097u; ++r) {
                d.kerning.push_back(KerningPair{0x20u + l, 0x20u + r, -1});
            }
        }
        expect_throws([&] { return glyphometry::write_ufo(d); }, "> 4096 kerning pairs");
    }
}

} // namespace

int main() {
    try {
        test_full_ufo_and_xml();
        test_omitted_kerning_and_boundary_valid();
        test_stop_token();
        test_invalid_inputs();
    } catch (const std::exception &ex) {
        std::cerr << "ufo_test FAILED: " << ex.what() << '\n';
        return 1;
    }
    return 0;
}
