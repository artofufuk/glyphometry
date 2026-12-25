#include "script_shaper.hpp"

#include "positioning.hpp"
#include "text.hpp"

#include <algorithm>

namespace glyphometry::layout {

using unicode::tag;

namespace {

class HebrewShaper : public ScriptShaper {
  public:
    HebrewShaper() { positioning_script = "hebr"; }

  private:
    // Old fonts draw points only in the presentation forms, which Unicode
    // does not compose.
    std::optional<char32_t> compose(const ShapingContext &context, char32_t a, char32_t b) const override {
        if (const auto composed = unicode::compose(a, b))
            return composed;
        if (context.plan.mask("mark"))
            return std::nullopt;
        constexpr char32_t first = 0xFB1D, last = 0xFB4E, dagesh = 0x05BC;
        constexpr char32_t shin_with_shin_dot = 0xFB2A, shin_with_sin_dot = 0xFB2B;
        for (auto c = first; c <= last; ++c)
            if (unicode::decompose(c) == std::pair{a, b})
                return c;
        // The dagesh comes last here but first in the decomposition.
        if (b == dagesh && (a == shin_with_shin_dot || a == shin_with_sin_dot))
            return a + 2;
        return std::nullopt;
    }

    // Meteg goes before sheva or hiriq when patah or qamats comes first.
    void order_marks(const ShapingContext &, std::vector<Item> &items, std::size_t start,
                     std::size_t end) const override {
        constexpr std::uint8_t patah = 20, qamats = 21, sheva = 22, hiriq = 23, meteg = 25, below = 220;
        for (auto i = start + 2; i < end; ++i) {
            const auto a = items[i - 2].combining_class, b = items[i - 1].combining_class, c = items[i].combining_class;
            if ((a == patah || a == qamats) && (b == sheva || b == hiriq) && (c == meteg || c == below)) {
                merge_clusters(items, i - 1, i + 1);
                std::swap(items[i - 1], items[i]);
                return;
            }
        }
    }
};

// Thai and Lao. Fonts draw sara am as its two parts, with the ring over the
// consonant and under its tone mark.
class ThaiShaper : public ScriptShaper {
  public:
    ThaiShaper() { places_marks = false; }

  private:
    static constexpr char32_t lao_offset = 0x80;
    static constexpr char32_t as_thai(char32_t c) { return c & ~lao_offset; }
    static bool above_base(char32_t c) {
        c = as_thai(c);
        return (c >= 0x0E34 && c <= 0x0E37) || (c >= 0x0E47 && c <= 0x0E4E) || c == 0x0E31 || c == 0x0E3B;
    }

    void prepare_text(ShapingContext &context) const override {
        constexpr char32_t sara_am = 0x0E33, to_ring = 0x0E4D - sara_am;
        auto &items = context.run.items;
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto c = items[i].character;
            if (as_thai(c) != sara_am)
                continue;
            auto ring = items[i];
            set_character(ring, c + to_ring);
            ring.continuation = true;
            ring.category = unicode::Category::nonspacing_mark;
            set_character(items[i], c - 1); // sara aa
            auto to = i;
            while (to > 0 && above_base(items[to - 1].character))
                --to;
            items.insert(iterator_at(items, to), ring);
            ++i;
            merge_clusters(items, to < i - 1 || to == 0 ? to : to - 1, i + 1);
        }
    }
};

// Hangul syllables are composed where the font has them. Otherwise the jamo
// of old syllables take their forms by features.
class HangulShaper : public ScriptShaper {
  public:
    HangulShaper() {
        zero_marks = ZeroMarks::never;
        places_marks = false;
        normalization = Normalization::none;
    }

  private:
    // Kept in Item::kind until the masks are set.
    enum Jamo : std::uint8_t { none, leading, vowel, trailing };

    static constexpr bool between(char32_t c, char32_t a, char32_t b) { return c >= a && c <= b; }
    static bool is_leading(char32_t c) { return between(c, 0x1100, 0x115F) || between(c, 0xA960, 0xA97C); }
    static bool is_vowel(char32_t c) { return between(c, 0x1160, 0x11A7) || between(c, 0xD7B0, 0xD7C6); }
    static bool is_trailing(char32_t c) { return between(c, 0x11A8, 0x11FF) || between(c, 0xD7CB, 0xD7FB); }
    static bool is_syllable(char32_t c) { return between(c, 0xAC00, 0xD7A3); }
    static bool is_tone(char32_t c) { return c == 0x302E || c == 0x302F; }

    void list_features(ShapePlan &plan) const override {
        for (const auto *feature : {"ljmo", "vjmo", "tjmo"})
            plan.add(feature);
    }
    // Some fonts apply the lookups of all jamo in calt.
    void override_features(ShapePlan &plan) const override { plan.disable("calt"); }

    void prepare_text(ShapingContext &context) const override {
        const auto input = std::move(context.run.items);
        auto &out = context.run.items;
        out.clear();
        // Where the last syllable starts and ends in out; the same if none.
        std::size_t start = 0, end = 0;
        const auto character = [&](std::size_t i) { return i < input.size() ? input[i].character : U'\0'; };
        const auto put = [&](Item item, char32_t c, Jamo kind) {
            set_character(item, c);
            item.kind = kind;
            out.push_back(item);
        };
        const auto put_whole = [&](std::size_t i, std::size_t count, char32_t c) {
            put(input[i], c, none);
            for (std::size_t k = 1; k < count; ++k)
                out.push_back(input[i + k]);
            merge_clusters(out, start, out.size());
            out.resize(start + 1);
        };
        for (std::size_t i = 0; i < input.size();) {
            const auto c = character(i);
            if (is_tone(c)) {
                put_tone(context, input[i++], start, end);
                start = end = out.size();
                continue;
            }
            start = end = out.size();
            if (is_leading(c) && is_vowel(character(i + 1))) {
                const auto v = character(i + 1), t = is_trailing(character(i + 2)) ? character(i + 2) : U'\0';
                const std::size_t count = t ? 3 : 2;
                auto whole = unicode::compose(c, v);
                if (whole && t)
                    whole = unicode::compose(*whole, t);
                if (whole && context.glyph(*whole)) {
                    put_whole(i, count, *whole);
                } else {
                    constexpr Jamo kinds[] = {leading, vowel, trailing};
                    for (std::size_t k = 0; k < count; ++k)
                        put(input[i + k], character(i + k), kinds[k]);
                    merge_clusters(out, start, out.size());
                }
                i += count;
                end = out.size();
                continue;
            }
            if (is_syllable(c)) {
                const auto t = is_trailing(character(i + 1)) ? character(i + 1) : U'\0';
                const auto with_t = t ? unicode::compose(c, t) : std::nullopt;
                if (with_t && context.glyph(*with_t)) {
                    put_whole(i, 2, *with_t);
                    i += 2;
                    end = out.size();
                    continue;
                }
                const bool has = context.glyph(c).has_value();
                const auto parts = split(c);
                const bool complete = parts[2] != 0;
                if (!has || (t && !complete)) {
                    const auto drawn = [&](char32_t part) { return !part || context.glyph(part); };
                    if (std::all_of(parts.begin(), parts.end(), drawn)) {
                        put(input[i], parts[0], leading);
                        put(input[i], parts[1], vowel);
                        if (complete)
                            put(input[i], parts[2], trailing);
                        ++i;
                        if (has && !complete)
                            put(input[i++], t, trailing);
                        merge_clusters(out, start, out.size());
                        end = out.size();
                        continue;
                    }
                }
                if (has)
                    end = start + 1;
            }
            out.push_back(input[i++]);
        }
    }

    static std::array<char32_t, 3> split(char32_t syllable) {
        auto parts = *unicode::decompose(syllable);
        if (!is_syllable(parts.first))
            return {parts.first, parts.second, 0};
        const auto pair = *unicode::decompose(parts.first);
        return {pair.first, pair.second, parts.second};
    }

    // A tone mark is drawn to the left of its syllable, or over it if it has
    // no width. Without a syllable it goes on a dotted circle.
    static void put_tone(ShapingContext &context, const Item &tone, std::size_t start, std::size_t end) {
        auto &out = context.run.items;
        const auto has_width = [&] {
            const auto glyph = context.glyph(tone.character);
            return !glyph || context.font.advance(*glyph) != 0;
        };
        if (start < end && end == out.size()) {
            out.push_back(tone);
            if (has_width()) {
                merge_clusters(out, start, out.size());
                std::rotate(iterator_at(out, start), out.end() - 1, out.end());
            }
            return;
        }
        constexpr char32_t dotted_circle = 0x25CC;
        if (!context.glyph(dotted_circle)) {
            out.push_back(tone);
            return;
        }
        auto circle = tone;
        set_character(circle, dotted_circle);
        const bool left = has_width();
        out.push_back(left ? tone : circle);
        out.push_back(left ? circle : tone);
    }

    void set_masks(ShapingContext &context) const override {
        const Mask masks[] = {0, context.plan.mask("ljmo"), context.plan.mask("vjmo"), context.plan.mask("tjmo")};
        for (auto &item : context.run.items)
            item.mask |= masks[item.kind];
    }
};

} // namespace

const ScriptShaper &default_shaper() {
    static const ScriptShaper shaper;
    return shaper;
}

const ScriptShaper &plain_shaper() {
    static const auto shaper = [] {
        ScriptShaper plain;
        plain.zero_marks = ScriptShaper::ZeroMarks::never;
        plain.places_marks = false;
        plain.normalization = ScriptShaper::Normalization::none;
        return plain;
    }();
    return shaper;
}

const ScriptShaper &hebrew_shaper() {
    static const HebrewShaper shaper;
    return shaper;
}

const ScriptShaper &thai_shaper() {
    static const ThaiShaper shaper;
    return shaper;
}

const ScriptShaper &hangul_shaper() {
    static const HangulShaper shaper;
    return shaper;
}

const ScriptShaper &script_shaper(Tag script, Direction direction, std::string_view chosen_script) {
    // Fonts for the third version of the tags of India leave the reordering to
    // the universal shaper.
    if (uses_universal_shaper(script) || (chosen_script.ends_with('3') && script != tag("Mymr")))
        return chosen_script != "DFLT" && chosen_script != "latn" ? universal_shaper() : default_shaper();
    const bool own_lookups = chosen_script != "DFLT";
    switch (script) {
    case tag("Arab"):
    case tag("Syrc"):
        // Fonts with lookups for the default script only may still have forms.
        if (horizontal(direction) && (own_lookups || script == tag("Arab")))
            return arabic_shaper();
        return default_shaper();
    case tag("Hebr"):
        return hebrew_shaper();
    case tag("Thai"):
    case tag("Laoo"):
        return thai_shaper();
    case tag("Hang"):
        return hangul_shaper();
    case tag("Beng"):
    case tag("Deva"):
    case tag("Gujr"):
    case tag("Guru"):
    case tag("Knda"):
    case tag("Mlym"):
    case tag("Orya"):
    case tag("Taml"):
    case tag("Telu"):
        return own_lookups && chosen_script != "latn" ? indic_shaper() : default_shaper();
    case tag("Khmr"):
        return khmer_shaper();
    case tag("Mymr"):
        // Fonts with the first tag expect glyphs as they are typed.
        return own_lookups && chosen_script != "latn" && chosen_script != "mymr" ? myanmar_shaper() : default_shaper();
    default:
        return default_shaper();
    }
}

} // namespace glyphometry::layout
