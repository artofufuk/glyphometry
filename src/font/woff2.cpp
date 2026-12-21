#include "woff2.hpp"

#include "brotli.hpp"
#include "sfnt_file.hpp"

#include <glyphometry/font.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <map>
#include <optional>
#include <string>

// WOFF2 as the W3C WOFF File Format 2.0 recommendation describes it: the
// header and table directory (section 4), the collection directory (4.3),
// the glyf and loca transform (5.1 to 5.3) and the hmtx transform (5.4).

namespace glyphometry::sfnt {
namespace {

constexpr std::uint32_t kSignature = 0x774f4632; // wOF2
constexpr std::uint32_t kCollection = 0x74746366; // ttcf
constexpr std::uint32_t kGlyf = 0x676c7966;
constexpr std::uint32_t kLoca = 0x6c6f6361;
constexpr std::uint32_t kHmtx = 0x686d7478;
constexpr std::uint32_t kHead = 0x68656164;
constexpr std::uint32_t kHhea = 0x68686561;
constexpr std::uint32_t kMaxp = 0x6d617870;

constexpr std::uint32_t tag(const char (&s)[5]) {
    return (std::uint32_t(std::uint8_t(s[0])) << 24) | (std::uint32_t(std::uint8_t(s[1])) << 16) |
           (std::uint32_t(std::uint8_t(s[2])) << 8) | std::uint8_t(s[3]);
}

// Section 4.2: the tags that a table directory entry can name by index.
constexpr std::array<std::uint32_t, 63> kKnownTags = {
    tag("cmap"), tag("head"), tag("hhea"), tag("hmtx"), tag("maxp"), tag("name"), tag("OS/2"), tag("post"),
    tag("cvt "), tag("fpgm"), tag("glyf"), tag("loca"), tag("prep"), tag("CFF "), tag("VORG"), tag("EBDT"),
    tag("EBLC"), tag("gasp"), tag("hdmx"), tag("kern"), tag("LTSH"), tag("PCLT"), tag("VDMX"), tag("vhea"),
    tag("vmtx"), tag("BASE"), tag("GDEF"), tag("GPOS"), tag("GSUB"), tag("EBSC"), tag("JSTF"), tag("MATH"),
    tag("CBDT"), tag("CBLC"), tag("COLR"), tag("CPAL"), tag("SVG "), tag("sbix"), tag("acnt"), tag("avar"),
    tag("bdat"), tag("bloc"), tag("bsln"), tag("cvar"), tag("fdsc"), tag("feat"), tag("fmtx"), tag("fvar"),
    tag("gvar"), tag("hsty"), tag("just"), tag("lcar"), tag("mort"), tag("morx"), tag("opbd"), tag("prop"),
    tag("trak"), tag("Zapf"), tag("Silf"), tag("Glat"), tag("Gloc"), tag("Feat"), tag("Sill")};

[[noreturn]] void bad(const std::string &why) { invalid("WOFF2 " + why); }

// A forward reader over one part of the file or of a decompressed stream.
class Reader {
public:
    Reader() = default;
    Reader(std::span<const std::uint8_t> data, const char *name) : data_(data), name_(name) {}

    std::size_t position() const { return at_; }
    std::size_t left() const { return data_.size() - at_; }
    std::span<const std::uint8_t> take(std::size_t n) {
        if (n > left()) bad(std::string("truncated ") + name_);
        const auto out = data_.subspan(at_, n);
        at_ += n;
        return out;
    }
    std::uint8_t u8() { return take(1)[0]; }
    std::uint16_t u16() {
        const auto b = take(2);
        return static_cast<std::uint16_t>((b[0] << 8) | b[1]);
    }
    std::int16_t i16() { return static_cast<std::int16_t>(u16()); }
    std::uint32_t u32() {
        const auto b = take(4);
        return (std::uint32_t(b[0]) << 24) | (std::uint32_t(b[1]) << 16) | (std::uint32_t(b[2]) << 8) | b[3];
    }
    // Section 4.1: UIntBase128, at most five bytes and no leading zeros.
    std::uint32_t base128() {
        std::uint32_t value = 0;
        for (int i = 0; i < 5; ++i) {
            const auto b = u8();
            if (i == 0 && b == 0x80) bad("UIntBase128 with a leading zero");
            if (value & 0xfe000000u) bad("UIntBase128 overflow");
            value = (value << 7) | (b & 0x7fu);
            if (!(b & 0x80)) return value;
        }
        bad("UIntBase128 longer than five bytes");
    }
    // Section 4.1: 255UInt16.
    std::uint16_t uint255() {
        const auto code = u8();
        if (code == 253) return u16();
        if (code == 255) return static_cast<std::uint16_t>(u8() + 253);
        if (code == 254) return static_cast<std::uint16_t>(u8() + 506);
        return code;
    }

private:
    std::span<const std::uint8_t> data_;
    const char *name_ = "";
    std::size_t at_ = 0;
};

struct Entry {
    std::uint32_t tag;
    bool transformed;
    std::uint32_t orig_length;
    std::uint32_t stored_length; // bytes in the decompressed stream
    std::size_t offset = 0;      // in the decompressed stream
};

struct Face {
    std::uint32_t flavor;
    std::vector<std::size_t> tables; // entry indices
};

void put16(std::vector<std::uint8_t> &out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v));
}
void put32(std::vector<std::uint8_t> &out, std::uint32_t v) {
    put16(out, v >> 16);
    put16(out, v);
}
void set16(std::span<std::uint8_t> out, std::size_t at, std::uint32_t v) {
    out[at] = static_cast<std::uint8_t>(v >> 8);
    out[at + 1] = static_cast<std::uint8_t>(v);
}
void set32(std::span<std::uint8_t> out, std::size_t at, std::uint32_t v) {
    set16(out, at, v >> 16);
    set16(out, at + 2, v);
}
std::uint16_t get16(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 2 > b.size()) bad("table too short");
    return static_cast<std::uint16_t>((b[at] << 8) | b[at + 1]);
}
std::size_t padded(std::size_t n) { return (n + 3) & ~std::size_t{3}; }

std::uint32_t checksum(std::span<const std::uint8_t> bytes) {
    std::uint32_t sum = 0;
    std::size_t i = 0;
    for (; i + 4 <= bytes.size(); i += 4)
        sum += (std::uint32_t(bytes[i]) << 24) | (std::uint32_t(bytes[i + 1]) << 16) |
               (std::uint32_t(bytes[i + 2]) << 8) | bytes[i + 3];
    std::uint32_t last = 0;
    for (unsigned k = 0; i < bytes.size(); ++i, ++k) last |= std::uint32_t(bytes[i]) << (24 - 8 * k);
    return sum + last;
}

// The glyf and loca tables rebuilt from the glyf transform, with the
// smallest x of every glyph for the hmtx transform.
struct Glyphs {
    std::vector<std::uint8_t> glyf, loca;
    std::vector<std::int16_t> x_min;
    unsigned index_format = 0;
};

constexpr std::uint16_t kArgsAreWords = 0x0001;
constexpr std::uint16_t kHaveScale = 0x0008;
constexpr std::uint16_t kMoreComponents = 0x0020;
constexpr std::uint16_t kHaveXYScale = 0x0040;
constexpr std::uint16_t kHaveTwoByTwo = 0x0080;
constexpr std::uint16_t kHaveInstructions = 0x0100;

constexpr std::uint8_t kOnCurve = 0x01;
constexpr std::uint8_t kXShort = 0x02;
constexpr std::uint8_t kYShort = 0x04;
constexpr std::uint8_t kRepeat = 0x08;
constexpr std::uint8_t kXSame = 0x10; // or positive short x
constexpr std::uint8_t kYSame = 0x20; // or positive short y
constexpr std::uint8_t kOverlapSimple = 0x40;

struct Point {
    std::int32_t x, y;
    bool on;
};

// Section 5.2: one point of the triplet encoding.
Point next_point(std::uint8_t flag, Reader &glyphs, std::int32_t x, std::int32_t y) {
    const bool on = !(flag & 0x80);
    flag &= 0x7f;
    const auto sign = [](unsigned f, std::int32_t v) { return (f & 1) ? v : -v; };
    std::int32_t dx, dy;
    if (flag < 10) {
        const auto b = glyphs.u8();
        dx = 0;
        dy = sign(flag, ((flag & 14) << 7) + b);
    } else if (flag < 20) {
        const auto b = glyphs.u8();
        dx = sign(flag, (((flag - 10) & 14) << 7) + b);
        dy = 0;
    } else if (flag < 84) {
        const unsigned b0 = flag - 20;
        const auto b1 = glyphs.u8();
        dx = sign(flag, 1 + (b0 & 0x30) + (b1 >> 4));
        dy = sign(flag >> 1, 1 + ((b0 & 0x0c) << 2) + (b1 & 0x0f));
    } else if (flag < 120) {
        const unsigned b0 = flag - 84;
        const auto b = glyphs.take(2);
        dx = sign(flag, 1 + ((b0 / 12) << 8) + b[0]);
        dy = sign(flag >> 1, 1 + (((b0 % 12) >> 2) << 8) + b[1]);
    } else if (flag < 124) {
        const auto b = glyphs.take(3);
        dx = sign(flag, (b[0] << 4) + (b[1] >> 4));
        dy = sign(flag >> 1, ((b[1] & 0x0f) << 8) + b[2]);
    } else {
        const auto b = glyphs.take(4);
        dx = sign(flag, (b[0] << 8) + b[1]);
        dy = sign(flag >> 1, (b[2] << 8) + b[3]);
    }
    return {x + dx, y + dy, on};
}

bool fits16(std::int32_t v) { return v >= -32768 && v <= 32767; }

// Writes a simple glyph in the usual glyf form: short coordinates where
// they fit and repeated flags where they repeat.
void write_simple(std::vector<std::uint8_t> &out, const std::vector<std::uint16_t> &ends,
                  std::span<const Point> points, std::array<std::int16_t, 4> box,
                  std::span<const std::uint8_t> instructions, bool overlap) {
    put16(out, static_cast<std::uint16_t>(ends.size()));
    for (auto v : box) put16(out, static_cast<std::uint16_t>(v));
    for (auto e : ends) put16(out, e);
    put16(out, static_cast<std::uint16_t>(instructions.size()));
    out.insert(out.end(), instructions.begin(), instructions.end());

    std::vector<std::uint8_t> flags, xs, ys;
    flags.reserve(points.size());
    std::int32_t px = 0, py = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto &p = points[i];
        const std::int32_t dx = p.x - px, dy = p.y - py;
        if (!fits16(dx) || !fits16(dy)) bad("glyf point step outside 16 bits");
        std::uint8_t f = p.on ? kOnCurve : 0;
        if (i == 0 && overlap) f |= kOverlapSimple;
        if (dx == 0) {
            f |= kXSame;
        } else if (dx >= -255 && dx <= 255) {
            f |= kXShort;
            if (dx > 0) f |= kXSame;
            xs.push_back(static_cast<std::uint8_t>(dx > 0 ? dx : -dx));
        } else {
            xs.push_back(static_cast<std::uint8_t>(static_cast<std::uint16_t>(dx) >> 8));
            xs.push_back(static_cast<std::uint8_t>(dx));
        }
        if (dy == 0) {
            f |= kYSame;
        } else if (dy >= -255 && dy <= 255) {
            f |= kYShort;
            if (dy > 0) f |= kYSame;
            ys.push_back(static_cast<std::uint8_t>(dy > 0 ? dy : -dy));
        } else {
            ys.push_back(static_cast<std::uint8_t>(static_cast<std::uint16_t>(dy) >> 8));
            ys.push_back(static_cast<std::uint8_t>(dy));
        }
        flags.push_back(f);
        px = p.x;
        py = p.y;
    }
    for (std::size_t i = 0; i < flags.size();) {
        std::size_t run = 1;
        while (i + run < flags.size() && flags[i + run] == flags[i] && run < 256) ++run;
        if (run > 1) {
            out.push_back(flags[i] | kRepeat);
            out.push_back(static_cast<std::uint8_t>(run - 1));
        } else {
            out.push_back(flags[i]);
        }
        i += run;
    }
    out.insert(out.end(), xs.begin(), xs.end());
    out.insert(out.end(), ys.begin(), ys.end());
}

bool bit(std::span<const std::uint8_t> bitmap, std::size_t i) { return bitmap[i >> 3] & (0x80u >> (i & 7)); }

Glyphs reconstruct_glyf(std::span<const std::uint8_t> data, std::uint32_t loca_length) {
    Reader header(data, "glyf transform header");
    (void)header.u16(); // reserved
    const auto options = header.u16();
    const unsigned count = header.u16();
    const unsigned index_format = header.u16();
    if (index_format > 1) bad("glyf transform index format");
    if (options & ~1u) bad("glyf transform option flags");
    std::array<std::uint32_t, 7> sizes{};
    for (auto &s : sizes) s = header.u32();
    const char *names[7] = {"contour counts", "point counts", "flags", "glyph data", "composites", "bounding boxes",
                            "instructions"};
    std::array<Reader, 7> streams;
    for (int i = 0; i < 7; ++i) streams[i] = Reader(header.take(sizes[i]), names[i]);
    std::span<const std::uint8_t> overlap;
    if (options & 1) overlap = header.take((count + 7) / 8);
    auto &contours = streams[0], &npoints = streams[1], &flags = streams[2], &glyphs = streams[3],
         &composites = streams[4], &boxes = streams[5], &instructions = streams[6];
    const auto box_bitmap = boxes.take(4 * ((std::size_t{count} + 31) / 32));

    const std::uint32_t expected_loca = (count + 1) * (index_format ? 4u : 2u);
    if (loca_length != expected_loca) bad("loca length does not match the glyph count");

    Glyphs out;
    out.index_format = index_format;
    out.x_min.assign(count, 0);
    std::vector<std::uint32_t> starts;
    starts.reserve(count + 1);
    std::vector<std::uint16_t> ends;
    std::vector<Point> points;
    for (unsigned g = 0; g < count; ++g) {
        starts.push_back(static_cast<std::uint32_t>(out.glyf.size()));
        const auto contour_count = contours.i16();
        const bool has_box = bit(box_bitmap, g);
        std::array<std::int16_t, 4> box{};
        if (has_box)
            for (auto &v : box) v = boxes.i16();
        if (contour_count == 0) {
            if (has_box) bad("bounding box for an empty glyph");
            continue;
        }
        if (contour_count < 0) {
            if (contour_count != -1) bad("negative contour count other than -1");
            if (!has_box) bad("composite glyph without a bounding box");
            const auto start = composites.position();
            Reader all = composites;
            bool with_instructions = false;
            std::uint16_t component_flags;
            do {
                component_flags = composites.u16();
                with_instructions |= (component_flags & kHaveInstructions) != 0;
                std::size_t size = 2 + ((component_flags & kArgsAreWords) ? 4 : 2);
                if (component_flags & kHaveScale) size += 2;
                else if (component_flags & kHaveXYScale) size += 4;
                else if (component_flags & kHaveTwoByTwo) size += 8;
                (void)composites.take(size);
            } while (component_flags & kMoreComponents);
            const auto body = all.take(composites.position() - start);
            put16(out.glyf, 0xffff);
            for (auto v : box) put16(out.glyf, static_cast<std::uint16_t>(v));
            out.glyf.insert(out.glyf.end(), body.begin(), body.end());
            if (with_instructions) {
                const auto length = glyphs.uint255();
                const auto code = instructions.take(length);
                put16(out.glyf, length);
                out.glyf.insert(out.glyf.end(), code.begin(), code.end());
            }
            out.x_min[g] = box[0];
        } else {
            ends.clear();
            std::uint32_t total = 0;
            for (int c = 0; c < contour_count; ++c) {
                const auto n = npoints.uint255();
                if (n == 0) bad("contour without points");
                total += n;
                if (total > 0xffff) bad("too many points in a glyph");
                ends.push_back(static_cast<std::uint16_t>(total - 1));
            }
            points.clear();
            points.reserve(total);
            std::int32_t x = 0, y = 0;
            for (std::uint32_t i = 0; i < total; ++i) {
                const auto p = next_point(flags.u8(), glyphs, x, y);
                if (!fits16(p.x) || !fits16(p.y)) bad("glyf coordinate outside 16 bits");
                points.push_back(p);
                x = p.x;
                y = p.y;
            }
            const auto length = glyphs.uint255();
            const auto code = instructions.take(length);
            if (!has_box) {
                std::int32_t x0 = points[0].x, y0 = points[0].y, x1 = x0, y1 = y0;
                for (const auto &p : points) {
                    x0 = std::min(x0, p.x);
                    y0 = std::min(y0, p.y);
                    x1 = std::max(x1, p.x);
                    y1 = std::max(y1, p.y);
                }
                box = {static_cast<std::int16_t>(x0), static_cast<std::int16_t>(y0), static_cast<std::int16_t>(x1),
                       static_cast<std::int16_t>(y1)};
            }
            write_simple(out.glyf, ends, points, box, code, !overlap.empty() && bit(overlap, g));
            out.x_min[g] = box[0];
        }
        while (out.glyf.size() % 4) out.glyf.push_back(0);
        if (out.glyf.size() > max_font_bytes) bad("glyf larger than the size limit");
    }
    starts.push_back(static_cast<std::uint32_t>(out.glyf.size()));
    if (!index_format && out.glyf.size() > 0x1fffe) bad("glyf too large for short loca offsets");
    for (auto s : starts) {
        if (index_format) put32(out.loca, s);
        else put16(out.loca, s / 2);
    }
    return out;
}

// Section 5.4: advances are stored, side bearings may be left out where
// they equal the glyph's smallest x.
std::vector<std::uint8_t> reconstruct_hmtx(std::span<const std::uint8_t> data, std::uint32_t orig_length,
                                           const Glyphs &glyphs, unsigned metrics) {
    const auto count = glyphs.x_min.size();
    if (!metrics || metrics > count) bad("hhea numberOfHMetrics outside the glyph count");
    if (orig_length != 4 * metrics + 2 * (count - metrics)) bad("hmtx length does not match the glyph count");
    Reader in(data, "hmtx transform");
    const auto flags = in.u8();
    if ((flags & ~3u) || !(flags & 3)) bad("hmtx transform flags");
    std::vector<std::uint16_t> advances(metrics);
    for (auto &a : advances) a = in.u16();
    std::vector<std::int16_t> bearings(count);
    for (std::size_t g = 0; g < metrics; ++g) bearings[g] = (flags & 1) ? glyphs.x_min[g] : in.i16();
    for (std::size_t g = metrics; g < count; ++g) bearings[g] = (flags & 2) ? glyphs.x_min[g] : in.i16();
    if (in.left()) bad("hmtx transform longer than its data");
    std::vector<std::uint8_t> out;
    out.reserve(orig_length);
    for (std::size_t g = 0; g < count; ++g) {
        if (g < metrics) put16(out, advances[g]);
        put16(out, static_cast<std::uint16_t>(bearings[g]));
    }
    return out;
}

class Decoder {
public:
    explicit Decoder(std::span<const std::uint8_t> file) : file_(file) {}

    std::vector<std::uint8_t> run() {
        if (file_.size() > max_font_bytes) bad("file exceeds the size limit");
        Reader in(file_, "header");
        if (in.u32() != kSignature) bad("signature");
        flavor_ = in.u32();
        if (in.u32() != file_.size()) bad("length does not match the file");
        const unsigned table_count = in.u16();
        if (!table_count) bad("file without tables");
        if (in.u16() != 0) bad("reserved field");
        (void)in.u32(); // totalSfntSize: informative only
        const auto compressed_size = in.u32();
        (void)in.u32(); // version
        const auto meta_offset = in.u32(), meta_length = in.u32();
        (void)in.u32(); // metaOrigLength
        const auto private_offset = in.u32(), private_length = in.u32();

        read_directory(in, table_count);
        if (flavor_ == kCollection) read_collection(in);
        else faces_.push_back({flavor_, all_tables()});

        const auto compressed = in.take(compressed_size);
        check_block(meta_offset, meta_length, in.position());
        check_block(private_offset, private_length, in.position());

        std::size_t total = 0;
        for (auto &e : entries_) {
            e.offset = total;
            total += e.stored_length;
            if (total > max_font_bytes) bad("tables exceed the size limit");
        }
        stream_ = brotli::decode(compressed, total);
        if (stream_.size() != total) bad("decompressed size does not match the table directory");
        build_tables();
        return faces_.size() == 1 && flavor_ != kCollection ? write_font() : write_collection();
    }

private:
    void read_directory(Reader &in, unsigned count) {
        entries_.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            const auto flags = in.u8();
            const unsigned index = flags & 63;
            const unsigned version = flags >> 6;
            Entry e{};
            e.tag = index == 63 ? in.u32() : kKnownTags[index];
            e.orig_length = in.base128();
            if (e.tag == kGlyf || e.tag == kLoca) {
                if (version == 1 || version == 2)
                    throw Unsupported("WOFF2 glyf or loca transform version " + std::to_string(version));
                e.transformed = version == 0;
            } else if (version != 0) {
                if (e.tag != kHmtx || version != 1)
                    throw Unsupported("WOFF2 transform version " + std::to_string(version) + " of a table");
                e.transformed = true;
            }
            e.stored_length = e.transformed ? in.base128() : e.orig_length;
            if (e.tag == kLoca && e.transformed && e.stored_length != 0) bad("transformed loca with data");
            entries_.push_back(e);
        }
        if (flavor_ != kCollection) {
            std::vector<std::uint32_t> tags;
            for (const auto &e : entries_) tags.push_back(e.tag);
            std::sort(tags.begin(), tags.end());
            if (std::adjacent_find(tags.begin(), tags.end()) != tags.end()) bad("duplicate table");
        }
    }

    std::vector<std::size_t> all_tables() const {
        std::vector<std::size_t> out(entries_.size());
        for (std::size_t i = 0; i < out.size(); ++i) out[i] = i;
        return out;
    }

    void read_collection(Reader &in) {
        const auto version = in.u32();
        if (version != 0x00010000 && version != 0x00020000) bad("collection version");
        const unsigned count = in.uint255();
        if (!count) bad("collection without fonts");
        for (unsigned f = 0; f < count; ++f) {
            Face face;
            const unsigned n = in.uint255();
            if (!n) bad("collection font without tables");
            face.flavor = in.u32();
            if (face.flavor == kCollection) bad("collection inside a collection");
            std::vector<std::uint32_t> tags;
            for (unsigned i = 0; i < n; ++i) {
                const unsigned index = in.uint255();
                if (index >= entries_.size()) bad("collection table index");
                face.tables.push_back(index);
                tags.push_back(entries_[index].tag);
            }
            std::sort(tags.begin(), tags.end());
            if (std::adjacent_find(tags.begin(), tags.end()) != tags.end()) bad("duplicate table in a collection font");
            faces_.push_back(std::move(face));
        }
    }

    void check_block(std::uint32_t offset, std::uint32_t length, std::size_t data_end) const {
        if (!offset && !length) return;
        if (offset < data_end || offset > file_.size() || length > file_.size() - offset) bad("metadata or private block");
    }

    std::span<const std::uint8_t> stored(const Entry &e) const {
        return std::span<const std::uint8_t>(stream_).subspan(e.offset, e.stored_length);
    }

    // The table with `tag` in a face, or none.
    std::optional<std::size_t> find(const Face &face, std::uint32_t t) const {
        for (auto i : face.tables)
            if (entries_[i].tag == t) return i;
        return std::nullopt;
    }

    std::span<const std::uint8_t> table(std::size_t i) const {
        if (const auto it = rebuilt_.find(i); it != rebuilt_.end()) return it->second;
        return stored(entries_[i]);
    }

    void build_tables() {
        for (const auto &face : faces_) {
            const auto glyf = find(face, kGlyf), loca = find(face, kLoca);
            if (glyf.has_value() != loca.has_value()) bad("glyf without loca or loca without glyf");
            if (!glyf) {
                if (const auto hmtx = find(face, kHmtx); hmtx && entries_[*hmtx].transformed)
                    bad("transformed hmtx without glyf");
                continue;
            }
            const auto &g = entries_[*glyf];
            const auto &l = entries_[*loca];
            if (g.transformed != l.transformed) bad("glyf and loca with different transforms");
            if (!g.transformed) {
                if (const auto hmtx = find(face, kHmtx); hmtx && entries_[*hmtx].transformed)
                    bad("transformed hmtx without a transformed glyf");
                continue;
            }
            auto it = glyphs_.find(*glyf);
            if (it == glyphs_.end()) {
                auto built = reconstruct_glyf(stored(g), l.orig_length);
                if (const auto done = rebuilt_.find(*loca); done != rebuilt_.end() && done->second != built.loca)
                    bad("loca shared by different glyf tables");
                rebuilt_[*glyf] = built.glyf;
                rebuilt_[*loca] = built.loca;
                it = glyphs_.emplace(*glyf, std::move(built)).first;
            } else if (rebuilt_[*loca] != it->second.loca) {
                bad("glyf paired with different loca tables");
            }
            const auto &glyphs = it->second;
            const auto head = find(face, kHead), maxp = find(face, kMaxp);
            if (!head || !maxp) bad("glyf font without head or maxp");
            if (get16(table(*maxp), 4) != glyphs.x_min.size()) bad("glyf transform glyph count does not match maxp");
            if (get16(table(*head), 50) != glyphs.index_format) bad("glyf transform index format does not match head");
            if (const auto hmtx = find(face, kHmtx); hmtx && entries_[*hmtx].transformed && !rebuilt_.count(*hmtx)) {
                const auto hhea = find(face, kHhea);
                if (!hhea) bad("hmtx without hhea");
                rebuilt_[*hmtx] =
                    reconstruct_hmtx(stored(entries_[*hmtx]), entries_[*hmtx].orig_length, glyphs, get16(table(*hhea), 34));
            }
        }
        for (std::size_t i = 0; i < entries_.size(); ++i)
            if (entries_[i].transformed && !rebuilt_.count(i) && entries_[i].tag != kLoca)
                bad("transformed table that no font uses");
    }

    std::vector<std::size_t> sorted(const Face &face) const {
        auto order = face.tables;
        std::sort(order.begin(), order.end(), [&](auto a, auto b) { return entries_[a].tag < entries_[b].tag; });
        return order;
    }

    // Appends the tables of a face that are not written yet, each padded
    // to four bytes, and records where each one starts.
    void append_tables(std::vector<std::uint8_t> &out, const std::vector<std::size_t> &order,
                       std::map<std::size_t, std::uint32_t> &where) const {
        for (auto i : order) {
            if (where.count(i)) continue;
            const auto data = table(i);
            if (padded(data.size()) > max_font_bytes - out.size()) bad("rebuilt font exceeds the size limit");
            where[i] = static_cast<std::uint32_t>(out.size());
            out.insert(out.end(), data.begin(), data.end());
            out.resize(padded(out.size()), 0);
        }
    }

    // Writes the table directory of one face at `at`, with checksums of the
    // table data as it stands in `out`.
    void write_directory(std::vector<std::uint8_t> &out, std::size_t at, const Face &face,
                         const std::vector<std::size_t> &order, const std::map<std::size_t, std::uint32_t> &where) const {
        const auto count = static_cast<unsigned>(order.size());
        const auto search = std::bit_floor(count);
        std::span<std::uint8_t> dir(out);
        set32(dir, at, face.flavor);
        set16(dir, at + 4, count);
        set16(dir, at + 6, 16 * search);
        set16(dir, at + 8, static_cast<unsigned>(std::bit_width(search) - 1));
        set16(dir, at + 10, 16 * (count - search));
        for (std::size_t r = 0; r < order.size(); ++r) {
            const auto i = order[r];
            const auto length = table(i).size();
            const auto record = at + 12 + 16 * r;
            set32(dir, record, entries_[i].tag);
            set32(dir, record + 4, checksum(dir.subspan(where.at(i), length)));
            set32(dir, record + 8, where.at(i));
            set32(dir, record + 12, static_cast<std::uint32_t>(length));
        }
    }

    std::vector<std::uint8_t> write_font() const {
        const auto &face = faces_.front();
        const auto order = sorted(face);
        const std::size_t header = 12 + 16 * order.size();
        std::vector<std::uint8_t> out(header, 0);
        std::map<std::size_t, std::uint32_t> where;
        append_tables(out, order, where);
        // head.checkSumAdjustment makes the whole font sum to 0xB1B0AFBA.
        const auto head = find(face, kHead);
        const bool adjust = head && table(*head).size() >= 12;
        if (adjust) set32(out, where.at(*head) + 8, 0);
        write_directory(out, 0, face, order, where);
        if (adjust) set32(out, where.at(*head) + 8, 0xb1b0afbau - checksum(out));
        return out;
    }

    std::vector<std::uint8_t> write_collection() const {
        std::vector<std::uint8_t> out;
        put32(out, kCollection);
        put32(out, 0x00010000);
        put32(out, static_cast<std::uint32_t>(faces_.size()));
        const std::size_t offsets_at = out.size();
        out.resize(out.size() + 4 * faces_.size(), 0);
        std::vector<std::size_t> directory_at;
        for (const auto &face : faces_) {
            directory_at.push_back(out.size());
            out.resize(padded(out.size() + 12 + 16 * face.tables.size()), 0);
        }
        std::map<std::size_t, std::uint32_t> where;
        for (const auto &face : faces_) append_tables(out, sorted(face), where);
        for (std::size_t f = 0; f < faces_.size(); ++f) {
            set32(out, offsets_at + 4 * f, static_cast<std::uint32_t>(directory_at[f]));
            write_directory(out, directory_at[f], faces_[f], sorted(faces_[f]), where);
        }
        return out;
    }

    std::span<const std::uint8_t> file_;
    std::uint32_t flavor_ = 0;
    std::vector<Entry> entries_;
    std::vector<Face> faces_;
    std::vector<std::uint8_t> stream_;
    std::map<std::size_t, std::vector<std::uint8_t>> rebuilt_;
    std::map<std::size_t, Glyphs> glyphs_;
};

} // namespace

bool is_woff2(std::span<const std::uint8_t> bytes) noexcept {
    return bytes.size() >= 4 && bytes[0] == 'w' && bytes[1] == 'O' && bytes[2] == 'F' && bytes[3] == '2';
}

std::vector<std::uint8_t> decode_woff2(std::span<const std::uint8_t> file) { return Decoder(file).run(); }

} // namespace glyphometry::sfnt
