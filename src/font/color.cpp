#include <glyphometry/color.hpp>

#include "axes.hpp"
#include "color_tables.hpp"
#include "deflate.hpp"
#include "table_writer.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace glyphometry {
namespace sfnt {

Palettes::Palettes(Bytes table) {
    constexpr std::size_t color_size = 4;
    constexpr unsigned unnamed = 0xFFFF;
    const auto version = table.u16(0);
    if (version > 1)
        throw Unsupported("Unsupported CPAL version");
    const std::size_t entries = table.u16(2), count = table.u16(4), stored = table.u16(6);
    const auto colors = table.slice(table.u32(8), stored * color_size);
    const auto lists = 12 + 2 * count;
    table.require(0, lists + (version ? 12 : 0));
    const std::size_t types = version ? table.u32(lists) : 0, names = version ? table.u32(lists + 4) : 0,
                      entry_list = version ? table.u32(lists + 8) : 0;
    const auto name = [&](std::size_t list, std::size_t i) -> std::optional<unsigned> {
        const unsigned id = list ? table.u16(list + 2 * i) : unnamed;
        return id == unnamed ? std::nullopt : std::optional(id);
    };
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t first = table.u16(12 + 2 * i);
        if (first + entries > stored)
            invalid("CPAL palette beyond the colors");
        ColorPalette palette;
        for (auto at = first * color_size; at < (first + entries) * color_size; at += color_size)
            palette.colors.push_back({colors.u8(at + 2), colors.u8(at + 1), colors.u8(at), colors.u8(at + 3)});
        const auto type = types ? table.u32(types + 4 * i) : 0;
        palette.for_light_background = type & 1;
        palette.for_dark_background = type & 2;
        palette.name = name(names, i);
        palettes.push_back(std::move(palette));
    }
    for (std::size_t i = 0; i < entries; ++i)
        entry_names.push_back(name(entry_list, i));
}

SvgDocuments::SvgDocuments(Bytes table, unsigned glyph_count) : glyph_count_(glyph_count) {
    constexpr std::size_t record_size = 12;
    if (table.u16(0) != 0)
        throw Unsupported("Unsupported SVG table version");
    const auto offset = table.u32(2);
    if (offset < 10 || table.u32(6) != 0)
        invalid("SVG table header");
    list_ = table.tail(offset);
    count_ = list_.u16(0);
    if (!count_)
        invalid("empty SVG document list");
    list_.require(2, record_size * count_);
    unsigned next = 0;
    for (unsigned i = 0; i < count_; ++i) {
        const auto record = 2 + record_size * i;
        const unsigned first = list_.u16(record), last = list_.u16(record + 2);
        const auto start = list_.u32(record + 4), length = list_.u32(record + 8);
        if (first < next || first > last || last >= glyph_count)
            invalid("SVG glyph range");
        if (start < 2 + record_size * count_ || !length)
            invalid("SVG document extent");
        list_.require(start, length);
        next = last + 1;
    }
}

std::vector<bool> SvgDocuments::coverage() const {
    std::vector<bool> covered(glyph_count_);
    for (unsigned i = 0; i < count_; ++i)
        std::fill(covered.begin() + list_.u16(2 + 12 * i), covered.begin() + list_.u16(4 + 12 * i) + 1, true);
    return covered;
}

std::optional<std::string> SvgDocuments::document(GlyphId glyph) const {
    constexpr std::size_t max_size = std::size_t{64} << 20;
    for (unsigned i = 0; i < count_; ++i) {
        const auto record = 2 + 12 * i;
        if (glyph < list_.u16(record) || glyph > list_.u16(record + 2))
            continue;
        const auto stored = list_.slice(list_.u32(record + 4), list_.u32(record + 8)).data;
        if (stored.size() > 2 && stored[0] == 0x1F && stored[1] == 0x8B) {
            const auto text = deflate::decode_gzip(stored, max_size);
            return std::string(text.begin(), text.end());
        }
        return std::string(stored.begin(), stored.end());
    }
    return std::nullopt;
}

std::vector<std::uint8_t> SvgDocuments::subset(const std::vector<bool> &glyphs) const {
    std::vector<std::size_t> kept;
    for (unsigned i = 0; i < count_; ++i) {
        const auto first = glyphs.begin() + list_.u16(2 + 12 * i), last = glyphs.begin() + list_.u16(4 + 12 * i);
        if (std::find(first, last + 1, true) != last + 1)
            kept.push_back(2 + std::size_t{12} * i);
    }
    if (kept.empty())
        return {};
    detail::TableWriter out, documents;
    out.u16(0);
    out.u32(10);
    out.u32(0);
    out.u16(kept.size());
    for (const auto record : kept) {
        const auto document = list_.slice(list_.u32(record + 4), list_.u32(record + 8)).data;
        out.bytes(list_.slice(record, 4).data);
        out.u32(2 + 12 * kept.size() + documents.size());
        out.u32(document.size());
        documents.bytes(document);
    }
    out.bytes(documents.take());
    return out.take();
}

} // namespace sfnt

struct ColorFont::Impl {
    FontFace face;
    sfnt::Palettes colors;
    std::optional<sfnt::ColorLayers> layers;
    std::optional<sfnt::StoreInstance> deltas;
    std::optional<sfnt::Pictures> pictures;
    std::optional<sfnt::SvgDocuments> svg;
    std::vector<unsigned> sizes;
    std::vector<bool> covered;

    static sfnt::Palettes read_palettes(const FontFace &face) {
        // Fonts whose layers all use the color of the text have no CPAL.
        static constexpr std::uint8_t none[12]{};
        const auto table = face.table("CPAL");
        return sfnt::Palettes({table ? *table : std::span<const std::uint8_t>(none)});
    }

    Impl(const FontFace &source, const AxisLocation &location) : face(source), colors(read_palettes(face)) {
        const auto table = [&](std::string_view tag) -> std::optional<sfnt::Bytes> {
            const auto view = face.table(tag);
            return view ? std::optional(sfnt::Bytes{*view}) : std::nullopt;
        };
        std::vector<Rational> normalized;
        if (const auto fvar = table("fvar"))
            normalized = sfnt::read_axes(*fvar, table("avar")).normalize_tags(location);
        else if (!location.empty())
            throw std::invalid_argument("A static font has no axes");
        const auto glyphs = face.glyph_count();
        if (const auto colr = table("COLR")) {
            layers.emplace(*colr, glyphs, static_cast<unsigned>(normalized.size()));
            if (layers->store())
                deltas.emplace(*layers->store(), normalized);
        }
        const auto index = table("CBLC"), data = table("CBDT");
        if (index && data)
            pictures.emplace(*index, *data, glyphs);
        else if (const auto sbix = table("sbix"))
            pictures.emplace(*sbix, glyphs);
        if (const auto documents = table("SVG "))
            svg.emplace(*documents, glyphs);
        if (pictures)
            sizes = pictures->sizes();
        sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
        covered = sfnt::color_coverage(table, glyphs);
    }

    void check(GlyphId glyph) const {
        if (glyph >= face.glyph_count())
            throw std::out_of_range("Glyph ID is outside the font inventory");
    }
};

ColorFont::ColorFont(const FontFace &face, const AxisLocation &location)
    : impl_(std::make_shared<Impl>(face, location)) {}

const std::vector<ColorPalette> &ColorFont::palettes() const noexcept { return impl_->colors.palettes; }
const std::vector<std::optional<unsigned>> &ColorFont::entry_names() const noexcept {
    return impl_->colors.entry_names;
}

Color ColorFont::resolve(const PaletteColor &color, std::size_t palette, Color text) const {
    auto out = text;
    if (color.entry != PaletteColor::text_color)
        out = palettes().at(palette).colors.at(color.entry);
    out.alpha = static_cast<std::uint8_t>(std::lround(out.alpha * std::clamp(color.alpha, 0.0, 1.0)));
    return out;
}

bool ColorFont::describes(GlyphId glyph) const {
    impl_->check(glyph);
    return !impl_->covered.empty() && impl_->covered[glyph];
}

std::vector<ColorLayer> ColorFont::layers(GlyphId glyph) const {
    impl_->check(glyph);
    return impl_->layers ? impl_->layers->layers(glyph) : std::vector<ColorLayer>{};
}

std::optional<Paint> ColorFont::paint(GlyphId glyph) const {
    impl_->check(glyph);
    return impl_->layers ? impl_->layers->paint(glyph, impl_->deltas ? &*impl_->deltas : nullptr) : std::nullopt;
}

const std::vector<unsigned> &ColorFont::picture_sizes() const noexcept { return impl_->sizes; }

std::optional<GlyphPicture> ColorFont::picture(GlyphId glyph, unsigned pixels_per_em) const {
    impl_->check(glyph);
    return impl_->pictures ? impl_->pictures->find(glyph, pixels_per_em) : std::nullopt;
}

std::optional<std::string> ColorFont::svg(GlyphId glyph) const {
    impl_->check(glyph);
    return impl_->svg ? impl_->svg->document(glyph) : std::nullopt;
}

} // namespace glyphometry
