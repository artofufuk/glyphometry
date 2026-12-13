#include "pair_positioning.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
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

constexpr bool is_unicode_scalar(std::uint32_t scalar) noexcept {
    return scalar <= 0x10FFFFu && (scalar < 0xD800u || scalar > 0xDFFFu);
}

std::uint16_t checked_u16(std::size_t value, const char *what) {
    if (value > kMaxU16) {
        throw std::overflow_error(what);
    }
    return static_cast<std::uint16_t>(value);
}

void append_u16(std::vector<std::uint8_t> &out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

void append_i16(std::vector<std::uint8_t> &out, std::int16_t v) {
    append_u16(out, static_cast<std::uint16_t>(v));
}

void append_tag(std::vector<std::uint8_t> &out, const char (&tag)[5]) {
    for (std::size_t i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(tag[i]));
    }
}

void patch_u16(std::vector<std::uint8_t> &out, std::size_t pos, std::uint16_t v) {
    if (pos > out.size() || out.size() - pos < 2) {
        throw std::out_of_range("GPOS patch position out of range");
    }
    out[pos] = static_cast<std::uint8_t>(v >> 8);
    out[pos + 1] = static_cast<std::uint8_t>(v & 0xFFu);
}

std::uint16_t read_u16(std::span<const std::uint8_t> data, std::size_t pos) {
    if (pos > data.size() || data.size() - pos < 2) {
        throw std::runtime_error("GPOS verification out of bounds");
    }
    return static_cast<std::uint16_t>((static_cast<unsigned>(data[pos]) << 8) |
                                      static_cast<unsigned>(data[pos + 1]));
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
        if (!is_unicode_scalar(scalar)) {
            throw std::invalid_argument("Invalid Unicode scalar in letters");
        }
        if (i > 0 && scalar <= letters[i - 1].scalar) {
            throw std::invalid_argument("Letters must be strictly increasing by scalar");
        }
    }
}

std::uint16_t map_scalar_to_gid(std::span<const GridLetter> letters, std::uint32_t scalar) {
    if (!is_unicode_scalar(scalar)) {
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

    const std::vector<MappedPair> mapped = prepare_pairs(letters, pairs);
    std::vector<PairGroup> groups;
    groups.reserve(mapped.size());
    for (std::size_t i = 0; i < mapped.size();) {
        std::size_t j = i + 1;
        while (j < mapped.size() && mapped[j].left == mapped[i].left) {
            ++j;
        }
        groups.push_back(PairGroup{mapped[i].left, i, j});
        i = j;
    }

    const std::size_t expected_size = 88 + 6 * groups.size() + 4 * mapped.size();
    std::vector<std::uint8_t> out;
    out.reserve(expected_size);

    // GPOS v1.0 header
    append_u16(out, kGposMajor);
    append_u16(out, kGposMinor);
    const std::size_t script_list_off_pos = out.size();
    append_u16(out, 0);
    const std::size_t feature_list_off_pos = out.size();
    append_u16(out, 0);
    const std::size_t lookup_list_off_pos = out.size();
    append_u16(out, 0);

    // ScriptList: DFLT and latn (sorted), each with a default LangSys referencing feature 0
    const std::size_t script_list_start = out.size();
    patch_u16(out, script_list_off_pos, checked_u16(script_list_start, "scriptListOffset overflow"));
    append_u16(out, 2u);
    append_tag(out, "DFLT");
    const std::size_t dflt_off_pos = out.size();
    append_u16(out, 0);
    append_tag(out, "latn");
    const std::size_t latn_off_pos = out.size();
    append_u16(out, 0);

    const auto emit_script_with_default_langsys = [&](std::size_t record_off_pos) {
        const std::size_t script_start = out.size();
        patch_u16(out, record_off_pos,
                  checked_u16(script_start - script_list_start, "scriptOffset overflow"));
        append_u16(out, 4u); // defaultLangSysOffset from start of Script table
        append_u16(out, 0u); // langSysCount
        append_u16(out, 0u); // lookupOrderOffset (reserved NULL)
        append_u16(out, kNoRequiredFeature);
        append_u16(out, 1u); // featureIndexCount
        append_u16(out, 0u); // featureIndices[0] = 'kern'
    };
    emit_script_with_default_langsys(dflt_off_pos);
    emit_script_with_default_langsys(latn_off_pos);

    // FeatureList: single 'kern' feature referencing lookup 0
    const std::size_t feature_list_start = out.size();
    patch_u16(out, feature_list_off_pos, checked_u16(feature_list_start, "featureListOffset overflow"));
    append_u16(out, 1u);
    append_tag(out, "kern");
    const std::size_t feat_off_pos = out.size();
    append_u16(out, 0);
    const std::size_t feat_start = out.size();
    patch_u16(out, feat_off_pos, checked_u16(feat_start - feature_list_start, "featureOffset overflow"));
    append_u16(out, 0u); // featureParamsOffset (NULL)
    append_u16(out, 1u); // lookupIndexCount
    append_u16(out, 0u); // lookupListIndices[0]

    // LookupList: single PairPos lookup (type 2) with one Format 1 subtable
    const std::size_t lookup_list_start = out.size();
    patch_u16(out, lookup_list_off_pos, checked_u16(lookup_list_start, "lookupListOffset overflow"));
    append_u16(out, 1u);
    const std::size_t lookup_off_pos = out.size();
    append_u16(out, 0);
    const std::size_t lookup_start = out.size();
    patch_u16(out, lookup_off_pos, checked_u16(lookup_start - lookup_list_start, "lookupOffset overflow"));
    append_u16(out, kLookupTypePairPos);
    append_u16(out, 0u); // lookupFlag
    append_u16(out, 1u); // subTableCount
    const std::size_t subtable_off_pos = out.size();
    append_u16(out, 0);

    // PairPosFormat1 subtable
    const std::size_t subtable_start = out.size();
    patch_u16(out, subtable_off_pos,
              checked_u16(subtable_start - lookup_start, "subtableOffset overflow"));
    append_u16(out, kPairPosFormat1);
    const std::size_t cov_off_pos = out.size();
    append_u16(out, 0);
    append_u16(out, kValueFormatXAdvance);
    append_u16(out, kValueFormatNone);
    append_u16(out, checked_u16(groups.size(), "pairSetCount overflow"));
    const std::size_t pair_set_offsets_pos = out.size();
    for (std::size_t i = 0; i < groups.size(); ++i) {
        append_u16(out, 0);
    }

    // CoverageFormat1 table (strictly sorted first glyph IDs)
    const std::size_t cov_start = out.size();
    patch_u16(out, cov_off_pos, checked_u16(cov_start - subtable_start, "coverageOffset overflow"));
    append_u16(out, kCoverageFormat1);
    append_u16(out, checked_u16(groups.size(), "coverage glyphCount overflow"));
    for (const PairGroup &group : groups) {
        append_u16(out, group.first_gid);
    }

    // PairSet tables (each with strictly sorted secondGlyph IDs)
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const std::size_t ps_start = out.size();
        patch_u16(out, pair_set_offsets_pos + 2 * i,
                  checked_u16(ps_start - subtable_start, "pairSetOffset overflow"));
        const std::size_t count = groups[i].end - groups[i].begin;
        append_u16(out, checked_u16(count, "pairValueCount overflow"));
        for (std::size_t k = groups[i].begin; k < groups[i].end; ++k) {
            append_u16(out, mapped[k].right);
            if (!adjustment_offsets.empty())
                adjustment_offsets[mapped[k].source] = out.size();
            append_i16(out, mapped[k].adjustment);
        }
    }

    require(out.size() == expected_size, "Unexpected GPOS table byte length");
    verify_gpos(out, groups.size(), mapped.size(), letters.size());
    return out;
}

} // namespace glyphometry::detail
