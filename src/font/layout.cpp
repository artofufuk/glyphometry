#include <glyphometry/layout.hpp>

#include "sfnt_reader.hpp"

#include <algorithm>
#include <bit>
#include <map>
#include <set>
#include <stdexcept>

namespace glyphometry {
namespace {

using sfnt::Bytes;
using sfnt::invalid;

constexpr std::uint16_t kNoFeature = 0xFFFF;
constexpr std::uint16_t kUseMarkFilteringSet = 0x0010;

// Offsets may point many records at the same data, so a small table can
// describe an enormous structure. Reading and listing stop at a fixed amount
// of work, far above any real font, instead of running for hours.
class Budget {
public:
    explicit Budget(std::size_t limit) : left_(limit) {}
    void spend(std::size_t n, const char *what) {
        if (n > left_) invalid(std::string(what) + " too large to read");
        left_ -= n;
    }

private:
    std::size_t left_;
};
constexpr std::size_t kStructureBudget = std::size_t{1} << 22;
constexpr std::size_t kListBudget = std::size_t{1} << 24;

std::size_t offset_from(const Bytes &b, std::size_t base, std::size_t field, const char *what) {
    const std::size_t off = b.u16(field);
    if (off == 0) invalid(std::string("missing ") + what);
    b.require(base + off, 2);
    return base + off;
}

std::optional<std::size_t> coverage_index(const Bytes &b, std::size_t at, GlyphId glyph) {
    const auto format = b.u16(at);
    const std::size_t count = b.u16(at + 2);
    if (format == 1) {
        b.require(at + 4, count * 2);
        std::size_t lo = 0, hi = count;
        while (lo < hi) {
            const auto mid = (lo + hi) / 2;
            const auto g = b.u16(at + 4 + mid * 2);
            if (g < glyph) lo = mid + 1;
            else if (g > glyph) hi = mid;
            else return mid;
        }
        return std::nullopt;
    }
    if (format == 2) {
        b.require(at + 4, count * 6);
        std::size_t lo = 0, hi = count;
        while (lo < hi) {
            const auto mid = (lo + hi) / 2;
            const auto r = at + 4 + mid * 6;
            const auto start = b.u16(r), end = b.u16(r + 2);
            if (end < start) invalid("Coverage range ends before it starts");
            if (glyph < start) hi = mid;
            else if (glyph > end) lo = mid + 1;
            else return std::size_t{b.u16(r + 4)} + (glyph - start);
        }
        return std::nullopt;
    }
    invalid("unknown Coverage format");
}

// Covered glyphs with their coverage indices.
// Covered glyphs with their coverage indices. Glyphs must be in increasing
// order, as the binary search in coverage_index() assumes, so a coverage
// lists at most 65536 glyphs.
std::vector<std::pair<GlyphId, std::size_t>> coverage_glyphs(const Bytes &b, std::size_t at, Budget &budget) {
    const auto format = b.u16(at);
    const std::size_t count = b.u16(at + 2);
    std::vector<std::pair<GlyphId, std::size_t>> out;
    if (format == 1) {
        b.require(at + 4, count * 2);
        budget.spend(count, "Coverage list");
        for (std::size_t i = 0; i < count; ++i) {
            const auto g = b.u16(at + 4 + i * 2);
            if (!out.empty() && g <= out.back().first) invalid("Coverage glyphs out of order");
            out.emplace_back(g, i);
        }
        return out;
    }
    if (format == 2) {
        b.require(at + 4, count * 6);
        for (std::size_t i = 0; i < count; ++i) {
            const auto r = at + 4 + i * 6;
            const std::size_t start = b.u16(r), end = b.u16(r + 2), first = b.u16(r + 4);
            if (end < start) invalid("Coverage range ends before it starts");
            if (!out.empty() && start <= out.back().first) invalid("Coverage ranges out of order");
            if (first != out.size()) invalid("Coverage range index does not follow the previous ranges");
            budget.spend(end - start + 1, "Coverage list");
            for (std::size_t g = start; g <= end; ++g)
                out.emplace_back(static_cast<GlyphId>(g), first + (g - start));
        }
        return out;
    }
    invalid("unknown Coverage format");
}

std::uint16_t class_of(const Bytes &b, std::size_t at, GlyphId glyph) {
    const auto format = b.u16(at);
    if (format == 1) {
        const std::size_t start = b.u16(at + 2), count = b.u16(at + 4);
        b.require(at + 6, count * 2);
        return glyph >= start && glyph - start < count ? b.u16(at + 6 + (glyph - start) * 2) : 0;
    }
    if (format == 2) {
        const std::size_t count = b.u16(at + 2);
        b.require(at + 4, count * 6);
        std::size_t lo = 0, hi = count;
        while (lo < hi) {
            const auto mid = (lo + hi) / 2;
            const auto r = at + 4 + mid * 6;
            const auto start = b.u16(r), end = b.u16(r + 2);
            if (end < start) invalid("ClassDef range ends before it starts");
            if (glyph < start) hi = mid;
            else if (glyph > end) lo = mid + 1;
            else return b.u16(r + 4);
        }
        return 0;
    }
    invalid("unknown ClassDef format");
}

std::size_t value_size(std::uint16_t format) {
    if (format & 0xFF00) invalid("reserved ValueFormat bits set");
    return 2 * static_cast<std::size_t>(std::popcount(static_cast<unsigned>(format)));
}

LayoutTable::PairValue read_value(const Bytes &b, std::size_t at, std::uint16_t format) {
    LayoutTable::PairValue v;
    std::int16_t *fields[] = {&v.x_placement, &v.y_placement, &v.x_advance, &v.y_advance};
    for (unsigned bit = 0; bit < 4; ++bit) {
        if (format & (1u << bit)) {
            *fields[bit] = b.i16(at);
            at += 2;
        }
    }
    return v;
}

} // namespace

LayoutTable::LayoutTable(std::span<const std::uint8_t> table, Kind kind)
    : bytes_(table.begin(), table.end()), kind_(kind) {
    const Bytes b{bytes_};
    Budget budget{kStructureBudget};
    if (b.u16(0) != 1 || b.u16(2) > 1) invalid("unsupported layout table version");
    const std::size_t script_list = b.u16(4), feature_list = b.u16(6), lookup_list = b.u16(8);

    if (script_list != 0) {
        const std::size_t scripts = b.u16(script_list);
        b.require(script_list + 2, scripts * 6);
        for (std::size_t i = 0; i < scripts; ++i) {
            const auto record = script_list + 2 + i * 6;
            const auto tag = b.string(record, 4);
            const auto script = offset_from(b, script_list, record + 4, "Script table");
            const auto add = [&](std::size_t at, std::string language) {
                const auto required = b.u16(at + 2);
                const std::size_t n = b.u16(at + 4);
                b.require(at + 6, n * 2);
                budget.spend(n + 1, "ScriptList");
                Language lang{tag, std::move(language),
                              required == kNoFeature ? std::nullopt : std::optional<std::uint16_t>(required), {}};
                for (std::size_t k = 0; k < n; ++k) lang.features.push_back(b.u16(at + 6 + k * 2));
                languages_.push_back(std::move(lang));
            };
            if (b.u16(script) != 0) add(offset_from(b, script, script, "DefaultLangSys"), "dflt");
            const std::size_t langs = b.u16(script + 2);
            b.require(script + 4, langs * 6);
            for (std::size_t k = 0; k < langs; ++k) {
                const auto lang_record = script + 4 + k * 6;
                add(offset_from(b, script, lang_record + 4, "LangSys table"), b.string(lang_record, 4));
            }
        }
    }

    if (feature_list != 0) {
        const std::size_t count = b.u16(feature_list);
        b.require(feature_list + 2, count * 6);
        for (std::size_t i = 0; i < count; ++i) {
            const auto record = feature_list + 2 + i * 6;
            const auto feature = offset_from(b, feature_list, record + 4, "Feature table");
            const std::size_t n = b.u16(feature + 2);
            b.require(feature + 4, n * 2);
            budget.spend(n + 1, "FeatureList");
            Feature f{b.string(record, 4), {}};
            for (std::size_t k = 0; k < n; ++k) f.lookups.push_back(b.u16(feature + 4 + k * 2));
            features_.push_back(std::move(f));
        }
    }

    const std::uint16_t extension_type = kind == Kind::substitution ? 7 : 9;
    const std::uint16_t max_type = kind == Kind::substitution ? 8 : 9;
    if (lookup_list != 0) {
        const std::size_t count = b.u16(lookup_list);
        b.require(lookup_list + 2, count * 2);
        for (std::size_t i = 0; i < count; ++i) {
            const auto at = offset_from(b, lookup_list, lookup_list + 2 + i * 2, "Lookup table");
            Lookup lookup{b.u16(at), b.u16(at + 2), false, {}};
            if (lookup.type == 0 || lookup.type > max_type) invalid("unknown lookup type");
            const std::size_t n = b.u16(at + 4);
            b.require(at + 6, n * 2 + ((lookup.flag & kUseMarkFilteringSet) ? 2 : 0));
            budget.spend(n + 1, "LookupList");
            if (lookup.flag & kUseMarkFilteringSet) lookup.mark_filtering_set = b.u16(at + 6 + n * 2);
            for (std::size_t k = 0; k < n; ++k)
                lookup.subtables.push_back(offset_from(b, at, at + 6 + k * 2, "lookup subtable"));
            if (lookup.type == extension_type) {
                lookup.extension = true;
                std::optional<std::uint16_t> real;
                for (auto &subtable : lookup.subtables) {
                    if (b.u16(subtable) != 1) invalid("unknown Extension subtable format");
                    const auto type = b.u16(subtable + 2);
                    if (type == 0 || type > max_type || type == extension_type) invalid("invalid Extension lookup type");
                    if (real && *real != type) invalid("Extension subtables of different lookup types");
                    real = type;
                    const std::size_t target = subtable + std::size_t{b.u32(subtable + 4)};
                    b.require(target, 2);
                    subtable = target;
                }
                lookup.type = real.value_or(extension_type);
            }
            lookups_.push_back(std::move(lookup));
        }
    }

    for (auto &lang : languages_) {
        // Some fonts store 0 instead of 0xFFFF for "no required feature"
        // while having no features at all; shapers ignore such an index.
        if (lang.required_feature && *lang.required_feature >= features_.size()) lang.required_feature.reset();
        for (const auto f : lang.features)
            if (f >= features_.size()) invalid("feature index out of range");
    }
    for (const auto &f : features_)
        for (const auto l : f.lookups)
            if (l >= lookups_.size()) invalid("lookup index out of range");
}

const LayoutTable::Lookup &LayoutTable::lookup_of(std::size_t lookup, std::uint16_t type) const {
    if (lookup >= lookups_.size()) throw std::out_of_range("no such lookup");
    const auto &l = lookups_[lookup];
    const auto expected_kind = type == 2 ? Kind::positioning : Kind::substitution;
    if (kind_ != expected_kind || l.type != type)
        throw std::invalid_argument("lookup " + std::to_string(lookup) + " has type " + std::to_string(l.type));
    return l;
}

std::optional<GlyphId> LayoutTable::single_substitute(std::size_t lookup, GlyphId glyph) const {
    const Bytes b{bytes_};
    for (const auto st : lookup_of(lookup, 1).subtables) {
        const auto format = b.u16(st);
        const auto index = coverage_index(b, offset_from(b, st, st + 2, "Coverage"), glyph);
        if (!index) continue;
        if (format == 1) return static_cast<GlyphId>((glyph + b.u16(st + 4)) & 0xFFFF);
        if (format != 2) invalid("unknown SingleSubst format");
        if (*index >= b.u16(st + 4)) invalid("SingleSubst coverage beyond its substitutes");
        return b.u16(st + 6 + *index * 2);
    }
    return std::nullopt;
}

std::vector<std::pair<GlyphId, GlyphId>> LayoutTable::single_substitutions(std::size_t lookup) const {
    const Bytes b{bytes_};
    Budget budget{kListBudget};
    std::map<GlyphId, GlyphId> out;
    for (const auto st : lookup_of(lookup, 1).subtables) {
        const auto format = b.u16(st);
        if (format != 1 && format != 2) invalid("unknown SingleSubst format");
        for (const auto &[glyph, index] : coverage_glyphs(b, offset_from(b, st, st + 2, "Coverage"), budget)) {
            GlyphId sub;
            if (format == 1) {
                sub = static_cast<GlyphId>((glyph + b.u16(st + 4)) & 0xFFFF);
            } else {
                if (index >= b.u16(st + 4)) invalid("SingleSubst coverage beyond its substitutes");
                sub = b.u16(st + 6 + index * 2);
            }
            out.emplace(glyph, sub); // an earlier subtable wins
        }
    }
    return {out.begin(), out.end()};
}

namespace {
template <class Visit> void ligature_set(const Bytes &b, std::size_t st, std::size_t index, Visit visit) {
    if (index >= b.u16(st + 4)) invalid("LigatureSubst coverage beyond its sets");
    const auto set = offset_from(b, st, st + 6 + index * 2, "LigatureSet");
    const std::size_t n = b.u16(set);
    b.require(set + 2, n * 2);
    for (std::size_t k = 0; k < n; ++k) {
        const auto lig = offset_from(b, set, set + 2 + k * 2, "Ligature");
        const std::size_t components = b.u16(lig + 2);
        if (components == 0) invalid("Ligature without components");
        b.require(lig + 4, (components - 1) * 2);
        if (visit(lig, components)) return;
    }
}
} // namespace

std::optional<LayoutTable::Ligature> LayoutTable::ligature(std::size_t lookup, std::span<const GlyphId> glyphs) const {
    const Bytes b{bytes_};
    const auto &l = lookup_of(lookup, 4);
    if (glyphs.empty()) return std::nullopt;
    for (const auto st : l.subtables) {
        if (b.u16(st) != 1) invalid("unknown LigatureSubst format");
        const auto index = coverage_index(b, offset_from(b, st, st + 2, "Coverage"), glyphs[0]);
        if (!index) continue;
        std::optional<Ligature> found;
        ligature_set(b, st, *index, [&](std::size_t lig, std::size_t components) {
            if (components > glyphs.size()) return false;
            for (std::size_t c = 1; c < components; ++c)
                if (b.u16(lig + 4 + (c - 1) * 2) != glyphs[c]) return false;
            found = Ligature{{glyphs.begin(), glyphs.begin() + static_cast<std::ptrdiff_t>(components)}, b.u16(lig)};
            return true;
        });
        if (found) return found;
    }
    return std::nullopt;
}

std::vector<LayoutTable::Ligature> LayoutTable::ligatures(std::size_t lookup) const {
    const Bytes b{bytes_};
    Budget budget{kListBudget};
    std::vector<Ligature> out;
    std::set<std::vector<GlyphId>> seen;
    for (const auto st : lookup_of(lookup, 4).subtables) {
        if (b.u16(st) != 1) invalid("unknown LigatureSubst format");
        for (const auto &[first, index] : coverage_glyphs(b, offset_from(b, st, st + 2, "Coverage"), budget)) {
            ligature_set(b, st, index, [&](std::size_t lig, std::size_t components) {
                budget.spend(components, "LigatureSubst list");
                std::vector<GlyphId> sequence{first};
                for (std::size_t c = 1; c < components; ++c) sequence.push_back(b.u16(lig + 4 + (c - 1) * 2));
                if (seen.insert(sequence).second) out.push_back({std::move(sequence), b.u16(lig)});
                return false;
            });
        }
    }
    return out;
}

std::optional<LayoutTable::PairValue> LayoutTable::pair_value(std::size_t lookup, GlyphId first, GlyphId second) const {
    const Bytes b{bytes_};
    for (const auto st : lookup_of(lookup, 2).subtables) {
        const auto format = b.u16(st);
        const auto format1 = b.u16(st + 4), format2 = b.u16(st + 6);
        const auto size1 = value_size(format1), size2 = value_size(format2);
        const auto index = coverage_index(b, offset_from(b, st, st + 2, "Coverage"), first);
        if (!index) continue;
        if (format == 1) {
            if (*index >= b.u16(st + 8)) invalid("PairPos coverage beyond its pair sets");
            const auto set = offset_from(b, st, st + 10 + *index * 2, "PairSet");
            const std::size_t n = b.u16(set);
            const std::size_t record = 2 + size1 + size2;
            b.require(set + 2, n * record);
            std::size_t lo = 0, hi = n;
            while (lo < hi) {
                const auto mid = (lo + hi) / 2;
                const auto at = set + 2 + mid * record;
                const auto g = b.u16(at);
                if (g < second) lo = mid + 1;
                else if (g > second) hi = mid;
                else return read_value(b, at + 2, format1);
            }
            continue; // a later subtable may have the pair
        }
        if (format != 2) invalid("unknown PairPos format");
        const auto c1 = class_of(b, offset_from(b, st, st + 8, "ClassDef1"), first);
        const auto c2 = class_of(b, offset_from(b, st, st + 10, "ClassDef2"), second);
        const std::size_t class1_count = b.u16(st + 12), class2_count = b.u16(st + 14);
        if (c1 >= class1_count || c2 >= class2_count) continue;
        const std::size_t record = size1 + size2;
        const auto at = st + 16 + (c1 * class2_count + c2) * record;
        b.require(at, record);
        return read_value(b, at, format1);
    }
    return std::nullopt;
}

} // namespace glyphometry
