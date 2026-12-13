# shared TrueType points from C

Use [grid.h](../include/glyphometry/grid.h) to convert one glyph across
one or more corresponding masters. The result owns integer points in
contour order. Every master has the same per-contour counts and on-curve
flags. This lets an editor preview all weights from one plan and pass
the stored points to a font writer.

## example

These four arcs meet at midpoints of adjacent handles. At zero grid
tolerance the four stored controls reproduce all eight original points.
The first node falls between the last and first controls.

```c
#include <glyphometry/grid.h>
#include <stdio.h>

int main(void) {
    gm_outline_t *path = gm_outline_new(1000);
    const gm_outline_t *masters[] = {path};
    gm_grid_t *plan = NULL;
    gm_grid_point_t points[4];
    int status = 1;
    if (!path || !gm_outline_move_to(path, 0, 1) ||
        !gm_outline_quad_to(path, 0, 0, 1.5, 0) ||
        !gm_outline_quad_to(path, 3, 0, 3, 1) ||
        !gm_outline_quad_to(path, 3, 2, 1.5, 2) ||
        !gm_outline_quad_to(path, 0, 2, 0, 1) ||
        !gm_outline_close(path))
        goto done;
    plan = gm_grid_plan(masters, 1, 0.25, 0);
    if (!plan || !gm_grid_read(plan, 0, 0, points, 4))
        goto done;
    printf("%zu stored, %zu implied\n", gm_grid_stored(plan), gm_grid_implied(plan));
    status = 0;
done:
    if (status)
        fprintf(stderr, "%s\n", gm_last_error());
    gm_grid_free(plan);
    gm_outline_free(path);
    return status;
}
```

For variable fonts pass the drawings together. Match contour order,
starting nodes, segment counts and degrees first. All masters must
share a coordinate frame and units per em. For each zero-based contour
index use `gm_grid_count` to size the output buffer, then call
`gm_grid_read` once per master. An invalid index or a short buffer
leaves the buffer unchanged. For an empty glyph both totals are zero.

The plan borrows the originals only for the duration of `gm_grid_plan`.
The decoded outline from `gm_grid_outline` has its own lifetime.
Release it with `gm_outline_free`. Decoding preserves zero-length
segments, including a closed single-line path imported through
[anchors](anchors.md). A plugin can call these operations through the
[host table](../include/glyphometry/plugin.h) and stage each decoded
master before freeing its local copy.

## tolerances and limits

The first tolerance controls the [quadratic partition](quadratic-plan.md)
and must be positive. The second bounds the distance from each decoded
piece to the corresponding original curve, including rounding. It can
be zero. Both are finite and in design units. For a quarter-unit first
tolerance, a final tolerance of one leaves room for rounding both
coordinates by half a unit.

A failed plan returns `NULL`. Inspect `gm_last_error()` immediately.
An infeasible assignment identifies the first failing contour on the
chosen partition. Input validation, resource limits and out-of-range
coordinates have separate diagnostics. The C entry point accepts
1 to 256 masters, up to 4,096 contours and 32,768 segments per
outline, and up to 65,536 pieces across all masters at either stage.
The coordinate limit is 2,048 bits per numerator and denominator.
The remaining [comparison limits](../include/glyphometry/representation.hpp)
use their defaults.

Stored coordinates must fit signed 32-bit integers. An export tool
still needs to validate font field widths, deltas, instructions and
references to point indices. See [the error guarantee](truetype-plan.md)
for the scope of interpolation and topology checks.

## replay

The [C11 check](../experiments/reader/grid_roundtrip.c) expands the
point list independently, compares it with the anchors of the decoded
outline and plans that outline again at zero grid tolerance. It checks
every stored coordinate and flag as well as the point counts.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_EXPERIMENTS=ON
cmake --build build --parallel 3 --target reader_grid_roundtrip glyphometry-conversion-check
cmake -DBIN="$PWD/build" -DWORK="$PWD/build/fonts" -P experiments/conversion/reproduce.cmake
build/reader_grid_roundtrip build/fonts/*-Regular.otf fixtures/historical/DejaVuSans-2.36.ttf
```

The three [pinned CFF fonts](../experiments/variation/nominal-fonts.txt)
and DejaVu Sans 2.36 yielded 11,763 glyphs and 27,040 contours. The
second export matched all 370,077 stored points and the totals for
88,952 implied nodes. The [separate curve replay](../VALIDATION.md#rounding-outlines)
checks the distance to the original over each full parameter interval.
