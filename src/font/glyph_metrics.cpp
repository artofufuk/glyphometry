#include <glyphometry/metrics.hpp>

#include "axes.hpp"
#include "hvar.hpp"
#include <glyphometry/font.hpp>
#include <glyphometry/variable.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace glyphometry {
namespace {

using sfnt::Bytes;

std::int32_t nearest(const Rational &value) {
    const double rounded = std::round(value.convert_to<double>());
    if (std::abs(rounded) > 0x3FFFFFFF)
        throw Unsupported("Glyph metric exceeds the coordinate range");
    return static_cast<std::int32_t>(rounded);
}

// hmtx or vmtx: an advance and a bearing for the first glyphs, then bearings
// for glyphs that share the last advance.
struct SideMetrics {
    Bytes table;
    std::size_t long_metrics;

    static std::optional<SideMetrics> read(const FontFace &face, std::string_view header, std::string_view metrics) {
        const auto head = face.table(header), table = face.table(metrics);
        if (!head || !table)
            return std::nullopt;
        const std::size_t count = Bytes{*head}.u16(34);
        if (!count || count > face.glyph_count())
            sfnt::invalid(std::string(header) + " metric count");
        return SideMetrics{{*table}, count};
    }
    std::uint16_t advance(std::size_t glyph) const { return table.u16(4 * std::min(glyph, long_metrics - 1)); }
    std::int16_t bearing(std::size_t glyph) const {
        return table.i16(glyph < long_metrics ? 4 * glyph + 2 : 2 * (long_metrics + glyph));
    }
};

// Delta sets of HVAR or VVAR at one location.
struct Deltas {
    sfnt::Hvar table;
    sfnt::StoreInstance at;

    Deltas(Bytes bytes, std::span<const Rational> normalized, const std::string &name)
        : table(bytes, static_cast<unsigned>(normalized.size()), name), at(table.store(), normalized) {}
    std::int32_t advance(GlyphId glyph) const { return at.rounded(table.index(glyph)); }
};

} // namespace

struct GlyphMetrics::Impl {
    FontFace face;
    std::vector<Rational> normalized;
    bool moved = false; // away from the default location
    SideMetrics horizontal;
    std::optional<SideMetrics> vertical;
    std::optional<Deltas> hvar, vvar;
    std::optional<sfnt::DeltaIndexMap> origin_map; // VVAR's map for VORG
    LineMetrics line;
    // Opened when a glyph's outline or phantom points are first needed.
    std::optional<Font> font;
    std::optional<VariableFont> variable;

    std::optional<Bytes> table(std::string_view tag) const {
        const auto view = face.table(tag);
        return view ? std::optional(Bytes{*view}) : std::nullopt;
    }

    static SideMetrics required(const FontFace &face) {
        auto metrics = SideMetrics::read(face, "hhea", "hmtx");
        if (!metrics)
            sfnt::invalid("missing hhea or hmtx");
        return *metrics;
    }

    Impl(const FontFace &source, const AxisLocation &location)
        : face(source), horizontal(required(source)), vertical(SideMetrics::read(source, "vhea", "vmtx")),
          line(FontMetrics(source, location).line) {
        const auto fvar = table("fvar");
        if (!fvar || fvar->u16(8) == 0)
            return;
        normalized = sfnt::read_axes(*fvar, table("avar")).normalize_tags(location);
        moved = std::any_of(normalized.begin(), normalized.end(), [](const Rational &x) { return x != 0; });
        if (!moved)
            return;
        if (const auto bytes = table("HVAR"))
            hvar.emplace(*bytes, normalized, "HVAR");
        if (const auto bytes = table("VVAR")) {
            vvar.emplace(*bytes, normalized, "VVAR");
            if (const auto map = bytes->u32(20))
                origin_map.emplace(bytes->tail(map), "VVAR");
        }
    }

    void check(GlyphId glyph) const {
        if (glyph >= face.glyph_count())
            throw std::out_of_range("Glyph ID is outside the font inventory");
    }

    const Font &outlines() {
        if (!font)
            font = face.font();
        return *font;
    }
    const VariableFont &variations() {
        if (!variable)
            variable.emplace(outlines());
        return *variable;
    }

    std::int32_t advance(GlyphId glyph) {
        check(glyph);
        const std::int32_t stored = horizontal.advance(glyph);
        if (!moved)
            return stored;
        return hvar ? stored + hvar->advance(glyph) : nearest(variations().advance_at(glyph, normalized));
    }

    std::int32_t vertical_advance(GlyphId glyph) {
        check(glyph);
        if (!vertical)
            return nearest(line.ascender - line.descender);
        const std::int32_t stored = vertical->advance(glyph);
        if (!moved)
            return stored;
        if (vvar)
            return stored + vvar->advance(glyph);
        const auto phantom = variations().phantom_deltas(glyph, normalized);
        return nearest(stored + phantom[2].y - phantom[3].y);
    }

    std::int32_t vertical_origin(GlyphId glyph) {
        check(glyph);
        if (const auto vorg = table("VORG"))
            return stored_origin(*vorg, glyph);
        if (vertical && table("glyf")) {
            // The top phantom point: the stored top of the glyph and its bearing.
            const auto stored = stored_box(glyph).value_or(GlyphBox{});
            const std::int32_t top = stored.y_max + vertical->bearing(glyph);
            return !moved ? top : nearest(top + variations().phantom_deltas(glyph, normalized)[2].y);
        }
        // Centered between the ascender and the descender.
        const auto drawn = box(glyph).value_or(GlyphBox{});
        const auto space = nearest(line.ascender - line.descender) - (drawn.y_max - drawn.y_min);
        return drawn.y_max + (space >> 1);
    }

    std::int32_t stored_origin(Bytes vorg, GlyphId glyph) const {
        std::int32_t origin = vorg.i16(4);
        std::size_t low = 0, high = vorg.u16(6);
        while (low < high) {
            const auto middle = (low + high) / 2;
            const auto found = vorg.u16(8 + middle * 4);
            if (found == glyph) {
                origin = vorg.i16(10 + middle * 4);
                break;
            }
            (found < glyph ? low : high) = found < glyph ? middle + 1 : middle;
        }
        return origin_map ? origin + vvar->at.rounded(origin_map->at(glyph)) : origin;
    }

    // The box in the header of a glyf glyph.
    std::optional<GlyphBox> stored_box(GlyphId glyph) const {
        const auto glyf = table("glyf"), loca = table("loca"), head = table("head");
        if (!glyf || !loca || !head)
            sfnt::invalid("glyf without loca or head");
        const bool wide = head->u16(50) != 0;
        const std::size_t start = wide ? loca->u32(4 * glyph) : 2u * loca->u16(2 * glyph);
        const std::size_t end = wide ? loca->u32(4 * glyph + 4) : 2u * loca->u16(2 * glyph + 2);
        if (end <= start)
            return std::nullopt;
        return GlyphBox{glyf->i16(start + 2), glyf->i16(start + 4), glyf->i16(start + 6), glyf->i16(start + 8)};
    }

    std::optional<GlyphBox> box(GlyphId glyph) {
        check(glyph);
        if (!moved && table("glyf"))
            return stored_box(glyph);
        const auto outline = moved ? variations().outline_at(glyph, normalized)
                             : outlines().is_variable()
                                 ? variations().outline_at(glyph, normalized)
                                 : outlines().stored_outline(glyph);
        const Point *first = nullptr;
        Point low, high;
        for (const auto &contour : outline.contours)
            for (const auto &segment : contour)
                for (const auto &p : segment) {
                    if (!first) {
                        first = &p;
                        low = high = p;
                    }
                    low = {std::min(low.x, p.x), std::min(low.y, p.y)};
                    high = {std::max(high.x, p.x), std::max(high.y, p.y)};
                }
        if (!first)
            return std::nullopt;
        return GlyphBox{nearest(low.x), nearest(low.y), nearest(high.x), nearest(high.y)};
    }
};

GlyphMetrics::GlyphMetrics(const FontFace &face, const AxisLocation &location)
    : impl_(std::make_shared<Impl>(face, location)) {}
std::int32_t GlyphMetrics::advance(GlyphId glyph) const { return impl_->advance(glyph); }
std::int32_t GlyphMetrics::vertical_advance(GlyphId glyph) const { return impl_->vertical_advance(glyph); }
std::int32_t GlyphMetrics::vertical_origin(GlyphId glyph) const { return impl_->vertical_origin(glyph); }
std::optional<GlyphBox> GlyphMetrics::box(GlyphId glyph) const { return impl_->box(glyph); }
const std::vector<Rational> &GlyphMetrics::normalized() const noexcept { return impl_->normalized; }

} // namespace glyphometry
