#include "syllables.hpp"
#include "text.hpp"

#include <algorithm>
#include <string_view>

namespace glyphometry::layout {
namespace {

using unicode::tag;

// Vowels that look like another letter with one of the signs after them. The
// Unicode Standard advises against such spellings, script by script.
struct Lookalike {
    char32_t first;
    std::u32string_view signs;
};
constexpr Lookalike lookalikes[] = {
    {0x0905, U"\u093A\u093B\u093E\u0945\u0946\u0949\u094A\u094B\u094C\u094F\u0956\u0957"}, // Devanagari
    {0x0906, U"\u093A\u0945\u0946\u0947\u0948"},
    {0x0909, U"\u0941"},
    {0x090F, U"\u0945\u0946\u0947"},
    {0x0985, U"\u09BE"}, // Bengali
    {0x098B, U"\u09C3"},
    {0x098C, U"\u09E2"},
    {0x0A05, U"\u0A3E\u0A48\u0A4C"}, // Gurmukhi
    {0x0A72, U"\u0A3F\u0A40\u0A47"},
    {0x0A73, U"\u0A41\u0A42\u0A4B"},
    {0x0A85, U"\u0ABE\u0AC5\u0AC7\u0AC8\u0AC9\u0ACB\u0ACC"}, // Gujarati
    {0x0AC5, U"\u0ABE"},
    {0x0B05, U"\u0B3E"}, // Oriya
    {0x0B0F, U"\u0B57"},
    {0x0B13, U"\u0B57"},
    {0x0B85, U"\u0BC2"}, // Tamil
    {0x0C12, U"\u0C4C\u0C55"}, // Telugu
    {0x0C3F, U"\u0C55"},
    {0x0C46, U"\u0C55"},
    {0x0C4A, U"\u0C55"},
    {0x0C89, U"\u0CBE"}, // Kannada
    {0x0C8B, U"\u0CBE"},
    {0x0C92, U"\u0CCC"},
    {0x0D07, U"\u0D57"}, // Malayalam
    {0x0D09, U"\u0D57"},
    {0x0D0E, U"\u0D46"},
    {0x0D12, U"\u0D3E\u0D57"},
    {0x0D85, U"\u0DCF\u0DD0\u0DD1"}, // Sinhala
    {0x0D8B, U"\u0DDF"},
    {0x0D8D, U"\u0DD8"},
    {0x0D8F, U"\u0DDF"},
    {0x0D91, U"\u0DCA\u0DD9\u0DDA\u0DDC\u0DDD\u0DDE"},
    {0x0D94, U"\u0DDF"},
    {0x11005, U"\U00011038"}, // Brahmi
    {0x1100B, U"\U0001103E"},
    {0x1100F, U"\U00011042"},
    {0x11200, U"\U0001122C\U00011231\U00011233"}, // Khojki
    {0x11206, U"\U0001122C"},
    {0x11240, U"\U0001122E"},
    {0x112B0, U"\U000112E0\U000112E5\U000112E6\U000112E7\U000112E8"}, // Khudawadi
    {0x11481, U"\U000114B0"}, // Tirhuta
    {0x1148B, U"\U000114BA"},
    {0x1148D, U"\U000114BA"},
    {0x114AA, U"\U000114B5\U000114B6"},
    {0x11600, U"\U00011639\U0001163A"}, // Modi
    {0x11601, U"\U00011639\U0001163A"},
    {0x11680, U"\U000116AD\U000116B4\U000116B5"}, // Takri
    {0x11686, U"\U000116B2"}};

bool looks_alike(char32_t first, char32_t second) {
    const auto found = std::lower_bound(std::begin(lookalikes), std::end(lookalikes), first,
                                        [](const Lookalike &l, char32_t c) { return l.first < c; });
    return found != std::end(lookalikes) && found->first == first && found->signs.find(second) != found->signs.npos;
}

} // namespace

void separate_lookalike_vowels(ShapingContext &context) {
    auto &items = context.run.items;
    const auto character = [&](std::size_t i) { return items[i].character; };
    std::vector<Item> out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        // Reph over the vowel i looks like the long vowel in Devanagari.
        const bool reph = i >= 2 && character(i - 2) == 0x0930 && character(i - 1) == 0x094D && character(i) == 0x0907;
        if (reph || (i > 0 && looks_alike(character(i - 1), character(i)))) {
            auto circle = items[i];
            set_character(circle, 0x25CC);
            out.push_back(circle);
        }
        out.push_back(items[i]);
    }
    items = std::move(out);
}

} // namespace glyphometry::layout
