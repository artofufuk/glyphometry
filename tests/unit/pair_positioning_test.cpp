#include "pair_positioning.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using glyphometry::KerningPair;
using glyphometry::detail::GridLetter;
using glyphometry::detail::pair_positioning;

struct TestFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void check(bool condition, const std::string &message) {
    if (!condition) {
        throw TestFailure(message);
    }
}

template <typename Fn>
void expect_throws(Fn &&fn, const std::string &label) {
    try {
        fn();
    } catch (const std::exception &) {
        return;
    }
    throw TestFailure("Expected exception was not thrown: " + label);
}

GridLetter make_letter(std::uint32_t scalar) {
    GridLetter letter;
    letter.scalar = scalar;
    letter.advance = 600;
    return letter;
}

std::vector<GridLetter> make_letters(std::initializer_list<std::uint32_t> scalars) {
    std::vector<GridLetter> out;
    out.reserve(scalars.size());
    for (std::uint32_t s : scalars) {
        out.push_back(make_letter(s));
    }
    return out;
}

struct DecodedPair {
    std::uint16_t left_gid{};
    std::uint16_t right_gid{};
    std::int16_t x_advance{};

    friend bool operator==(const DecodedPair &, const DecodedPair &) = default;
};

struct DecodedGpos {
    std::vector<DecodedPair> pairs;
    std::size_t pair_set_count{};
    std::uint16_t coverage_offset{};
    std::uint16_t max_pair_set_offset{};
};

std::uint16_t decode_u16(std::span<const std::uint8_t> data, std::size_t pos) {
    check(pos <= data.size() && data.size() - pos >= 2, "decode_u16 out of bounds");
    return static_cast<std::uint16_t>((static_cast<unsigned>(data[pos]) << 8) |
                                      static_cast<unsigned>(data[pos + 1]));
}

std::int16_t decode_i16(std::span<const std::uint8_t> data, std::size_t pos) {
    return std::bit_cast<std::int16_t>(decode_u16(data, pos));
}

std::string decode_tag(std::span<const std::uint8_t> data, std::size_t pos) {
    check(pos <= data.size() && data.size() - pos >= 4, "decode_tag out of bounds");
    std::string tag(4, '\0');
    for (std::size_t i = 0; i < 4; ++i) {
        tag[i] = static_cast<char>(data[pos + i]);
    }
    return tag;
}

void mark_range(std::vector<std::uint8_t> &covered, std::size_t pos, std::size_t len,
                const std::string &what) {
    check(pos <= covered.size() && covered.size() - pos >= len, what + " exceeds table bounds");
    for (std::size_t i = 0; i < len; ++i) {
        check(covered[pos + i] == 0u, what + " overlaps another subtable");
        covered[pos + i] = 1u;
    }
}

DecodedGpos decode_and_verify_gpos(std::span<const std::uint8_t> data, std::size_t max_gid) {
    check(data.size() >= 10, "GPOS smaller than 10-byte v1.0 header");
    std::vector<std::uint8_t> covered(data.size(), 0u);
    mark_range(covered, 0, 10, "GPOS header");

    check(decode_u16(data, 0) == std::uint16_t{1}, "GPOS majorVersion must be 1");
    check(decode_u16(data, 2) == std::uint16_t{0}, "GPOS minorVersion must be 0");

    const std::size_t script_list_off = decode_u16(data, 4);
    const std::size_t feature_list_off = decode_u16(data, 6);
    const std::size_t lookup_list_off = decode_u16(data, 8);

    // ScriptList
    const std::size_t script_count = decode_u16(data, script_list_off);
    check(script_count == 2, "ScriptList must have exactly 2 scripts (DFLT, latn)");
    mark_range(covered, script_list_off, 2 + 6 * script_count, "ScriptList");

    const std::string expected_scripts[2] = {"DFLT", "latn"};
    std::string prev_script;
    for (std::size_t i = 0; i < script_count; ++i) {
        const std::string tag = decode_tag(data, script_list_off + 2 + 6 * i);
        check(tag == expected_scripts[i], "Unexpected script tag: " + tag);
        if (i > 0) {
            check(prev_script < tag, "ScriptList tags not strictly sorted");
        }
        prev_script = tag;

        const std::size_t script_rel = decode_u16(data, script_list_off + 6 + 6 * i);
        check(script_rel > 0, "Script offset must be non-zero");
        const std::size_t script_pos = script_list_off + script_rel;
        mark_range(covered, script_pos, 4, "Script table " + tag);

        const std::size_t default_lang_rel = decode_u16(data, script_pos);
        const std::size_t lang_sys_count = decode_u16(data, script_pos + 2);
        check(default_lang_rel > 0, "Script missing defaultLangSysOffset");
        check(lang_sys_count == 0, "Script must have no extra LangSys records");

        const std::size_t lang_pos = script_pos + default_lang_rel;
        mark_range(covered, lang_pos, 8, "Default LangSys " + tag);
        check(decode_u16(data, lang_pos) == std::uint16_t{0}, "LangSys lookupOrderOffset must be 0");
        check(decode_u16(data, lang_pos + 2) == std::uint16_t{0xFFFFu},
              "LangSys requiredFeatureIndex must be 0xFFFF");
        check(decode_u16(data, lang_pos + 4) == std::uint16_t{1},
              "LangSys featureIndexCount must be 1");
        check(decode_u16(data, lang_pos + 6) == std::uint16_t{0},
              "LangSys featureIndices[0] must be 0");
    }

    // FeatureList
    const std::size_t feature_count = decode_u16(data, feature_list_off);
    check(feature_count == 1, "FeatureList must contain exactly 1 feature ('kern')");
    mark_range(covered, feature_list_off, 2 + 6 * feature_count, "FeatureList");
    check(decode_tag(data, feature_list_off + 2) == "kern", "Only feature must be 'kern'");

    const std::size_t feat_rel = decode_u16(data, feature_list_off + 6);
    check(feat_rel > 0, "Feature offset must be non-zero");
    const std::size_t feat_pos = feature_list_off + feat_rel;
    mark_range(covered, feat_pos, 6, "Feature table");
    check(decode_u16(data, feat_pos) == std::uint16_t{0}, "featureParamsOffset must be 0");
    check(decode_u16(data, feat_pos + 2) == std::uint16_t{1}, "Feature lookupIndexCount must be 1");
    check(decode_u16(data, feat_pos + 4) == std::uint16_t{0}, "Feature lookupListIndices[0] must be 0");

    // LookupList
    const std::size_t lookup_count = decode_u16(data, lookup_list_off);
    check(lookup_count == 1, "LookupList must contain exactly 1 lookup");
    mark_range(covered, lookup_list_off, 2 + 2 * lookup_count, "LookupList");

    const std::size_t lookup_rel = decode_u16(data, lookup_list_off + 2);
    check(lookup_rel > 0, "Lookup offset must be non-zero");
    const std::size_t lookup_pos = lookup_list_off + lookup_rel;
    mark_range(covered, lookup_pos, 8, "Lookup table");
    check(decode_u16(data, lookup_pos) == std::uint16_t{2}, "LookupType must be 2 (PairPos)");
    check(decode_u16(data, lookup_pos + 2) == std::uint16_t{0}, "LookupFlag must be 0");
    check(decode_u16(data, lookup_pos + 4) == std::uint16_t{1}, "SubTableCount must be 1");

    const std::size_t sub_rel = decode_u16(data, lookup_pos + 6);
    check(sub_rel > 0, "Subtable offset must be non-zero");
    const std::size_t sub_pos = lookup_pos + sub_rel;

    // PairPosFormat1
    check(decode_u16(data, sub_pos) == std::uint16_t{1}, "PairPos posFormat must be 1");
    const std::uint16_t cov_rel = decode_u16(data, sub_pos + 2);
    check(cov_rel > 0, "Coverage offset must be non-zero");
    check(decode_u16(data, sub_pos + 4) == std::uint16_t{0x0004u},
          "valueFormat1 must be 0x0004 (X_ADVANCE)");
    check(decode_u16(data, sub_pos + 6) == std::uint16_t{0x0000u}, "valueFormat2 must be 0x0000");

    const std::size_t pair_set_count = decode_u16(data, sub_pos + 8);
    check(pair_set_count >= 1, "pairSetCount must be >= 1");
    mark_range(covered, sub_pos, 10 + 2 * pair_set_count, "PairPosFormat1 header");

    // CoverageFormat1
    const std::size_t cov_pos = sub_pos + cov_rel;
    check(decode_u16(data, cov_pos) == std::uint16_t{1}, "Coverage format must be 1");
    const std::size_t cov_glyph_count = decode_u16(data, cov_pos + 2);
    check(cov_glyph_count == pair_set_count, "Coverage glyphCount must equal pairSetCount");
    mark_range(covered, cov_pos, 4 + 2 * cov_glyph_count, "CoverageFormat1");

    DecodedGpos decoded;
    decoded.pair_set_count = pair_set_count;
    decoded.coverage_offset = cov_rel;

    std::uint16_t prev_first_gid = 0;
    for (std::size_t i = 0; i < pair_set_count; ++i) {
        const std::uint16_t first_gid = decode_u16(data, cov_pos + 4 + 2 * i);
        check(first_gid > prev_first_gid, "Coverage GIDs must be strictly sorted and > 0");
        check(static_cast<std::size_t>(first_gid) <= max_gid, "Coverage GID exceeds mapped letters");
        prev_first_gid = first_gid;

        const std::uint16_t ps_rel = decode_u16(data, sub_pos + 10 + 2 * i);
        check(ps_rel > 0, "PairSet offset must be non-zero");
        if (ps_rel > decoded.max_pair_set_offset) {
            decoded.max_pair_set_offset = ps_rel;
        }

        const std::size_t ps_pos = sub_pos + ps_rel;
        const std::size_t pair_value_count = decode_u16(data, ps_pos);
        check(pair_value_count >= 1, "PairSet pairValueCount must be >= 1");
        mark_range(covered, ps_pos, 2 + 4 * pair_value_count, "PairSet");

        std::uint16_t prev_second_gid = 0;
        for (std::size_t j = 0; j < pair_value_count; ++j) {
            const std::uint16_t second_gid = decode_u16(data, ps_pos + 2 + 4 * j);
            check(second_gid > prev_second_gid,
                  "PairSet secondGlyphs must be strictly sorted and > 0");
            check(static_cast<std::size_t>(second_gid) <= max_gid,
                  "PairSet secondGlyph exceeds mapped letters");
            prev_second_gid = second_gid;

            const std::int16_t x_advance = decode_i16(data, ps_pos + 4 + 4 * j);
            decoded.pairs.push_back(DecodedPair{first_gid, second_gid, x_advance});
        }
    }

    for (std::size_t i = 0; i < covered.size(); ++i) {
        check(covered[i] == 1u, "Uncovered gap or trailing byte in GPOS table");
    }
    return decoded;
}

void test_empty_pairs() {
    const std::vector<GridLetter> empty_letters;
    const std::vector<KerningPair> empty_pairs;
    check(pair_positioning(empty_letters, empty_pairs).empty(),
          "Empty letters and empty pairs must return empty bytes");

    const auto letters = make_letters({'A', 'V', 'W'});
    check(pair_positioning(letters, empty_pairs).empty(),
          "Valid letters with empty pairs must return empty bytes");

    std::vector<GridLetter> max_letters;
    max_letters.reserve(4096);
    for (std::uint32_t i = 0; i < 4096; ++i) {
        max_letters.push_back(make_letter(0x0020u + i));
    }
    check(pair_positioning(max_letters, empty_pairs).empty(),
          "4096 letters with empty pairs must return empty bytes");
}

void test_single_pair_and_exact_bytes() {
    const auto letters = make_letters({'A', 'T', 'V'}); // GIDs: A=1, T=2, V=3
    const std::vector<KerningPair> pairs = {{'A', 'V', -80}};
    const auto bytes = pair_positioning(letters, pairs);
    check(bytes.size() == 98, "Single-pair GPOS table should be 98 bytes");

    const DecodedGpos decoded = decode_and_verify_gpos(bytes, letters.size());
    check(decoded.pair_set_count == 1, "Expected 1 PairSet");
    check(decoded.pairs == std::vector<DecodedPair>{{1, 3, -80}}, "Decoded single pair mismatch");

    // Last 4 bytes are the PairValueRecord: secondGlyph=3 (0x0003), xAdvance=-80 (0xFFB0)
    check(bytes[94] == 0x00u && bytes[95] == 0x03u && bytes[96] == 0xFFu && bytes[97] == 0xB0u,
          "Unexpected raw bytes in PairValueRecord for ('A', 'V', -80)");
}

void test_sorting_grouping_and_determinism() {
    // Includes boundary Unicode scalars: U+0000, U+D7FF, U+E000, BMP, supplementary, U+10FFFF
    const auto letters =
        make_letters({0x0000u, 'A', 'T', 'V', 0xD7FFu, 0xE000u, 0x1F600u, 0x10FFFFu});
    // GIDs: 0x0000=1, A=2, T=3, V=4, 0xD7FF=5, 0xE000=6, 0x1F600=7, 0x10FFFF=8

    const std::vector<KerningPair> pairs_a = {
        {0x10FFFFu, 0x0000u, 25},
        {'V', 'A', -70},
        {'A', 'V', -80},
        {'A', 'A', 0},
        {'A', 'T', -45},
        {0xD7FFu, 0xE000u, 12},
        {0x1F600u, 0x1F600u, -120},
    };
    std::vector<KerningPair> pairs_b = pairs_a;
    std::reverse(pairs_b.begin(), pairs_b.end());

    const std::vector<KerningPair> pairs_c = {
        {'A', 'T', -45},
        {0x1F600u, 0x1F600u, -120},
        {'A', 'A', 0},
        {0x10FFFFu, 0x0000u, 25},
        {'A', 'V', -80},
        {0xD7FFu, 0xE000u, 12},
        {'V', 'A', -70},
    };

    const auto bytes_a = pair_positioning(letters, pairs_a);
    const auto bytes_b = pair_positioning(letters, pairs_b);
    const auto bytes_c = pair_positioning(letters, pairs_c);

    check(bytes_a == bytes_b && bytes_a == bytes_c,
          "GPOS encoding must be deterministic across input pair permutations");

    const DecodedGpos decoded = decode_and_verify_gpos(bytes_a, letters.size());
    const std::vector<DecodedPair> expected = {
        {2, 2, 0},
        {2, 3, -45},
        {2, 4, -80},
        {4, 2, -70},
        {5, 6, 12},
        {7, 7, -120},
        {8, 1, 25},
    };
    check(decoded.pair_set_count == 5, "Expected 5 distinct first glyphs");
    check(decoded.pairs == expected, "Canonical sorted pairs mismatch");
}

void test_int16_adjustment_boundaries() {
    const auto letters = make_letters({'A', 'B', 'C', 'D', 'E'});
    const std::vector<KerningPair> pairs = {
        {'A', 'A', -32768},
        {'A', 'B', -1},
        {'A', 'C', 0},
        {'A', 'D', 1},
        {'A', 'E', 32767},
    };
    const auto bytes = pair_positioning(letters, pairs);
    const DecodedGpos decoded = decode_and_verify_gpos(bytes, letters.size());
    const std::vector<DecodedPair> expected = {
        {1, 1, -32768},
        {1, 2, -1},
        {1, 3, 0},
        {1, 4, 1},
        {1, 5, 32767},
    };
    check(decoded.pairs == expected, "int16 boundary adjustments failed round-trip");
}

void test_max_4096_distinct_first_glyphs() {
    std::vector<GridLetter> letters;
    letters.reserve(4096);
    for (std::uint32_t i = 0; i < 4096; ++i) {
        // Non-contiguous scalars spanning BMP and supplementary planes, skipping surrogates
        std::uint32_t scalar = (i < 2048) ? (0x0020u + i * 3u) : (0x10000u + (i - 2048u) * 5u);
        letters.push_back(make_letter(scalar));
    }

    // Build 4096 pairs with 4096 distinct first glyphs in scrambled order
    std::vector<KerningPair> pairs;
    pairs.reserve(4096);
    std::vector<DecodedPair> expected;
    expected.reserve(4096);
    for (std::size_t i = 0; i < 4096; ++i) {
        const std::size_t idx = (i * 257u + 13u) % 4096u; // coprime permutation of 0..4095
        const std::size_t second_idx = (4095u - idx);
        const int adj = (idx == 0) ? -32768 : (idx == 4095 ? 32767 : static_cast<int>(idx) - 2048);
        pairs.push_back(KerningPair{letters[idx].scalar, letters[second_idx].scalar, adj});
    }
    for (std::size_t idx = 0; idx < 4096; ++idx) {
        const std::size_t second_idx = 4095u - idx;
        const int adj = (idx == 0) ? -32768 : (idx == 4095 ? 32767 : static_cast<int>(idx) - 2048);
        expected.push_back(DecodedPair{
            static_cast<std::uint16_t>(idx + 1),
            static_cast<std::uint16_t>(second_idx + 1),
            static_cast<std::int16_t>(adj),
        });
    }

    const auto bytes = pair_positioning(letters, pairs);
    const DecodedGpos decoded = decode_and_verify_gpos(bytes, letters.size());
    check(decoded.pair_set_count == 4096, "Expected 4096 distinct PairSets");
    check(decoded.max_pair_set_offset > 32767u,
          "Expected max pairSetOffset > INT16_MAX to exercise unsigned Offset16");
    check(decoded.pairs == expected, "4096 distinct first glyphs decode mismatch");
}

void test_max_4096_single_first_glyph_and_skewed() {
    std::vector<GridLetter> letters;
    letters.reserve(4096);
    for (std::uint32_t i = 0; i < 4096; ++i) {
        letters.push_back(make_letter(0x0040u + i));
    }

    // All 4096 pairs on the last glyph (GID 4096), input reversed
    std::vector<KerningPair> single_first_pairs;
    single_first_pairs.reserve(4096);
    for (std::size_t i = 4096; i > 0; --i) {
        const std::size_t j = i - 1;
        single_first_pairs.push_back(
            KerningPair{letters[4095].scalar, letters[j].scalar, static_cast<int>(j) - 1000});
    }
    const auto bytes1 = pair_positioning(letters, single_first_pairs);
    const DecodedGpos dec1 = decode_and_verify_gpos(bytes1, letters.size());
    check(dec1.pair_set_count == 1, "Expected 1 PairSet for single first glyph");
    check(dec1.pairs.size() == 4096, "Expected 4096 decoded pairs for single first glyph");
    for (std::size_t j = 0; j < 4096; ++j) {
        check(dec1.pairs[j] ==
                  DecodedPair{4096, static_cast<std::uint16_t>(j + 1),
                              static_cast<std::int16_t>(static_cast<int>(j) - 1000)},
              "Single first glyph pair mismatch");
    }

    // Skewed: 4095 pairs on first glyph GID 1, 1 pair on GID 4096
    std::vector<KerningPair> skewed_pairs;
    skewed_pairs.reserve(4096);
    skewed_pairs.push_back(KerningPair{letters[4095].scalar, letters[0].scalar, -55});
    for (std::size_t j = 0; j < 4095; ++j) {
        skewed_pairs.push_back(
            KerningPair{letters[0].scalar, letters[j].scalar, static_cast<int>(j % 200u) - 100});
    }
    const auto bytes2 = pair_positioning(letters, skewed_pairs);
    const DecodedGpos dec2 = decode_and_verify_gpos(bytes2, letters.size());
    check(dec2.pair_set_count == 2, "Expected 2 PairSets for skewed pairs");
    check(dec2.pairs.size() == 4096, "Expected 4096 decoded pairs for skewed case");
    check(dec2.pairs.back() == DecodedPair{4096, 1, -55}, "Last skewed pair mismatch");
}

void test_rejections() {
    const auto valid_letters = make_letters({'A', 'B', 'V'});
    const std::vector<KerningPair> empty_pairs;

    // Duplicate pairs (same and differing adjustments)
    expect_throws(
        [&] {
            const std::vector<KerningPair> p = {{'A', 'V', -50}, {'A', 'V', -50}};
            (void)pair_positioning(valid_letters, p);
        },
        "duplicate pair same adjustment");
    expect_throws(
        [&] {
            const std::vector<KerningPair> p = {{'A', 'V', -50}, {'B', 'A', 10}, {'A', 'V', -60}};
            (void)pair_positioning(valid_letters, p);
        },
        "duplicate pair different adjustment");

    // Missing glyphs
    expect_throws(
        [&] {
            const std::vector<KerningPair> p = {{'Z', 'A', -10}};
            (void)pair_positioning(valid_letters, p);
        },
        "missing left scalar");
    expect_throws(
        [&] {
            const std::vector<KerningPair> p = {{'A', 'Z', -10}};
            (void)pair_positioning(valid_letters, p);
        },
        "missing right scalar");
    expect_throws(
        [&] {
            const std::vector<GridLetter> none;
            const std::vector<KerningPair> p = {{'A', 'B', -10}};
            (void)pair_positioning(none, p);
        },
        "empty letters with non-empty pairs");

    // Invalid Unicode scalars in letters (surrogates & > 0x10FFFF)
    const std::uint32_t bad_scalars[] = {0xD800u, 0xDC00u, 0xDFFFu, 0x110000u, 0xFFFFFFFFu};
    for (std::uint32_t bad : bad_scalars) {
        expect_throws(
            [&] {
                const auto l = make_letters({'A', bad});
                const std::vector<KerningPair> p = {{'A', 'A', -10}};
                (void)pair_positioning(l, p);
            },
            "invalid scalar in letters with pair");
        expect_throws(
            [&] {
                const auto l = make_letters({bad});
                (void)pair_positioning(l, empty_pairs);
            },
            "invalid scalar in letters with empty pairs");
        expect_throws(
            [&] {
                const std::vector<KerningPair> p = {{bad, 'A', -10}};
                (void)pair_positioning(valid_letters, p);
            },
            "invalid left scalar in pair");
        expect_throws(
            [&] {
                const std::vector<KerningPair> p = {{'A', bad, -10}};
                (void)pair_positioning(valid_letters, p);
            },
            "invalid right scalar in pair");
    }

    // Unordered and duplicate letters
    expect_throws(
        [&] {
            const auto l = make_letters({'B', 'A'});
            const std::vector<KerningPair> p = {{'A', 'B', -10}};
            (void)pair_positioning(l, p);
        },
        "descending letters with pair");
    expect_throws(
        [&] {
            const auto l = make_letters({'B', 'A'});
            (void)pair_positioning(l, empty_pairs);
        },
        "descending letters with empty pairs");
    expect_throws(
        [&] {
            const auto l = make_letters({'A', 'C', 'B'});
            const std::vector<KerningPair> p = {{'A', 'B', -10}};
            (void)pair_positioning(l, p);
        },
        "out-of-order letters in middle");
    expect_throws(
        [&] {
            const auto l = make_letters({'A', 'A', 'B'});
            const std::vector<KerningPair> p = {{'A', 'B', -10}};
            (void)pair_positioning(l, p);
        },
        "duplicate scalar in letters");
    expect_throws(
        [&] {
            const auto l = make_letters({'A', 'A'});
            (void)pair_positioning(l, empty_pairs);
        },
        "duplicate scalar in letters with empty pairs");

    // Invalid int16 adjustments
    const int bad_adjustments[] = {
        -32769,
        32768,
        std::numeric_limits<int>::min(),
        std::numeric_limits<int>::max(),
    };
    for (int adj : bad_adjustments) {
        expect_throws(
            [&] {
                const std::vector<KerningPair> p = {{'A', 'V', adj}};
                (void)pair_positioning(valid_letters, p);
            },
            "out-of-range int16 adjustment");
    }

    // Exceeding max 4096 letters
    {
        std::vector<GridLetter> too_many_letters;
        too_many_letters.reserve(4097);
        for (std::uint32_t i = 0; i < 4097; ++i) {
            too_many_letters.push_back(make_letter(0x0020u + i));
        }
        expect_throws(
            [&] {
                const std::vector<KerningPair> p = {{0x0020u, 0x0021u, -10}};
                (void)pair_positioning(too_many_letters, p);
            },
            "4097 letters with pair");
        expect_throws(
            [&] { (void)pair_positioning(too_many_letters, empty_pairs); },
            "4097 letters with empty pairs");
    }

    // Exceeding max 4096 pairs
    {
        std::vector<GridLetter> max_letters;
        max_letters.reserve(4096);
        for (std::uint32_t i = 0; i < 4096; ++i) {
            max_letters.push_back(make_letter(0x0020u + i));
        }
        std::vector<KerningPair> too_many_pairs;
        too_many_pairs.reserve(4097);
        for (std::size_t i = 0; i < 4096; ++i) {
            too_many_pairs.push_back(KerningPair{max_letters[0].scalar, max_letters[i].scalar, -1});
        }
        too_many_pairs.push_back(KerningPair{max_letters[1].scalar, max_letters[0].scalar, -1});
        expect_throws(
            [&] { (void)pair_positioning(max_letters, too_many_pairs); },
            "4097 pairs");
    }
}

} // namespace

int main() {
    struct TestCase {
        const char *name;
        void (*fn)();
    };

    const TestCase tests[] = {
        {"empty_pairs", test_empty_pairs},
        {"single_pair_and_exact_bytes", test_single_pair_and_exact_bytes},
        {"sorting_grouping_and_determinism", test_sorting_grouping_and_determinism},
        {"int16_adjustment_boundaries", test_int16_adjustment_boundaries},
        {"max_4096_distinct_first_glyphs", test_max_4096_distinct_first_glyphs},
        {"max_4096_single_first_glyph_and_skewed", test_max_4096_single_first_glyph_and_skewed},
        {"rejections", test_rejections},
    };

    int failures = 0;
    for (const TestCase &tc : tests) {
        try {
            tc.fn();
        } catch (const std::exception &e) {
            std::cerr << "[FAIL] " << tc.name << ": " << e.what() << '\n';
            ++failures;
        } catch (...) {
            std::cerr << "[FAIL] " << tc.name << ": unknown exception\n";
            ++failures;
        }
    }

    if (failures != 0) {
        std::cerr << failures << " test(s) failed.\n";
        return 1;
    }
    return 0;
}
