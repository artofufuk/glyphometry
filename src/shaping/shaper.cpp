#include <glyphometry/shaper.hpp>

#include "fallback.hpp"
#include "kerx.hpp"
#include "morx.hpp"
#include "plan.hpp"
#include "positioning.hpp"
#include "script_shaper.hpp"
#include "scripts.hpp"
#include "substitution.hpp"
#include "text.hpp"

#include <algorithm>
#include <utility>

namespace glyphometry {
namespace {

using layout::backward;
using layout::GlyphRun;
using layout::horizontal;
using layout::Item;
using layout::Mask;
using layout::Position;
using layout::ScriptShaper;
using layout::ShapePlan;
using layout::ShapingContext;

constexpr char32_t fraction_slash = 0x2044;

struct RunProperties {
    layout::Tag script;
    Direction direction;

    RunProperties(const ShapeOptions &options, std::u32string_view text)
        : script(options.script.empty() ? layout::script_of(text) : layout::parse_script(options.script)),
          direction(options.direction) {
        if (direction == Direction::automatic)
            direction = unicode::right_to_left(script) ? Direction::right_to_left : Direction::left_to_right;
    }
};

// Characters that point the other way in text from right to left.
void mirror(ShapingContext &context) {
    const auto unmirrored = context.plan.mask("rtlm");
    for (auto &item : context.run.items) {
        const auto mirrored = unicode::mirrored(item.character);
        if (mirrored != item.character && context.glyph(mirrored))
            layout::set_character(item, mirrored);
        else
            item.mask |= unmirrored;
    }
}

// Digits around a fraction slash become numerators and denominators.
void mark_fractions(ShapingContext &context, Direction direction) {
    const auto fraction = context.plan.mask("frac"), numerator = context.plan.mask("numr"),
               denominator = context.plan.mask("dnom");
    if (!fraction && !(numerator && denominator))
        return;
    auto &items = context.run.items;
    const auto digit = [&](std::size_t i) { return items[i].category == unicode::Category::decimal_number; };
    auto before = fraction | numerator, after = fraction | denominator;
    if (backward(direction))
        std::swap(before, after);
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (items[i].character != fraction_slash)
            continue;
        auto start = i, end = i + 1;
        while (start > 0 && digit(start - 1))
            --start;
        while (end < items.size() && digit(end))
            ++end;
        if (start == i || end == i + 1)
            continue;
        for (auto k = start; k < i; ++k)
            items[k].mask |= before;
        items[i].mask |= fraction;
        for (auto k = i + 1; k < end; ++k)
            items[k].mask |= after;
        i = end - 1;
    }
}

void drop_mark_advances(const GlyphRun &run, bool shift_back, std::vector<Position> &positions) {
    for (std::size_t i = 0; i < run.size(); ++i) {
        if (run.items[i].glyph_class != layout::mark_glyph)
            continue;
        auto &p = positions[i];
        if (shift_back) {
            p.x_offset -= p.x_advance;
            p.y_offset -= p.y_advance;
        }
        p.x_advance = p.y_advance = 0;
    }
}

void drop_ignorable_advances(const GlyphRun &run, Direction direction, std::vector<Position> &positions) {
    for (std::size_t i = 0; i < run.size(); ++i) {
        if (!run.items[i].ignorable)
            continue;
        auto &p = positions[i];
        p.x_advance = p.y_advance = 0;
        (horizontal(direction) ? p.x_offset : p.y_offset) = 0;
    }
}

// Default ignorable characters leave no trace: they become a space without
// width, or vanish from a font that has none.
void hide_ignorables(const ShapingContext &context, std::vector<Position> &positions) {
    auto &items = context.run.items;
    if (const auto space = context.glyph(U' ')) {
        for (auto &item : items)
            if (item.ignorable)
                item.glyph = *space;
        return;
    }
    std::vector<Position> kept;
    for (std::size_t i = 0, k = 0; k < positions.size(); ++k) {
        if (items[i].ignorable) {
            context.run.erase(i);
        } else {
            kept.push_back(positions[k]);
            ++i;
        }
    }
    positions = std::move(kept);
}

} // namespace

Shaper::Shaper(Tables tables)
    : gdef_(tables.gdef.begin(), tables.gdef.end()), kern_(tables.kern.begin(), tables.kern.end()),
      morx_(tables.morx.begin(), tables.morx.end()), kerx_(tables.kerx.begin(), tables.kerx.end()),
      ankr_(tables.ankr.begin(), tables.ankr.end()),
      font_(std::move(tables)) {
    if (!font_.gsub.empty())
        gsub_.emplace(font_.gsub, LayoutTable::Kind::substitution);
    if (!font_.gpos.empty())
        gpos_.emplace(font_.gpos, LayoutTable::Kind::positioning);
    font_.gsub = font_.gpos = font_.gdef = font_.kern = font_.morx = font_.kerx = font_.ankr = {}; // the caller's bytes may go
    if (!font_.advance)
        font_.advance = [](GlyphId) { return 0; };

    const layout::Gdef gdef{gdef_}; // rejects a malformed header now
    const bool moved = std::any_of(font_.location.begin(), font_.location.end(), [](const auto &x) { return x != 0; });
    if (gdef.variation_store() && moved) {
        const auto axes = static_cast<unsigned>(font_.location.size());
        store_ = std::make_shared<sfnt::VariationStore>(sfnt::Bytes{gdef_}.tail(gdef.variation_store()), axes, "GDEF");
        deltas_ = std::make_shared<sfnt::StoreInstance>(*store_, font_.location);
    }
}

bool Shaper::uses_morx(Direction direction) const { return !morx_.empty() && (horizontal(direction) || !gsub_); }

std::vector<std::pair<bool, std::size_t>> Shaper::plan(const ShapeOptions &options) const {
    const RunProperties run(options, {});
    const ShapePlan plan(*this, options, run.script, run.direction, true);
    std::vector<std::pair<bool, std::size_t>> out;
    const auto list = [&](const auto &stages, const auto &table) {
        for (const auto &stage : stages)
            for (const auto &use : stage.lookups)
                out.emplace_back(use.positioning, static_cast<std::size_t>(use.lookup - table->lookups().data()));
    };
    list(plan.substitution(), gsub_);
    list(plan.positioning(), gpos_);
    return out;
}

std::vector<ShapedGlyph> Shaper::shape(std::u32string_view text, const ShapeOptions &options) const {
    const RunProperties properties(options, text);
    const ShapePlan plan(*this, options, properties.script, properties.direction, true);
    const layout::Gdef gdef{gdef_};
    GlyphRun run(gdef, layout::read_text(text));
    ShapingContext context{plan, font_, run};
    const auto direction = layout::to_native_direction(run.items, properties.script, properties.direction);

    plan.script_shaper().prepare_text(context);
    if (backward(properties.direction))
        mirror(context);
    layout::normalize(context);
    for (auto &item : run.items) {
        item.mask |= plan.initial_mask();
        run.classify(item);
    }
    mark_fractions(context, direction);
    plan.script_shaper().set_masks(context);
    return apply_plan(context, direction, options);
}

std::vector<ShapedGlyph> Shaper::shape_glyphs(std::span<const GlyphId> glyphs, const ShapeOptions &options) const {
    const RunProperties properties(options, {});
    const ShapePlan plan(*this, options, properties.script, properties.direction, false);
    const layout::Gdef gdef{gdef_};
    std::vector<Item> items(glyphs.size());
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        items[i].glyph = glyphs[i];
        items[i].cluster = i;
        items[i].mask = plan.initial_mask();
    }
    GlyphRun run(gdef, std::move(items));
    ShapingContext context{plan, font_, run};
    return apply_plan(context, properties.direction, options);
}

std::vector<ShapedGlyph> Shaper::apply_plan(ShapingContext &context, Direction direction,
                                             const ShapeOptions &options) const {
    const auto &plan = context.plan;
    const auto &shaper = plan.mark_rules();
    auto &run = context.run;
    plan.apply_settings(run.items);

    // GPOS goes with GSUB, and kerx with morx where a font has them all.
    const bool gsub_applies = gsub_ && !uses_morx(direction);
    const bool gpos_applies = gpos_ && plan.uses_positioning() && (kerx_.empty() || gsub_applies);
    const bool needs_kerning = !gpos_applies || !plan.has_positioning("kern");
    const bool kerx_applies = needs_kerning && !kerx_.empty();
    const layout::KernTable kern{needs_kerning && !kerx_applies ? std::span<const std::uint8_t>(kern_)
                                                                : std::span<const std::uint8_t>{}};
    const bool places_marks = !gpos_applies && !kerx_applies && !kern.places_across() && shaper.places_marks;
    if (places_marks)
        layout::sort_by_place(run.items);
    if (!layout::Gdef{gdef_}.has_classes())
        run.guess_classes();
    if (uses_morx(direction)) {
        std::vector<FeatureSetting> settings;
        for (const auto &feature : options.features)
            if (feature.start == 0 && feature.end == FeatureSetting::to_end)
                settings.push_back(feature);
        layout::Morx(morx_).apply(run, direction, settings);
    } else if (gsub_) {
        layout::Substitution substitution(run, *gsub_);
        for (const auto &stage : plan.substitution()) {
            for (const auto &use : stage.lookups)
                substitution.apply_lookup(use);
            if (stage.then)
                stage.then(context);
        }
    } else {
        for (const auto &stage : plan.substitution())
            if (stage.then)
                stage.then(context);
    }

    std::vector<Position> positions(run.size());
    for (std::size_t i = 0; i < run.size(); ++i) {
        const auto glyph = run.items[i].glyph;
        auto &p = positions[i];
        if (horizontal(direction)) {
            p.x_advance = font_.advance(glyph);
        } else {
            const auto em = static_cast<std::int32_t>(font_.units_per_em);
            p.y_advance = -(font_.vertical_advance ? font_.vertical_advance(glyph) : em);
            p.x_offset = -(font_.advance(glyph) / 2);
            p.y_offset = -(font_.vertical_origin ? font_.vertical_origin(glyph) : em);
        }
    }
    layout::size_missing_spaces(context, direction, positions);

    // Without lookups that place it a mark hangs over the glyph before it. In
    // a backward run it does so by itself once the run is reversed.
    const bool shift_marks = !gpos_applies && !backward(direction);
    using ZeroMarks = ScriptShaper::ZeroMarks;
    // Those tables say for themselves what a mark takes
    const auto zero_marks = kerx_applies || kern.has_machine() ? ZeroMarks::never : shaper.zero_marks;
    if (zero_marks == ZeroMarks::before_positioning)
        drop_mark_advances(run, shift_marks, positions);
    if (gpos_applies) {
        layout::Positioning positioning(run, *gpos_, direction, deltas_.get(), positions);
        for (const auto &use : plan.positioning().front().lookups)
            positioning.apply_lookup(use);
    }
    if (kerx_applies)
        layout::Kerx(kerx_, ankr_).apply(run, plan.mask("kern"), direction, positions);
    if (!kern.empty())
        kern.apply(run, plan.mask("kern"), direction, positions);
    if (zero_marks == ZeroMarks::after_positioning)
        drop_mark_advances(run, shift_marks, positions);
    drop_ignorable_advances(run, direction, positions);
    layout::place_attachments(positions, direction);
    if (places_marks)
        layout::place_marks(context, direction, positions);

    hide_ignorables(context, positions);
    std::vector<ShapedGlyph> out;
    out.reserve(run.size());
    for (std::size_t i = 0; i < run.size(); ++i) {
        const auto &p = positions[i];
        out.push_back({run.items[i].glyph, run.items[i].cluster, p.x_advance, p.y_advance, p.x_offset, p.y_offset});
    }
    if (backward(direction))
        std::reverse(out.begin(), out.end());
    return out;
}

} // namespace glyphometry
