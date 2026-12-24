#pragma once

#include "glyph_run.hpp"

#include <cstddef>
#include <vector>

namespace glyphometry::layout {

// Applies the lookups of one table to a run. GSUB and GPOS differ in what a
// matching subtable does; both have contextual lookups, which find a sequence
// of glyphs and apply other lookups inside it.
class LookupEngine {
  public:
    LookupEngine(GlyphRun &run, const LayoutTable &table);
    virtual ~LookupEngine() = default;
    LookupEngine(const LookupEngine &) = delete;
    LookupEngine &operator=(const LookupEngine &) = delete;

  protected:
    GlyphRun &run_;
    const LayoutTable &table_;
    const Bytes b_;
    // Where the lookup continues after the last subtable that applied.
    std::size_t next_ = 0;

    // Applies the first subtable that matches at a glyph, if one does.
    bool apply(const LayoutTable::Lookup &lookup, std::size_t i, int depth = 0);
    // Applies one subtable, sets next_ and returns true if it matches.
    virtual bool apply_subtable(const LayoutTable::Lookup &lookup, std::size_t subtable, std::size_t i, int depth) = 0;

    std::optional<std::size_t> covered(std::size_t subtable, GlyphId glyph) const;

    // How the values of a sequence describe a glyph: as its id, as its class
    // or as the offset of a Coverage that lists it.
    struct GlyphTest {
        enum class Kind { glyph, glyph_class, coverage } kind;
        std::size_t table = 0; // the ClassDef, or the base of the offsets
    };
    // 16-bit values that must match consecutive glyphs.
    struct Sequence {
        std::size_t at = 0, count = 0;
        std::size_t end() const { return at + count * 2; }
    };
    Sequence read_sequence(std::size_t at) const; // a count, then the values

    // Each returns whether the glyphs beside i that are not skipped match.
    bool match_after(const LayoutTable::Lookup &lookup, std::size_t i, Sequence sequence, GlyphTest test,
                     std::vector<std::size_t> *matched = nullptr) const;
    bool match_before(const LayoutTable::Lookup &lookup, std::size_t i, Sequence sequence, GlyphTest test) const;

    bool apply_context(const LayoutTable::Lookup &lookup, std::size_t subtable, std::size_t i, int depth, bool chained);

  private:
    // A contextual rule. The input leaves out the first glyph.
    struct Rule {
        Sequence before, input, after, records;
    };
    struct RuleTests {
        GlyphTest before, input, after;
    };

    bool matches(GlyphTest test, std::size_t value, GlyphId glyph) const;
    Rule read_rule(std::size_t at, bool chained, bool lists_first_glyph) const;
    // On a match gives the positions of the input glyphs.
    bool match_rule(const LayoutTable::Lookup &lookup, std::size_t i, const Rule &rule, const RuleTests &tests,
                    std::vector<std::size_t> &matched) const;
    std::optional<Rule> find_rule(const LayoutTable::Lookup &lookup, std::size_t set, std::size_t i, bool chained,
                                  const RuleTests &tests, std::vector<std::size_t> &matched);
    void apply_records(Sequence records, std::vector<std::size_t> matched, int depth);
};

} // namespace glyphometry::layout
