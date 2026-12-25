#include "unicode_data.hpp"

#include <algorithm>
#include <iterator>

namespace glyphometry::unicode {
namespace {

struct CharacterRecord {
    std::uint8_t category, combining_class, joining, script, syllabic, positional, bidi, flags;
};
struct Decomposition {
    char32_t from, first, second;
};
struct CharacterPair {
    char32_t from, to;
};
struct Bracket {
    char32_t from, to;
    bool opens;
};

#include "unicode_tables.inc"

constexpr unsigned block_size = 128;

// Hangul syllables are composed by arithmetic (section 3.12 of the standard).
constexpr char32_t hangul_first = 0xAC00, leading_first = 0x1100, vowel_first = 0x1161, trailing_base = 0x11A7;
constexpr unsigned leading_count = 19, vowel_count = 21, trailing_count = 28,
                   hangul_count = leading_count * vowel_count * trailing_count;

template <class Table> auto find(const Table &table, char32_t c) {
    const auto found = std::lower_bound(std::begin(table), std::end(table), c,
                                        [](const auto &entry, char32_t value) { return entry.from < value; });
    return found != std::end(table) && found->from == c ? found : std::end(table);
}

} // namespace

Properties properties(char32_t c) {
    c = std::min<char32_t>(c, 0x10FFFF); // an unassigned character
    const auto &r = records[blocks[block_index[c / block_size]][c % block_size]];
    return {static_cast<Category>(r.category),
            r.combining_class,
            static_cast<Joining>(r.joining),
            tag(script_codes[r.script]),
            static_cast<Syllabic>(r.syllabic),
            static_cast<Positional>(r.positional),
            static_cast<Bidi>(r.bidi),
            (r.flags & 1) != 0,
            (r.flags & 2) != 0,
            (r.flags & 4) != 0};
}

std::optional<std::pair<char32_t, char32_t>> decompose(char32_t c) {
    if (c >= hangul_first && c < hangul_first + hangul_count) {
        const unsigned index = c - hangul_first, trailing = index % trailing_count;
        if (trailing)
            return std::pair{c - trailing, trailing_base + trailing};
        const unsigned pair = index / trailing_count;
        return std::pair{leading_first + pair / vowel_count, vowel_first + pair % vowel_count};
    }
    const auto found = find(decompositions, c);
    if (found == std::end(decompositions))
        return std::nullopt;
    return std::pair{found->first, found->second};
}

std::optional<char32_t> compose(char32_t a, char32_t b) {
    if (a >= leading_first && a < leading_first + leading_count && b >= vowel_first && b < vowel_first + vowel_count)
        return hangul_first + ((a - leading_first) * vowel_count + (b - vowel_first)) * trailing_count;
    if (a >= hangul_first && a < hangul_first + hangul_count && (a - hangul_first) % trailing_count == 0 &&
        b > trailing_base && b < trailing_base + trailing_count)
        return a + (b - trailing_base);
    if (!b)
        return std::nullopt;
    const std::pair key{a, b};
    const auto found = std::lower_bound(std::begin(compositions), std::end(compositions), key,
                                        [](std::uint16_t i, const auto &k) {
                                            return std::pair{decompositions[i].first, decompositions[i].second} < k;
                                        });
    if (found == std::end(compositions) || decompositions[*found].first != a || decompositions[*found].second != b)
        return std::nullopt;
    return decompositions[*found].from;
}

char32_t mirrored(char32_t c) {
    const auto found = find(mirrors, c);
    return found == std::end(mirrors) ? c : found->to;
}

std::optional<PairedBracket> paired_bracket(char32_t c) {
    const auto found = find(brackets, c);
    if (found == std::end(brackets))
        return std::nullopt;
    return PairedBracket{found->to, found->opens};
}

bool right_to_left(Tag script) {
    // Scripts whose characters have the bidirectional classes R or AL.
    constexpr Tag scripts[] = {
        tag("Adlm"), tag("Arab"), tag("Armi"), tag("Avst"), tag("Chrs"), tag("Cprt"), tag("Elym"), tag("Gara"),
        tag("Hatr"), tag("Hebr"), tag("Hung"), tag("Khar"), tag("Lydi"), tag("Mand"), tag("Mani"), tag("Mend"),
        tag("Merc"), tag("Mero"), tag("Narb"), tag("Nbat"), tag("Nkoo"), tag("Orkh"), tag("Ougr"), tag("Palm"),
        tag("Phli"), tag("Phlp"), tag("Phnx"), tag("Prti"), tag("Rohg"), tag("Samr"), tag("Sarb"), tag("Sidt"),
        tag("Sogd"), tag("Sogo"), tag("Syrc"), tag("Thaa"), tag("Yezi")};
    return std::binary_search(std::begin(scripts), std::end(scripts), script);
}

} // namespace glyphometry::unicode
