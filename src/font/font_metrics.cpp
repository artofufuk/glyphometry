#include <glyphometry/metrics.hpp>

#include "axes.hpp"
#include "variation_store.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>
#include <stdexcept>

namespace glyphometry {
namespace {

using sfnt::Bytes;
using sfnt::DeltaIndex;

std::optional<Bytes> find(const FontFace &face, std::string_view tag) {
    const auto table = face.table(tag);
    return table ? std::optional(Bytes{*table}) : std::nullopt;
}

// The deltas that MVAR has for font-wide values at one location.
class MetricDeltas {
  public:
    MetricDeltas(const FontFace &face, const AxisLocation &location) {
        const auto fvar = find(face, "fvar");
        // An empty axis array makes a static font.
        if (!fvar || fvar->u16(8) == 0) {
            if (!location.empty())
                throw std::invalid_argument("A static font has no axes");
            return;
        }
        const auto space = sfnt::read_axes(*fvar, find(face, "avar"));
        normalized_ = space.normalize_tags(location);
        const auto mvar = find(face, "MVAR");
        if (!mvar || mvar->u16(8) == 0 || mvar->u16(10) == 0)
            return;
        if (mvar->u16(0) != 1 || mvar->u16(6) < 8)
            throw Unsupported("Unsupported MVAR version");
        records_ = *mvar;
        store_.emplace(mvar->tail(mvar->u16(10)), static_cast<unsigned>(space.axes().size()), "MVAR");
    }

    Rational operator()(std::string_view tag) const {
        if (!store_)
            return 0;
        const std::size_t size = records_.u16(6), count = records_.u16(8);
        for (std::size_t i = 0; i < count; ++i) {
            const auto at = 12 + i * size;
            const DeltaIndex index{records_.u16(at + 4), records_.u16(at + 6)};
            if (records_.string(at, 4) == tag)
                return store_->contains(index) ? store_->delta(index, normalized_) : Rational(0);
        }
        return 0;
    }

  private:
    std::vector<Rational> normalized_;
    Bytes records_{};
    std::optional<sfnt::VariationStore> store_;
};

} // namespace

FontMetrics::FontMetrics(const FontFace &face, const AxisLocation &location) : units_per_em(face.units_per_em()) {
    const MetricDeltas delta(face, location);
    const auto head = find(face, "head");
    for (std::size_t i = 0; head && i < box.size(); ++i)
        box[i] = head->i16(36 + i * 2);
    if (const auto table = find(face, "hhea"))
        hhea = {table->i16(4), table->i16(6), table->i16(8)};

    bool prefer_typographic = false;
    if (const auto os2 = find(face, "OS/2"); os2 && os2->size() >= 68) {
        const auto version = os2->u16(0);
        weight_class = os2->u16(4);
        width_class = os2->u16(6);
        strikeout = {os2->i16(28) + delta("stro"), os2->i16(26) + delta("strs")};
        // Early Apple fonts end before the line metrics.
        if (os2->size() >= 78) {
            typographic = {os2->i16(68) + delta("hasc"), os2->i16(70) + delta("hdsc"), os2->i16(72) + delta("hlgp")};
            win_ascent = os2->u16(74) + delta("hcla");
            win_descent = os2->u16(76) + delta("hcld");
            prefer_typographic = os2->u16(62) & 0x80;
        }
        if (version >= 2 && os2->size() >= 90) {
            x_height = os2->i16(86) + delta("xhgt");
            cap_height = os2->i16(88) + delta("cpht");
        }
    }
    // MVAR names a single set of line metrics, which moves both tables.
    hhea.ascender += delta("hasc");
    hhea.descender += delta("hdsc");
    hhea.line_gap += delta("hlgp");
    const bool no_hhea = hhea.ascender == 0 && hhea.descender == 0;
    line = typographic && (prefer_typographic || no_hhea) ? *typographic : hhea;

    if (const auto post = find(face, "post"); post && post->size() >= 16) {
        italic_angle = Rational(static_cast<std::int32_t>(post->u32(4)), 65536);
        underline = {post->i16(8) + delta("undo"), post->i16(10) + delta("unds")};
        fixed_pitch = post->u32(12) != 0;
    }
}

} // namespace glyphometry
