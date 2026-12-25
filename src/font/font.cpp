#include <glyphometry/font.hpp>
#include "cff.hpp"
#include "glyf.hpp"
#include "variable_tables.hpp"
#include "sfnt_cmap.hpp"
#include "sfnt_file.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string_view>
#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace glyphometry {
namespace {
using sfnt::Bytes;
using sfnt::Cursor;
using sfnt::invalid;

// An SVG table can cover a small subset of an otherwise ordinary face.
// Validate only the index. Never parse or decompress document contents.
std::vector<bool> svg_coverage(Bytes table, unsigned glyph_count) {
    if (table.u16(0) != 0) throw Unsupported("Unsupported SVG table version");
    const auto offset = table.u32(2);
    if (offset < 10 || table.u32(6) != 0) invalid("SVG table header");
    const auto list = table.tail(offset);
    const unsigned count = list.u16(0);
    if (!count) invalid("empty SVG document list");
    list.require(2, 12 * count);
    std::vector<bool> covered(glyph_count);
    unsigned next = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto record = 2 + 12 * i;
        const unsigned first = list.u16(record), last = list.u16(record + 2);
        const auto start = list.u32(record + 4), length = list.u32(record + 8);
        if (first < next || first > last || last >= glyph_count) invalid("SVG glyph range");
        if (start < 2 + 12 * count || !length) invalid("SVG document extent");
        list.require(start, length);
        next = last + 1;
        std::fill(covered.begin() + first, covered.begin() + next, true);
    }
    return covered;
}

std::string fallback_name(unsigned gid) {
    if (!gid) return ".notdef";
    std::string name = "glyph00000";
    for (auto pos = name.size(); gid; gid /= 10)
        name[--pos] = static_cast<char>('0' + gid % 10);
    return name;
}

// Check a Pascal string without reading past its containing table.
bool valid_name(std::span<const std::uint8_t> tail, std::size_t length) {
#if defined(__aarch64__) && defined(__ARM_NEON)
    // Unsigned subtraction maps printable bytes into [0, 93]. Mask
    // lanes beyond the length byte's count before reducing the block.
    constexpr std::uint8_t lanes[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    while (tail.size() >= 16) {
        const auto v = vsubq_u8(vld1q_u8(tail.data()), vdupq_n_u8(0x21));
        const auto active = vcltq_u8(vld1q_u8(lanes), vdupq_n_u8(static_cast<std::uint8_t>(length)));
        const auto ok = vmaxvq_u8(vandq_u8(v, active)) <= 0x7e - 0x21;
        if (!ok || length <= 16)
            return ok;
        tail = tail.subspan(16);
        length -= 16;
    }
#endif
    // Each 7-bit lane sets bit 7 on adding 95 iff the byte is at least
    // 33, and on adding one iff it is 127. Reject original high bits too.
    constexpr auto ones = std::uint64_t{0x0101010101010101};
    constexpr auto high = ones * 128;
    while (length && tail.size() >= 8) {
        std::uint64_t word;
        std::memcpy(&word, tail.data(), sizeof word);
        const auto ascii = word & ~high;
        const auto bad = (word | (ascii + ones) | ~(ascii + 95 * ones)) & high;
        if (length < 8) {
            const auto shift = (8 - length) * 8;
            if constexpr (std::endian::native == std::endian::little)
                return (bad << shift) == 0;
            else if constexpr (std::endian::native == std::endian::big)
                return (bad >> shift) == 0;
            else
                break;
        }
        if (bad)
            return false;
        tail = tail.subspan(8);
        length -= 8;
    }
    const auto rest = tail.first(length);
    return std::all_of(rest.begin(), rest.end(), [](auto c) { return c >= 0x21 && c <= 0x7e; });
}

// Validate all referenced names at open time. The index holds views into
// immutable font bytes. Owning strings are needed only for names().
struct PostNames {
    Bytes post{};
    std::size_t custom_count{};
    static constexpr const char *standard[] = {
#include "post_names.inc"
    };
    static_assert(std::size(standard) == 258);

    void read(Bytes b, unsigned n) {
        const auto version = b.u32(0);
        if (version == 0x10000) {
            if (n > std::size(standard)) return;
        } else if (version == 0x25000) {
            if (b.u16(32) != n) invalid("post glyph count");
            for (unsigned i = 0; i < n; ++i) {
                const int index = static_cast<int>(i) + static_cast<std::int8_t>(b.u8(34 + i));
                if (index < 0 || index >= 258) invalid("post name index");
            }
        } else if (version == 0x20000) {
            if (b.u16(32) != n) invalid("post glyph count");
            const auto ids = b.slice(34, 2 * n).data;
            unsigned highest = 0;
            for (unsigned i = 0; i < n; ++i)
                highest = std::max(highest, (unsigned(ids[2 * i]) << 8) | ids[2 * i + 1]);
            if (highest >= std::size(standard)) {
                custom_count = highest + 1 - std::size(standard);
                auto rest = b.tail(34 + n * 2).data;
                for (std::size_t i = 0; i < custom_count; ++i) {
                    if (rest.empty() || !rest[0] || rest[0] >= rest.size())
                        invalid("invalid PostScript glyph name length");
                    if (!valid_name(rest.subspan(1), rest[0]))
                        invalid("invalid PostScript glyph name");
                    rest = rest.subspan(rest[0] + 1);
                }
            }
        } else {
            return;
        }
        post = b;
    }

    std::vector<std::string> decode(unsigned n) const {
        std::vector<std::string> result;
        if (!post.size()) return result;
        const auto version = post.u32(0);
        std::vector<std::string_view> custom;
        custom.reserve(custom_count);
        std::size_t pos = 34 + n * 2;
        for (std::size_t i = 0; i < custom_count; ++i) {
            const auto length = post.u8(pos++);
            const auto name = post.slice(pos, length).data;
            custom.emplace_back(reinterpret_cast<const char *>(name.data()), length);
            pos += length;
        }
        result.reserve(n);
        for (unsigned i = 0; i < n; ++i) {
            unsigned index = i;
            if (version == 0x25000)
                index = static_cast<unsigned>(static_cast<int>(i) + static_cast<std::int8_t>(post.u8(34 + i)));
            else if (version == 0x20000)
                index = post.u16(34 + 2 * i);
            if (index < std::size(standard))
                result.emplace_back(standard[index]);
            else
                result.emplace_back(custom[index - std::size(standard)]);
        }
        return result;
    }
};

bool distinct(const std::vector<std::string> &names) {
    std::vector<std::string_view> order(names.begin(), names.end());
    std::sort(order.begin(), order.end());
    return std::adjacent_find(order.begin(), order.end()) == order.end();
}

struct GlyphLayout {
    sfnt::GlyphOffsets offsets;
    sfnt::Bearings bearings;
};

template <class Table> GlyphLayout read_layout(const Table &table, unsigned count) {
    const auto format = table("head").i16(50);
    if (format != 0 && format != 1)
        invalid("loca format");
    const auto metrics = table("hhea").u16(34);
    if (!metrics || metrics > count)
        invalid("hhea numberOfHMetrics");
    const auto hmtx = table("hmtx");
    hmtx.require(0, 2 * (metrics + count));
    return {sfnt::GlyphOffsets(table("loca"), count + 1, format != 0, table("glyf").size()),
            {hmtx, metrics, count}};
}

template <class Find>
sfnt::VariableTables variation_tables(const Find &find, const GlyphLayout &layout) {
    const auto fvar = find("fvar"), gvar = find("gvar"), glyf = find("glyf");
    if (!fvar || !glyf || !gvar)
        throw Unsupported("Expected a variable TrueType font with fvar, glyf and gvar");
    for (const auto *tag : {"COLR", "CBDT", "EBDT", "sbix", "SVG ", "VARC"})
        if (find(tag))
            throw Unsupported("Color, bitmap, SVG and VARC variable fonts are unsupported");
    return {*fvar, *gvar, *glyf, find("avar"), find("HVAR"), layout.offsets, layout.bearings};
}

constexpr std::size_t max_component_depth = 32;

struct Expansion {
    std::vector<Contour> contours;
    std::vector<GlyphId> ancestors;
    std::vector<Point> stored;
    std::size_t glyphs = 1, points = 0;
    ComponentGraph *graph;

    explicit Expansion(ComponentGraph *graph) : graph(graph) {}

    std::vector<sfnt::Component> components(Bytes glyph) {
        Cursor cursor{glyph, 10};
        std::vector<sfnt::Component> parts;
        bool instructions = false;
        do {
            // Charge each child at decode time, including pending siblings.
            if (++glyphs > 4096)
                throw Unsupported("Expanded glyph exceeds component budget");
            parts.push_back(sfnt::read_component(cursor));
            instructions |= (parts.back().flags & 0x100) != 0;
        } while (parts.back().flags & 0x20);
        if (instructions)
            cursor.skip(cursor.u16());
        return parts;
    }

    std::optional<std::size_t> record(const sfnt::Component &part, std::optional<std::size_t> parent,
                                      unsigned ordinal) const {
        if (!graph)
            return std::nullopt;
        ComponentInstance instance;
        instance.source_gid = part.id;
        if (parent)
            instance.path = graph->instances[*parent].path;
        instance.path.push_back(ordinal);
        instance.contour_begin = contours.size();
        instance.flags = part.flags;
        if (part.flags & 2)
            instance.encoded_offset = part.encoded_offset;
        else
            instance.attachment = PointAttachment{static_cast<std::uint16_t>(part.parent_point),
                                                  static_cast<std::uint16_t>(part.child_point)};
        graph->instances.push_back(std::move(instance));
        return graph->instances.size() - 1;
    }

    // A parent's translation may depend on one of its descendants. Finish
    // the accumulated transforms in preorder once all local poses are known.
    void place_graph(int shift) const {
        graph->root_placement.dx = shift;
        std::array<const Affine *, max_component_depth + 1> stack{&graph->root_placement};
        for (auto &instance : graph->instances) {
            const auto depth = instance.path.size();
            instance.placed = compose(*stack[depth - 1], instance.local);
            stack[depth] = &instance.placed;
        }
    }
};

Affine placement(const sfnt::Component &part, std::span<const Point> parent, std::span<const Point> child) {
    if (part.flags & 2)
        return part.placed();
    if (part.parent_point >= parent.size() || part.child_point >= child.size())
        throw Unsupported("Point attachment outside stored outline points");
    // The child point is transformed before matching. Neither the offset
    // scaling flags nor the child's horizontal origin enter this subtraction.
    auto t = part.transform;
    const auto &target = parent[part.parent_point];
    const auto anchor = t.apply(child[part.child_point]);
    t.dx = target.x - anchor.x;
    t.dy = target.y - anchor.y;
    return t;
}

}

struct Font::Impl {
    // Keep the backing storage alive for every table view below.
    sfnt::Snapshot snapshot{};
    std::optional<FontFace> retained;
    Bytes bytes;
    std::optional<sfnt::Directory> directory;
    const sfnt::Directory &tables;
    unsigned upem, count;
    std::string limited;
    sfnt::CmapIndex index;
    PostNames post;
    bool variable = false;
    mutable std::once_flag digest_once, names_once, mapping_once;
    mutable std::string digest;
    mutable std::map<Mapping, GlyphId> mapping;
    mutable std::vector<std::string> names;
    mutable bool stored = false;
    std::optional<detail::Cff> cff;
    std::optional<detail::Cff2> cff2;
    sfnt::GlyphOffsets offsets;
    sfnt::Bearings bearings;
    std::vector<bool> svg;

    void check_glyph(GlyphId id) const {
        if (id >= count) throw std::out_of_range("Glyph ID is outside the font inventory");
        if (!limited.empty()) throw Unsupported(limited);
        if (!svg.empty() && svg[id]) throw Unsupported("Glyph has an SVG description");
    }

    // Outlines at the default location, which CFF tables hold for all glyphs.
    std::optional<Outline> cff_outline(GlyphId id) const {
        if (cff) return cff->outline(id);
        if (cff2) return cff2->outline(id, {});
        return std::nullopt;
    }

    Bytes table(std::string_view tag) const {
        const auto &record = tables.require(tag);
        return bytes.slice(record.offset, record.length);
    }
    explicit Impl(sfnt::Snapshot owner)
        : snapshot(std::move(owner)), bytes(snapshot.bytes()),
          directory(std::in_place, bytes, bytes.size()), tables(*directory) {
        read();
    }
    explicit Impl(FontFace face)
        : retained(std::move(face)), bytes{retained->single_bytes()}, tables(retained->directory()) {
        read();
    }

    void read() {
        auto head = table("head");
        count = table("maxp").u16(4);
        upem = head.u16(18);
        if (!count || upem < 16 || upem > 16384) invalid("invalid glyph count or units per em");
        if (tables.contains("cmap")) index = sfnt::index_cmap(table("cmap"), count);
        if (tables.contains("fvar")) {
            const auto fvar = table("fvar");
            // An empty axis array in fvar 1.0 makes this a static font.
            variable = fvar.size() < 16 || fvar.u32(0) != 0x00010000 || fvar.u16(8) != 0;
        }
        if (variable) limited = "Supply a static instance with fixed axes";
        else if (tables.contains("COLR") ||
                 tables.contains("sbix") || tables.contains("CBDT") || tables.contains("EBDT"))
            limited = "Color, bitmap and layered fonts are unsupported";
        else if (tables.contains("SVG ")) {
            try {
                svg = svg_coverage(table("SVG "), count);
            } catch (const Unsupported& e) { limited = e.what(); }
        }
        if (tables.contains("glyf")) {
            const auto layout = read_layout([this](auto tag) { return table(tag); }, count);
            offsets = layout.offsets;
            bearings = layout.bearings;
        } else if (tables.contains("CFF ") && limited.empty()) {
            try {
                cff.emplace(table("CFF ").data, upem, count);
                if (cff->has_stored_names() && cff->names().size() != count) invalid("glyph name count");
            } catch (const Unsupported& e) { limited = e.what(); }
        } else if (tables.contains("CFF2") && limited.empty()) {
            try {
                cff2.emplace(table("CFF2").data, upem, count, 0);
            } catch (const Unsupported& e) { limited = e.what(); }
        } else if (limited.empty()) limited = "TrueType or CFF outlines required";

        if ((!cff || !cff->has_stored_names()) && tables.contains("post"))
            post.read(table("post"), count);
    }

    void prepare_names() const {
        std::call_once(names_once, [this] {
            auto result = cff && cff->has_stored_names() ? cff->names() : post.decode(count);
            const bool unique = !result.empty() && distinct(result);
            if (!unique) {
                result.clear();
                result.reserve(count);
                for (unsigned i = 0; i < count; ++i)
                    result.push_back(fallback_name(i));
            }
            names = std::move(result);
            stored = unique;
        });
    }

    // Flatten in the stored glyf coordinate system. The return value is the
    // translation from that system into this glyph's horizontal origin frame.
    int draw(GlyphId id, Expansion &out, bool retain, std::optional<std::size_t> parent) const {
        if (id >= count) invalid("composite glyph id");
        auto &ancestors = out.ancestors;
        if (ancestors.size() > max_component_depth)
            throw Unsupported("Expanded glyph exceeds component budget");
        if (std::find(ancestors.begin(), ancestors.end(), id) != ancestors.end())
            invalid("cyclic component");
        const auto glyph = table("glyf").slice(offsets[id], offsets[id + 1] - offsets[id]);
        if (glyph.size() == 0)
            return bearings[id];
        glyph.require(0, 10);
        const auto contours = glyph.i16(0);
        int origin_shift = bearings[id] - glyph.i16(2);
        if (contours >= 0) {
            auto simple = sfnt::read_simple(glyph, contours, out.points);
            sfnt::append_contours(simple, out.contours, false);
            if (retain)
                out.stored.insert(out.stored.end(), std::make_move_iterator(simple.points.begin()),
                                  std::make_move_iterator(simple.points.end()));
            return origin_shift;
        }
        if (contours != -1) invalid("unknown glyph contour count");
        if (out.graph && ancestors.empty())
            out.graph->evidence = GraphEvidence::stored_components;
        ancestors.push_back(id);
        const auto parts = out.components(glyph);
        // Implied midpoints and discarded degenerate contours change path
        // numbering. Keep the original points only for subtrees that need them.
        const bool need_points = retain || std::any_of(parts.begin(), parts.end(),
                                                        [](const auto &p) { return !(p.flags & 2); });
        const auto first = out.stored.size();
        unsigned ordinal = 0;
        for (const auto &part : parts) {
            const auto node = out.record(part, parent, ordinal++);
            const auto start = out.contours.size();
            const auto before = out.stored.size();
            const auto child_shift = draw(part.id, out, need_points, node);
            if (part.flags & 0x200)
                origin_shift = child_shift;

            auto points = std::span(out.stored);
            const auto child = points.subspan(before);
            const auto t = placement(part, points.subspan(first, before - first), child);
            if (node) {
                auto &instance = out.graph->instances[*node];
                instance.local = t;
                instance.contour_end = out.contours.size();
            }
            for (auto &p : child)
                p = t.apply(p);
            for (auto &contour : std::span(out.contours).subspan(start))
                for (auto &segment : contour)
                    for (auto &p : segment)
                        p = t.apply(p);
        }
        if (!retain)
            out.stored.resize(first);
        ancestors.pop_back();
        return origin_shift;
    }

    Outline glyf_outline(GlyphId id, ComponentGraph *graph = nullptr) const {
        Expansion out(graph);
        const int shift = draw(id, out, false, std::nullopt);
        if (shift)
            for (auto &contour : out.contours)
                for (auto &segment : contour)
                    for (auto &point : segment)
                        point.x += shift;
        if (graph)
            out.place_graph(shift);
        Outline result;
        result.units_per_em = upem;
        result.contours = std::move(out.contours);
        return result;
    }
};

std::optional<Bytes> sfnt::VariableReader::table(const Font &font, std::string_view tag) {
    const auto &source = *font.impl_;
    if (const auto *entry = source.tables.find(tag))
        return source.bytes.slice(entry->offset, entry->length);
    return std::nullopt;
}

sfnt::VariableTables sfnt::VariableReader::open(const Font &font) {
    const auto &source = *font.impl_;
    if (!font.is_variable())
        throw Unsupported("Expected a variable TrueType font with fvar, glyf and gvar");
    return variation_tables([&](std::string_view tag) { return table(font, tag); }, {source.offsets, source.bearings});
}

sfnt::VariableTables sfnt::VariableReader::open(const FontFace &face) {
    const auto find = [&](std::string_view tag) -> std::optional<Bytes> {
        if (const auto view = face.table(tag))
            return Bytes{*view};
        return std::nullopt;
    };
    if (!find("glyf"))
        throw Unsupported("Expected a variable TrueType font with glyf");
    const auto required = [&](std::string_view tag) {
        const auto value = find(tag);
        if (!value)
            invalid("missing " + std::string(tag));
        return *value;
    };
    return variation_tables(find, read_layout(required, face.glyph_count()));
}

unsigned Font::default_advance(GlyphId id) const {
    if (id >= glyph_count())
        throw std::out_of_range("Glyph ID is outside the font inventory");
    const unsigned count = impl_->table("hhea").u16(34);
    if (!count || count > glyph_count())
        invalid("hhea numberOfHMetrics");
    return impl_->table("hmtx").u16(4 * std::min<unsigned>(id, count - 1));
}

Font::Font(const std::filesystem::path& path) : impl_(std::make_shared<Impl>(sfnt::load_font(path))) {}
Font::Font(std::span<const std::uint8_t> bytes) : impl_(std::make_shared<Impl>(sfnt::copy_font(bytes))) {}
Font::Font(FontFace face) : impl_(std::make_shared<Impl>(std::move(face))) {}
unsigned Font::units_per_em() const { return impl_->upem; }
std::size_t Font::glyph_count() const { return impl_->count; }
std::optional<GlyphId> Font::glyph_id(std::uint32_t scalar) const noexcept {
    return impl_->index.lookup(scalar);
}
GlyphMap Font::compile_map() const { return GlyphMap(impl_->index); }
const std::map<Mapping, GlyphId>& Font::mappings() const {
    std::call_once(impl_->mapping_once, [this] { impl_->mapping = impl_->index.materialize(); });
    return impl_->mapping;
}
const std::vector<std::string>& Font::names() const {
    impl_->prepare_names();
    return impl_->names;
}
bool Font::is_variable() const noexcept { return impl_->variable; }
bool Font::has_stored_names() const {
    impl_->prepare_names();
    return impl_->stored;
}
const std::string& Font::limitation() const { return impl_->limited; }
const std::string& Font::sha256() const {
    std::call_once(impl_->digest_once, [this] { impl_->digest = detail::sha256(impl_->bytes.data); });
    return impl_->digest;
}

Outline Font::outline(GlyphId id) const {
    impl_->check_glyph(id);
    if (auto outline = impl_->cff_outline(id)) return std::move(*outline);
    return impl_->glyf_outline(id);
}
SourcedOutline Font::sourced_outline(GlyphId id, SelectionContext selection) const {
    if (selection.method != "explicit_gid" || !selection.axis_location.empty())
        throw std::invalid_argument("Font selection requires an explicit GID in a static font");
    impl_->check_glyph(id);
    GlyphSource source;
    source.selection = std::move(selection);
    source.sha256 = sha256();
    source.gid = id;
    source.format = impl_->cff ? SourceFormat::cff1 : impl_->cff2 ? SourceFormat::cff2 : SourceFormat::truetype_glyf;
    if (has_stored_names()) source.stored_name = names().at(id);
    for (const auto& [mapping, gid] : mappings())
        if (gid == id) source.unicode_mappings.push_back(mapping);
    ComponentGraph graph;
    Outline outline;
    if (auto stored = impl_->cff_outline(id)) {
        outline = std::move(*stored);
    } else {
        graph.evidence = GraphEvidence::simple_glyph;
        outline = impl_->glyf_outline(id, &graph);
    }
    return SourcedOutline(std::move(outline), std::move(source), std::move(graph));
}
}
