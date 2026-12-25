# subsets

`subset_font` (`glyphometry/subset.hpp`) writes a font with some of the
glyphs of another: smaller for a web page or a document, or a sample that
holds no more than it should.

```cpp
#include <glyphometry/font.hpp>
#include <glyphometry/subset.hpp>
#include <fstream>

int main(int argc, char **argv) {
    if (argc != 3)
        return 2;
    glyphometry::SubsetOptions options;
    options.characters = {U'A', U'V', U'a', U'y'};
    const auto subset = glyphometry::subset_font(glyphometry::FontFace(argv[1]), options);
    std::ofstream out(argv[2], std::ios::binary);
    out.write(reinterpret_cast<const char *>(subset.font.data()), static_cast<std::streamsize>(subset.font.size()));
    return out ? 0 : 1;
}
```

From the command line:

```sh
build/glyphometry-subset Example.ttf "AVay" small.ttf
build/glyphometry-subset Example.ttf "AVay" embedded.ttf --compact
```

## two ways to number glyphs

By default every glyph keeps its number, and those left out become empty.
Kerning, ligatures, all features, colors and the axes of a variable font go
on working, so text of the kept characters looks as it does in the full
font. Glyphs that GSUB can make of the kept ones come along, whatever the
feature. Set `follow_substitutions` to false to leave them out; a feature
that asks for one then shows an empty glyph.

With `Numbering::compact` the glyphs move together and only the tables that
draw them stay. This suits a PDF or another document that names glyphs and
does not lay out text again. `FontSubset::glyphs` gives the old number of
every new glyph. Variations stay, colors do not.

Both ways keep `.notdef`, the components of composite glyphs, the glyphs of
color layers, and hinting. TrueType, CFF and CFF2 outlines work, as do the
pictures of CBDT and sbix. Subroutines and glyph names of CFF that nothing
uses any more are emptied.

## what is not made smaller

GSUB, GPOS, GDEF, COLR and the tables of Apple's layout stay as they are
when glyphs keep their numbers, so a small subset of a font with much
kerning is mostly GPOS. Black and white bitmaps, device metrics and the
signature are left out. The result is a TrueType or OpenType file and is not
compressed as WOFF or WOFF2.

Whether a license allows a changed copy of a font is not something this
function knows.
