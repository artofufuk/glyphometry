#include <glyphometry/font.hpp>
#include "cff.hpp"
#include "glyf.hpp"
#include "variable_tables.hpp"
#include "sfnt_cmap.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <set>
#include <sstream>

namespace glyphometry {
namespace {
using sfnt::Bytes;
using sfnt::Cursor;
using sfnt::invalid;
constexpr std::size_t max_font_bytes = 128 * 1024 * 1024;

std::vector<std::uint8_t> copy_font(std::span<const std::uint8_t> bytes) {
    if (bytes.empty() || bytes.size() > max_font_bytes) invalid("empty font or file exceeds size limit");
    return {bytes.begin(), bytes.end()};
}

std::vector<std::uint8_t> load(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) throw std::runtime_error("Cannot open font: " + path.string());
    auto size = in.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(max_font_bytes)) invalid("empty font or file exceeds size limit");
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(data.data()), size)) invalid("font read failed");
    return data;
}

std::map<std::string, Bytes> directory(Bytes font) {
    auto tag = font.u32(0);
    if (tag != 0x00010000 && tag != 0x4f54544f && tag != 0x74727565)
        invalid("expected a single uncompressed sfnt");
    std::map<std::string, Bytes> tables;
    for (unsigned i = 0, n = font.u16(4); i < n; ++i) {
        const auto rec = 12 + i * 16;
        auto bytes = font.slice(font.u32(rec + 8), font.u32(rec + 12));
        if (!tables.emplace(font.string(rec, 4), bytes).second) invalid("duplicate sfnt table");
    }
    return tables;
}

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
    std::ostringstream stream;
    stream << "glyph" << std::setfill('0') << std::setw(5) << gid;
    return stream.str();
}

std::vector<std::string> post_names(Bytes b, unsigned n) {
    static constexpr const char* standard[] = {
#include "post_names.inc"
    };
    static_assert(std::size(standard) == 258);
    std::vector<std::string> names;
    names.reserve(n);
    auto version = b.u32(0);
    if (version == 0x10000) {
        if (n > std::size(standard)) return {};
        for (unsigned i = 0; i < n; ++i) names.emplace_back(standard[i]);
    } else if (version == 0x25000) {
        if (b.u16(32) != n) invalid("post glyph count");
        for (unsigned i = 0; i < n; ++i) {
            int index = static_cast<int>(i) + static_cast<std::int8_t>(b.u8(34 + i));
            if (index < 0 || index >= 258) invalid("post name index");
            names.emplace_back(standard[index]);
        }
    } else if (version == 0x20000) {
        if (b.u16(32) != n) invalid("post glyph count");
        std::vector<std::string> custom;
        std::size_t pos = 34 + n * 2;
        for (unsigned i = 0; i < n; ++i) {
            auto index = b.u16(34 + i * 2);
            if (index < std::size(standard)) { names.emplace_back(standard[index]); continue; }
            std::size_t j = index - std::size(standard);
            while (j >= custom.size()) {
                auto len = b.u8(pos++);
                auto name = b.string(pos, len);
                pos += len;
                if (name.empty() || std::any_of(name.begin(), name.end(), [](unsigned char c) {
                        return c < 0x21 || c > 0x7e;
                    })) invalid("invalid PostScript glyph name");
                custom.push_back(std::move(name));
            }
            names.push_back(custom[j]);
        }
    }
    return names;
}

struct Budget { unsigned glyphs = 0; std::size_t points = 0; };

}

struct Font::Impl {
    std::vector<std::uint8_t> data;
    std::map<std::string, Bytes> tables;
    unsigned upem, count;
    std::string digest, limited;
    std::map<Mapping, GlyphId> mapping;
    std::vector<std::string> names;
    bool stored = false, variable = false;
    std::optional<detail::Cff> cff;
    std::vector<std::uint32_t> offsets;
    std::vector<std::int16_t> bearings;
    std::vector<bool> svg;

    void check_glyph(GlyphId id) const {
        if (id >= count) throw std::out_of_range("Glyph ID is outside the font inventory");
        if (!limited.empty()) throw Unsupported(limited);
        if (!svg.empty() && svg[id]) throw Unsupported("Glyph has an SVG description");
    }

    Bytes table(const std::string& tag) const {
        auto it = tables.find(tag);
        if (it == tables.end()) invalid("missing " + tag);
        return it->second;
    }
    explicit Impl(std::vector<std::uint8_t> bytes) : data(std::move(bytes)), tables(directory({data})) {
        digest = detail::sha256(data);
        auto head = table("head");
        count = table("maxp").u16(4);
        upem = head.u16(18);
        if (!count || upem < 16 || upem > 16384) invalid("invalid glyph count or units per em");
        if (tables.contains("cmap")) mapping = sfnt::read_cmap(table("cmap"), count);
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
            auto loca = table("loca"), glyf = table("glyf");
            auto format = head.i16(50);
            if (format != 0 && format != 1) invalid("loca format");
            for (unsigned i = 0; i <= count; ++i) {
                auto offset = format ? loca.u32(i*4) : loca.u16(i*2)*2u;
                if (offset > glyf.size() || (i && offset < offsets.back())) invalid("invalid loca offset");
                offsets.push_back(offset);
            }
            auto n_metrics = table("hhea").u16(34);
            if (!n_metrics || n_metrics > count) invalid("hhea numberOfHMetrics");
            auto hmtx = table("hmtx");
            for (unsigned i = 0; i < count; ++i) {
                std::size_t pos = i < n_metrics ? 4*i + 2 : 4*n_metrics + 2*(i-n_metrics);
                bearings.push_back(hmtx.i16(pos));
            }
        } else if (tables.contains("CFF ") && limited.empty()) {
            try {
                cff.emplace(table("CFF ").data, upem, count);
                if (cff->has_stored_names()) names = cff->names();
            } catch (const Unsupported& e) { limited = e.what(); }
        } else if (limited.empty()) limited = "Static TrueType or CFF outlines required";

        if (names.empty() && tables.contains("post")) names = post_names(table("post"), count);
        if (!names.empty() && names.size() != count) invalid("glyph name count");
        stored = !names.empty() && std::set<std::string>(names.begin(), names.end()).size() == count;
        if (!stored) {
            names.clear();
            for (unsigned i = 0; i < count; ++i) names.push_back(fallback_name(i));
        }
    }

    // Flatten in the stored glyf coordinate system. The return value is the
    // translation from that system into this glyph's horizontal origin frame.
    int draw(GlyphId id, std::vector<GlyphId>& ancestors, Budget& budget,
              std::vector<Contour>& out, ComponentGraph* graph = nullptr,
              std::optional<std::size_t> parent = std::nullopt) const {
        if (id >= count) invalid("composite glyph id");
        if (++budget.glyphs > 4096 || ancestors.size() > 32)
            throw Unsupported("Expanded glyph exceeds component budget");
        if (std::find(ancestors.begin(), ancestors.end(), id) != ancestors.end()) invalid("cyclic component");
        auto g = table("glyf").slice(offsets[id], offsets[id+1]-offsets[id]);
        if (g.size() == 0) return bearings[id];
        auto contours = g.i16(0);
        g.require(0, 10);
        int origin_shift = bearings[id] - g.i16(2);
        if (graph && ancestors.empty()) {
            graph->evidence = contours < 0 ? GraphEvidence::stored_components : GraphEvidence::simple_glyph;
        }
        if (contours >= 0) {
            sfnt::append_contours(sfnt::read_simple(g, contours, budget.points), out, false);
            return origin_shift;
        }
        if (contours != -1) invalid("unknown glyph contour count");
        ancestors.push_back(id);
        Cursor cursor{g, 10};
        unsigned flags, ordinal = 0;
        bool instructions = false;
        do {
            const auto component = sfnt::read_component(cursor);
            flags = component.flags;
            const auto child = component.id;
            if (!(flags & 2)) throw Unsupported("TrueType point-attached component");
            const auto t = component.placed();
            auto start = out.size();
            std::optional<std::size_t> node;
            if (graph) {
                ComponentInstance instance;
                instance.source_gid = child;
                if (parent) instance.path = graph->instances[*parent].path;
                instance.path.push_back(ordinal);
                instance.local = t;
                instance.placed = compose(parent ? graph->instances[*parent].placed : graph->root_placement, t);
                instance.contour_begin = start;
                instance.flags = flags;
                instance.encoded_offset = component.encoded_offset;
                node = graph->instances.size();
                graph->instances.push_back(std::move(instance));
            }
            ++ordinal;
            int child_shift = draw(child, ancestors, budget, out, graph, node);
            if (flags & 0x200) origin_shift = child_shift;
            if (node) graph->instances[*node].contour_end = out.size();
            for (std::size_t i = start; i < out.size(); ++i) {
                for (auto& segment : out[i])
                    for (auto& p : segment) p = t.apply(p);
            }
            instructions = instructions || (flags & 0x100);
        } while (flags & 0x20);
        if (instructions) cursor.skip(cursor.u16());
        ancestors.pop_back();
        return origin_shift;
    }

    Outline glyf_outline(GlyphId id, ComponentGraph* graph = nullptr) const {
        Outline result;
        result.units_per_em = upem;
        Budget budget;
        std::vector<GlyphId> ancestors;
        int shift = draw(id, ancestors, budget, result.contours, graph);
        if (shift) {
            for (auto& contour : result.contours)
                for (auto& segment : contour)
                    for (auto& point : segment) point.x += shift;
            if (graph) {
                graph->root_placement.dx = shift;
                for (auto& instance : graph->instances) instance.placed.dx += shift;
            }
        }
        return result;
    }
};

sfnt::VariableTables sfnt::VariableReader::open(const Font &font) {
    const auto &source = *font.impl_;
    if (!font.is_variable() || !source.tables.contains("glyf") || !source.tables.contains("gvar"))
        throw Unsupported("Expected a variable TrueType font with fvar, glyf and gvar");
    for (const auto *tag : {"COLR", "CBDT", "EBDT", "sbix", "SVG ", "VARC"})
        if (source.tables.contains(tag))
            throw Unsupported("Color, bitmap, SVG and VARC variable fonts are unsupported");
    VariableTables tables{source.table("fvar"), source.table("gvar"), source.table("glyf"),
                          std::nullopt, std::nullopt, source.offsets, source.bearings};
    if (source.tables.contains("avar"))
        tables.avar = source.table("avar");
    if (source.tables.contains("HVAR"))
        tables.hvar = source.table("HVAR");
    return tables;
}

unsigned Font::default_advance(GlyphId id) const {
    if (id >= glyph_count())
        throw std::out_of_range("Glyph ID is outside the font inventory");
    const unsigned count = impl_->table("hhea").u16(34);
    if (!count || count > glyph_count())
        invalid("hhea numberOfHMetrics");
    return impl_->table("hmtx").u16(4 * std::min<unsigned>(id, count - 1));
}

Font::Font(const std::filesystem::path& path) : impl_(std::make_shared<Impl>(load(path))) {}
Font::Font(std::span<const std::uint8_t> bytes) : impl_(std::make_shared<Impl>(copy_font(bytes))) {}
unsigned Font::units_per_em() const { return impl_->upem; }
std::size_t Font::glyph_count() const { return impl_->count; }
const std::map<Mapping, GlyphId>& Font::mappings() const { return impl_->mapping; }
const std::vector<std::string>& Font::names() const { return impl_->names; }
bool Font::is_variable() const noexcept { return impl_->variable; }
bool Font::has_stored_names() const { return impl_->stored; }
const std::string& Font::limitation() const { return impl_->limited; }
const std::string& Font::sha256() const { return impl_->digest; }

Outline Font::outline(GlyphId id) const {
    impl_->check_glyph(id);
    if (impl_->cff) return impl_->cff->outline(id);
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
    source.format = impl_->cff ? SourceFormat::cff1 : SourceFormat::truetype_glyf;
    if (has_stored_names()) source.stored_name = names().at(id);
    for (const auto& [mapping, gid] : mappings())
        if (gid == id) source.unicode_mappings.push_back(mapping);
    ComponentGraph graph;
    Outline outline;
    if (impl_->cff) {
        outline = impl_->cff->outline(id);
    } else {
        graph.evidence = GraphEvidence::simple_glyph;
        outline = impl_->glyf_outline(id, &graph);
    }
    return SourcedOutline(std::move(outline), std::move(source), std::move(graph));
}
}
