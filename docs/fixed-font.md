# fixed drawings and axis ranges

A font editor might flag clipping at a particular normalized weight.
Several slider values can select the same drawing. To show the whole
affected range, pass the first and last ticks of a clip run to
`FixedFont::preimage`. The result includes both endpoints.

## one drawing

This example takes the bundled variable Raleway file as its argument.
It prints the raw user range that selects the same weight tick as 700,
then the horizontal extent of the stored points in font units.

```cpp
#include <glyphometry/fixed_font.hpp>
#include <glyphometry/grid_bounds.hpp>
#include <cstdint>
#include <iostream>
#include <vector>

int main(int argc, char **argv) {
    using namespace glyphometry;
    if (argc != 2)
        return 1;
    const FixedFont font{FontFace::map_immutable(argv[1])};
    const auto id = font.face().coverage().glyph_id(U'A');
    if (!id || !font.axis_count() || font.axis(0).tag != "wght")
        return 2;

    std::vector<std::int16_t> ticks(font.axis_count());
    ticks[0] = font.normalize(0, 700 * 65536);
    const auto cell = font.preimage(0, ticks[0], ticks[0]);
    const auto drawing = font.draw(*id, ticks);
    const auto box = control_bounds(drawing.points);
    if (!cell || !box)
        return 3;
    std::cout << cell->first << ' ' << cell->last << '\n'
              << double(box->xmin) / drawing.scale << ' '
              << double(box->xmax) / drawing.scale << '\n';
}
```

Use `grid_bounds(drawing.points, drawing.flags, drawing.ends)` for a
tight integer box around the quadratic trace. Control points can lie
outside that box. For a sweep, call `font.fixed_glyph(*id)` once,
allocate `point_count()` points and reuse that span in `evaluate`.
Compiled glyphs and returned drawings own their data.

## coordinates

Axes follow fvar order. A user value is a signed 16.16 integer.
Divide either endpoint of a `FixedRange` by 65536 to recover user units.
A location passed to `draw` contains one post-avar F2DOT14 tick per
axis. Zero selects the default on that axis. An axis whose default is
its minimum only admits nonnegative ticks. The reverse applies at a
maximum. A constant axis admits zero alone.

`normalize` clamps to the design interval, normalizes on the appropriate
side of the default and rounds the magnitude to 16.16. It applies
the piecewise linear avar map, rounding each interpolated increment to
16.16, then rounds to F2DOT14 with final ties toward positive infinity.
The integer path follows `AxisSpace::normalize_f2dot14`.

For the nondecreasing result f, let L(t) be the first in-range integer
x with f(x) >= t, or one past the maximum. Two binary searches give
[L(first), L(last + 1)) even across flat segments. The upper sentinel
uses 64 bits so the largest signed 16.16 input remains searchable.
Equal bounds return `std::nullopt`. Otherwise the API subtracts one
from the upper bound to return a closed interval. Inputs must satisfy
-16384 <= first <= last <= 16384. The result concerns axis coordinates.
Distinct ticks can still produce identical points for a given glyph.

## ownership and validation

Use `FixedFont(path)` or `FixedFont(bytes)` to take a private snapshot.
`FixedFont::borrow(bytes)` requires immutable storage that outlives the
reader and any retained faces or views. On macOS and Linux
`FontFace::map_immutable` maps a regular file read-only. Never modify or
truncate that file while a mapping is alive. On other platforms it takes
a snapshot. Use a snapshot if another process can change the file.

The by-ID reader opens variable TrueType tables. Request character
coverage separately through `face().coverage()`. A query checks the
structures it reads. `draw` skips payloads of inactive variation tuples,
and `default_drawing` reads the base glyf drawing without applying gvar.
Compile with `fixed_glyph` to decode all tuples of that glyph and its
components. A successful query makes no assertion about unused tables
or other glyphs. Use [VariableFont](variable.md) for rational outlines,
named instances and advance queries.

## measuring a batch

When several glyphs share a location, use `control_boxes` for stored
points or `trace_boxes` for tight quadratic bounds. Supply one optional
result per ID, including repeated IDs. Both calls use the same normalized
coordinates and grid multiplier as `draw`.

```cpp
#include <glyphometry/fixed_font.hpp>
#include <array>
#include <iostream>

int main() {
    using namespace glyphometry;
    const FixedFont font("fixtures/raleway/source/Raleway.ttf");
    const std::array<GlyphId, 3> ids{1043, 0, 1043};
    const std::array ticks{font.normalize(0, 500 * 65536)};
    std::array<std::optional<GridBox>, ids.size()> boxes;
    font.trace_boxes(ids, ticks, boxes);
    if (boxes.front())
        std::cout << Rational(boxes.front()->xmin, 64) << '\n';
    return boxes.front() == boxes.back() ? 0 : 1;
}
```

An empty outline produces no box. A lone on-curve point contributes to
control bounds only. The output is ordered by input position. If a glyph
fails to decode, earlier outputs may already have been written. The work
limits for points, components and tuples apply separately to each glyph.
Scratch buffers belong to a single call. No mutable location or glyph
cache is shared between threads.

The decoder accumulates the active tuples while reading them. It keeps
the original points for sparse interpolation. For a simple glyph, a
positive scale and monotone rounding commute with the minimum and
maximum. The control query can round four extrema after reduction.
For composite glyphs the child grid rounding, transform and attachment
operations must precede the final reduction. A [positioned run](placement.md)
can use trace boxes and origins from an external shaping engine.
