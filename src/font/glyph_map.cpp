#include <glyphometry/font.hpp>
#include "sfnt_cmap.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace glyphometry {

struct GlyphMap::Impl {
    using Kind = sfnt::CmapIndex::Kind;
    using Page = std::array<GlyphId, 256>;
    // Page zero is the missing glyph for every unassigned block.
    std::vector<std::uint16_t> index;
    std::vector<Page> pages;

    explicit Impl(const sfnt::CmapIndex &source) {
        const auto &ranges = source.ranges;
        if (ranges.empty())
            return;
        index.resize(1 + (ranges.back().last >> 8));
        std::size_t blocks = 1;
        for (const auto &range : ranges)
            for (auto i = range.first >> 8; i <= (range.last >> 8); ++i)
                if (!index[i])
                    index[i] = static_cast<std::uint16_t>(blocks++);
        // Unicode has 4352 blocks. Even a format 13 last-resort font
        // cannot overflow the page numbers or allocate over 4353 pages.
        pages.resize(blocks);
        for (const auto &range : ranges) {
            for (auto first = range.first; first <= range.last;) {
                auto &page = pages[index[first >> 8]];
                const auto count = std::min(256u - (first & 255u), range.last - first + 1);
                auto *dst = page.data() + (first & 255u);
                if (range.kind == Kind::indexed)
                    std::copy_n(source.glyphs.data() + (range.start + first - range.first), count, dst);
                else if (range.kind == Kind::constant)
                    std::fill_n(dst, count, range.start);
                else
                    for (unsigned i = 0; i < count; ++i)
                        dst[i] = static_cast<GlyphId>(range.start + first - range.first + i);
                first += count;
            }
        }
    }

    GlyphId get(std::uint32_t cp) const noexcept {
        const auto block = cp >> 8;
        return block < index.size() ? pages[index[block]][cp & 255] : 0;
    }
};

GlyphMap::GlyphMap(const sfnt::CmapIndex &index) : impl_(std::make_shared<Impl>(index)) {}
GlyphMap FontCoverage::compile() const { return GlyphMap(*index_); }
GlyphId GlyphMap::lookup(std::uint32_t scalar) const noexcept { return impl_->get(scalar); }

void GlyphMap::lookup(std::span<const char32_t> text, std::span<GlyphId> output) const {
    if (text.size() != output.size())
        throw std::invalid_argument("Expected one glyph ID per code point");
    const auto &map = *impl_;
    for (std::size_t i = 0; i < text.size(); ++i)
        output[i] = map.get(text[i]);
}

std::size_t GlyphMap::storage_bytes() const noexcept {
    return impl_->index.size() * sizeof(std::uint16_t) + impl_->pages.size() * sizeof(Impl::Page);
}

} // namespace glyphometry
