#include "pair_positioning.hpp"

#include "big_endian.hpp"
#include "unicode.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace glyphometry::detail {
namespace {

constexpr std::size_t kMaxLetters = 4096;
constexpr std::size_t kMaxPairs = 4096;
constexpr std::uint16_t kGposMajor = 1u;
constexpr std::uint16_t kGposMinor = 0u;
constexpr std::uint16_t kLookupTypePairPos = 2u;
constexpr std::uint16_t kPairPosFormat1 = 1u;
constexpr std::uint16_t kCoverageFormat1 = 1u;
constexpr std::uint16_t kValueFormatXAdvance = 0x0004u;
constexpr std::uint16_t kValueFormatNone = 0x0000u;
constexpr std::uint16_t kNoRequiredFeature = 0xFFFFu;
constexpr std::size_t kMaxU16 = std::numeric_limits<std::uint16_t>::max();

struct MappedPair {
    std::uint16_t left{};
    std::uint16_t right{};
    std::int16_t adjustment{};
    std::size_t source{};
};

struct PairGroup {
    std::uint16_t first_gid{};
    std::size_t begin{};
    std::size_t end{};
};

std::uint16_t checked_u16(std::size_t value, const char *what) {
    if (value > kMaxU16) {
        throw std::overflow_error(what);
    }
    return static_cast<std::uint16_t>(value);
}

std::uint16_t read_u16(std::span<const std::uint8_t> data, std::size_t pos) {
    if (pos > data.size() || data.size() - pos < 2) {
        throw std::runtime_error("GPOS verification out of bounds");
    }
    return load_u16(data, pos);
}

bool has_tag(std::span<const std::uint8_t> data, std::size_t pos, const char (&tag)[5]) {
    if (pos > data.size() || data.size() - pos < 4) {
        return false;
    }
    for (std::size_t i = 0; i < 4; ++i) {
        if (data[pos + i] != static_cast<std::uint8_t>(tag[i])) {
            return false;
        }
    }
    return true;
}

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void validate_letters(std::span<const GridLetter> letters) {
    if (letters.size() > kMaxLetters) {
        throw std::invalid_argument("Letter count exceeds GPOS limit of 4096");
    }
    for (std::size_t i = 0; i < letters.size(); ++i) {
        const std::uint32_t scalar = letters[i].scalar;
        if (!is_scalar(scalar)) {
            throw std::invalid_argument("Invalid Unicode scalar in letters");
        }
        if (i > 0 && scalar <= letters[i - 1].scalar) {
            throw std::invalid_argument("Letters must be strictly increasing by scalar");
        }
    }
}

std::uint16_t map_scalar_to_gid(std::span<const GridLetter> letters, std::uint32_t scalar) {
    if (!is_scalar(scalar)) {
        throw std::invalid_argument("Invalid Unicode scalar in kerning pair");
    }
    const auto it = std::lower_bound(
        letters.begin(), letters.end(), scalar,
        [](const GridLetter &letter, std::uint32_t target) { return letter.scalar < target; });
    if (it == letters.end() || it->scalar != scalar) {
        throw std::invalid_argument("Kerning pair references unmapped Unicode scalar");
    }
    return checked_u16(static_cast<std::size_t>(it - letters.begin()) + 1, "Glyph ID overflow");
}

std::vector<MappedPair> prepare_pairs(std::span<const GridLetter> letters,
                                      std::span<const KerningPair> pairs) {
    if (pairs.size() > kMaxPairs) {
        throw std::invalid_argument("Kerning pair count exceeds GPOS limit of 4096");
    }
    constexpr int kMinAdj = std::numeric_limits<std::int16_t>::min();
    constexpr int kMaxAdj = std::numeric_limits<std::int16_t>::max();

    std::vector<MappedPair> mapped;
    mapped.reserve(pairs.size());
    for (const KerningPair &pair : pairs) {
        if (pair.adjustment < kMinAdj || pair.adjustment > kMaxAdj) {
            throw std::invalid_argument("Kerning adjustment outside int16 range");
        }
        mapped.push_back(MappedPair{
            map_scalar_to_gid(letters, pair.left),
            map_scalar_to_gid(letters, pair.right),
            static_cast<std::int16_t>(pair.adjustment), mapped.size(),
        });
    }

    std::sort(mapped.begin(), mapped.end(), [](const MappedPair &a, const MappedPair &b) {
        return a.left < b.left || (a.left == b.left && a.right < b.right);
    });
    for (std::size_t i = 1; i < mapped.size(); ++i) {
        if (mapped[i].left == mapped[i - 1].left && mapped[i].right == mapped[i - 1].right) {
            throw std::invalid_argument("Duplicate kerning pair");
        }
    }
    return mapped;
}

void verify_gpos(std::span<const std::uint8_t> data, std::size_t expected_groups,
                 std::size_t expected_pairs, std::size_t max_gid) {
    require(read_u16(data, 0) == kGposMajor && read_u16(data, 2) == kGposMinor,
            "Invalid GPOS version");
    const std::size_t script_off = read_u16(data, 4);
    const std::size_t feature_off = read_u16(data, 6);
    const std::size_t lookup_off = read_u16(data, 8);

    require(read_u16(data, script_off) == std::uint16_t{2}, "Unexpected scriptCount");
    require(has_tag(data, script_off + 2, "DFLT") && has_tag(data, script_off + 8, "latn"),
            "Unexpected script tags");
    for (std::size_t s = 0; s < 2; ++s) {
        const std::size_t script_pos = script_off + read_u16(data, script_off + 6 + 6 * s);
        const std::size_t lang_rel = read_u16(data, script_pos);
        require(lang_rel != 0 && read_u16(data, script_pos + 2) == std::uint16_t{0},
                "Invalid Script table");
        const std::size_t lang_pos = script_pos + lang_rel;
        require(read_u16(data, lang_pos) == std::uint16_t{0} &&
                    read_u16(data, lang_pos + 2) == kNoRequiredFeature &&
                    read_u16(data, lang_pos + 4) == std::uint16_t{1} &&
                    read_u16(data, lang_pos + 6) == std::uint16_t{0},
                "Invalid LangSys table");
    }

    require(read_u16(data, feature_off) == std::uint16_t{1} && has_tag(data, feature_off + 2, "kern"),
            "Invalid FeatureList");
    const std::size_t feat_pos = feature_off + read_u16(data, feature_off + 6);
    require(read_u16(data, feat_pos) == std::uint16_t{0} &&
                read_u16(data, feat_pos + 2) == std::uint16_t{1} &&
                read_u16(data, feat_pos + 4) == std::uint16_t{0},
            "Invalid Feature table");

    require(read_u16(data, lookup_off) == std::uint16_t{1}, "Invalid LookupList");
    const std::size_t lookup_pos = lookup_off + read_u16(data, lookup_off + 2);
    require(read_u16(data, lookup_pos) == kLookupTypePairPos &&
                read_u16(data, lookup_pos + 2) == std::uint16_t{0} &&
                read_u16(data, lookup_pos + 4) == std::uint16_t{1},
            "Invalid Lookup table");

    const std::size_t sub_pos = lookup_pos + read_u16(data, lookup_pos + 6);
    const std::size_t cov_pos = sub_pos + read_u16(data, sub_pos + 2);
    const std::size_t pair_set_count = read_u16(data, sub_pos + 8);
    require(read_u16(data, sub_pos) == kPairPosFormat1 &&
                read_u16(data, sub_pos + 4) == kValueFormatXAdvance &&
                read_u16(data, sub_pos + 6) == kValueFormatNone &&
                pair_set_count == expected_groups,
            "Invalid PairPosFormat1 header");

    require(read_u16(data, cov_pos) == kCoverageFormat1 &&
                static_cast<std::size_t>(read_u16(data, cov_pos + 2)) == pair_set_count,
            "Invalid Coverage table");

    std::uint16_t prev_first = 0;
    std::size_t total_pairs = 0;
    for (std::size_t i = 0; i < pair_set_count; ++i) {
        const std::uint16_t first_gid = read_u16(data, cov_pos + 4 + 2 * i);
        require(first_gid > prev_first && static_cast<std::size_t>(first_gid) <= max_gid,
                "Unsorted or invalid Coverage GID");
        prev_first = first_gid;

        const std::size_t ps_pos = sub_pos + read_u16(data, sub_pos + 10 + 2 * i);
        const std::size_t count = read_u16(data, ps_pos);
        require(count >= std::size_t{1}, "Empty PairSet");
        require(ps_pos <= data.size() && data.size() - ps_pos >= 2 + 4 * count,
                "PairSet exceeds table bounds");

        std::uint16_t prev_second = 0;
        for (std::size_t j = 0; j < count; ++j) {
            const std::uint16_t second_gid = read_u16(data, ps_pos + 2 + 4 * j);
            require(second_gid > prev_second && static_cast<std::size_t>(second_gid) <= max_gid,
                    "Unsorted or invalid PairSet secondGlyph");
            prev_second = second_gid;
        }
        total_pairs += count;
    }
    require(total_pairs == expected_pairs, "Pair count mismatch in encoded GPOS");
}

// The bytes of the table under construction. An offset field is left empty
// when it is written and filled in once the target is reached.
class GposBuilder {
  public:
    explicit GposBuilder(std::size_t size) { out_.reserve(size); }

    std::size_t position() const { return out_.size(); }
    std::vector<std::uint8_t> take() { return std::move(out_); }

    void u16(std::uint16_t v) { append_u16(out_, v); }
    void tag(std::string_view name) { out_.insert(out_.end(), name.begin(), name.end()); }
    std::size_t offset_field() {
        u16(0);
        return out_.size() - 2;
    }
    // Makes an offset from the start of a table point to the current position.
    void point_here(std::size_t field, std::size_t table, const char *overflow) {
        store_u16(out_, field, checked_u16(out_.size() - table, overflow));
    }

  private:
    std::vector<std::uint8_t> out_;
};

// DFLT and latn, each with a default language system that uses feature 0.
void write_script_list(GposBuilder &out) {
    const auto list = out.position();
    out.u16(2); // scriptCount
    std::array<std::size_t, 2> scripts;
    out.tag("DFLT");
    scripts[0] = out.offset_field();
    out.tag("latn");
    scripts[1] = out.offset_field();
    for (const auto script : scripts) {
        out.point_here(script, list, "scriptOffset overflow");
        out.u16(4); // defaultLangSysOffset, right behind this table
        out.u16(0); // langSysCount
        out.u16(0); // lookupOrderOffset, reserved
        out.u16(kNoRequiredFeature);
        out.u16(1); // featureIndexCount
        out.u16(0); // featureIndices[0]
    }
}

// One kern feature that uses lookup 0.
void write_feature_list(GposBuilder &out) {
    const auto list = out.position();
    out.u16(1); // featureCount
    out.tag("kern");
    const auto feature = out.offset_field();
    out.point_here(feature, list, "featureOffset overflow");
    out.u16(0); // featureParamsOffset
    out.u16(1); // lookupIndexCount
    out.u16(0); // lookupListIndices[0]
}

// The pairs in the order of their glyphs, one PairSet per left glyph.
// Records where each adjustment went when offsets are wanted.
void write_pairs(GposBuilder &out, std::span<const PairGroup> groups, std::span<const MappedPair> mapped,
                 std::span<std::size_t> adjustment_offsets) {
    const auto subtable = out.position();
    out.u16(kPairPosFormat1);
    const auto coverage = out.offset_field();
    out.u16(kValueFormatXAdvance);
    out.u16(kValueFormatNone);
    out.u16(checked_u16(groups.size(), "pairSetCount overflow"));
    std::vector<std::size_t> sets;
    for (std::size_t i = 0; i < groups.size(); ++i) {
        sets.push_back(out.offset_field());
    }

    out.point_here(coverage, subtable, "coverageOffset overflow");
    out.u16(kCoverageFormat1);
    out.u16(checked_u16(groups.size(), "coverage glyphCount overflow"));
    for (const auto &group : groups) {
        out.u16(group.first_gid);
    }

    for (std::size_t i = 0; i < groups.size(); ++i) {
        out.point_here(sets[i], subtable, "pairSetOffset overflow");
        const auto set = mapped.subspan(groups[i].begin, groups[i].end - groups[i].begin);
        out.u16(checked_u16(set.size(), "pairValueCount overflow"));
        for (const auto &pair : set) {
            out.u16(pair.right);
            if (!adjustment_offsets.empty()) {
                adjustment_offsets[pair.source] = out.position();
            }
            out.u16(static_cast<std::uint16_t>(pair.adjustment));
        }
    }
}

// One pair adjustment lookup with one subtable.
void write_lookup_list(GposBuilder &out, std::span<const PairGroup> groups, std::span<const MappedPair> mapped,
                       std::span<std::size_t> adjustment_offsets) {
    const auto list = out.position();
    out.u16(1); // lookupCount
    const auto lookup_field = out.offset_field();
    const auto lookup = out.position();
    out.point_here(lookup_field, list, "lookupOffset overflow");
    out.u16(kLookupTypePairPos);
    out.u16(0); // lookupFlag
    out.u16(1); // subTableCount
    const auto subtable = out.offset_field();
    out.point_here(subtable, lookup, "subtableOffset overflow");
    write_pairs(out, groups, mapped, adjustment_offsets);
}

std::vector<PairGroup> group_by_left(std::span<const MappedPair> mapped) {
    std::vector<PairGroup> groups;
    for (std::size_t i = 0; i < mapped.size(); ++i) {
        if (groups.empty() || groups.back().first_gid != mapped[i].left) {
            groups.push_back({mapped[i].left, i, i});
        }
        groups.back().end = i + 1;
    }
    return groups;
}

} // namespace

std::vector<std::uint8_t> pair_positioning(std::span<const GridLetter> letters,
                                           std::span<const KerningPair> pairs,
                                           std::span<std::size_t> adjustment_offsets) {
    if (!adjustment_offsets.empty() && adjustment_offsets.size() != pairs.size())
        throw std::invalid_argument("Expected one offset per kerning pair");
    validate_letters(letters);
    if (pairs.empty()) {
        return {};
    }

    const auto mapped = prepare_pairs(letters, pairs);
    const auto groups = group_by_left(mapped);
    const std::size_t expected_size = 88 + 6 * groups.size() + 4 * mapped.size();
    GposBuilder out(expected_size);
    out.u16(kGposMajor);
    out.u16(kGposMinor);
    const auto scripts = out.offset_field();
    const auto features = out.offset_field();
    const auto lookups = out.offset_field();
    out.point_here(scripts, 0, "scriptListOffset overflow");
    write_script_list(out);
    out.point_here(features, 0, "featureListOffset overflow");
    write_feature_list(out);
    out.point_here(lookups, 0, "lookupListOffset overflow");
    write_lookup_list(out, groups, mapped, adjustment_offsets);

    auto table = out.take();
    require(table.size() == expected_size, "Unexpected GPOS table byte length");
    verify_gpos(table, groups.size(), mapped.size(), letters.size());
    return table;
}

} // namespace glyphometry::detail
