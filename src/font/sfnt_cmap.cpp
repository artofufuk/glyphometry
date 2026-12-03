#include "sfnt_cmap.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <set>

namespace glyphometry::sfnt {
namespace {

using Registry = std::map<Mapping, GlyphId>;

bool scalar(std::uint32_t cp) {
    return cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff);
}

class Decoder {
public:
    explicit Decoder(unsigned count) : num_glyphs(count) {}

    void simple(std::uint32_t cp, std::uint32_t gid) {
        if (gid != 0) insert({cp}, gid);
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
            if (first > 0x10ffff || count > 0x110000 - first) invalid("cmap character range");
            const unsigned start = format == 6 ? 10 : 20;
            for (unsigned i = 0; i < count; ++i) simple(first + i, sub.u16(start + 2 * i));
        } else if (format == 12 || format == 13) {
            const auto count = sub.u32(12);
            if (count > 0x110000) invalid("too many cmap groups");
            std::uint32_t previous = 0;
            for (std::size_t i = 0; i < count; ++i) {
                const std::size_t pos = 16 + i * 12;
                const auto first = sub.u32(pos), last = sub.u32(pos + 4), start = sub.u32(pos + 8);
                if (first > last || last > 0x10ffff || (i && first <= previous))
                    invalid("invalid or overlapping cmap groups");
                if (start >= num_glyphs || (format == 12 && last - first >= num_glyphs - start))
                    invalid("cmap glyph outside inventory");
                for (auto cp = first; cp <= last; ++cp) {
                    // Some last-resort fonts assign fallback glyphs to UTF-16
                    // surrogate code points. They are absent from the scalar inventory.
                    if (format == 13 && !scalar(cp)) continue;
                    simple(cp, format == 12 ? start + cp - first : start);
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
        if (selectors > 0x110000) invalid("too many variation selectors");
        for (std::size_t i = 0; i < selectors; ++i) {
            auto pos = 10 + 11 * i;
            auto vs = sub.u24(pos), defaults = sub.u32(pos + 3), alternates = sub.u32(pos + 7);
            if (!scalar(vs)) invalid("invalid variation selector");
            if (defaults) {
                auto d = sub.tail(defaults);
                auto count = d.u32(0);
                for (std::size_t j = 0; j < count; ++j) {
                    auto first = d.u24(4 + j * 4);
                    auto last = first + d.u8(7 + j * 4);
                    for (auto cp = first; cp <= last; ++cp) {
                        auto found = result.find({cp});
                        if (found == result.end()) invalid("variation sequence lacks base mapping");
                        insert({cp, vs}, found->second);
                    }
                }
            }
            if (alternates) {
                auto d = sub.tail(alternates);
                auto count = d.u32(0);
                for (std::size_t j = 0; j < count; ++j) {
                    auto start = 4 + j * 5;
                    insert({d.u24(start), vs}, d.u16(start + 3));
                }
            }
        }
    }

    Registry result;

private:
    unsigned num_glyphs;
    std::size_t visits = 0;

    void insert(Mapping key, std::uint32_t gid) {
        if (++visits > 2000000) throw Unsupported("Unicode inventory exceeds mapping budget");
        if (!scalar(key[0]) || gid >= num_glyphs) invalid("cmap character or glyph");
        auto [entry, added] = result.emplace(std::move(key), static_cast<GlyphId>(gid));
        if (!added && entry->second != gid) invalid("conflicting Unicode mappings");
    }

    void segmented(Bytes sub) {
        const auto bytes = sub.u16(6);
        if (!bytes || bytes % 2) invalid("cmap segment count");
        const auto n = bytes / 2;
        unsigned previous = 0;
        for (int i = 0; i < n; ++i) {
            const unsigned last = sub.u16(14 + 2 * i);
            const unsigned first = sub.u16(16 + 2 * n + 2 * i);
            const unsigned delta = sub.u16(16 + 4 * n + 2 * i);
            const std::size_t pos = 16 + 6 * n + 2 * i;
            const auto offset = sub.u16(pos);
            if (first > last || (i && first <= previous) || (offset & 1)) invalid("invalid cmap segment");
            previous = last;
            for (unsigned cp = first; cp <= last; ++cp) {
                auto raw = offset ? sub.u16(pos + offset + 2 * (cp - first)) : cp;
                auto gid = (offset && !raw) ? 0u : (raw + delta) & 0xffffu;
                simple(cp, gid);
            }
        }
    }
};
}

std::map<Mapping, GlyphId> read_cmap(Bytes cmap, unsigned glyph_count) {
    constexpr std::array<std::pair<int, int>, 8> priority{{
        {3, 10}, {0, 6}, {0, 4}, {3, 1}, {0, 3}, {0, 2}, {0, 1}, {0, 0}
    }};
    if (cmap.u16(0) != 0) invalid("cmap version");
    std::set<std::size_t> variation_tables;
    std::size_t best = priority.size(), chosen = 0;
    const auto records = cmap.u16(2);
    for (std::size_t i = 0; i < records; ++i) {
        const auto rec = 4 + 8 * i;
        const std::pair<int, int> key{cmap.u16(rec), cmap.u16(rec + 2)};
        const auto offset = cmap.u32(rec + 4);
        if (cmap.u16(offset) == 14) { variation_tables.insert(offset); continue; }
        const auto which = std::find(priority.begin(), priority.end(), key);
        const auto rank = static_cast<std::size_t>(which - priority.begin());
        if (rank < best) { best = rank; chosen = offset; }
    }
    Decoder decoder(glyph_count);
    if (best < priority.size()) decoder.base(cmap.tail(chosen));
    for (auto p : variation_tables) decoder.variations(cmap.tail(p));
    return std::move(decoder.result);
}
}
