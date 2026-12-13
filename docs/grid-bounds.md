# grid bounds and clipping

A font atlas needs room for the outline at the weight actually drawn.
Two weight extremes can both fit a slot while an intermediate drawing
crosses its edge. A control point outside a slot can also be harmless.

## check a slot

```sh
vf=fixtures/raleway/source/Raleway.ttf
build/glyphometry clip "$vf" 1043 --axis wght=100:900 --endpoints
build/glyphometry clip "$vf" 1043 --axis wght=100:900 --box -18 572 536 858 --ci
build/glyphometry clip "$vf" --all --axis wght=100:900 --endpoints --json > slots.jsonl
```

The first command uses the smallest rectangle enclosing both endpoint
drawings of `uni03020300`. Its edges in font units are 2, 573, 536, 858.
The outline crosses the left edge at ticks 26 through 11591 and the
bottom at 16158 through 16170. The lowest y is enclosed by 9167/16
font units. A sampler taking every 256th tick misses that second run.
The second command uses a larger frame that contains every instance.

Supply one increasing axis interval in user coordinates. Other axes
default to the font defaults and may be set with `--at TAG=VALUE`.
Both ends and fixed coordinates must land exactly on the normalized
F2DOT14 grid after `avar`. A tick is 1/16384 of a normalized unit.
To choose the raw coordinate scale, use `--ppem-scale N` as in
[fixed evaluation](variable.md#every-encoded-position-on-one-axis).
Box edges are in font units and must be multiples of 1/(64 N).
Edges are inclusive. A zero-width or zero-height box is valid.

With `--ci`, any crossing returns 1. A complete query otherwise returns
0. Invalid or incomplete queries return 2. For `--all --json`, accept a
stream only after checking the exit status and the final summary.
Reports use `glyphometry.clip/1`. Frame and envelope are arrays of exact
rational strings in xmin, ymin, xmax, ymax order. Runs use inclusive
post-avar ticks and list every failing side. The final
`glyphometry.clip-summary/1` records the number of affected glyphs and
the total number of glyph positions outside their frames. A position
crossing two sides counts once.

## c++20

```cpp
#include <glyphometry/grid_bounds.hpp>
#include <iostream>

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const glyphometry::VariableFont font(argv[1]);
    const glyphometry::FixedGlyph glyph(font.glyph(1043));
    glyphometry::ClipOptions options;
    options.axis = 0;    // Raleway wght
    options.first = 0;
    options.last = 16384;
    const auto result = glyphometry::clip_profile(glyph, options);
    if (!result.profile)
        return 2;
    for (const auto &run : result.profile->runs)
        std::cout << run.first << ".." << run.last << '\n';
    return 0;
}
```

The C++ API takes integer grid coordinates. Divide each box edge by
`glyph.scale()` to recover font units. An optional `options.box` replaces
the endpoint frame. Set `options.fixed` to all the normalized ticks in
`fvar` order or leave it empty for defaults. The selected axis is
overwritten. A single tick is valid. The profile holds the union
envelope, frame, total vertices, outside count and maximal runs.
For an empty trace the envelope and derived frame are absent. A supplied
frame remains in the report.

To process one drawing, use
`grid_bounds(points, glyph.flags(), glyph.ends())` after
`glyph.evaluate(ticks, points)`. The spans can also describe an external
quadratic outline. Stored positions must lie in [-2^45, 2^45]. Set bit
zero for on-curve points. Supply strictly increasing inclusive contour
ends covering the entire array. Isolated on-curve anchors add no
segments. An empty trace returns `std::nullopt`. Invalid layouts throw
`std::invalid_argument`. Unsupported coordinates throw `Unsupported`.

The single drawing query takes linear time and constant extra space.
A profile reuses one point buffer and stores one record per failing run.
It checks the contour, segment, input bit and work budgets and polls the
stop token and deadline between evaluations. The fixed arithmetic uses
at most 128-bit products. There is no arbitrary-precision refinement.
On cancellation or exhaustion, inspect `stop_reason`. No partial profile
is returned.

## why the rectangle is minimal

One projected quadratic has endpoints a and c and control b. Its
derivative divided by two is (b − a)(1 − t) + (c − b)t. An interior
maximum requires b above both endpoints. The minimum case follows
by reversing the sign of the coordinate.

Let u = 2(b − a) and v = 2(b − c) in the maximum case. Both are
positive integers even at an implied midpoint. The derivative vanishes
at t = u/(u + v). Substitution gives the maximum

```text
b − uv / (2(u + v)).
```

Since b is integral, subtracting the integer quotient rounded down
gives the least upper grid edge. The lower edge follows by symmetry.
An extremum at a join is handled by rounding the doubled endpoint
outwards. A line needs only its endpoints. The coordinate limit gives
u and v at most 2^47, so the largest product fits in 95 bits.

Explicit on-curve points are attained. If they already enclose every
control, convexity finishes the query. Otherwise a control inside the
current box can be skipped. Any adjacent implied endpoint outside that
box has a neighbouring control outside it as well. The neighbour accounts
for the join. Taking the componentwise union over all ticks preserves
minimality on the requested grid.

The [independent check](../experiments/variation/box_check.cpp) tests
the sign of each boundary polynomial over the whole parameter interval
without computing its stationary point. See the [validation results](../VALIDATION.md).

## scope

The result encloses the continuous, unhinted quadratic trace at discrete
axis positions. It includes overlapping and retraced curves. A renderer
may require extra space for hinting, antialiasing, stroke, filtering or
padding. Layout, raster coverage, cubic CFF outlines and simultaneous
movement on several axes are outside this query. The
[OpenType glyf rectangle](https://learn.microsoft.com/en-us/typography/opentype/spec/glyf)
uses all stored controls and can be larger.
