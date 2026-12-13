# font access

Use `FontCoverage` to find a font that maps a character. Use `Font`
for a full snapshot. Use `VariableFont` for variation axes, instances
or reusable glyph programs. A font already in memory can be supplied
as a `std::span<const std::uint8_t>` to any of the three constructors.

## select by character

```cpp
#include <glyphometry/font.hpp>
#include <iostream>

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const glyphometry::FontCoverage coverage(argv[1]);
    const auto gid = coverage.glyph_id(U'İ');
    if (!gid)
        return 1;
    std::cout << *gid << '\n';
    return 0;
}
```

For a Unicode variation sequence, pass the base and selector separately.
For example, `coverage.glyph_id(0x2764, 0xfe0f)` asks for the explicit
sequence in cmap format 14. A default sequence resolves to the base glyph.
A non-default sequence uses its recorded alternate. Missing mappings
return `std::nullopt`. Coverage only answers character map questions.
Shaping, positioning and the availability of particular renderers can
affect the text that an application displays.

The file constructor reads the sfnt directory, glyph count and cmap.
It checks directory extents, duplicate tags and the selected character
maps. Other table contents, including glyph data and names, remain
unchecked by this query. The memory constructor uses the supplied bytes
only while building the index. Both retain an owned index. Neither keeps
a file handle or a pointer into the supplied bytes.

## use an open font

Call `font.glyph_id(cp)` on a `Font`, or `variable.font().glyph_id(cp)`
on a `VariableFont`. This uses the existing index and performs a binary
search over sorted ranges. The C11 entry point `gm_font_lookup` and
the command line U+ selector use the same lookup. A contiguous format
13 group can represent many characters with one record. Surrogate code
points are excluded. Use `font.mappings()` to enumerate the complete
ordered inventory, including variation sequences.

A full font owns a snapshot of the original bytes. The constructor
validates the selected cmap and referenced post names as before.
`names()` and `has_stored_names()` share one name cache. The
`mappings()` tree and `sha256()` digest are built separately on first
use. Concurrent callers share the results, including through copies
of the same font. A failed allocation leaves initialization retryable.
These first calls can allocate and should be made ahead of a latency
sensitive rendering loop when the data will be needed.

Keep the snapshot if both selection and subsequent drawing must use
identical bytes. Opening a path twice can observe two different versions
of a changing file. Avoid reopening a variable font for each frame.
Compile a [fixed glyph](variable.md#every-encoded-position-on-one-axis)
once for repeated evaluation.

## choose a box

`control_bounds(points)` in `glyphometry/grid_bounds.hpp` takes a span
of `FixedPoint` and returns the min and max stored x and y values in
the original grid. It includes off-curve controls and isolated anchors,
supports the full signed 64-bit range and returns `std::nullopt` for an
empty span. It uses constant extra space, never allocates and takes
linear time.

A control box is useful as a quick containment check. If all the controls
fit, the curve fits. If any control lies outside, use
[`grid_bounds`](grid-bounds.md) to check the actual trace. The latter
also needs the on-curve flags and contour ends.
