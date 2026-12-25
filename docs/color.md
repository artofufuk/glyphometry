# color

`ColorFont` (`glyphometry/color.hpp`) reads what a font says about the color
of its glyphs: palettes (CPAL), layers and paints (COLR versions 0 and 1),
pictures (CBDT, sbix) and SVG documents. Values come at any location of a
variable font.

```cpp
#include <glyphometry/color.hpp>
#include <glyphometry/font.hpp>
#include <iostream>

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const glyphometry::FontFace face(argv[1]);
    const glyphometry::ColorFont colors(face);
    const auto glyph = face.coverage().glyph_id(U'A').value_or(0);
    for (const auto &layer : colors.layers(glyph)) {
        const auto color = colors.resolve({layer.entry, 1});
        std::cout << layer.glyph << ' ' << int{color.red} << ' ' << int{color.green} << ' ' << int{color.blue} << '\n';
    }
    if (const auto picture = colors.picture(glyph, 64))
        std::cout << picture->format << picture->width << 'x' << picture->height << '\n';
    return 0;
}
```

`paint` gives a version 1 picture as a tree. A step fills with a color or a
gradient, or changes what the steps below it draw: it clips to an outline,
moves, turns, scales or skews, or composes two pictures. All ways to move
come as one matrix. The layers of version 0 have the same form, so one
renderer serves both. A color names a palette entry and an alpha; `resolve`
looks it up. The outlines are those of `Font::stored_outline`, or of
`VariableFont::outline_at` for a variable font.

`picture` takes the smallest size that is large enough, else the largest,
and gives the bytes as the font stores them, such as a PNG. `svg` gives the
text of a document, decompressed when the font compresses it. Neither is
decoded or drawn.

From the command line:

```sh
build/glyphometry-color Example.ttf A
build/glyphometry-color Example.ttf A --palette 1 --location wght=650 --save A.svg
build/glyphometry-color Example.ttf :42 --save 42.png
```

`--save` writes layers and paints as SVG, or the stored document or picture.
SVG has no sweep gradients and not every composite mode; a glyph that needs
them is reported and not written.

## outlines of glyphs with color

`Font::has_color` tells whether a table draws a glyph in place of its
outline. `Font::outline` and `VariableFont::outline` reject such a glyph,
since a measurement of its outline would not be one of what readers see.
Other glyphs of the font are read as usual. Black and white bitmaps (EBDT)
stand in for an outline at small sizes only and do not count.

## limits

A picture has at most 65,536 steps, nested 64 deep. One that refers back to
itself throws `std::runtime_error`, as do damaged tables. Radii that a
variation makes negative become zero. Bitmaps of CBDT other than PNG
(formats 17 to 19) and versions of the tables that do not exist yet throw
`Unsupported`.
