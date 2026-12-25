#include "woff2.hpp"

#include "brotli.hpp"
#include "glyf_writer.hpp"
#include "sfnt_build.hpp"
#include "sfnt_file.hpp"
#include "sfnt_layout.hpp"

#include <glyphometry/font.hpp>

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <string>

// WOFF2 as the W3C WOFF File Format 2.0 recommendation describes it: the
// header and table directory (section 4), the collection directory (4.3),
// the glyf and loca transform (5.1 to 5.3) and the hmtx transform (5.4).

namespace glyphometry::sfnt {
namespace {

using namespace detail;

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
    std::uint16_t u16() { return load_u16(take(2), 0); }
    std::int16_t i16() { return static_cast<std::int16_t>(u16()); }
    std::uint32_t u32() { return load_u32(take(4), 0); }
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

std::uint16_t get16(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 2 > b.size()) bad("table too short");
    return load_u16(b, at);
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

// Section 5.2: the point after (x, y) in the triplet encoding.
GlyfPoint next_point(std::uint8_t flag, Reader &glyphs, std::int32_t x, std::int32_t y) {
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

bool bit(std::span<const std::uint8_t> bitmap, std::size_t i) { return bitmap[i >> 3] & (0x80u >> (i & 7)); }

// Section 5.1: seven streams that hold one kind of data for all glyphs.
class GlyfTransform {
public:
    explicit GlyfTransform(std::span<const std::uint8_t> data) {
        Reader header(data, "glyf transform header");
        (void)header.u16(); // reserved
        const auto options = header.u16();
        count_ = header.u16();
        index_format_ = header.u16();
        if (index_format_ > 1) bad("glyf transform index format");
        if (options & ~1u) bad("glyf transform option flags");
        const std::array<std::pair<Reader *, const char *>, 7> streams{{
            {&contours_, "contour counts"},
            {&point_counts_, "point counts"},
            {&flags_, "flags"},
            {&coordinates_, "glyph data"},
            {&composites_, "composites"},
            {&boxes_, "bounding boxes"},
            {&instructions_, "instructions"},
        }};
        std::array<std::uint32_t, streams.size()> sizes{};
        for (auto &size : sizes) size = header.u32();
        for (std::size_t i = 0; i < streams.size(); ++i)
            *streams[i].first = Reader(header.take(sizes[i]), streams[i].second);
        if (options & 1) overlap_bitmap_ = header.take((count_ + 7) / 8);
        box_bitmap_ = boxes_.take(4 * ((std::size_t{count_} + 31) / 32));
    }

    Glyphs rebuild(std::uint32_t loca_length) {
        if (loca_length != (count_ + 1) * (index_format_ ? 4u : 2u)) bad("loca length does not match the glyph count");
        Glyphs out;
        out.index_format = index_format_;
        std::vector<std::uint32_t> starts;
        starts.reserve(count_ + 1);
        for (unsigned g = 0; g < count_; ++g) {
            starts.push_back(static_cast<std::uint32_t>(out.glyf.size()));
            out.x_min.push_back(append_glyph(out.glyf, g));
            out.glyf.resize(sfnt_padded(out.glyf.size()));
            if (out.glyf.size() > max_font_bytes) bad("glyf larger than the size limit");
        }
        starts.push_back(static_cast<std::uint32_t>(out.glyf.size()));
        if (!index_format_ && out.glyf.size() > 0x1fffe) bad("glyf too large for short loca offsets");
        for (auto start : starts) {
            if (index_format_) append_u32(out.loca, start);
            else append_u16(out.loca, start / 2);
        }
        return out;
    }

private:
    using Box = std::array<std::int16_t, 4>;

    // Appends a glyph and returns its smallest x, or 0 for an empty one.
    std::int16_t append_glyph(std::vector<std::uint8_t> &out, unsigned g) {
        const auto contours = contours_.i16();
        std::optional<Box> box;
        if (bit(box_bitmap_, g)) {
            box.emplace();
            for (auto &edge : *box) edge = boxes_.i16();
        }
        if (contours == 0) {
            if (box) bad("bounding box for an empty glyph");
            return 0;
        }
        if (contours > 0) return append_simple(out, contours, box, !overlap_bitmap_.empty() && bit(overlap_bitmap_, g));
        if (contours != -1) bad("negative contour count other than -1");
        if (!box) bad("composite glyph without a bounding box");
        append_composite(out, *box);
        return box->front();
    }

    void append_composite(std::vector<std::uint8_t> &out, const Box &box) {
        Reader components = composites_;
        bool with_instructions = false;
        std::uint16_t flags;
        do {
            flags = composites_.u16();
            with_instructions |= (flags & kHaveInstructions) != 0;
            std::size_t size = 2 + ((flags & kArgsAreWords) ? 4 : 2);
            if (flags & kHaveScale) size += 2;
            else if (flags & kHaveXYScale) size += 4;
            else if (flags & kHaveTwoByTwo) size += 8;
            (void)composites_.take(size);
        } while (flags & kMoreComponents);
        const auto body = components.take(composites_.position() - components.position());
        append_u16(out, 0xffff);
        for (auto edge : box) append_u16(out, static_cast<std::uint16_t>(edge));
        out.insert(out.end(), body.begin(), body.end());
        if (with_instructions) {
            const auto length = coordinates_.uint255();
            const auto code = instructions_.take(length);
            append_u16(out, length);
            out.insert(out.end(), code.begin(), code.end());
        }
    }

    std::int16_t append_simple(std::vector<std::uint8_t> &out, int contours, const std::optional<Box> &box, bool overlap) {
        glyph_.ends.clear();
        std::uint32_t total = 0;
        for (int c = 0; c < contours; ++c) {
            const auto n = point_counts_.uint255();
            if (n == 0) bad("contour without points");
            total += n;
            if (total > 0xffff) bad("too many points in a glyph");
            glyph_.ends.push_back(static_cast<std::uint16_t>(total - 1));
        }
        const auto fits16 = [](std::int32_t v) { return v >= -32768 && v <= 32767; };
        glyph_.points.clear();
        glyph_.points.reserve(total);
        GlyfPoint p;
        for (std::uint32_t i = 0; i < total; ++i) {
            p = next_point(flags_.u8(), coordinates_, p.x, p.y);
            if (!fits16(p.x) || !fits16(p.y)) bad("glyf coordinate outside 16 bits");
            glyph_.points.push_back(p);
        }
        glyph_.instructions = instructions_.take(coordinates_.uint255());
        glyph_.box = box ? *box : bounds(glyph_.points);
        glyph_.overlap = overlap;
        if (!append_simple_glyph(out, glyph_, 2)) bad("glyf point step outside 16 bits");
        return glyph_.box.front();
    }

    static Box bounds(std::span<const GlyfPoint> points) {
        const auto [left, right] = std::ranges::minmax(points, {}, &GlyfPoint::x);
        const auto [bottom, top] = std::ranges::minmax(points, {}, &GlyfPoint::y);
        return {static_cast<std::int16_t>(left.x), static_cast<std::int16_t>(bottom.y),
                static_cast<std::int16_t>(right.x), static_cast<std::int16_t>(top.y)};
    }

    unsigned count_ = 0, index_format_ = 0;
    Reader contours_, point_counts_, flags_, coordinates_, composites_, boxes_, instructions_;
    std::span<const std::uint8_t> overlap_bitmap_, box_bitmap_;
    detail::SimpleGlyph glyph_; // reused, so that its vectors keep their storage
};

// Section 5.4: advances are stored, side bearings may be left out where
// they equal the glyph's smallest x.
std::vector<std::uint8_t> reconstruct_hmtx(std::span<const std::uint8_t> data, std::uint32_t orig_length,
                                           std::span<const std::int16_t> x_min, unsigned metrics) {
    const auto count = x_min.size();
    if (!metrics || metrics > count) bad("hhea numberOfHMetrics outside the glyph count");
    if (orig_length != 4 * metrics + 2 * (count - metrics)) bad("hmtx length does not match the glyph count");
    Reader in(data, "hmtx transform");
    const auto flags = in.u8();
    if ((flags & ~3u) || !(flags & 3)) bad("hmtx transform flags");
    std::vector<std::uint16_t> advances(metrics);
    for (auto &a : advances) a = in.u16();
    std::vector<std::int16_t> bearings(count);
    for (std::size_t g = 0; g < metrics; ++g) bearings[g] = (flags & 1) ? x_min[g] : in.i16();
    for (std::size_t g = metrics; g < count; ++g) bearings[g] = (flags & 2) ? x_min[g] : in.i16();
    if (in.left()) bad("hmtx transform longer than its data");
    std::vector<std::uint8_t> out;
    out.reserve(orig_length);
    for (std::size_t g = 0; g < count; ++g) {
        if (g < metrics) append_u16(out, advances[g]);
        append_u16(out, static_cast<std::uint16_t>(bearings[g]));
    }
    return out;
}

// The smallest x of every glyph of a glyf table that is stored as it is.
std::vector<std::int16_t> stored_x_min(std::span<const std::uint8_t> glyf, std::span<const std::uint8_t> loca,
                                       unsigned index_format, std::size_t count) {
    if (index_format > 1) bad("head index format");
    const GlyphOffsets offsets({loca}, count + 1, index_format != 0, glyf.size());
    std::vector<std::int16_t> out(count);
    for (std::size_t g = 0; g < count; ++g)
        if (offsets[g + 1] > offsets[g]) out[g] = static_cast<std::int16_t>(get16(glyf, offsets[g] + 2));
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
            const auto glyf = find(face, kGlyf), loca = find(face, kLoca), hmtx = find(face, kHmtx);
            const bool rebuild_metrics = hmtx && entries_[*hmtx].transformed && !rebuilt_.count(*hmtx);
            if (glyf.has_value() != loca.has_value()) bad("glyf without loca or loca without glyf");
            if (!glyf) {
                if (rebuild_metrics) bad("transformed hmtx without glyf");
                continue;
            }
            if (entries_[*glyf].transformed != entries_[*loca].transformed)
                bad("glyf and loca with different transforms");
            if (!entries_[*glyf].transformed && !rebuild_metrics) continue;
            const auto head = find(face, kHead), maxp = find(face, kMaxp);
            if (!head || !maxp) bad("glyf font without head or maxp");
            const unsigned count = get16(table(*maxp), 4), index_format = get16(table(*head), 50);
            std::vector<std::int16_t> stored_bearings;
            std::span<const std::int16_t> x_min;
            if (entries_[*glyf].transformed) {
                const auto &glyphs = rebuild_glyphs(*glyf, *loca);
                if (count != glyphs.x_min.size()) bad("glyf transform glyph count does not match maxp");
                if (index_format != glyphs.index_format) bad("glyf transform index format does not match head");
                x_min = glyphs.x_min;
            } else {
                stored_bearings = stored_x_min(table(*glyf), table(*loca), index_format, count);
                x_min = stored_bearings;
            }
            if (rebuild_metrics) {
                const auto hhea = find(face, kHhea);
                if (!hhea) bad("hmtx without hhea");
                const auto &e = entries_[*hmtx];
                rebuilt_[*hmtx] = reconstruct_hmtx(stored(e), e.orig_length, x_min, get16(table(*hhea), 34));
            }
        }
        for (std::size_t i = 0; i < entries_.size(); ++i)
            if (entries_[i].transformed && !rebuilt_.count(i) && entries_[i].tag != kLoca)
                bad("transformed table that no font uses");
    }

    // Fonts of a collection may share the tables, which are rebuilt once.
    const Glyphs &rebuild_glyphs(std::size_t glyf, std::size_t loca) {
        const auto known = glyphs_.find(glyf);
        if (known != glyphs_.end()) {
            if (rebuilt_[loca] != known->second.loca) bad("glyf paired with different loca tables");
            return known->second;
        }
        auto built = GlyfTransform(stored(entries_[glyf])).rebuild(entries_[loca].orig_length);
        if (const auto done = rebuilt_.find(loca); done != rebuilt_.end() && done->second != built.loca)
            bad("loca shared by different glyf tables");
        rebuilt_[glyf] = built.glyf;
        rebuilt_[loca] = built.loca;
        return glyphs_.emplace(glyf, std::move(built)).first->second;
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
            if (sfnt_padded(data.size()) > max_font_bytes - out.size()) bad("rebuilt font exceeds the size limit");
            where[i] = static_cast<std::uint32_t>(out.size());
            out.insert(out.end(), data.begin(), data.end());
            out.resize(sfnt_padded(out.size()), 0);
        }
    }

    // Writes the table directory of one face at `at`, with checksums of the
    // table data as it stands in `out`.
    void write_directory(std::vector<std::uint8_t> &out, std::size_t at, const Face &face,
                         const std::vector<std::size_t> &order, const std::map<std::size_t, std::uint32_t> &where) const {
        store_sfnt_header(out, at, face.flavor, static_cast<unsigned>(order.size()));
        auto record = at + sfnt_header_size;
        for (auto i : order) {
            const auto offset = where.at(i);
            const auto length = static_cast<std::uint32_t>(table(i).size());
            const auto sum = sfnt_checksum(std::span<const std::uint8_t>(out).subspan(offset, length));
            store_sfnt_record(out, record, {entries_[i].tag, sum, offset, length});
            record += sfnt_record_size;
        }
    }

    std::vector<std::uint8_t> write_font() const {
        std::vector<TableBytes> tables;
        for (const auto i : sorted(faces_.front())) tables.push_back({entries_[i].tag, table(i)});
        return build_sfnt(faces_.front().flavor, std::move(tables));
    }

    std::vector<std::uint8_t> write_collection() const {
        std::vector<std::uint8_t> out;
        append_u32(out, kCollection);
        append_u32(out, 0x00010000);
        append_u32(out, static_cast<std::uint32_t>(faces_.size()));
        const std::size_t offsets_at = out.size();
        out.resize(out.size() + 4 * faces_.size(), 0);
        std::vector<std::size_t> directory_at;
        for (const auto &face : faces_) {
            directory_at.push_back(out.size());
            out.resize(sfnt_padded(out.size() + sfnt_header_size + sfnt_record_size * face.tables.size()), 0);
        }
        std::map<std::size_t, std::uint32_t> where;
        for (const auto &face : faces_) append_tables(out, sorted(face), where);
        for (std::size_t f = 0; f < faces_.size(); ++f) {
            store_u32(out, offsets_at + 4 * f, static_cast<std::uint32_t>(directory_at[f]));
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
