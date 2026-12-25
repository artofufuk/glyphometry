# variable fonts

Three questions come up when preparing a font for interpolation.

- Which axis positions give a particular line width for a fixed sequence of glyphs?
- How far does the drawing move if a tool keeps only the corners of a design region?
- Which intermediate positions must a piecewise linear preview retain to meet a tolerance?

The answers below use the unhinted variation program in the font.
Coordinates and comparisons use rational arithmetic by default.
The optional sampled queries can reproduce finite precision effects.
No external font engine is required by the library.

## example

Build the library and link `glyphometry::glyphometry`. Pass
`fixtures/raleway/source/Raleway.ttf` as the only argument.

```cpp
#include <glyphometry/deviation.hpp>
#include <array>
#include <iostream>

int main(int argc, char **argv) {
    using namespace glyphometry;
    if (argc != 2) return 2;
    const VariableFont font(argv[1]);
    const auto &cmap = font.font().mappings();
    const auto a = cmap.at({0x41});
    const std::array run{a, cmap.at({0x56}), a};
    const auto result = font.fit_advances(run, {"wght", {100, 900}, {2028, 2030}, {}});
    if (!result.fit) return 3;
    for (const auto &r : result.fit->solutions)
        std::cout << r.lower << " to " << r.upper << '\n';

    DeviationOptions options;
    options.ranges = {{0, 0, 1}}; // Raleway has one axis, default at its minimum.
    options.threshold = 1;
    const auto error = interpolation_deviation(font.glyph(a), options);
    if (!error.report) return 3;
    const auto plan = plan_axis(font, options, std::array{a});
    if (!plan.plan) return 3;
    std::cout << plan.plan->retained.size() << " knots\n";
    return 0;
}
```

```text
168625/771 to 558400/1733
210075/371 to 444725/742
3 knots
```

The two intervals are approximately 218.71 to 322.22 and 566.24 to
599.36. The total advance is 2026 at weight 100, rises to 2034 at 500
and falls to 2006 at 900. An endpoint test would miss both solutions.
For the A outline, using only the endpoints displaces a corresponding
point by 116347/8192 font units at weight 500. Keeping the middle
position reduces the maximum to zero.

## coordinates and instances

```sh
vf=fixtures/raleway/source/Raleway.ttf
build/glyphometry axes "$vf" --json
build/glyphometry instance "$vf" U+0041 --at wght=500 --json > a.json
build/glyphometry joins --paths a.json a.json a.json a.json --json
```

`VariableFont` accepts a file, a byte span or a `Font` handle. The last
form shares storage. `Font::is_variable()` identifies a variation
declaration. Opening `VariableFont` checks whether the model is supported.
The static `Font::outline` call still requires a static font.

`space().axes()` and `space().instances()` follow the stored order.
The latter appends an implicit default if the font omits it. The CLI
reports name IDs. `normalize_tags` takes a map of four-byte tags to
user values. Missing axes use their defaults, out-of-range values
clamp and unknown tags fail. `normalize` accepts a dense vector.
Both normalize on the correct side of the default, then apply the
piecewise linear `avar` map. `preimage` returns the full in-range user
interval of a post-map coordinate, including plateaus. For example,
Raleway weight 500 maps to 3277/8192.

`avar` version 2 can move an axis by the positions of the others, for
example to drive hidden parametric axes. `normalize` and `normalize_tags`
add those deltas exactly and clamp to -1 and 1. `independent()` is false
for such a font. A user range on one axis is then no box of normalized
coordinates, so `preimage`, advance fitting and the range queries throw
`Unsupported`. Queries at one location work as usual.

`normalize_f2dot14` is a separate fixed-point path for interoperability.
It rounds the design value, normalization magnitude and interpolated
map increment to 16.16, then rounds to 2.14. The continuous queries
use the rational path. Quantization would turn continuous segments
into steps.

`font.outline(id, {{"wght", 500}})` accepts user coordinates.
For repeated queries compile once with `auto g = font.glyph(id)`.
The immutable `g` can outlive the font. `g.at(location)` takes all
normalized, post-map values in axis order. It applies inferred deltas
on the original stored points before constructing implied midpoints.
Variable paths preserve zero-length lines between distinct indices so
segment correspondence survives a coincident pair. Horizontal origin
shifts use the left phantom point. Components retain their transforms.
Point attachments require stored points on both sides.

`Font::default_advance` reads the horizontal metric. `VariableFont::advance`
and `advance_at` use user and normalized coordinates respectively.
They apply the HVAR advance delta when that table exists. Otherwise
they use the difference of the two horizontal phantom deltas and
follow inherited component metrics. Applying both would double count.

C11 callers include `glyphometry/c_api.h`. Enumerate axes with
`gm_font_axis_count` and `gm_font_axis`. Pass one finite double per
axis in user coordinates to `gm_font_normalize`, `gm_font_outline_at`
or `gm_font_advance_at`. Release returned outlines with `gm_outline_free`.
Check `gm_last_error` on failure. Exact profiles, deviation queries
and plans are available in C++ and the CLI.

## width fitting

```sh
build/glyphometry fit "$vf" U+0041 U+0056 U+0041 --axis wght=100:900 --target 2028:2030 --json
```

`fit_advances` accepts a fixed run of glyph IDs, one varying axis,
a closed user range, a closed advance band in design units and optional
fixed values on other axes. Equal target endpoints request an exact
width. An empty run has zero width. An empty solution list is a
completed query. A missing `fit` indicates a stopped query.

On one axis, each active region contributes a tent scaled by the
other coordinates. The implementation counts repeated glyphs, evaluates
the total at the left endpoint and accumulates changes in slope at
clipped ramp endpoints. One ordered pass recovers the entire advance
profile. With K distinct event positions and N contributing ramps,
the ordered updates cost O(N log(K + 1)) after decoding and weighting.
The method makes no monotonicity assumption. Intersect each affine
piece with the target band, map both ends back through the full
inverse axis map and merge touching solutions. Singletons and flat
pieces are preserved.

The result measures horizontal advances before positioning. It does
not perform character shaping, substitutions, kerning, tracking, GPOS
or hinting. A layout engine must recheck the shaped result, especially
when features change with the axis. An axis-independent adjustment can
be subtracted from both target endpoints.

## continuous interpolation error

```sh
build/glyphometry deviation "$vf" U+0041 --axis wght=100:900 --threshold 1 --json
build/glyphometry deviation "$vf" --all --axis wght=100:900 --threshold 1 --json > inventory.jsonl
```

The C++ `DeviationOptions` ranges are normalized, after `avar`.
The CLI accepts user ranges entirely inside the declared axes and
requires distinct normalized endpoints. Repeat `--axis` to vary several
axes and `--at` to fix others. Omitted axes take their defaults.
The corner blend uses normalized coordinates. The result says nothing
about a blend linear in raw slider values.

For each original segment, compare points at the same curve parameter t.
Let Q(x,t) be the vector from the multilinear blend of the outer
corner drawings to the native drawing at location x. Report the largest
Euclidean length over every segment, t and x. This correspondence
depends on segment order and parameterization. Remeshing can change it.
It is neither a nearest-point distance nor a measure of visual quality.

1. `VariableGlyph::partition` takes one normalized interval per axis.
   It splits at active tuple starts, peaks and ends, including those
   of components. Fixed axes have a single coordinate. Active one-sided
   discontinuities on the box are rejected.
2. At fixed t each support is a product of affine factors on each
   resulting box. The other operations on positions are affine.
   Q is therefore multi-affine on the box. Each value is a convex
   combination of vertex vectors. The triangle inequality bounds its
   length by the largest vertex length, attained at a vertex.
3. At a vertex, P(t) = Q(t) dot Q(t) has degree at most four.
   Endpoints and all real roots of P' inside the segment suffice.
   Isolate the roots with rational arithmetic. If an enclosure
   straddles the squared threshold L, a Sturm–Tarski sign query for
   P - L at that root distinguishes strict inequalities and equality.
4. With U the largest squared norm of the difference controls,
   the Bézier hull bounds the norms of Q, Q' and Q'' by sqrt(U),
   4 sqrt(U) and 8 sqrt(U). Hence |P''| is at most 48 U. The value
   at a stationary point in a bracket of width w differs from the
   midpoint value by at most 6 U w². This sets the refinement width.

`control_squared` is the exact maximum for control points.
`peak_squared` encloses the maximum on the trace with absolute width
at most 2^(-bits) in squared units. The default is 20 bits.
`relation` compares distance to the requested nonnegative threshold
exactly, even at equality. A location supplies a segment, a normalized
vertex and a t interval containing a point attaining at least the
lower bound. On failure it contains a strict violation. It need not
identify a unique maximizer. Zero error has no location.

## sampled outlines

Use `VariableGlyph::sample` to measure an instance in the arithmetic of
a particular drawing pipeline. The output stores the resulting numbers
as exact fractions. The default `at` method retains rational coordinates.

```cpp
#include <array>
#include <glyphometry/deviation.hpp>

// Pass the bundled Raleway font, with weight on axis 0.
int main(int argc, char **argv) {
    using namespace glyphometry;
    if (argc != 2) return 2;
    const VariableFont font(argv[1]);
    const auto glyph = font.glyph(font.font().mappings().at({0x41}));
    const OutlineSampling mode{OutlinePrecision::fixed_26_6};
    const auto position = font.space().normalize_tags({{"wght", 500}});
    const auto drawing = glyph.sample(position, mode);
    if (drawing.contours.empty()) return 3;

    DeviationOptions options;
    options.ranges = {{0, 0, 1}};
    options.threshold = 1;
    const std::array extra{AxisSample{0, Rational(1, 2)}};
    const auto result = sampled_deviation(glyph, options, mode, extra);
    if (!result.report) return 3;
    return result.report->vertices == 4 ? 0 : 1;
}
```

```sh
vf=fixtures/raleway/source/Raleway.ttf
build/glyphometry instance "$vf" U+0041 --at wght=500 --sampled binary32 --json
build/glyphometry deviation "$vf" U+0041 --axis wght=100:900 --threshold 1 \
    --sampled 26.6 --normalized-knot wght=1/2 --json
```

The CLI keeps `--axis` and `--at` in user units. Each optional
`--normalized-knot` is an extra position after `avar`. Repeat it to add
positions. Raleway weight 500 maps to 3277/8192, so the sample at 1/2
is distinct. The examples use exact coordinate normalization. For a
fixed-point axis conversion in C++, use `normalize_f2dot14` first.

- `fixed_26_6` rounds the running support product and displaced
  interpolation slopes to 16.16. It accumulates the contributions
  before rounding stored points to 1/64 unit and component offsets
  to whole units. Ties in this final rounding go toward positive
  infinity. The midpoint of two off-curve controls may lie on a
  1/128 grid. With HVAR, horizontal phantom deltas are suppressed.
  Scaled XY offsets require a nonnegative diagonal transform.
  The optional integer `--ppem-scale` (C++ `OutlineSampling::ppem_scale`)
  defaults to 1. The product of this multiplier and units per em must
  fit in 65535 pixels. A component matrix acts after scaling, so its
  products round to a grid of 1/(64 times the multiplier) in font units.
  Increasing the multiplier preserves the earlier point and offset grids.
- `binary32` uses single precision for support products, scaled
  deltas, point accumulation and component placement. With private point
  lists, dense tuples following a sparse tuple accumulate in its delta
  buffer. A new sparse tuple flushes the buffer. Shared dense data can
  update points directly. The encoded position of a component is the
  starting value for these additions. Matrix rows round the y product
  before a fused multiply-add with x. Scaled offsets translate the child
  before the matrix is applied. Interpolation between two explicit
  deltas uses a fused multiply-add. Implied
  midpoints round once more at drawing output. This mode requires
  IEEE binary32 and round-to-nearest.

Both modes scale explicit deltas before inferring missing ones.
Rounding a completed exact outline would lose the component boundaries
and can give a different result. The [reference tests](../VALIDATION.md)
exercise specific engine builds. Other engine versions, hinting, drawing
scales and arithmetic choices can change the result.

`sampled_deviation` uses the same slice validation and work limits as
`interpolation_deviation`. It takes the Cartesian product of the glyph's
active partition and the extra positions merged into each axis. Endpoints
are included and repeated positions coalesce. At every vertex, the
sampled drawing and the blend of sampled corners are compared along
the full curves with rational arithmetic. A grid containing only the
outer corners has zero residual by construction.

Rounding can create a jump anywhere between two knots. The sampled
maximum applies only to the selected grid. A passing `--ci` result
therefore covers those positions only. `plan` accepts only the
continuous model. `instance` always reports the exact advance.
Sampled JSON records the precision and extra positions in `query`.
The schemas for sampled comparisons are
`glyphometry.sampled-deviation/1` and
`glyphometry.sampled-deviation-summary/1`.

## every encoded position on one axis

In the bundled Raleway, glyph 662 stays under one font unit of error
at the weight endpoints and intermediate knot. One tick after that knot,
the error exceeds one unit. To reproduce both decisions, run

```sh
vf=fixtures/raleway/source/Raleway.ttf
build/glyphometry deviation "$vf" 662 --axis wght=100:900 --sampled 26.6 --threshold 1
build/glyphometry deviation "$vf" 662 --axis wght=100:900 --lattice --threshold 1
```

The second query checks all 16385 positions from 0 to 1 after `avar`.
Its maximum squared distance is 270182149/268435456 at normalized
weight 6555/16384. The reported user interval is the exact inverse
of this coordinate under the axis map. A renderer can quantize that
user value during normalization. Use raw ticks to replay the result.

```cpp
#include <glyphometry/deviation.hpp>
#include <array>
#include <vector>

int main(int argc, char **argv) {
    using namespace glyphometry;
    if (argc != 2) return 2;
    const VariableFont font(argv[1]);
    const auto glyph = font.fixed_glyph(662);
    LatticeOptions q;
    q.axis = 0;
    q.first = 0;
    q.last = 16384;
    q.threshold = 1;
    const auto result = lattice_deviation(glyph, q);
    if (!result.report) return 3;
    if (result.report->relation != DeviationRelation::above) return 4;

    std::vector<FixedPoint> points(glyph.point_count());
    const std::array<std::int16_t, 1> at{6555};
    glyph.evaluate(at, points);
    return points.empty() ? 5 : 0;
}
```

`FixedGlyph` owns a compiled 26.6 program. Keep it across queries.
Use `font.fixed_glyph(id, scale)` when only grid positions are needed.
This skips exact interpolation of sparse tuple deltas. The grid evaluator
interpolates after scaling, when the displaced slopes are known. If you
already have a `VariableGlyph`, construct `FixedGlyph(glyph, scale)` to
reuse its decoded data. Both paths default to a scale multiplier of one.

Supply one signed post-avar tick per axis in `fvar` order. Each unit
has 16384 ticks. An axis whose default is its minimum has no negative
side. A default at the maximum leaves no positive side. In a lattice
query `fixed` may be empty for defaults, otherwise supply one tick
per axis. The varying coordinate overrides its entry.

`evaluate` writes to a caller-owned buffer of exactly `point_count()`
stored points. Divide each coordinate by `scale()` to get font units.
The scale is 64 times the optional ppem multiplier. Bit zero of
`flags()[i]` identifies an on-curve point. Each entry in `ends()` is
the inclusive last index of a contour. Phantom and implied points are
absent from the buffer. Separate output buffers allow simultaneous
evaluations. Discard a buffer if evaluation throws.

### error bounds

Let n be the span in ticks, k the offset from the first tick, and P(k)
a stored position in scaled integers. For each corresponding control
the numerator of the residual from the endpoint blend is

```text
R(k) = n P(k) - (n - k) P(0) - k P(n)
```

The common denominator is n times the point scale. Doubling the
numerators and denominator also represents implied midpoints exactly.
A first pass finds the largest control norm and an attained lower bound
from the segment endpoints and quadratic midpoints. A second pass is
needed only when those bounds differ. It discards a quadratic if its
control hull, possibly after midpoint subdivision, fits inside the
attained radius. Remaining curves use the same stationary-point and
exact threshold tests as continuous interpolation. The subdivision
depth limits pruning work. It never decides a doubtful comparison.

This covers every tick in an inclusive one-axis slice and the entire
continuous curve parameter at each tick. It makes no assertion about
finer variation coordinates, other slices, hinting or raster coverage.
No continuity across a tuple boundary is required. The algorithm
stores endpoint and scratch buffers proportional to the glyph size.
It never materializes the full list of drawings.

The CLI takes user coordinates. Endpoints and fixed values must map
exactly to ticks. Incompatible requests return status 2. The schemas
are `glyphometry.lattice-deviation/1` and
`glyphometry.lattice-deviation-summary/1`. Vertices count ticks and
cells count adjacent tick pairs. The work budget defaults to 100000000
visits. A stopped search returns no report. Coordinate bit limits count
the unreduced tick and doubled point grids. The fixed program checks
signed 32-bit source coordinates and explicit deltas, including sums
of duplicate references. It bounds transformed coordinates to 2^45
in scaled integers. The search requires magnitudes below 2^30 so
the largest subdivided squared length fits in 128 bits. Exceeding
these arithmetic ranges raises `Unsupported`.

## knot selection

```sh
build/glyphometry plan "$vf" --all --axis wght=100:900 --threshold 1 --json
```

`plan_axis` takes exactly one varying axis. A nonempty span selects
distinct glyph IDs. An empty selection means the full font. The
candidate set is the union of active knots over that selection, the
endpoints and zero when inside the range. Only endpoints are mandatory.

A directed edge i to j is feasible if the straight blend across this
span passes the continuous test on every selected glyph. A glyph with
no internal knot on the span needs no test. Adjacent candidates always
form a feasible edge. For each j, minimize cost[i] + 1 over feasible
predecessors, starting at cost[0] = 0. Skip edges that cannot improve
the current cost. Following predecessors yields a minimum number of
spans among these candidates. The optimum need not hold for arbitrary
new knot positions. The method does not modify the font.

`minimum_intervals` gives the optimal cost for every prefix.
`rejected` records one failing glyph for each tested, infeasible
shortcut. Untested edges are absent. `peak_squared` encloses the
worst squared error on the retained spans. The CLI also gives
`peak` in font units. This concerns outlines only.
An independent advance profile may require other positions.

## limits and output

The reader accepts TrueType with `fvar`, `glyf` and `gvar`, and
OpenType with `fvar` and `CFF2`. For CFF2 `outline`, `outline_at` and the
advances work, exactly. Glyph programs (`glyph`, `fixed_glyph` and the
queries built on them) need `gvar`. It accepts axis maps in `avar` 1.0 and 2.0, the latter with
cross-axis deltas. VARC fonts are unsupported. Glyphs that a [color
table](color.md) draws are rejected except by `outline_at`. It does not
execute hint programs.

The continuous and sampled grids grow as products of knot counts. Defaults limit each query
to 4096 vertices and 262144 stored corner controls. Plans default to
256 distinct candidates and 262144 stored knots. Comparison limits and
stop tokens bound work. A stopped call omits its result. Invalid inputs
and unsupported models raise exceptions. No approximate answer replaces
an exhausted search.

Select a glyph by decimal ID, stored name or Unicode value. Use decimal
or rational arguments. A leading `~` marks rounded display values.
JSON stores rational numbers as strings and
includes the source digest. Instance JSON is a schema 1 outline.
The other schemas are `glyphometry.axes/1`, `glyphometry.fit/1`,
`glyphometry.deviation/1` and `glyphometry.plan/1`.
For `deviation --all --json`, check the exit status and require the final
`glyphometry.deviation-summary/1` line before consuming an inventory.
With `--ci`, deviation returns 1 for a strict violation. Equality
passes. Errors return 2. These reports have no standalone certificate
verifier. See [validation](../VALIDATION.md) for independent checks.

## references

- Rida T. Farouki, [The Bernstein polynomial basis](https://doi.org/10.1016/j.cagd.2012.03.001),
  reviews the Bernstein basis and subdivision used in the lattice bounds.
- The OpenType [component transformation](https://learn.microsoft.com/en-us/typography/opentype/spec/glyf#composite-glyph-description)
  defines the order of the image vectors of the two coordinate axes.
- FreeType [glyph loading](https://freetype.org/freetype2/docs/reference/ft2-glyph_retrieval.html#ft_glyphslotrec),
  [variation deltas](https://github.com/freetype/freetype/blob/VER-2-15-0/src/truetype/ttgxvar.c)
  and [component placement](https://github.com/freetype/freetype/blob/VER-2-15-0/src/truetype/ttgload.c)
  describe the fixed-point operations tested at units-per-em size.
- HarfBuzz [tuple interpolation](https://github.com/harfbuzz/harfbuzz/blob/15.2.0/src/hb-ot-var-gvar-table.hh)
  and [outline drawing](https://harfbuzz.github.io/harfbuzz-hb-draw.html)
  describe the floating-point reference path.
- OpenType [axis records](https://learn.microsoft.com/en-us/typography/opentype/spec/fvar),
  [axis maps](https://learn.microsoft.com/en-us/typography/opentype/spec/avar)
  and [variation regions](https://learn.microsoft.com/en-us/typography/opentype/spec/otvaroverview)
  define the two coordinate systems and scalar products.
- The [tuple format](https://learn.microsoft.com/en-us/typography/opentype/spec/otvarcommonformats),
  [glyph variations](https://learn.microsoft.com/en-us/typography/opentype/spec/gvar)
  and [horizontal metrics](https://learn.microsoft.com/en-us/typography/opentype/spec/hvar)
  specify delta decoding, inferred points and advance selection.
- Belta and Habets, [Controlling a Class of Nonlinear Systems on Rectangles](https://calinbelta.com/wp-content/uploads/2023/12/Controlling_a_Class_of_Nonlinear_Systems_on_Rectangles.pdf),
  give the vertex representation for multi-affine maps.
- Wenda Li, [The Sturm–Tarski Theorem](https://isa-afp.org/browser_info/current/AFP/Sturm_Tarski/outline.pdf),
  gives the sign query used for the exact threshold decision.
- The [Imai and Iri shortcut graph](https://jocg.org/index.php/jocg/article/download/4106/3795#page=8)
  motivates the shortest path step. Here the edge test uses corresponding
  curve points over the whole span for every selected glyph.
