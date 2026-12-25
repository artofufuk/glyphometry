#include "arabic.hpp"

#include "script_shaper.hpp"
#include "text.hpp"

#include <algorithm>
#include <array>

namespace glyphometry::layout {

using unicode::Joining;
using unicode::tag;

namespace {

constexpr std::array<std::string_view, 7> form_tags = {"isol", "fina", "fin2", "fin3", "medi", "med2", "init"};

} // namespace

std::vector<Form> joining_forms(const std::vector<Item> &items) {
    std::vector<Form> forms(items.size(), Form::none);
    // The last character that is not transparent.
    std::optional<std::size_t> last;
    Joining before = Joining::none;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto joining = unicode::properties(items[i].character).joining;
        if (joining == Joining::transparent)
            continue;
        const bool joins_backward = joining != Joining::none && joining != Joining::left;
        const bool joins_forward_before = before == Joining::left || before == Joining::dual;
        auto &form = forms[i];
        if (joins_backward && joins_forward_before) {
            form = Form::final;
            forms[*last] = forms[*last] == Form::isolated ? Form::initial : Form::medial;
        } else if (joining == Joining::alaph && before == Joining::dalath_rish) {
            form = Form::final_after_dalath;
        } else if (joining == Joining::alaph && before != Joining::none) {
            form = Form::final_unjoined;
        } else if (joining != Joining::none) {
            form = Form::isolated;
        }
        // An alaph that turns out not to end its word changes again.
        if (joins_backward && before == Joining::alaph) {
            if (forms[*last] == Form::final)
                forms[*last] = Form::medial_alaph;
            else if (forms[*last] != Form::isolated)
                forms[*last] = Form::isolated;
        }
        last = i;
        before = joining;
    }
    // Mongolian variation selectors take the form of their letter.
    for (std::size_t i = 1; i < items.size(); ++i)
        if (const auto c = items[i].character; (c >= 0x180B && c <= 0x180D) || c == 0x180F)
            forms[i] = forms[i - 1];
    return forms;
}

void set_form_masks(const ShapePlan &plan, std::vector<Item> &items) {
    std::array<Mask, form_tags.size()> masks{};
    for (std::size_t i = 0; i < masks.size(); ++i)
        masks[i] = plan.mask(form_tags[i]);
    const auto forms = joining_forms(items);
    for (std::size_t i = 0; i < items.size(); ++i)
        if (forms[i] != Form::none)
            items[i].mask |= masks[static_cast<std::size_t>(forms[i]) - 1];
}

namespace {

// Hamza, small high and low letters and other marks that belong right beside
// the letter, before the vowels (Unicode Technical Report 53).
bool modifier_mark(char32_t c) {
    constexpr char32_t marks[] = {0x0654, 0x0655, 0x0658, 0x06DC, 0x06E3, 0x06E7, 0x06E8,
                                  0x08CA, 0x08CB, 0x08CD, 0x08CE, 0x08CF, 0x08D3, 0x08F3};
    return std::find(std::begin(marks), std::end(marks), c) != std::end(marks);
}

class ArabicShaper : public ScriptShaper {
    void list_features(ShapePlan &plan) const override {
        plan.enable("ccmp", sees_joiner);
        plan.enable("locl", sees_joiner);
        plan.pause();
        for (const auto form : form_tags) {
            plan.add(form, sees_joiner);
            plan.pause();
        }
        // In Arabic text ZWJ keeps letters from forming ligatures, as ZWNJ does.
        plan.enable("rlig", sees_joiner);
        plan.pause();
        plan.enable("calt", sees_joiner);
        if (!plan.has_substitution("rclt")) {
            plan.pause();
            plan.enable("rclt", sees_joiner);
        }
        for (const auto *feature : {"liga", "clig", "mset"})
            plan.enable(feature, sees_joiner);
    }

    void order_marks(const ShapingContext &, std::vector<Item> &items, std::size_t start,
                     std::size_t end) const override {
        // Their new classes sort before all others of the script.
        constexpr std::pair<std::uint8_t, std::uint8_t> classes[] = {{220, 22}, {230, 26}};
        auto i = start;
        for (const auto &[combining_class, moved_class] : classes) {
            while (i < end && items[i].combining_class < combining_class)
                ++i;
            auto after = i;
            while (after < end && items[after].combining_class == combining_class &&
                   modifier_mark(items[after].character))
                items[after++].combining_class = moved_class;
            if (after == i)
                continue;
            merge_clusters(items, start, after);
            std::rotate(iterator_at(items, start), iterator_at(items, i), iterator_at(items, after));
            start += after - i;
            i = after;
        }
    }

    void set_masks(ShapingContext &context) const override { set_form_masks(context.plan, context.run.items); }
};

} // namespace

const ScriptShaper &arabic_shaper() {
    static const ArabicShaper shaper;
    return shaper;
}

} // namespace glyphometry::layout
