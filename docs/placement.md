# fitting a positioned run

A label can fit by advance width and still lose part of an accent or
an overhanging stem. `fit_run` moves the whole label together. It keeps
the supplied spacing and gives the closest shift to a preferred position
among all shifts that minimize the worst overrun on any edge.

## example

Pass the local boxes from `FixedFont::trace_boxes` and the glyph origins
from a layout engine. Keep both in the same grid as the viewport, with
positive y up. Here the two glyphs span 17 units in a 12-unit viewport.

```cpp
#include <glyphometry/placement.hpp>
#include <array>
#include <iostream>

int main() {
    using namespace glyphometry;
    const std::array run{
        PlacedBox{GridBox{-2, 0, 3, 5}, {0, 1}},
        PlacedBox{GridBox{0, -2, 8, 3}, {7, 2}}
    };
    const auto fit = fit_run(run, {0, 0, 12, 10}, {-4, 0});
    if (!fit)
        return 0;
    std::cout << fit->translation.x << ' ' << fit->translation.y << '\n'
              << fit->overflow << ' ' << fit->left.index << '\n';
}
```

The preferred x shift of -4 would lose six units on the left. Shifting
by -1 instead leaves three units outside on the left and two on the
right. The y shift stays at zero. Expanding the viewport by three units
on each edge is sufficient. No integer translation can do better.

## results

- `bounds` encloses the run before applying the chosen shift.
- `overflow` is zero exactly when an integer shift can fit the whole run.
- `translations` contains every optimal shift, including both endpoints
  on each axis. `translation` is the nearest one to the preference in
  Euclidean distance. The default preference is zero.
- `left`, `bottom`, `right` and `top` give the first input index reaching
  each extreme and the signed clearance after applying `translation`.
  Touching gives zero. A negative value gives the depth of clipping.

An absent box contributes nothing. An all-empty run returns `nullopt`.
A box of zero width or height still participates. Inverted boxes throw
`std::invalid_argument`. Computation uses widened integers and throws
`std::overflow_error` if a reported coordinate or clearance exceeds the
signed 64-bit range. Uniform overflow is unsigned.

With tight [trace boxes](grid-bounds.md), containment is exact for
the unhinted trace at integer shifts. The caller supplies any extra
margin needed by filtering, hinting or stroke effects.

## locking an anchor

After a weight change, `anchor_shift(new_bounds, old_bounds)` returns
the exact shift that restores the previous box center. Its `Point`
coordinates are rationals in the input grid, so changes of half a unit
survive. Choose `BoxAnchor::minimum` horizontally and `BoxAnchor::maximum`
vertically to lock the upper left corner instead. For integer output,
round using the application's snapping policy before passing the shift
as the preference to `fit_run`.

## why the minimum is exact

For a run extending from a to b and a viewport from c to d, a shift x
fits after uniform expansion p exactly when c - a - p ≤ x ≤ d - b + p.
Each unit of expansion closes two units of deficit. Take the largest of
zero and the two axis deficits, divide by two and round up. This makes
both integer intervals nonempty. Clamping the preferred coordinates to
these intervals minimizes squared distance independently on each axis.
The calculation uses one pass over the run and constant extra space.

## moving a limited number of atlas slots

A renderer can keep its existing slot frames and adjust the origin of
a few drawings to reduce shared padding. Use the envelopes from an
[axis profile](atlas.md). Each adjustment stays constant over the whole
slider. Compensate for it in the bearing or texture origin when drawing
text. This keeps the baseline and the positioned run unchanged.

```cpp
#include <glyphometry/placement.hpp>
#include <iostream>

int main() {
    using namespace glyphometry;
    const FixedFont font("fixtures/raleway/source/Raleway.ttf");
    std::vector<AtlasSlot> slots;
    for (unsigned i = 0; i < font.face().glyph_count(); ++i)
        slots.push_back({static_cast<GlyphId>(i), {}});
    const AtlasOptions query{0, {100 * 65536, 900 * 65536}, {}};
    ComparisonLimits budget;
    budget.max_work = 4'000'000'000u;
    const auto result = atlas_profile(font, slots, query, budget);
    if (!result.profile)
        return 1;
    const auto &profile = *result.profile;
    const auto units = font.face().units_per_em();
    const auto plan = fit_slots(profile.slots, {.max_moves = 1, .numerator = 64,
                                                .denominator = profile.scale * units});
    std::cout << plan.padding << '\n';
    for (const auto &m : plan.moves)
        std::cout << m.glyph << ' ' << m.translation.x << ' ' << m.translation.y << '\n';
}
```

This prints a one-pixel margin and a single move, glyph 1043 one pixel
to the right. Keeping every origin fixed needs two pixels. Both the
frames and full envelopes are rounded outwards before solving. To
use an existing profile at size P, pass its `slots` with numerator P
and denominator `profile.scale * units_per_em`. Omit both factors to
work directly on the original drawing grid.

Each entry needs a frame if its envelope is present. An absent envelope
contributes no cost. The result contains only nonzero shifts, in input
order. Empty input needs zero padding. The scaling factors must be
positive. Intermediate products and subtractions are widened before
rounding. A shift or padding outside the result type throws
`std::overflow_error`.

For each slot i, let A(i) be the necessary padding at its current origin
and B(i) the optimum with free translation. Every feasible padding must
reach the largest B(i). At padding p, exactly the slots with A(i) > p
must move. With k moves, the other lower bound is therefore the
(k + 1)th largest A(i), or zero when k covers every slot. The larger
of the two bounds is attainable. Project zero onto each required
translation interval at that padding. This moves the fewest slots and
minimizes the sum of squared shifts among solutions at minimum padding.
The algorithm uses linear storage and average linear time.
