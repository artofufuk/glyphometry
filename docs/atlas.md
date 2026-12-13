# variable font atlas planning

A weight slider changes every glyph on the screen at once. An atlas
slot that fits the lightest and heaviest drawings can still clip an
intermediate accent. The limiting glyph can change as the slider moves.

`atlas_profile` answers four questions from one scan of the selected
glyphs. Its output owns the data needed for subsequent queries.

- `safe_ranges(p)` returns all uninterrupted slider intervals that fit
  with at most p extra drawing grid units on each edge of each slot.
- `widest(p)` finds the longest such interval, preferring the earliest
  start. The returned padding is the minimum for that winning band.
- `fit(n)` gives the smallest padding for at least n consecutive slider
  settings, then the widest interval at that padding.
- `required(range)` gives the exact additional padding needed over a
  particular interval. The first worst run identifies a limiting glyph
  and edge when the result is positive.

See the [command line](atlas-cli.md) for the JSON format and build checks.

## example

Use the bundled Raleway font. The first slot holds an accent and the
second holds A. The default frame for each glyph is the smallest
rectangle containing both endpoint drawings.

```cpp
#include <glyphometry/atlas.hpp>
#include <array>
#include <cstdint>
#include <iostream>

int main(int argc, char **argv) {
    using namespace glyphometry;
    if (argc != 2)
        return 2;
    const FixedFont font(argv[1]);
    const auto a = font.face().coverage().glyph_id(U'A');
    if (!a || font.axis(0).tag != "wght")
        return 2;
    const std::array slots{AtlasSlot{1043, {}}, AtlasSlot{*a, {}}};
    const AtlasOptions query{0, {100 * 65536, 900 * 65536}, {}};
    const auto result = atlas_profile(font, slots, query);
    if (!result.profile)
        return 2;
    const auto &profile = *result.profile;
    const auto best = profile.fit(320ULL * 65536 + 1);
    if (!best)
        return 1;
    const auto cost = profile.required(query.range);
    std::cout << Rational(best->padding, profile.scale) << '\n'
              << Rational(cost.padding, profile.scale) << ' ' << cost.glyph << '\n';
}
```

A span of 320 includes both ends, hence the extra setting. The smallest
uniform margin for that span is 201/16 font units. Reserving the whole
100 through 900 range needs 609/32 units, with glyph 1043 limiting the
left edge. For a separate repair per glyph, take the union of its
`frame` and `envelope` in `profile.slots`. This preserves the initial
allocation and expands only the edges that need more space.

## coordinate contract

Use a nonempty list of distinct glyph IDs. Slots retain input order.
Each optional frame is a closed rectangle in glyph coordinates on the
drawing grid. The scale is 64 times `ppem_scale` grid steps per font
unit. An isolated on-curve anchor adds no trace. An empty trace has no
envelope and needs no padding. An explicit frame remains in the report.

The axis range and fixed coordinates are signed 16.16 integers inside
their respective fvar domains. Omit the fixed vector for defaults or
supply one entry per axis in fvar order. The swept entry is ignored.
The scan covers every reachable post-avar F2DOT14 tick within the user
interval. [Quantization](fixed-font.md) can skip ticks or give many
settings the same drawing. An interval may contain up to 4294967296
settings. A single setting is a valid interval. A zero count to `fit`
or an out-of-domain interval to `required` is invalid. An unattainable
count or padding query returns an empty optional.

All conclusions concern unhinted quadratic traces on the chosen grid.
A pixel atlas must account separately for scaling, filtering, hinting,
texture sampling and any distance field spread. This API assumes a
fixed placement and adds the same margin on each side. It does not
pack rectangles or simulate shaping.

## why the returned padding is minimal

For each reachable tick the [trace box](grid-bounds.md) has the smallest
integer edges enclosing the quadratic curves. For one slot take the
largest of zero and its four outward overruns. The maximum over slots
is necessary because a smaller margin fails at a witnessing edge. It is
sufficient because every side of every slot is inside the expanded frame.
Ties select the lowest glyph ID, then left, bottom, right and top.
Adjacent cells with equal padding and witness form a single run.

At padding p the legal settings form contiguous components separated
by runs that cost more than p. A component first appears or grows at
the cost of a run it contains. A decreasing stack keeps the earliest
open start for each unresolved cost. A higher cost closes every lower
level immediately to its left. Equal costs share the earliest start.
Closing the remaining levels at the end covers components touching the
last setting. Lengths use user endpoints, so a broad avar plateau
contributes its full width.

Sort the candidate bands by increasing cost, decreasing length and
increasing start. Retain changes to the best band, including an earlier
winner at equal length. Costs strictly increase and lengths never
decrease. Two binary searches over this list answer the forward and
inverse queries. The one-dimensional threshold construction is related
to the [component tree](https://pubmed.ncbi.nlm.nih.gov/17076410/).
Here the stack exploits the total order of an axis.

For T reachable ticks and R output runs, the scan keeps T cell records
and one compiled glyph at a time. T is at most 32769. Finding cells
takes at most 32 bisection steps per cell after its first normalization.
Each nonempty glyph is evaluated once per cell. Building the frontier
costs O(R log R) time and O(R) extra space. Both `fit` and `widest`
take O(log R) time. Enumerating safe intervals takes O(R).
`required` uses a binary search followed by a scan of intersecting runs.

A stopped query returns a reason and no partial profile. Contour and
segment limits apply per glyph. The work limit and optional deadline
cover the whole query. For large selections choose an explicit work
budget. The C++ default is 500 million visits. The command line uses
a larger budget for whole-font scans.
