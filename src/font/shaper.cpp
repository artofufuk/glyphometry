#include <glyphometry/shaper.hpp>

#include "sfnt_reader.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <set>
#include <stdexcept>

namespace glyphometry {
namespace {

using sfnt::Bytes;
using sfnt::invalid;

constexpr std::uint16_t kIgnoreBase = 0x0002;
constexpr std::uint16_t kIgnoreLigatures = 0x0004;
constexpr std::uint16_t kIgnoreMarks = 0x0008;
constexpr std::uint16_t kRightToLeft = 0x0001;
constexpr std::uint16_t kMarkAttachmentType = 0xFF00;

constexpr unsigned kBase = 1, kLigature = 2, kMark = 3;
constexpr int kMaxNesting = 6;
// Work allowed per input glyph, and the longest a run may grow. Far above
// what real fonts need; a font that loops or multiplies glyphs stops here.
constexpr std::size_t kWorkPerGlyph = 4096;
constexpr std::size_t kGrowth = 64;

std::size_t offset_at(const Bytes &b, std::size_t base, std::size_t field, const char *what) {
    const std::size_t off = b.u16(field);
    if (off == 0) invalid(std::string("missing ") + what);
    b.require(base + off, 2);
    return base + off;
}

std::optional<std::size_t> covered(const Bytes &b, std::size_t at, GlyphId glyph) {
    const auto format = b.u16(at);
    const std::size_t count = b.u16(at + 2);
    if (format == 1) {
        b.require(at + 4, count * 2);
        std::size_t lo = 0, hi = count;
        while (lo < hi) {
            const auto mid = (lo + hi) / 2;
            const auto g = b.u16(at + 4 + mid * 2);
            if (g < glyph) lo = mid + 1;
            else if (g > glyph) hi = mid;
            else return mid;
        }
        return std::nullopt;
    }
    if (format == 2) {
        b.require(at + 4, count * 6);
        std::size_t lo = 0, hi = count;
        while (lo < hi) {
            const auto mid = (lo + hi) / 2;
            const auto r = at + 4 + mid * 6;
            const auto start = b.u16(r), end = b.u16(r + 2);
            if (end < start) invalid("Coverage range ends before it starts");
            if (glyph < start) hi = mid;
            else if (glyph > end) lo = mid + 1;
            else return std::size_t{b.u16(r + 4)} + (glyph - start);
        }
        return std::nullopt;
    }
    invalid("unknown Coverage format");
}

std::uint16_t class_in(const Bytes &b, std::size_t at, GlyphId glyph) {
    const auto format = b.u16(at);
    if (format == 1) {
        const std::size_t start = b.u16(at + 2), count = b.u16(at + 4);
        b.require(at + 6, count * 2);
        return glyph >= start && glyph - start < count ? b.u16(at + 6 + (glyph - start) * 2) : 0;
    }
    if (format == 2) {
        const std::size_t count = b.u16(at + 2);
        b.require(at + 4, count * 6);
        std::size_t lo = 0, hi = count;
        while (lo < hi) {
            const auto mid = (lo + hi) / 2;
            const auto r = at + 4 + mid * 6;
            const auto start = b.u16(r), end = b.u16(r + 2);
            if (end < start) invalid("ClassDef range ends before it starts");
            if (glyph < start) hi = mid;
            else if (glyph > end) lo = mid + 1;
            else return b.u16(r + 4);
        }
        return 0;
    }
    invalid("unknown ClassDef format");
}

std::size_t value_size(std::uint16_t format) {
    if (format & 0xFF00) invalid("reserved ValueFormat bits set");
    return 2 * static_cast<std::size_t>(std::popcount(static_cast<unsigned>(format)));
}

struct Value {
    std::int32_t x_placement{}, y_placement{}, x_advance{}, y_advance{};
};

Value read_value(const Bytes &b, std::size_t at, std::uint16_t format) {
    b.require(at, value_size(format));
    Value v;
    std::int32_t *fields[] = {&v.x_placement, &v.y_placement, &v.x_advance, &v.y_advance};
    for (unsigned bit = 0; bit < 4; ++bit)
        if (format & (1u << bit)) {
            *fields[bit] = b.i16(at);
            at += 2;
        }
    return v; // Device and VariationIndex tables are not applied
}

std::pair<std::int32_t, std::int32_t> anchor(const Bytes &b, std::size_t at) {
    const auto format = b.u16(at);
    if (format < 1 || format > 3) invalid("unknown Anchor format");
    return {b.i16(at + 2), b.i16(at + 4)};
}

struct Item {
    GlyphId glyph{};
    std::size_t cluster{};
    unsigned glyph_class{};
    unsigned attach_class{};
    unsigned lig_id{};   // nonzero for ligatures and the marks that followed their components
    unsigned lig_comp{}; // the component a mark followed, from 1; 0 when none
    unsigned components{1};
};

struct Position {
    std::int32_t x_advance{}, y_advance{}, x_offset{}, y_offset{};
    int chain{};          // offset to the glyph this one is attached to
    unsigned attach_type{}; // 1 mark, 2 cursive
};

class Gdef {
public:
    explicit Gdef(std::span<const std::uint8_t> bytes) : b_{bytes} {
        if (bytes.empty()) return;
        const auto major = b_.u16(0), minor = b_.u16(2);
        if (major != 1) invalid("unsupported GDEF version");
        if (b_.u16(4)) glyph_classes_ = offset_at(b_, 0, 4, "GlyphClassDef");
        if (b_.u16(10)) attach_classes_ = offset_at(b_, 0, 10, "MarkAttachClassDef");
        if (minor >= 2 && b_.u16(12)) mark_sets_ = offset_at(b_, 0, 12, "MarkGlyphSetsDef");
    }
    unsigned glyph_class(GlyphId g) const { return glyph_classes_ ? class_in(b_, *glyph_classes_, g) : 0; }
    unsigned attach_class(GlyphId g) const { return attach_classes_ ? class_in(b_, *attach_classes_, g) : 0; }
    bool in_mark_set(std::uint16_t set, GlyphId g) const {
        if (!mark_sets_) return false;
        const auto at = *mark_sets_;
        if (b_.u16(at) != 1) invalid("unknown MarkGlyphSets format");
        if (set >= b_.u16(at + 2)) return false;
        const std::uint32_t off = b_.u32(at + 4 + set * 4);
        if (off == 0) invalid("missing MarkGlyphSet Coverage");
        const std::size_t cov = at + std::size_t{off};
        b_.require(cov, 4);
        return covered(b_, cov, g).has_value();
    }

private:
    Bytes b_;
    std::optional<std::size_t> glyph_classes_, attach_classes_, mark_sets_;
};

class Run {
public:
    Run(const Gdef &gdef, const LayoutTable *gsub, const LayoutTable *gpos, const ShapeOptions &options,
        std::vector<Item> items)
        : gdef_(gdef), gsub_(gsub), gpos_(gpos), options_(options), items_(std::move(items)),
          max_items_(std::max<std::size_t>(items_.size(), 1) * kGrowth),
          work_left_(std::max<std::size_t>(items_.size(), 1) * kWorkPerGlyph) {}

    std::vector<Item> &items() { return items_; }
    std::vector<Position> &positions() { return positions_; }

    void substitute(std::size_t lookup) {
        const auto &lk = gsub_->lookups().at(lookup);
        if (lk.type == 8) {
            for (std::size_t i = items_.size(); i-- > 0;) {
                spend();
                if (!ignored(lk, items_[i])) apply(false, lookup, i, 0);
            }
            return;
        }
        for (std::size_t i = 0; i < items_.size();) {
            spend();
            if (ignored(lk, items_[i]) || !apply(false, lookup, i, 0)) ++i;
            else i = next_;
        }
    }

    void position(std::size_t lookup) {
        if (positions_.size() != items_.size()) invalid("positions out of step with glyphs");
        const auto &lk = gpos_->lookups().at(lookup);
        for (std::size_t i = 0; i < items_.size();) {
            spend();
            if (ignored(lk, items_[i]) || !apply(true, lookup, i, 0)) ++i;
            else i = std::max(next_, i + 1);
        }
    }

private:
    const Gdef &gdef_;
    const LayoutTable *gsub_;
    const LayoutTable *gpos_;
    const ShapeOptions &options_;
    std::vector<Item> items_;
    std::vector<Position> positions_;
    std::size_t max_items_;
    std::size_t work_left_;
    std::size_t next_{};
    unsigned next_lig_id_{1};

    void spend() {
        if (work_left_ == 0) throw std::runtime_error("shaping stopped: the font's lookups do too much work");
        --work_left_;
    }

    bool ignored(const LayoutTable::Lookup &lk, const Item &item) const {
        const auto c = item.glyph_class;
        if (c == kBase && (lk.flag & kIgnoreBase)) return true;
        if (c == kLigature && (lk.flag & kIgnoreLigatures)) return true;
        if (c == kMark) {
            if (lk.flag & kIgnoreMarks) return true;
            if (lk.mark_filtering_set) return !gdef_.in_mark_set(*lk.mark_filtering_set, item.glyph);
            const unsigned type = (lk.flag & kMarkAttachmentType) >> 8;
            if (type && item.attach_class != type) return true;
        }
        return false;
    }

    std::optional<std::size_t> next_index(const LayoutTable::Lookup &lk, std::size_t i) const {
        for (++i; i < items_.size(); ++i)
            if (!ignored(lk, items_[i])) return i;
        return std::nullopt;
    }
    std::optional<std::size_t> previous_index(const LayoutTable::Lookup &lk, std::size_t i) const {
        while (i-- > 0)
            if (!ignored(lk, items_[i])) return i;
        return std::nullopt;
    }

    void set_glyph(Item &item, GlyphId g) {
        item.glyph = g;
        item.glyph_class = gdef_.glyph_class(g);
        item.attach_class = gdef_.attach_class(g);
    }

    const LayoutTable &table(bool gpos) const { return gpos ? *gpos_ : *gsub_; }

    // Applies the first subtable of `lookup` that matches at i. On success
    // next_ is where the lookup continues.
    bool apply(bool gpos, std::size_t lookup, std::size_t i, int depth) {
        if (depth > kMaxNesting) return false;
        (void)gpos;
        const auto &t = table(current_gpos_);
        const auto &lk = t.lookups().at(lookup);
        const Bytes b{t.bytes()};
        for (const auto st : lk.subtables) {
            spend();
            if (t.kind() == LayoutTable::Kind::substitution ? substitute_at(b, lk, st, i, depth)
                                                             : position_at(b, lk, st, i, depth))
                return true;
        }
        return false;
    }

    // ---- GSUB ----

    bool substitute_at(const Bytes &b, const LayoutTable::Lookup &lk, std::size_t st, std::size_t i, int depth) {
        const auto format = b.u16(st);
        const auto glyph = items_[i].glyph;
        switch (lk.type) {
        case 1: {
            const auto index = covered(b, offset_at(b, st, st + 2, "Coverage"), glyph);
            if (!index) return false;
            if (format == 1) set_glyph(items_[i], static_cast<GlyphId>((glyph + b.u16(st + 4)) & 0xFFFF));
            else if (format == 2) {
                if (*index >= b.u16(st + 4)) invalid("SingleSubst coverage beyond its substitutes");
                set_glyph(items_[i], b.u16(st + 6 + *index * 2));
            } else invalid("unknown SingleSubst format");
            next_ = i + 1;
            return true;
        }
        case 2:
        case 3: {
            if (format != 1) invalid("unknown Multiple or Alternate substitution format");
            const auto index = covered(b, offset_at(b, st, st + 2, "Coverage"), glyph);
            if (!index) return false;
            if (*index >= b.u16(st + 4)) invalid("substitution coverage beyond its sequences");
            const auto seq = offset_at(b, st, st + 6 + *index * 2, "Sequence");
            const std::size_t n = b.u16(seq);
            b.require(seq + 2, n * 2);
            if (lk.type == 3) {
                if (n == 0) return false;
                set_glyph(items_[i], b.u16(seq + 2 + std::min<std::size_t>(options_.alternate, n - 1) * 2));
                next_ = i + 1;
                return true;
            }
            if (items_.size() - 1 + n > max_items_) throw std::runtime_error("shaping stopped: too many glyphs");
            const Item proto = items_[i];
            items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i));
            for (std::size_t k = 0; k < n; ++k) {
                Item item = proto;
                set_glyph(item, b.u16(seq + 2 + k * 2));
                items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(i + k), item);
            }
            next_ = i + n;
            return true;
        }
        case 4: {
            if (format != 1) invalid("unknown LigatureSubst format");
            const auto index = covered(b, offset_at(b, st, st + 2, "Coverage"), glyph);
            if (!index) return false;
            if (*index >= b.u16(st + 4)) invalid("LigatureSubst coverage beyond its sets");
            const auto set = offset_at(b, st, st + 6 + *index * 2, "LigatureSet");
            const std::size_t count = b.u16(set);
            b.require(set + 2, count * 2);
            for (std::size_t k = 0; k < count; ++k) {
                spend();
                const auto lig = offset_at(b, set, set + 2 + k * 2, "Ligature");
                const std::size_t components = b.u16(lig + 2);
                if (components == 0) invalid("Ligature without components");
                b.require(lig + 4, (components - 1) * 2);
                std::vector<std::size_t> matched{i};
                for (std::size_t c = 1; c < components; ++c) {
                    const auto j = next_index(lk, matched.back());
                    if (!j || items_[*j].glyph != b.u16(lig + 4 + (c - 1) * 2)) break;
                    matched.push_back(*j);
                }
                if (matched.size() != components) continue;
                ligate(matched, b.u16(lig));
                return true;
            }
            return false;
        }
        case 5:
        case 6:
            return context(b, lk, st, i, depth, lk.type == 6);
        case 8: {
            if (format != 1) invalid("unknown ReverseChainSingleSubst format");
            const auto index = covered(b, offset_at(b, st, st + 2, "Coverage"), glyph);
            if (!index) return false;
            std::size_t at = st + 4;
            const std::size_t back = b.u16(at);
            b.require(at + 2, back * 2);
            std::size_t p = i;
            for (std::size_t k = 0; k < back; ++k) {
                const auto j = previous_index(lk, p);
                if (!j || !covered(b, offset_at(b, st, at + 2 + k * 2, "Coverage"), items_[*j].glyph)) return false;
                p = *j;
            }
            at += 2 + back * 2;
            const std::size_t ahead = b.u16(at);
            b.require(at + 2, ahead * 2);
            p = i;
            for (std::size_t k = 0; k < ahead; ++k) {
                const auto j = next_index(lk, p);
                if (!j || !covered(b, offset_at(b, st, at + 2 + k * 2, "Coverage"), items_[*j].glyph)) return false;
                p = *j;
            }
            at += 2 + ahead * 2;
            if (*index >= b.u16(at)) invalid("ReverseChainSingleSubst coverage beyond its substitutes");
            set_glyph(items_[i], b.u16(at + 2 + *index * 2));
            next_ = i + 1;
            return true;
        }
        default:
            return false;
        }
    }

    void ligate(const std::vector<std::size_t> &matched, GlyphId ligature) {
        auto &first = items_[matched.front()];
        // Marks between the components keep their place and remember which
        // component they followed, for mark-to-ligature attachment.
        const unsigned id = next_lig_id_++;
        std::size_t cluster = first.cluster;
        unsigned components = 0;
        for (const auto m : matched) {
            cluster = std::min(cluster, items_[m].cluster);
            components += items_[m].components;
        }
        unsigned comp = first.components;
        for (std::size_t m = 1; m < matched.size(); ++m) {
            for (std::size_t k = matched[m - 1] + 1; k < matched[m]; ++k)
                if (items_[k].glyph_class == kMark) {
                    items_[k].lig_id = id;
                    items_[k].lig_comp = comp;
                }
            comp += items_[matched[m]].components;
        }
        for (std::size_t k = matched.back() + 1; k < items_.size() && items_[k].glyph_class == kMark; ++k)
            if (items_[k].lig_id == items_[matched.back()].lig_id && items_[k].lig_comp > 0) {
                items_[k].lig_id = id;
                items_[k].lig_comp = comp - items_[matched.back()].components + items_[k].lig_comp;
            } else if (items_[k].lig_comp == 0) {
                break;
            }
        set_glyph(first, ligature);
        first.cluster = cluster;
        first.lig_id = id;
        first.lig_comp = 0;
        first.components = std::max(components, 1u);
        for (std::size_t m = matched.size(); m-- > 1;)
            items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(matched[m]));
        // Clusters of marks that sat inside the ligature merge with it.
        for (std::size_t k = matched.front() + 1; k < items_.size() && items_[k].lig_id == id; ++k)
            items_[k].cluster = cluster;
        next_ = matched.front() + 1;
    }

    // ---- contextual lookups (GSUB 5, 6 and GPOS 7, 8) ----

    using Test = std::function<bool(std::size_t value, GlyphId glyph)>;

    bool match_forward(const LayoutTable::Lookup &lk, std::size_t i, std::size_t count, const Test &test,
                       std::vector<std::size_t> *positions) const {
        std::size_t p = i;
        for (std::size_t k = 0; k < count; ++k) {
            const auto j = next_index(lk, p);
            if (!j || !test(k, items_[*j].glyph)) return false;
            if (positions) positions->push_back(*j);
            p = *j;
        }
        return true;
    }
    bool match_backward(const LayoutTable::Lookup &lk, std::size_t i, std::size_t count, const Test &test) const {
        std::size_t p = i;
        for (std::size_t k = 0; k < count; ++k) {
            const auto j = previous_index(lk, p);
            if (!j || !test(k, items_[*j].glyph)) return false;
            p = *j;
        }
        return true;
    }

    bool context(const Bytes &b, const LayoutTable::Lookup &lk, std::size_t st, std::size_t i, int depth,
                 bool chained) {
        const auto format = b.u16(st);
        const auto glyph = items_[i].glyph;
        std::vector<std::size_t> matched{i};
        std::size_t records = 0, record_count = 0;

        const auto rules = [&](std::size_t set, const Test &backtrack_test, const Test &input_test,
                               const Test &ahead_test) -> bool {
            const std::size_t n = b.u16(set);
            b.require(set + 2, n * 2);
            for (std::size_t r = 0; r < n; ++r) {
                spend();
                std::size_t at = offset_at(b, set, set + 2 + r * 2, "rule");
                std::size_t back = 0, back_at = 0;
                if (chained) {
                    back = b.u16(at);
                    back_at = at + 2;
                    b.require(back_at, back * 2);
                    at = back_at + back * 2;
                }
                const std::size_t input = b.u16(at);
                if (input == 0) invalid("contextual rule without input");
                std::size_t lookups_count = 0, input_at = at + 2, ahead = 0, ahead_at = 0;
                if (chained) {
                    b.require(input_at, (input - 1) * 2);
                    at = input_at + (input - 1) * 2;
                    ahead = b.u16(at);
                    ahead_at = at + 2;
                    b.require(ahead_at, ahead * 2);
                    at = ahead_at + ahead * 2;
                    lookups_count = b.u16(at);
                    at += 2;
                } else {
                    lookups_count = b.u16(at + 2);
                    input_at = at + 4;
                    b.require(input_at, (input - 1) * 2);
                    at = input_at + (input - 1) * 2;
                }
                matched.assign(1, i);
                const auto in = [&](std::size_t k, GlyphId g) { return input_test(b.u16(input_at + k * 2), g); };
                if (!match_forward(lk, i, input - 1, in, &matched)) continue;
                if (chained) {
                    const auto bk = [&](std::size_t k, GlyphId g) { return backtrack_test(b.u16(back_at + k * 2), g); };
                    const auto ah = [&](std::size_t k, GlyphId g) { return ahead_test(b.u16(ahead_at + k * 2), g); };
                    if (!match_backward(lk, i, back, bk) || !match_forward(lk, matched.back(), ahead, ah, nullptr))
                        continue;
                }
                records = at;
                record_count = lookups_count;
                return true;
            }
            return false;
        };

        bool found = false;
        if (format == 1) {
            const auto index = covered(b, offset_at(b, st, st + 2, "Coverage"), glyph);
            if (!index) return false;
            if (*index >= b.u16(st + 4)) invalid("contextual coverage beyond its rule sets");
            if (!b.u16(st + 6 + *index * 2)) return false;
            const Test same = [](std::size_t value, GlyphId g) { return value == g; };
            found = rules(offset_at(b, st, st + 6 + *index * 2, "rule set"), same, same, same);
        } else if (format == 2) {
            if (!covered(b, offset_at(b, st, st + 2, "Coverage"), glyph)) return false;
            std::size_t back_def = 0, input_def, ahead_def = 0, sets;
            if (chained) {
                back_def = b.u16(st + 4) ? offset_at(b, st, st + 4, "ClassDef") : 0;
                input_def = offset_at(b, st, st + 6, "ClassDef");
                ahead_def = b.u16(st + 8) ? offset_at(b, st, st + 8, "ClassDef") : 0;
                sets = st + 10;
            } else {
                input_def = offset_at(b, st, st + 4, "ClassDef");
                sets = st + 6;
            }
            const auto cls = class_in(b, input_def, glyph);
            if (cls >= b.u16(sets)) return false;
            if (!b.u16(sets + 2 + cls * 2)) return false;
            const Test in_back = [&](std::size_t v, GlyphId g) { return (back_def ? class_in(b, back_def, g) : 0) == v; };
            const Test in_input = [&](std::size_t v, GlyphId g) { return class_in(b, input_def, g) == v; };
            const Test in_ahead = [&](std::size_t v, GlyphId g) { return (ahead_def ? class_in(b, ahead_def, g) : 0) == v; };
            found = rules(offset_at(b, st, sets + 2 + cls * 2, "class rule set"), in_back, in_input, in_ahead);
        } else if (format == 3) {
            const Test cov = [&](std::size_t v, GlyphId g) {
                b.require(st + v, 2);
                return covered(b, st + v, g).has_value();
            };
            std::size_t at = st + 2;
            std::size_t back = 0, back_at = 0, ahead = 0, ahead_at = 0, input, input_at;
            if (chained) {
                back = b.u16(at);
                back_at = at + 2;
                b.require(back_at, back * 2);
                at = back_at + back * 2;
                input = b.u16(at);
                input_at = at + 2;
                b.require(input_at, input * 2);
                at = input_at + input * 2;
                ahead = b.u16(at);
                ahead_at = at + 2;
                b.require(ahead_at, ahead * 2);
                at = ahead_at + ahead * 2;
                record_count = b.u16(at);
                records = at + 2;
            } else {
                input = b.u16(at);
                record_count = b.u16(at + 2);
                input_at = at + 4;
                b.require(input_at, input * 2);
                records = input_at + input * 2;
            }
            if (input == 0) invalid("contextual rule without input");
            if (!cov(b.u16(input_at), glyph)) return false;
            const auto in = [&](std::size_t k, GlyphId g) { return cov(b.u16(input_at + (k + 1) * 2), g); };
            if (!match_forward(lk, i, input - 1, in, &matched)) return false;
            if (chained) {
                const auto bk = [&](std::size_t k, GlyphId g) { return cov(b.u16(back_at + k * 2), g); };
                const auto ah = [&](std::size_t k, GlyphId g) { return cov(b.u16(ahead_at + k * 2), g); };
                if (!match_backward(lk, i, back, bk) || !match_forward(lk, matched.back(), ahead, ah, nullptr))
                    return false;
            }
            found = true;
        } else {
            invalid("unknown contextual lookup format");
        }
        if (!found) return false;

        b.require(records, record_count * 4);
        std::size_t end = matched.back() + 1;
        for (std::size_t r = 0; r < record_count; ++r) {
            const std::size_t seq = b.u16(records + r * 4);
            const std::size_t nested = b.u16(records + r * 4 + 2);
            if (seq >= matched.size()) continue;
            const auto before = items_.size();
            const auto at = matched[seq];
            if (at >= items_.size()) continue;
            const auto &t = table(current_gpos_);
            if (nested >= t.lookups().size()) invalid("nested lookup index out of range");
            if (ignored(t.lookups()[nested], items_[at])) continue;
            if (!apply(current_gpos_, nested, at, depth + 1)) continue;
            const auto delta = static_cast<std::ptrdiff_t>(items_.size()) - static_cast<std::ptrdiff_t>(before);
            if (delta == 0) continue;
            const bool deleted = delta < 0 && next_ == at;
            const auto min_end = deleted ? at : at + 1;
            const auto new_end = static_cast<std::ptrdiff_t>(end) + delta;
            end = new_end > static_cast<std::ptrdiff_t>(min_end) ? static_cast<std::size_t>(new_end) : min_end;
            // Later matched positions move with the glyphs inserted or removed.
            std::vector<std::size_t> moved;
            for (std::size_t k = 0; k < matched.size(); ++k) {
                if (k < seq) {
                    moved.push_back(matched[k]);
                } else if (k == seq) {
                    if (!deleted && at < items_.size()) {
                        moved.push_back(at);
                        for (std::ptrdiff_t d = 1; d <= delta; ++d)
                            if (at + static_cast<std::size_t>(d) < items_.size())
                                moved.push_back(at + static_cast<std::size_t>(d));
                    }
                } else {
                    const auto shifted = static_cast<std::ptrdiff_t>(matched[k]) + delta;
                    const auto min_pos = deleted ? static_cast<std::ptrdiff_t>(at) : static_cast<std::ptrdiff_t>(at) + 1;
                    if (shifted >= min_pos && shifted < static_cast<std::ptrdiff_t>(items_.size()))
                        moved.push_back(static_cast<std::size_t>(shifted));
                }
            }
            matched = std::move(moved);
        }
        next_ = std::min(end, items_.size());
        return true;
    }

public:
    bool current_gpos_ = false;

private:
    // ---- GPOS ----

    void adjust(std::size_t i, const Value &v) {
        auto &p = positions_[i];
        p.x_offset += v.x_placement;
        p.y_offset += v.y_placement;
        p.x_advance += v.x_advance;
        p.y_advance += v.y_advance;
    }

    std::optional<std::size_t> previous_base(std::size_t i, bool allow_marks) const {
        // The glyph a mark attaches to: the previous glyph that is not a mark
        // (marks skipped regardless of the lookup flag), as shapers do.
        while (i-- > 0) {
            if (items_[i].glyph_class != kMark) return i;
            if (allow_marks) return i;
        }
        return std::nullopt;
    }

    void attach_mark(std::size_t mark, std::size_t base, std::pair<std::int32_t, std::int32_t> base_anchor,
                     std::pair<std::int32_t, std::int32_t> mark_anchor) {
        auto &p = positions_[mark];
        p.x_offset = base_anchor.first - mark_anchor.first;
        p.y_offset = base_anchor.second - mark_anchor.second;
        p.attach_type = 1;
        p.chain = static_cast<int>(base) - static_cast<int>(mark);
    }

    bool mark_record(const Bytes &b, std::size_t mark_array, std::size_t index, std::size_t class_count,
                     std::uint16_t &mark_class, std::pair<std::int32_t, std::int32_t> &mark_anchor) const {
        if (index >= b.u16(mark_array)) invalid("mark coverage beyond its records");
        const auto r = mark_array + 2 + index * 4;
        b.require(r, 4);
        mark_class = b.u16(r);
        if (mark_class >= class_count) invalid("mark class out of range");
        mark_anchor = anchor(b, offset_at(b, mark_array, r + 2, "mark Anchor"));
        return true;
    }

    bool position_at(const Bytes &b, const LayoutTable::Lookup &lk, std::size_t st, std::size_t i, int depth) {
        const auto format = b.u16(st);
        const auto glyph = items_[i].glyph;
        switch (lk.type) {
        case 1: {
            const auto index = covered(b, offset_at(b, st, st + 2, "Coverage"), glyph);
            if (!index) return false;
            const auto vf = b.u16(st + 4);
            if (format == 1) adjust(i, read_value(b, st + 6, vf));
            else if (format == 2) {
                if (*index >= b.u16(st + 6)) invalid("SinglePos coverage beyond its values");
                adjust(i, read_value(b, st + 8 + *index * value_size(vf), vf));
            } else invalid("unknown SinglePos format");
            next_ = i + 1;
            return true;
        }
        case 2: {
            const auto index = covered(b, offset_at(b, st, st + 2, "Coverage"), glyph);
            if (!index) return false;
            const auto j = next_index(lk, i);
            if (!j) return false;
            const auto vf1 = b.u16(st + 4), vf2 = b.u16(st + 6);
            const auto s1 = value_size(vf1), s2 = value_size(vf2);
            std::optional<std::size_t> values;
            if (format == 1) {
                if (*index >= b.u16(st + 8)) invalid("PairPos coverage beyond its pair sets");
                const auto set = offset_at(b, st, st + 10 + *index * 2, "PairSet");
                const std::size_t n = b.u16(set);
                const auto record = 2 + s1 + s2;
                b.require(set + 2, n * record);
                std::size_t lo = 0, hi = n;
                while (lo < hi) {
                    const auto mid = (lo + hi) / 2;
                    const auto g = b.u16(set + 2 + mid * record);
                    if (g < items_[*j].glyph) lo = mid + 1;
                    else if (g > items_[*j].glyph) hi = mid;
                    else {
                        values = set + 2 + mid * record + 2;
                        break;
                    }
                }
            } else if (format == 2) {
                const auto c1 = class_in(b, offset_at(b, st, st + 8, "ClassDef1"), glyph);
                const auto c2 = class_in(b, offset_at(b, st, st + 10, "ClassDef2"), items_[*j].glyph);
                const std::size_t n1 = b.u16(st + 12), n2 = b.u16(st + 14);
                if (c1 >= n1 || c2 >= n2) return false;
                values = st + 16 + (c1 * n2 + c2) * (s1 + s2);
            } else invalid("unknown PairPos format");
            if (!values) return false;
            adjust(i, read_value(b, *values, vf1));
            adjust(*j, read_value(b, *values + s1, vf2));
            next_ = vf2 ? *j + 1 : *j;
            return true;
        }
        case 3: {
            if (format != 1) invalid("unknown CursivePos format");
            const auto cov = offset_at(b, st, st + 2, "Coverage");
            const auto here = covered(b, cov, glyph);
            if (!here) return false;
            const std::size_t n = b.u16(st + 4);
            if (*here >= n) invalid("CursivePos coverage beyond its records");
            b.require(st + 6, n * 4);
            if (!b.u16(st + 6 + *here * 4)) return false; // no entry anchor
            const auto j = previous_index(lk, i);
            if (!j) return false;
            const auto there = covered(b, cov, items_[*j].glyph);
            if (!there || *there >= n || !b.u16(st + 6 + *there * 4 + 2)) return false;
            const auto entry = anchor(b, offset_at(b, st, st + 6 + *here * 4, "entry Anchor"));
            const auto exit = anchor(b, offset_at(b, st, st + 6 + *there * 4 + 2, "exit Anchor"));
            auto &prev = positions_[*j];
            auto &cur = positions_[i];
            prev.x_advance = exit.first + prev.x_offset;
            const auto d = entry.first + cur.x_offset;
            cur.x_advance -= d;
            cur.x_offset -= d;
            std::size_t child = *j, parent = i;
            auto y = entry.second - exit.second;
            if (lk.flag & kRightToLeft) {
                std::swap(child, parent);
                y = -y;
            }
            // Break a chain that already runs the other way.
            if (positions_[parent].attach_type == 2 &&
                static_cast<std::ptrdiff_t>(parent) + positions_[parent].chain == static_cast<std::ptrdiff_t>(child)) {
                positions_[parent].attach_type = 0;
                positions_[parent].chain = 0;
                positions_[parent].y_offset = 0;
            }
            positions_[child].attach_type = 2;
            positions_[child].chain = static_cast<int>(parent) - static_cast<int>(child);
            positions_[child].y_offset = y;
            next_ = i + 1;
            return true;
        }
        case 4:
        case 5:
        case 6: {
            if (format != 1) invalid("unknown mark attachment format");
            const auto mark_index = covered(b, offset_at(b, st, st + 2, "mark Coverage"), glyph);
            if (!mark_index) return false;
            const std::size_t class_count = b.u16(st + 6);
            const auto mark_array = offset_at(b, st, st + 8, "MarkArray");
            std::optional<std::size_t> j;
            if (lk.type == 6) {
                // Only the mark filters of the flag apply here: a base glyph
                // stops the search even when the lookup ignores base glyphs.
                LayoutTable::Lookup marks_only = lk;
                marks_only.flag = static_cast<std::uint16_t>(lk.flag & ~(kIgnoreBase | kIgnoreLigatures | kIgnoreMarks));
                j = previous_index(marks_only, i);
                if (!j || items_[*j].glyph_class != kMark) return false;
                // Both marks must sit on the same base or ligature component.
                const auto id1 = items_[i].lig_id, id2 = items_[*j].lig_id;
                const auto c1 = items_[i].lig_comp, c2 = items_[*j].lig_comp;
                const bool same = id1 == id2 ? (id1 == 0 || c1 == c2) : ((id1 > 0 && !c1) || (id2 > 0 && !c2));
                if (!same) return false;
            } else {
                j = previous_base(i, false);
                if (!j) return false;
            }
            const auto base_index = covered(b, offset_at(b, st, st + 4, "base Coverage"), items_[*j].glyph);
            if (!base_index) return false;
            std::uint16_t mark_class{};
            std::pair<std::int32_t, std::int32_t> mark_anchor{};
            mark_record(b, mark_array, *mark_index, class_count, mark_class, mark_anchor);
            const auto base_array = offset_at(b, st, st + 10, "base array");
            std::size_t record;
            if (lk.type == 5) {
                if (*base_index >= b.u16(base_array)) invalid("ligature coverage beyond its records");
                const auto attach = offset_at(b, base_array, base_array + 2 + *base_index * 2, "LigatureAttach");
                const std::size_t components = b.u16(attach);
                if (components == 0) return false;
                std::size_t comp = components - 1;
                if (items_[i].lig_id && items_[i].lig_id == items_[*j].lig_id && items_[i].lig_comp > 0)
                    comp = std::min<std::size_t>(items_[i].lig_comp, components) - 1;
                b.require(attach + 2, components * class_count * 2);
                record = attach + 2 + (comp * class_count + mark_class) * 2;
                if (!b.u16(record)) return false;
                attach_mark(i, *j, anchor(b, offset_at(b, attach, record, "ligature Anchor")), mark_anchor);
            } else {
                if (*base_index >= b.u16(base_array)) invalid("base coverage beyond its records");
                b.require(base_array + 2, b.u16(base_array) * class_count * 2);
                record = base_array + 2 + (*base_index * class_count + mark_class) * 2;
                if (!b.u16(record)) return false;
                attach_mark(i, *j, anchor(b, offset_at(b, base_array, record, "base Anchor")), mark_anchor);
            }
            next_ = i + 1;
            return true;
        }
        case 7:
        case 8:
            return context(b, lk, st, i, depth, lk.type == 8);
        default:
            return false;
        }
    }
};

std::set<std::size_t> selected_lookups(const LayoutTable &t, const ShapeOptions &options) {
    const LayoutTable::Language *found = nullptr;
    const auto find = [&](const std::string &script, const std::string &language) {
        for (const auto &l : t.languages())
            if (l.script == script && l.language == language) return &l;
        return static_cast<const LayoutTable::Language *>(nullptr);
    };
    for (const auto *script : {&options.script, static_cast<const std::string *>(nullptr)}) {
        const std::vector<std::string> scripts =
            script ? std::vector<std::string>{*script} : std::vector<std::string>{"DFLT", "dflt", "latn"};
        for (const auto &s : scripts) {
            if (!found) found = find(s, options.language);
            if (!found) found = find(s, "dflt");
        }
        if (found) break;
    }
    std::set<std::size_t> lookups;
    if (!found) return lookups;
    const auto add = [&](std::uint16_t feature) {
        for (const auto l : t.features().at(feature).lookups) lookups.insert(l);
    };
    if (found->required_feature) add(*found->required_feature);
    for (const auto f : found->features)
        if (std::find(options.features.begin(), options.features.end(), t.features().at(f).tag) !=
            options.features.end())
            add(f);
    return lookups;
}

} // namespace

Shaper::Shaper(Tables tables)
    : gdef_(tables.gdef.begin(), tables.gdef.end()), cmap_(std::move(tables.cmap)), advance_(std::move(tables.advance)) {
    if (!tables.gsub.empty()) gsub_.emplace(tables.gsub, LayoutTable::Kind::substitution);
    if (!tables.gpos.empty()) gpos_.emplace(tables.gpos, LayoutTable::Kind::positioning);
    Gdef check{gdef_}; // reject a malformed GDEF header now
    (void)check;
    if (!advance_) advance_ = [](GlyphId) { return 0u; };
}


std::vector<std::pair<bool, std::size_t>> Shaper::plan(const ShapeOptions &options) const {
    std::vector<std::pair<bool, std::size_t>> out;
    if (gsub_)
        for (const auto l : selected_lookups(*gsub_, options)) out.emplace_back(false, l);
    if (gpos_)
        for (const auto l : selected_lookups(*gpos_, options)) out.emplace_back(true, l);
    return out;
}

std::vector<ShapedGlyph> Shaper::shape(std::u32string_view text, const ShapeOptions &options) const {
    std::vector<GlyphId> glyphs;
    glyphs.reserve(text.size());
    for (const auto c : text) glyphs.push_back(cmap_ ? cmap_(static_cast<std::uint32_t>(c)).value_or(0) : 0);
    return shape_glyphs(glyphs, options);
}

std::vector<ShapedGlyph> Shaper::shape_glyphs(std::span<const GlyphId> glyphs, const ShapeOptions &options) const {
    const Gdef gdef{gdef_};
    std::vector<Item> items;
    items.reserve(glyphs.size());
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        Item item{glyphs[i], i, gdef.glyph_class(glyphs[i]), gdef.attach_class(glyphs[i]), 0, 0, 1};
        // A mark belongs to the cluster of the character it follows.
        if (item.glyph_class == kMark && !items.empty()) item.cluster = items.back().cluster;
        items.push_back(item);
    }

    Run run{gdef, gsub_ ? &*gsub_ : nullptr, gpos_ ? &*gpos_ : nullptr, options, std::move(items)};
    const auto steps = plan(options);
    for (const auto &[gpos, lookup] : steps)
        if (!gpos) run.substitute(lookup);

    auto &out_items = run.items();
    auto &pos = run.positions();
    pos.assign(out_items.size(), Position{});
    for (std::size_t i = 0; i < out_items.size(); ++i)
        pos[i].x_advance = static_cast<std::int32_t>(advance_(out_items[i].glyph));
    run.current_gpos_ = true;
    for (const auto &[gpos, lookup] : steps)
        if (gpos) run.position(lookup);

    // Marks take no room of their own once positioned (GDEF, late).
    for (std::size_t i = 0; i < out_items.size(); ++i)
        if (out_items[i].glyph_class == kMark) {
            pos[i].x_advance = 0;
            pos[i].y_advance = 0;
        }

    // Place attached glyphs relative to what they attach to, parents first.
    std::vector<unsigned char> done(pos.size(), 0);
    const std::function<void(std::size_t, int)> propagate = [&](std::size_t i, int guard) {
        if (done[i] || guard > static_cast<int>(pos.size())) return;
        done[i] = 1;
        if (!pos[i].attach_type || pos[i].chain == 0) return;
        const auto j = static_cast<std::ptrdiff_t>(i) + pos[i].chain;
        if (j < 0 || j >= static_cast<std::ptrdiff_t>(pos.size())) {
            pos[i].attach_type = 0;
            return;
        }
        const auto parent = static_cast<std::size_t>(j);
        propagate(parent, guard + 1);
        if (pos[i].attach_type == 2) {
            pos[i].y_offset += pos[parent].y_offset;
            return;
        }
        pos[i].x_offset += pos[parent].x_offset;
        pos[i].y_offset += pos[parent].y_offset;
        if (parent < i)
            for (std::size_t k = parent; k < i; ++k) {
                pos[i].x_offset -= pos[k].x_advance;
                pos[i].y_offset -= pos[k].y_advance;
            }
        else
            for (std::size_t k = i + 1; k < parent + 1; ++k) {
                pos[i].x_offset += pos[k].x_advance;
                pos[i].y_offset += pos[k].y_advance;
            }
    };
    for (std::size_t i = 0; i < pos.size(); ++i) propagate(i, 0);

    std::vector<ShapedGlyph> out;
    out.reserve(out_items.size());
    for (std::size_t i = 0; i < out_items.size(); ++i)
        out.push_back(ShapedGlyph{out_items[i].glyph, out_items[i].cluster, pos[i].x_advance, pos[i].y_advance,
                                  pos[i].x_offset, pos[i].y_offset});
    return out;
}

} // namespace glyphometry
