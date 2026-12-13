#include "sfnt_cmap.hpp"

#include <algorithm>
#include <array>
#include <optional>

namespace glyphometry::sfnt {
namespace {

using Kind = CmapIndex::Kind;
using Registry = std::map<Mapping, GlyphId>;

bool scalar(std::uint32_t cp) {
    return cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff);
}

bool variation_selector(std::uint32_t cp) {
    return (cp >= 0x180b && cp <= 0x180d) || cp == 0x180f ||
           (cp >= 0xfe00 && cp <= 0xfe0f) || (cp >= 0xe0100 && cp <= 0xe01ef);
}

class Decoder {
public:
    explicit Decoder(unsigned count) : num_glyphs(count) {}

    void simple(std::uint32_t cp, std::uint32_t gid) {
        if (!gid)
            return;
        if (!scalar(cp) || gid >= num_glyphs)
            invalid("cmap character or glyph");
        ++visits;
        auto &ranges = result.ranges;
        if (!ranges.empty()) {
            auto &r = ranges.back();
            if (r.kind == Kind::sequential && cp == r.last + 1 && gid == r.start + cp - r.first) {
                r.last = cp;
                return;
            }
        }
        ranges.push_back({cp, cp, static_cast<GlyphId>(gid), Kind::sequential});
    }

    void base(Bytes sub) {
        const auto format = sub.u16(0);
        if (format == 0 || format == 4 || format == 6 || format == 2) {
            sub = sub.slice(0, sub.u16(2));
        } else if (format == 10 || format == 12 || format == 13) {
            sub = sub.slice(0, sub.u32(4));
        }
        if (format == 0) {
            for (unsigned i = 0; i < 256; ++i) simple(i, sub.u8(6 + i));
        } else if (format == 4) {
            segmented(sub);
        } else if (format == 6 || format == 10) {
            const auto first = format == 6 ? sub.u16(6) : sub.u32(12);
            const auto count = format == 6 ? sub.u16(8) : sub.u32(16);
            const unsigned limit = format == 6 ? 0x10000 : 0x110000;
            if (first >= limit || count > limit - first) invalid("cmap character range");
            const unsigned start = format == 6 ? 10 : 20;
            sub.require(start, 2 * count);
            for (unsigned i = 0; i < count; ++i) simple(first + i, sub.u16(start + 2 * i));
        } else if (format == 12 || format == 13) {
            const auto count = sub.u32(12);
            if (count > 0x110000) invalid("too many cmap groups");
            // Check the entire array before decoding its fixed-width records.
            const auto records = sub.slice(16, 12 * count).data;
            const auto word = [](const std::uint8_t *p) {
                return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) |
                       (std::uint32_t(p[2]) << 8) | p[3];
            };
            result.ranges.reserve(count);
            std::uint32_t previous = 0;
            for (std::size_t i = 0; i < count; ++i) {
                const auto *record = records.data() + i * 12;
                const auto first = word(record), last = word(record + 4), start = word(record + 8);
                if (first > last || last > 0x10ffff || (i && first <= previous))
                    invalid("invalid or overlapping cmap groups");
                if (format == 12) {
                    sequential(first, last, start);
                } else if (start) {
                    if (start >= num_glyphs)
                        invalid("cmap glyph outside inventory");
                    // Last-resort fonts can cover the entire surrogate block.
                    if (first < 0xd800)
                        range(first, std::min(last, 0xd7ffu), start, Kind::constant);
                    if (last > 0xdfff)
                        range(std::max(first, 0xe000u), last, start, Kind::constant);
                }
                previous = last;
            }
        } else {
            throw Unsupported("Unsupported preferred Unicode cmap format " + std::to_string(format));
        }
    }

    void variations(Bytes sub) {
        sub = sub.slice(0, sub.u32(2));
        const auto selectors = sub.u32(6);
        if (selectors > 260) invalid("too many variation selectors");
        const std::size_t header = 10 + 11 * selectors;
        sub.require(10, header - 10);
        std::uint32_t previous = 0;
        for (std::size_t i = 0; i < selectors; ++i) {
            auto pos = 10 + 11 * i;
            auto vs = sub.u24(pos), defaults = sub.u32(pos + 3), alternates = sub.u32(pos + 7);
            if (!variation_selector(vs) || vs <= previous) invalid("invalid or unordered variation selector");
            previous = vs;
            if ((defaults && defaults < header) || (alternates && alternates < header))
                invalid("variation data overlaps selector records");
            if (defaults) {
                auto d = sub.tail(defaults);
                auto count = d.u32(0);
                if (count > (d.size() - 4) / 4) invalid("truncated default variation table");
                std::uint32_t prior_end = 0;
                for (std::size_t j = 0; j < count; ++j) {
                    auto first = d.u24(4 + j * 4);
                    auto last = first + d.u8(7 + j * 4);
                    if ((j && first <= prior_end) || !scalar(first) || !scalar(last))
                        invalid("invalid default variation range");
                    prior_end = last;
                    for (auto cp = first; cp <= last; ++cp) {
                        const auto found = result.lookup(cp);
                        if (!found) invalid("variation sequence lacks base mapping");
                        insert({cp, vs}, *found);
                    }
                }
            }
            if (alternates) {
                auto d = sub.tail(alternates);
                auto count = d.u32(0);
                if (count > (d.size() - 4) / 5) invalid("truncated non-default variation table");
                std::uint32_t prior = 0;
                for (std::size_t j = 0; j < count; ++j) {
                    auto start = 4 + j * 5;
                    const auto cp = d.u24(start);
                    if (j && cp <= prior) invalid("unordered non-default variations");
                    prior = cp;
                    insert({cp, vs}, d.u16(start + 3));
                }
            }
        }
    }

    CmapIndex result;

private:
    unsigned num_glyphs;
    std::size_t visits = 0;

    void charge(std::size_t count) {
        if (count > 2'000'000 - visits)
            throw Unsupported("Unicode inventory exceeds mapping budget");
        visits += count;
    }

    void range(std::uint32_t first, std::uint32_t last, std::uint32_t start, Kind kind) {
        // A validated base subtable has disjoint ranges within U+0000..10FFFF.
        visits += last - first + 1;
        result.ranges.push_back({first, last, static_cast<GlyphId>(start), kind});
    }

    void insert(std::pair<std::uint32_t, std::uint32_t> key, std::uint32_t gid) {
        charge(1);
        if (!scalar(key.first) || gid >= num_glyphs) invalid("cmap character or glyph");
        if (!result.sequences.emplace(std::move(key), static_cast<GlyphId>(gid)).second)
            invalid("duplicate or conflicting Unicode mapping");
    }

    void sequential(std::uint32_t first, std::uint32_t last, std::uint32_t start) {
        // A wrapping format 4 run necessarily contains glyph 65535,
        // outside every valid sfnt inventory. Glyph zero is omitted.
        if (start >= num_glyphs || last - first >= num_glyphs - start)
            invalid("cmap glyph outside inventory");
        if (!start) {
            ++first;
            ++start;
        }
        if (first > last)
            return;
        if (first <= 0xdfff && last >= 0xd800)
            invalid("cmap character or glyph");
        range(first, last, start, Kind::sequential);
    }

    void segmented(Bytes sub) {
        const auto bytes = sub.u16(6);
        if (!bytes || bytes % 2) invalid("cmap segment count");
        const unsigned n = bytes / 2;
        const unsigned glyph_array = 16 + 8 * n;
        const auto records = sub.slice(14, 2 + 8 * n).data;
        result.ranges.reserve(n);
        result.glyphs.reserve((sub.size() - glyph_array) / 2);
        const auto word = [](const std::uint8_t *p) -> unsigned {
            return (unsigned(p[0]) << 8) | p[1];
        };
        unsigned previous = 0;
        for (unsigned i = 0; i < n; ++i) {
            const auto *p = records.data() + 2 * i;
            const unsigned last = word(p);
            const unsigned first = word(p + 2 + 2 * n);
            const unsigned delta = word(p + 2 + 4 * n);
            const auto offset = word(p + 2 + 6 * n);
            if (first > last || (i && first <= previous) || (offset & 1)) invalid("invalid cmap segment");
            previous = last;
            if (!offset) {
                sequential(first, last, (first + delta) & 0xffffu);
                continue;
            }
            const auto start = 16 + 6 * n + 2 * i + offset;
            if (start < glyph_array)
                invalid("cmap glyph array overlaps segment records");
            const auto count = last - first + 1;
            const auto glyphs = sub.slice(start, 2 * count).data;
            // Sorted disjoint BMP segments store at most 65536 IDs, even
            // if several segments share the same encoded array.
            const auto pos = result.glyphs.size();
            result.glyphs.resize(pos + count);
            auto *out = result.glyphs.data() + pos;
            unsigned mapped = 0, highest = 0;
            for (unsigned j = 0; j < count; ++j) {
                const auto raw = word(glyphs.data() + 2 * j);
                const auto gid = raw ? (raw + delta) & 0xffffu : 0u;
                highest = std::max(highest, gid);
                mapped += gid != 0;
                out[j] = static_cast<GlyphId>(gid);
            }
            if (highest >= num_glyphs)
                invalid("cmap character or glyph");
            if (first <= 0xdfff && last >= 0xd800) {
                const auto begin = std::max(first, 0xd800u) - first;
                const auto end = std::min(last, 0xdfffu) - first + 1;
                if (std::any_of(out + begin, out + end, [](auto id) { return id != 0; }))
                    invalid("cmap character or glyph");
            }
            visits += mapped;
            if (mapped)
                result.ranges.push_back({first, last, static_cast<GlyphId>(pos), Kind::indexed});
        }
    }
};
}

std::optional<GlyphId> CmapIndex::lookup(std::uint32_t scalar) const noexcept {
    const auto it = std::lower_bound(ranges.begin(), ranges.end(), scalar,
                                     [](const Range &r, auto cp) { return r.last < cp; });
    if (it == ranges.end() || scalar < it->first)
        return std::nullopt;
    const auto gid = at(*it, scalar);
    return gid ? std::optional(gid) : std::nullopt;
}

Registry CmapIndex::materialize() const {
    Registry result;
    for (const auto &r : ranges)
        for (auto cp = r.first; cp <= r.last; ++cp)
            if (const auto gid = at(r, cp))
                result.emplace_hint(result.end(), Mapping{cp}, gid);
    for (const auto &[key, gid] : sequences)
        result.emplace(Mapping{key.first, key.second}, gid);
    return result;
}

Registry read_cmap(Bytes cmap, unsigned glyph_count) {
    return index_cmap(cmap, glyph_count).materialize();
}

CmapIndex index_cmap(Bytes cmap, unsigned glyph_count) {
    constexpr std::array<std::pair<int, int>, 8> priority{{
        {3, 10}, {0, 6}, {0, 4}, {3, 1}, {0, 3}, {0, 2}, {0, 1}, {0, 0}
    }};
    if (cmap.u16(0) != 0) invalid("cmap version");
    std::optional<std::size_t> variation_table;
    std::size_t best = priority.size(), chosen = 0;
    const auto records = cmap.u16(2);
    cmap.require(4, 8 * records);
    for (std::size_t i = 0; i < records; ++i) {
        const auto rec = 4 + 8 * i;
        const std::pair<int, int> key{cmap.u16(rec), cmap.u16(rec + 2)};
        const auto offset = cmap.u32(rec + 4);
        if (offset < 4u + 8u * records) invalid("cmap subtable overlaps directory");
        if (cmap.u16(offset) == 14) {
            if (variation_table && *variation_table != offset)
                invalid("multiple Unicode variation subtables");
            variation_table = offset;
            continue;
        }
        const auto which = std::find(priority.begin(), priority.end(), key);
        const auto rank = static_cast<std::size_t>(which - priority.begin());
        if (rank < best) { best = rank; chosen = offset; }
    }
    Decoder decoder(glyph_count);
    if (best < priority.size()) decoder.base(cmap.tail(chosen));
    if (variation_table) decoder.variations(cmap.tail(*variation_table));
    return std::move(decoder.result);
}
}
