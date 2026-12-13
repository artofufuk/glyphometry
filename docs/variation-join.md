# checking a subdivision in a variable font

An editor can remove a subdivision without changing the exact curve if
the same rational cut works throughout the selected axis range. Testing
only the lightest and heaviest drawings can miss an intermediate change.

In the bundled Raleway font, contour 0 of glyph 555 (U+0402) appears to
have a removable node at the start of segment 1. At weights 100 and 900,
both pieces are exact halves of a quadratic. The intermediate support
peak at weight 500 breaks that identity. The check finds the peak even
when the caller supplies only the bounds.

## query a selected node

`variation_join` takes a compiled variable TrueType glyph and one closed
interval per axis, in `fvar` order. Use normalized coordinates after
`avar`. A singleton fixes the axis. The glyph can be reused across
requests. Contour and seam indices start at zero on the expanded drawing
returned by `VariableGlyph::at`. The seam is the start of the outgoing
segment, including implicit points. Seam zero wraps around the contour.
An expanded index need not correspond to a stored TrueType point.

```cpp
#include <glyphometry/variation_join.hpp>
#include <array>
#include <iostream>

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    using namespace glyphometry;
    const VariableFont font(argv[1]);
    const auto glyph = font.glyph(555);
    const std::array box{MeasureInterval{0, 1}};
    const auto check = variation_join(glyph, box, 0, 1);
    if (check.decision != JoinDecision::not_subdivision)
        return 1;
    std::cout << check.witness.at(0) << '\n';
}
```

With `fixtures/raleway/source/Raleway.ttf` this prints `3277/8192`.
The C11 [example host](native-plugins.md#preview-a-variable-font) prints
the corresponding user coordinate.

- `mergeable` returns the common split parameter. Constant pairs impose
  no restriction. If every pair is constant the chosen parameter is 1/2.
- `not_subdivision` returns a location where the two arcs cannot be
  recovered from one parent at a rational cut.
- `parameter_mismatch` returns a reference location and a witness. Each
  permits a merge in isolation, but the required cuts differ.
- `inconclusive` returns a stop reason and no proposal. The default
  vertex limit is 4096. The work budget and cooperative cancellation
  apply across the entire request. Invalid boxes throw
  `std::invalid_argument`. An active one-sided jump raises `Unsupported`.

A negative answer stops at the first counterexample in grid order. Other
locations might also fail. A witness need not be the earliest failure
along an axis.

## c11 integration

`gm_font_check_join` in [editor.h](../include/glyphometry/editor.h)
takes unnormalized user coordinates. Pass finite in-range bounds,
one pair per axis. Use `gm_font_axis` for the full domain. Each optional
location buffer needs one interval per axis. Keep the three outputs
disjoint. Success means the decision is available. Permit a preview
only for `GM_JOIN_MERGEABLE`.

```c
#include <glyphometry/editor.h>
#include <stdio.h>

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    gm_font_t *font = gm_font_open(argv[1]);
    if (!font)
        return 1;
    const gm_interval_t weight = {100, 900};
    gm_variation_join_t result;
    gm_interval_t witness;
    int ok = gm_font_check_join(font, 555, 0, 1, &weight, 1, 4096,
                                NULL, &result, &witness, NULL);
    gm_font_free(font);
    if (!ok || result.decision != GM_JOIN_NOT_SUBDIVISION)
        return 1;
    printf("wght=[%.17g, %.17g]\n", witness.lower, witness.upper);
    return 0;
}
```

The C function encloses the exact cut or witness with outward-rounded
binary64 bounds. A flat `avar` mapping can give a whole interval of
equivalent user coordinates. It is clipped to the requested range first.
On failure the function returns zero, preserves the output buffers and
sets `gm_last_error()`. An optional cancellation token can be shared
with the editor preview.

## why the vertices suffice

The [OpenType variation model](https://learn.microsoft.com/en-us/typography/opentype/spec/otvaroverview)
multiplies the contributing axis factors for each tuple. Split the
normalized box at active tuple starts, peaks and ends, including those
of component glyphs. Within a continuous cell each factor is affine in
one axis. The point coordinates are therefore multi-affine, meaning
affine in each coordinate when the others are fixed.

The [gvar](https://learn.microsoft.com/en-us/typography/opentype/spec/gvar)
reader infers missing deltas in the original outline. Fixed component
transforms, point attachment, origin shifts and implicit midpoints
preserve multi-affinity in this exact model. Stored flags fix the segment
degrees. The reader retains zero-length lines between distinct indices.

Each cell is determined by its vertex drawings. At every vertex the
[local solver](unsubdivide.md#recovering-the-cut) reconstructs the parent
and replays the split. Degree elevation and splitting at a fixed
parameter are linear in the controls. Blending the parent controls
within the cell and then splitting gives the original pair throughout
the cell. Adjacent cells agree on their shared face. The scan visits
each distinct grid vertex at most once and never stores a grid of
complete outlines.

## limits of an edit

The decision concerns the unhinted, unrounded geometry of the supplied
source glyph. It does not authorize deleting a stored point from a font.
A writer must preserve point references, component attachment, variation
deltas, hinting and any required rounding. The host previews one drawing
without writing a font. Invalidate results when the source changes.
