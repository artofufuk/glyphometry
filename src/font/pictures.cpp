#include "color_tables.hpp"

#include "table_writer.hpp"
#include <glyphometry/font.hpp>

#include <algorithm>

namespace glyphometry::sfnt {
namespace {

constexpr std::size_t strike_size = 48, range_size = 8, big_metrics = 8;

// The size of a PNG stands in its first chunk.
void read_png_size(GlyphPicture &picture) {
    const Bytes png{picture.data};
    constexpr std::uint8_t signature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    if (png.size() < 24 || !std::equal(std::begin(signature), std::end(signature), png.data.begin()))
        return;
    picture.width = png.u32(16);
    picture.height = png.u32(20);
}

} // namespace

Pictures::Pictures(Bytes index, Bytes data, unsigned glyph_count)
    : index_(index), data_(data), glyph_count_(glyph_count), sbix_(false) {
    if ((index.u16(0) != 2 && index.u16(0) != 3) || data.u16(0) != index.u16(0))
        throw Unsupported("Unsupported version of the bitmap tables");
    const std::size_t strikes = index.u32(4);
    if (strikes > index.size() / strike_size)
        invalid("CBLC strikes");
    std::size_t budget = index.size() / range_size; // subtables never share their ranges
    for (std::size_t i = 0; i < strikes; ++i) {
        const auto record = 8 + i * strike_size;
        const std::size_t ranges = index.u32(record), count = index.u32(record + 8);
        Strike strike{index.u8(record + 45), {}, {}, record};
        if (count > budget)
            invalid("CBLC subtables");
        budget -= count;
        const auto list = index.tail(ranges);
        for (std::size_t k = 0; k < count; ++k) {
            const unsigned first = list.u16(k * range_size), last = list.u16(k * range_size + 2);
            const std::size_t offset = list.u32(k * range_size + 4);
            if (first > last || last >= glyph_count)
                invalid("CBLC glyph range");
            strike.subtables.push_back({first, last, list.tail(offset), ranges + offset});
        }
        strikes_.push_back(std::move(strike));
    }
    std::stable_sort(strikes_.begin(), strikes_.end(),
                     [](const auto &a, const auto &b) { return a.pixels_per_em < b.pixels_per_em; });
    for (const auto &strike : strikes_)
        sizes_.push_back(strike.pixels_per_em);
}

Pictures::Pictures(Bytes sbix, unsigned glyph_count) : index_(sbix), glyph_count_(glyph_count), sbix_(true) {
    if (sbix.u16(0) != 1)
        throw Unsupported("Unsupported sbix table version");
    const std::size_t count = sbix.u32(4);
    if (count > sbix.size() / 4)
        invalid("sbix strikes");
    for (std::size_t i = 0; i < count; ++i) {
        const auto strike = sbix.tail(sbix.u32(8 + 4 * i));
        strike.require(4, 4 * (std::size_t{glyph_count} + 1));
        strikes_.push_back({strike.u16(0), strike, {}, 0});
    }
    std::stable_sort(strikes_.begin(), strikes_.end(),
                     [](const auto &a, const auto &b) { return a.pixels_per_em < b.pixels_per_em; });
    for (const auto &strike : strikes_)
        sizes_.push_back(strike.pixels_per_em);
}

// Where the picture of a glyph lies in CBDT, or in the strike for sbix.
std::optional<Pictures::Entry> Pictures::entry(const Strike &strike, GlyphId glyph) const {
    if (sbix_) {
        const std::size_t start = strike.glyphs.u32(4 + 4 * glyph), end = strike.glyphs.u32(8 + 4 * glyph);
        if (start == end)
            return std::nullopt;
        if (start > end || end - start < 8)
            invalid("sbix glyph data");
        return Entry{start, end - start, 0, 0};
    }
    for (const auto &table : strike.subtables) {
        if (glyph < table.first || glyph > table.last)
            continue;
        const auto &b = table.bytes;
        const unsigned index_format = b.u16(0), format = b.u16(2);
        const std::size_t base = b.u32(4), k = glyph - table.first;
        const auto between = [&](std::size_t start, std::size_t end) -> std::optional<Entry> {
            if (start > end)
                invalid("CBLC offsets");
            if (start == end)
                return std::nullopt;
            return Entry{base + start, end - start, format, 0};
        };
        // The pairs of format 4 and the glyphs of format 5 are sorted.
        const auto find = [&](std::size_t at, std::size_t size) -> std::optional<std::size_t> {
            std::size_t low = 0, high = b.u32(at);
            b.require(at + 4, std::min<std::size_t>(high, b.size()) * size);
            while (low < high) {
                const auto middle = low + (high - low) / 2;
                const auto id = b.u16(at + 4 + middle * size);
                if (id == glyph)
                    return middle;
                (id < glyph ? low : high) = id < glyph ? middle + 1 : middle;
            }
            return std::nullopt;
        };
        std::optional<Entry> found;
        switch (index_format) {
        case 1: found = between(b.u32(8 + 4 * k), b.u32(12 + 4 * k)); break;
        case 2: found = Entry{base + k * std::size_t{b.u32(8)}, b.u32(8), format, table.at + 12}; break;
        case 3: found = between(b.u16(8 + 2 * k), b.u16(10 + 2 * k)); break;
        case 4:
            if (const auto pair = find(8, 4))
                found = between(b.u16(14 + 4 * *pair), b.u16(18 + 4 * *pair));
            break;
        case 5:
            if (const auto i = find(12 + big_metrics, 2))
                found = Entry{base + *i * std::size_t{b.u32(8)}, b.u32(8), format, table.at + 12};
            break;
        default: throw Unsupported("Unsupported CBLC index format");
        }
        if (found)
            return found;
    }
    return std::nullopt;
}

std::vector<bool> Pictures::coverage() const {
    std::vector<bool> covered(glyph_count_);
    const auto add = [&](const Strike &strike, unsigned glyph) {
        if (!covered[glyph])
            covered[glyph] = entry(strike, static_cast<GlyphId>(glyph)).has_value();
    };
    for (const auto &strike : strikes_) {
        if (sbix_)
            for (unsigned glyph = 0; glyph < glyph_count_; ++glyph)
                add(strike, glyph);
        // Ranges that overlap would make this slow for no gain.
        std::vector<bool> seen(glyph_count_);
        for (const auto &table : strike.subtables)
            for (unsigned glyph = table.first; glyph <= table.last && !seen[glyph]; ++glyph) {
                seen[glyph] = true;
                add(strike, glyph);
            }
    }
    return covered;
}

std::optional<GlyphPicture> Pictures::read_sbix(const Strike &strike, GlyphId glyph) const {
    // A picture may name another glyph whose picture it repeats.
    for (unsigned hops = 0; hops < 8; ++hops) {
        const auto found = entry(strike, glyph);
        if (!found)
            return std::nullopt;
        const auto data = strike.glyphs.slice(found->offset, found->length);
        GlyphPicture out{data.string(4, 4), data.tail(8).data, strike.pixels_per_em, 0, 0, data.i16(0), data.i16(2)};
        if (out.format != "dupe") {
            read_png_size(out);
            return out;
        }
        glyph = data.u16(8);
        if (glyph >= glyph_count_)
            break;
    }
    invalid("sbix glyph that repeats another");
}

std::optional<GlyphPicture> Pictures::read(const Strike &strike, GlyphId glyph) const {
    if (sbix_)
        return read_sbix(strike, glyph);
    const auto found = entry(strike, glyph);
    if (!found)
        return std::nullopt;
    if (found->format < 17 || found->format > 19)
        throw Unsupported("Unsupported format of an embedded bitmap");
    const auto data = data_.slice(found->offset, found->length);
    const bool apart = found->format == 19;
    if (apart && !found->metrics)
        invalid("CBLC format without metrics");
    const auto metrics = apart ? index_.tail(found->metrics) : data;
    const std::size_t start = apart ? 0 : found->format == 17 ? 5 : big_metrics;
    // Height, width, left bearing and the distance of the top from the baseline.
    const unsigned height = metrics.u8(0), width = metrics.u8(1);
    const int left = static_cast<std::int8_t>(metrics.u8(2)), top = static_cast<std::int8_t>(metrics.u8(3));
    return GlyphPicture{"png ", data.slice(start + 4, data.u32(start)).data, strike.pixels_per_em, width, height,
                        left,   top - static_cast<int>(height)};
}

std::optional<GlyphPicture> Pictures::find(GlyphId glyph, unsigned pixels_per_em) const {
    const auto wanted = static_cast<std::size_t>(
        std::lower_bound(sizes_.begin(), sizes_.end(), pixels_per_em) - sizes_.begin());
    for (auto i = wanted; i < strikes_.size(); ++i)
        if (auto picture = read(strikes_[i], glyph))
            return picture;
    for (auto i = wanted; i-- > 0;)
        if (auto picture = read(strikes_[i], glyph))
            return picture;
    return std::nullopt;
}

std::vector<std::uint8_t> Pictures::subset_sbix(const std::vector<bool> &glyphs) const {
    detail::TableWriter out;
    out.u16(1);
    out.u16(index_.u16(2));
    out.u32(strikes_.size());
    std::size_t start = 8 + 4 * strikes_.size();
    std::vector<std::vector<std::uint8_t>> written;
    for (const auto &strike : strikes_) {
        detail::TableWriter offsets, data;
        offsets.u16(strike.glyphs.u16(0));
        offsets.u16(strike.glyphs.u16(2));
        const std::size_t first = 4 + 4 * (glyphs.size() + 1);
        for (std::size_t glyph = 0; glyph < glyphs.size(); ++glyph) {
            offsets.u32(first + data.size());
            // Repeats are written out, as the glyph they repeat may be gone.
            const auto picture =
                glyphs[glyph] ? read_sbix(strike, static_cast<GlyphId>(glyph)) : std::optional<GlyphPicture>{};
            if (!picture)
                continue;
            data.i16(picture->left);
            data.i16(picture->bottom);
            data.tag(picture->format);
            data.bytes(picture->data);
        }
        offsets.u32(first + data.size());
        offsets.bytes(data.take());
        out.u32(start);
        start += offsets.size();
        written.push_back(offsets.take());
    }
    for (const auto &strike : written)
        out.bytes(strike);
    return out.take();
}

std::pair<std::vector<std::uint8_t>, std::vector<std::uint8_t>>
Pictures::subset_bitmaps(const std::vector<bool> &glyphs) const {
    detail::TableWriter index, data, tables;
    index.bytes(index_.slice(0, 8).data);
    data.bytes(data_.slice(0, 4).data);
    const std::size_t start = 8 + strike_size * strikes_.size();
    for (const auto &strike : strikes_) {
        // Neighbors that are kept and store their picture alike form a range.
        struct Range {
            unsigned first, format;
            std::vector<std::vector<std::uint8_t>> pictures;
        };
        std::vector<Range> ranges;
        for (unsigned glyph = 0; glyph < glyphs.size(); ++glyph) {
            const auto found = glyphs[glyph] ? entry(strike, static_cast<GlyphId>(glyph)) : std::optional<Entry>{};
            if (!found)
                continue;
            (void)read(strike, static_cast<GlyphId>(glyph)); // checks the format and the metrics
            detail::TableWriter picture;
            // Metrics that glyphs shared in the index move to their pictures.
            if (found->format == 19)
                picture.bytes(index_.slice(found->metrics, big_metrics).data);
            picture.bytes(data_.slice(found->offset, found->length).data);
            const auto format = found->format == 17 ? 17u : 18u;
            if (ranges.empty() || ranges.back().format != format ||
                ranges.back().first + ranges.back().pictures.size() != glyph)
                ranges.push_back({glyph, format, {}});
            ranges.back().pictures.push_back(picture.take());
        }
        const auto list = start + tables.size();
        detail::TableWriter subtables;
        for (const auto &range : ranges) {
            tables.u16(range.first);
            tables.u16(range.first + range.pictures.size() - 1);
            tables.u32(range_size * ranges.size() + subtables.size());
            subtables.u16(1);
            subtables.u16(range.format);
            subtables.u32(data.size());
            std::size_t offset = 0;
            subtables.u32(offset);
            for (const auto &picture : range.pictures) {
                data.bytes(picture);
                subtables.u32(offset += picture.size());
            }
        }
        index.u32(list);
        index.u32(range_size * ranges.size() + subtables.size());
        index.u32(ranges.size());
        index.bytes(index_.slice(strike.at + 12, 28).data);
        index.u16(ranges.empty() ? 0 : ranges.front().first);
        index.u16(ranges.empty() ? 0 : ranges.back().first + ranges.back().pictures.size() - 1);
        index.bytes(index_.slice(strike.at + 44, 4).data);
        tables.bytes(subtables.take());
    }
    index.bytes(tables.take());
    return {index.take(), data.take()};
}

} // namespace glyphometry::sfnt
