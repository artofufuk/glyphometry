#include <glyphometry/layout.hpp>

#include "layout_data.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace glyphometry {
namespace {

using layout::coverage_index;
using layout::follow;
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
            const auto script = follow(b, script_list, record + 4, "Script table");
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
            if (b.u16(script) != 0) add(follow(b, script, script, "DefaultLangSys"), "dflt");
            const std::size_t langs = b.u16(script + 2);
            b.require(script + 4, langs * 6);
            for (std::size_t k = 0; k < langs; ++k) {
                const auto lang_record = script + 4 + k * 6;
                add(follow(b, script, lang_record + 4, "LangSys table"), b.string(lang_record, 4));
            }
        }
    }

    if (feature_list != 0) {
        const std::size_t count = b.u16(feature_list);
        b.require(feature_list + 2, count * 6);
        for (std::size_t i = 0; i < count; ++i) {
            const auto record = feature_list + 2 + i * 6;
            const auto feature = follow(b, feature_list, record + 4, "Feature table");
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
            const auto at = follow(b, lookup_list, lookup_list + 2 + i * 2, "Lookup table");
            Lookup lookup{b.u16(at), b.u16(at + 2), false, {}};
            if (lookup.type == 0 || lookup.type > max_type) invalid("unknown lookup type");
            const std::size_t n = b.u16(at + 4);
            b.require(at + 6, n * 2 + ((lookup.flag & kUseMarkFilteringSet) ? 2 : 0));
            budget.spend(n + 1, "LookupList");
            if (lookup.flag & kUseMarkFilteringSet) lookup.mark_filtering_set = b.u16(at + 6 + n * 2);
            for (std::size_t k = 0; k < n; ++k)
                lookup.subtables.push_back(follow(b, at, at + 6 + k * 2, "lookup subtable"));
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
    if (b.u16(2) >= 1)
        if (const std::size_t at = b.u32(10)) read_variations(at);

    const auto check_lookups = [&](const std::vector<Feature> &features) {
        for (const auto &f : features)
            for (const auto l : f.lookups)
                if (l >= lookups_.size()) invalid("lookup index out of range");
    };
    check_lookups(features_);
    for (const auto &v : variations_) check_lookups(v.features);
}

void LayoutTable::read_variations(std::size_t at) {
    const Bytes b{bytes_};
    Budget budget{kStructureBudget};
    if (b.u16(at) != 1) invalid("unsupported FeatureVariations version");
    const std::size_t count = b.u32(at + 4);
    budget.spend(count, "FeatureVariations");
    for (std::size_t i = 0; i < count; ++i) {
        const auto record = at + 8 + i * 8;
        Variation v{std::vector<Condition>{}, {}, {}};
        if (const std::size_t offset = b.u32(record)) {
            const auto set = at + offset;
            const std::size_t n = b.u16(set);
            budget.spend(n, "ConditionSet");
            for (std::size_t k = 0; k < n; ++k) {
                const auto condition = set + b.u32(set + 2 + k * 4);
                if (b.u16(condition) != 1) {
                    v.conditions.reset();
                    break;
                }
                v.conditions->push_back({b.u16(condition + 2), b.i16(condition + 4), b.i16(condition + 6)});
            }
        }
        if (const std::size_t offset = b.u32(record + 4)) {
            const auto table = at + offset;
            if (b.u16(table) != 1) invalid("unsupported FeatureTableSubstitution version");
            const std::size_t n = b.u16(table + 4);
            for (std::size_t k = 0; k < n; ++k) {
                const auto replaced = b.u16(table + 6 + k * 6);
                const auto feature = table + b.u32(table + 8 + k * 6);
                const std::size_t lookups = b.u16(feature + 2);
                budget.spend(lookups + 1, "FeatureVariations");
                if (replaced >= features_.size()) invalid("replaced feature index out of range");
                Feature f{features_[replaced].tag, {}};
                for (std::size_t l = 0; l < lookups; ++l) f.lookups.push_back(b.u16(feature + 4 + l * 2));
                v.replaced.push_back(replaced);
                v.features.push_back(std::move(f));
            }
        }
        variations_.push_back(std::move(v));
    }
}

const std::vector<std::uint16_t> &LayoutTable::feature_lookups(std::size_t feature,
                                                               std::span<const Rational> normalized) const {
    const auto holds = [&](const Condition &c) {
        const Rational at = c.axis < normalized.size() ? normalized[c.axis] * 16384 : Rational{0};
        // The nearest F2Dot14 value, as conditions are compared elsewhere.
        const Rational half{1, 2};
        return at + half >= c.minimum && at - half < c.maximum;
    };
    for (const auto &v : variations_) {
        if (!v.conditions || !std::all_of(v.conditions->begin(), v.conditions->end(), holds)) continue;
        for (std::size_t k = 0; k < v.replaced.size(); ++k)
            if (v.replaced[k] == feature) return v.features[k].lookups;
        break;
    }
    return features_.at(feature).lookups;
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
        const auto index = coverage_index(b, follow(b, st, st + 2, "Coverage"), glyph);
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
        for (const auto &[glyph, index] : coverage_glyphs(b, follow(b, st, st + 2, "Coverage"), budget)) {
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
    const auto set = follow(b, st, st + 6 + index * 2, "LigatureSet");
    const std::size_t n = b.u16(set);
    b.require(set + 2, n * 2);
    for (std::size_t k = 0; k < n; ++k) {
        const auto lig = follow(b, set, set + 2 + k * 2, "Ligature");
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
        const auto index = coverage_index(b, follow(b, st, st + 2, "Coverage"), glyphs[0]);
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
        for (const auto &[first, index] : coverage_glyphs(b, follow(b, st, st + 2, "Coverage"), budget)) {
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
    for (const auto subtable : lookup_of(lookup, 2).subtables)
        if (const auto values = layout::pair_values(b, subtable, first, second)) {
            const auto v = layout::read_value(b, values->parent, values->first, values->first_format);
            const auto narrow = [](std::int32_t x) { return static_cast<std::int16_t>(x); };
            return PairValue{narrow(v.x_placement), narrow(v.y_placement), narrow(v.x_advance), narrow(v.y_advance)};
        }
    return std::nullopt;
}

} // namespace glyphometry
