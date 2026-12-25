// Unicode character data: properties of known characters, and normalization
// built on it for characters that decompose in several steps.
#include "unicode_data.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
using namespace glyphometry::unicode;

void check(bool ok, const std::string &why) {
    if (!ok) throw std::runtime_error(why);
}

using Pair = std::pair<char32_t, char32_t>;

void test_properties() {
    const auto beh = properties(0x628), shadda = properties(0x651), ka = properties(0x915);
    check(beh.joining == Joining::dual && beh.script == tag("Arab") && beh.bidi == Bidi::AL && beh.letter(), "beh");
    check(shadda.mark() && shadda.combining_class == 33 && shadda.script == inherited, "shadda");
    check(ka.syllabic == Syllabic::consonant && ka.positional == Positional::none && ka.script == tag("Deva"), "ka");
    check(properties(0x93F).positional == Positional::left, "vowel sign i stands before its consonant");
    check(properties(0x94D).syllabic == Syllabic::virama, "virama");
    check(properties(0x200D).default_ignorable && properties(0x200D).category == Category::format, "ZWJ");
    check(properties(0x710).joining == Joining::alaph && properties(0x715).joining == Joining::dalath_rish, "Syriac");
    check(properties(0x1F600).extended_pictographic && !properties('a').extended_pictographic, "pictographs");
    // Characters without data, inside and beyond the code space.
    check(properties(0x378).category == Category::unassigned && properties(0x378).script == unknown, "unassigned");
    check(properties(0xFFFFFFFF).script == unknown, "beyond Unicode");
    check(right_to_left(tag("Hebr")) && right_to_left(tag("Adlm")) && !right_to_left(tag("Latn")), "direction");
}

void test_composition() {
    check(decompose(0x1ED9) == Pair{0x1ECD, 0x302} && decompose(0x1ECD) == Pair{'o', 0x323}, "o with two marks");
    check(compose(0x1ECD, 0x302) == U'\u1ED9' && !compose('o', 'o'), "composition");
    check(decompose(0x212B) == Pair{0xC5, 0}, "the angstrom sign stands for one letter");
    check(!compose(0x915, 0x93C) && decompose(0x958) == Pair{0x915, 0x93C}, "composition exclusions");
    check(decompose(0xAC01) == Pair{0xAC00, 0x11A8} && decompose(0xAC00) == Pair{0x1100, 0x1161}, "Hangul syllables");
    check(compose(0xAC00, 0x11A8) == U'\uAC01' && compose(0x1100, 0x1161) == U'\uAC00', "Hangul jamo");
    check(!compose(0xAC01, 0x11A8) && !decompose('a'), "no decomposition");
}

void test_brackets() {
    check(mirrored('(') == ')' && mirrored(0x2264) == 0x2265 && mirrored('a') == 'a', "mirrored shapes");
    check(paired_bracket('[')->opens && paired_bracket(']')->other == '[' && !paired_bracket('<'), "brackets");
}

} // namespace

int main() try {
    test_properties();
    test_composition();
    test_brackets();
    std::cout << "unicode data checks passed\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "unicode test: " << e.what() << '\n';
    return 1;
}
