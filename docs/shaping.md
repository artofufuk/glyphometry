# shaping

`Shaper` lays out a run of text with a font: it turns characters into the
glyphs, advances and offsets that a text engine would draw. A check can then
measure set text (spacing in words, mark placement, joined letters) instead
of single glyphs. The engine is glyphometry's own and gives the results of
HarfBuzz.

```cpp
#include <glyphometry/font.hpp>
#include <glyphometry/shaper.hpp>

const glyphometry::FontFace face{"Example.ttf"};
const glyphometry::Shaper shaper{face, {{"wght", 650}}};
glyphometry::ShapeOptions options;
options.language = "TRK ";
options.features = {{"liga", 0}, {"salt", 2, 3, 5}};
for (const auto &g : shaper.shape(U"office", options))
    std::cout << g.glyph << ' ' << g.cluster << ' ' << g.x_advance << '\n';
```

The location is empty for a static font. A feature setting turns a feature
off with 0, on with 1, and picks an alternate with a higher number, for all
of the text or for the characters from a start up to an end. The script and
the direction come from the text unless they are given.

From the command line:

```sh
build/glyphometry-shape Example.ttf "office x̂̂"
build/glyphometry-shape Amiri.ttf "سلام" --language URD
build/glyphometry-shape Example.ttf "Tay" --location wght=650 --set liga=0,salt=2
build/glyphometry-shape Example.ttf "Tay" --features kern
```

`--set` changes features beside the default ones, `--features` applies the
listed features and no others.

## what happens to a run

1. Characters are split into those the font has, or composed into them.
   Marks are sorted. A variation selector picks its glyph from the font.
   Parentheses and other mirrored characters turn around from right to left.
2. GSUB lookups run in stages: first `rvrn`, then those of the script, then
   the ones every text has (`ccmp`, `locl`, `rlig`, `calt`, `liga` and so
   on). Digits around a fraction slash get `numr`, `frac` and `dnom`.
3. GPOS places the glyphs. At a location of a variable font its values, and
   those of GDEF, move with the axes, and FeatureVariations replace lookups.
4. Marks lose their advances and stand on what they attach to. Joiners and
   other ignorable characters become spaces without width.

All lookup types of GSUB and GPOS apply, with every lookup flag, mark
filtering sets and ligature components. The glyphs come in visual order.
Their clusters name the first character they came from; the characters of a
grapheme always share one.

A font with Apple's `morx` table gets its glyphs from there and not from GSUB,
as on macOS, except down the page. Its `kerx` table, with the anchors of
`ankr`, then places them: pairs, single glyphs of a context, movement across
the line and marks. Ligatures, small capitals, stylistic sets
and other features that both kinds of fonts have keep their OpenType tags.

A font without GPOS gets its kerning from the `kern` table, and its marks are
placed over and under their base by their boxes. A font without GDEF classes
gets them from Unicode. Spaces that the font lacks have their width.

## scripts

- Latin, Greek, Cyrillic, Armenian, Georgian, Ethiopic, Han, kana and others
  that need no more than the steps above.
- Arabic and Syriac: letters take their isolated, initial, medial and final
  forms, and marks are ordered as Unicode Technical Report 53 describes.
- Hebrew: points are ordered, and an old font without anchors gets the
  precomposed letters that Unicode itself does not compose.
- Thai and Lao: sara am splits, with its ring under the tone mark.
- Hangul: syllables are composed or split into what the font has, old ones
  take their jamo forms, and tone marks go to the left of their syllable.
- Devanagari, Bengali, Gurmukhi, Gujarati, Oriya, Tamil, Telugu, Kannada and
  Malayalam: conjuncts, half and below forms, rephs, and vowel signs that
  stand before their consonant or on both sides of it.
- Khmer and Myanmar, with their own order of subscripts, medials and signs.
- The scripts that OpenType gives to one universal engine, more than 80 of
  them: Sinhala, Tibetan, Javanese, Balinese, Sundanese, Cham, Tai Tham,
  Mongolian, N'Ko, Adlam, Grantha, Newa and others.

A sign without a letter to sit on gets a dotted circle, as does a sequence
that would only look like another letter.

Text can also run down the page, with vertical advances and origins.

## what is left to the caller

- Splitting a paragraph into runs of one script, direction and font. A run
  with several scripts is shaped with the features of one.
- Breaking and justifying lines.

Not done: joining forms for Arabic fonts without GSUB, the stretching of the
Syriac abbreviation mark (`stch`), the private characters of old Thai fonts,
the tracking of Apple's `trak` table, and marks that `kerx` attaches by points
of the outlines.

## robustness

Tables are checked as they are read; a damaged table throws
`std::runtime_error`. Nested lookups stop at a fixed depth and shaping stops
at a fixed amount of work per input glyph and a fixed growth of the run, so a
font whose lookups loop or multiply glyphs cannot run without limit. The
test suite shapes 300 randomly damaged copies of DejaVu Sans's tables.
