#include "text.hpp"

#include <algorithm>
#include <utility>

namespace glyphometry::layout {

using Normalization = ScriptShaper::Normalization;

std::uint8_t reordered_class(char32_t c, std::uint8_t canonical) {
    switch (c) {
    case 0x1A60: // the Tai Tham sakot stands behind tone marks
    case 0x0FC6: // the Tibetan padma stands behind vowels
        return 254;
    case 0x0F39: // the Tibetan tsa-phru stands before the vowel u
        return 127;
    default:
        break;
    }
    if (canonical >= 10 && canonical <= 26) {
        // Hebrew points: shin and sin dots first, then dagesh, rafe, holam,
        // the points below and meteg.
        constexpr std::uint8_t hebrew[] = {22, 15, 16, 17, 23, 18, 19, 20, 21, 14, 24, 12, 25, 13, 10, 11, 26};
        return hebrew[canonical - 10];
    }
    switch (canonical) {
    case 33: // the Arabic shadda stands before the vowels
        return 27;
    case 27: case 28: case 29: case 30: case 31: case 32:
        return static_cast<std::uint8_t>(canonical + 1);
    case 84: case 91: // Telugu length marks stand before the virama
        return canonical == 84 ? 4 : 5;
    case 103: // Thai sara u and uu stand before the virama
        return 3;
    case 130: // Tibetan vowels above stand behind those below
        return 132;
    case 132:
        return 131;
    default:
        return canonical;
    }
}

namespace {

constexpr char32_t space = 0x20, hyphen = 0x2010, non_breaking_hyphen = 0x2011, grapheme_joiner = 0x034F;

class Normalizer {
  public:
    explicit Normalizer(ShapingContext &context)
        : context_(context), shaper_(context.plan.script_shaper()), items_(context.run.items),
          // Without splitting first a character that the font has is final.
          keep_whole_(shaper_.normalization != Normalization::split_first) {}

    void run() {
        const bool simple = split();
        if (simple)
            return;
        sort_marks();
        if (shaper_.normalization != Normalization::none)
            join();
    }

  private:
    ShapingContext &context_;
    const ScriptShaper &shaper_;
    std::vector<Item> &items_;
    const bool keep_whole_;
    std::vector<Item> out_;

    void write(Item item, char32_t c, GlyphId glyph) {
        if (item.character != c) {
            const bool continues = item.continuation;
            set_character(item, c);
            item.continuation |= continues;
        }
        item.glyph = glyph;
        out_.push_back(item);
    }

    // Returns false when marks need sorting and joining.
    bool split() {
        bool simple = true;
        for (std::size_t i = 0; i < items_.size();) {
            auto end = i + 1;
            while (end < items_.size() && items_[end].mark())
                ++end;
            if (end == i + 1) {
                split_character(items_[i], keep_whole_);
            } else {
                simple = false;
                split_cluster(i, end);
            }
            i = end;
        }
        items_ = std::move(out_);
        return simple;
    }

    void split_cluster(std::size_t i, std::size_t end) {
        const auto selects = [](const Item &item) { return unicode::variation_selector(item.character); };
        if (std::any_of(iterator_at(items_, i), iterator_at(items_, end), selects)) {
            select_variations(i, end);
            return;
        }
        for (; i < end; ++i)
            split_character(items_[i], shaper_.normalization == Normalization::none);
    }

    // Characters that a selector follows never split.
    void select_variations(std::size_t i, std::size_t end) {
        const auto plain = [&](std::size_t k) {
            const auto c = items_[k].character;
            write(items_[k], c, context_.glyph(c).value_or(0));
        };
        while (i < end) {
            if (i + 1 == end || !unicode::variation_selector(items_[i + 1].character)) {
                plain(i++);
                continue;
            }
            const auto &font = context_.font;
            const auto glyph = font.variant ? font.variant(items_[i].character, items_[i + 1].character) : std::nullopt;
            if (glyph) {
                merge_clusters(items_, i, i + 2);
                write(items_[i], items_[i].character, *glyph);
            } else { // left to the lookups
                plain(i);
                plain(i + 1);
            }
            for (i += 2; i < end && unicode::variation_selector(items_[i].character); ++i)
                plain(i);
        }
    }

    void split_character(const Item &item, bool keep_whole) {
        const auto c = item.character;
        const auto glyph = context_.glyph(c);
        if (keep_whole && glyph) {
            write(item, c, *glyph);
            return;
        }
        if (write_parts(item, c, keep_whole))
            return;
        if (glyph) {
            write(item, c, *glyph);
            return;
        }
        if (item.category == unicode::Category::space_separator) {
            if (const auto blank = context_.glyph(space); blank && c != 0x1680) {
                write(item, c, *blank);
                out_.back().missing_space = true;
                return;
            }
        }
        if (c == non_breaking_hyphen) {
            if (const auto other = context_.glyph(hyphen)) {
                write(item, c, *other);
                return;
            }
        }
        write(item, c, 0);
    }

    // Writes the parts of a character if the font has all of them. With
    // `few`, no part splits further than the font needs.
    bool write_parts(const Item &item, char32_t c, bool few) {
        const auto parts = shaper_.decompose(context_, c);
        if (!parts)
            return false;
        const auto [a, b] = *parts;
        const auto second = b ? context_.glyph(b) : std::nullopt;
        if (b && !second)
            return false;
        const auto first = context_.glyph(a);
        if (!(few && first) && write_parts(item, a, few)) {
            // the first part is written
        } else if (first) {
            write(item, a, *first);
        } else {
            return false;
        }
        if (b)
            write(item, b, *second);
        return true;
    }

    void sort_marks() {
        const auto class_of = [&](std::size_t i) { return items_[i].combining_class; };
        constexpr std::size_t max_marks = 32;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            if (!class_of(i))
                continue;
            auto end = i + 1;
            while (end < items_.size() && class_of(end))
                ++end;
            if (end - i <= max_marks) {
                for (auto k = i + 1; k < end; ++k) {
                    auto to = k;
                    while (to > i && class_of(to - 1) > class_of(k))
                        --to;
                    if (to == k)
                        continue;
                    merge_clusters(items_, to, k + 1);
                    std::rotate(iterator_at(items_, to), iterator_at(items_, k), iterator_at(items_, k + 1));
                }
                shaper_.order_marks(context_, items_, i, end);
            }
            i = end;
        }
        // Lookups look past a grapheme joiner that kept no marks apart.
        for (std::size_t i = 1; i + 1 < items_.size(); ++i)
            if (items_[i].character == grapheme_joiner && (!class_of(i + 1) || class_of(i - 1) <= class_of(i + 1)))
                items_[i].hidden = false;
    }

    // Composes marks with their base where the font has the result.
    void join() {
        out_.clear();
        std::size_t base = 0;
        for (auto &item : items_) {
            // A mark reaches the base past marks of lower classes only.
            if (!out_.empty() && item.mark() &&
                (base == out_.size() - 1 || out_.back().combining_class < item.combining_class)) {
                const auto composed = shaper_.compose(context_, out_[base].character, item.character);
                const auto glyph = composed ? context_.glyph(*composed) : std::nullopt;
                if (glyph) {
                    out_.push_back(item);
                    merge_clusters(out_, base, out_.size());
                    out_.pop_back();
                    set_character(out_[base], *composed);
                    out_[base].glyph = *glyph;
                    continue;
                }
            }
            out_.push_back(item);
            if (!item.combining_class)
                base = out_.size() - 1;
        }
        items_ = std::move(out_);
    }
};

} // namespace

void normalize(ShapingContext &context) { Normalizer(context).run(); }

} // namespace glyphometry::layout
