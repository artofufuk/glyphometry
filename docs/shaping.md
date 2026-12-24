# shaping

`Shaper` lays out one run of left-to-right horizontal text with a font's
own GSUB, GPOS and GDEF tables. It turns characters into the glyphs,
advances and offsets a text engine would draw, so a check can measure set
text (spacing in words, mark placement, ligatures) instead of single glyphs.

```cpp
#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>

const glyphometry::FontFace face{"Example.ttf"};
const glyphometry::Shaper shaper{face};
glyphometry::ShapeOptions options;
options.script = "latn";
options.language = "TRK ";
for (const auto &g : shaper.shape(U"office", options))
    std::cout << g.glyph << ' ' << g.cluster << ' ' << g.x_advance << '\n';
```

From the command line:

```sh
build/glyphometry-shape fixtures/historical/DejaVuSans-2.35.ttf "office x̂̂" --script latn
```

## what is applied

- GSUB lookup types 1 to 6 and 8: single, multiple, alternate (the
  alternate chosen by `ShapeOptions::alternate`), ligature, contextual and
  chained contextual substitution in all three formats, and reverse chaining
  substitution. Extension lookups are resolved.
- GPOS lookup types 1 to 8: single and pair adjustment, cursive attachment,
  mark to base, mark to ligature (using the component a mark followed) and
  mark to mark, contextual and chained contextual positioning.
- Lookup flags: ignored base glyphs, ligatures and marks, mark attachment
  classes and mark filtering sets, with GDEF glyph classes.
- Lookups of the selected features run in lookup list order, every GSUB
  lookup before any GPOS lookup. The default feature list is the one a
  shaper uses for horizontal text without script-specific processing.
- Mark advances are set to zero after positioning, and attached marks and
  cursive chains are placed relative to what they attach to.
- A glyph GDEF classes as a mark joins the cluster of the glyph before it.

On 88 fonts (the fixtures and a Debian font set), 982 runs of
Latin, Turkish and Vietnamese text with ligatures, kerning, stacked and
attached marks gave the same glyphs, advances and offsets as HarfBuzz 11.

## what is not

- Unicode normalization: pass the composed or decomposed form the font maps.
- Default-ignorable characters such as ZWJ and ZWNJ: they are shaped as the
  glyphs the font maps them to, not hidden.
- Bidirectional reordering and right-to-left runs.
- Script-specific shaping such as Arabic joining or Indic reordering.
- Fonts without GDEF glyph classes: marks are not recognised from Unicode
  properties, so they keep their advances and clusters.
- Variation instances, Device and VariationIndex adjustments, vertical text.

## robustness

Tables are checked as they are read; a damaged table throws
`std::runtime_error`. Nested lookups stop at a fixed depth and shaping stops
at a fixed amount of work per input glyph and a fixed growth of the run, so a
font whose lookups loop or multiply glyphs cannot run without limit. The
test suite shapes 300 randomly damaged copies of DejaVu Sans's tables.
