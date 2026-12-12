# measuring ink changes

A translation preserves the total area of a glyph. A font editor still
needs to know how much of the old ink is gone and how much moved into a
previously empty region. Let A and B be the nonzero fills on the left and
right. Glyphometry measures the three disjoint parts A \\ B, B \\ A and
A intersect B. Each measurement is an inclusive rational interval.

## use from c++

```cpp
#include <glyphometry/ink_verifier.hpp>
#include <stdexcept>

glyphometry::InkDecision check(const glyphometry::Outline &a,
                               const glyphometry::Outline &b) {
    using namespace glyphometry;
    InkOptions options;
    options.max_area_width = Rational(1, 4096);
    const auto result = compare_ink(a, b, options);
    if (!result.certificate)
        throw std::runtime_error("ink measurement unavailable");

    const auto &proof = *result.certificate;
    const auto verdict = verification::verify_ink(a, b, proof, options.window);
    if (!verdict.accepted)
        throw std::runtime_error(verdict.reason);

    return proof.min_iou(Rational(97, 100));
}
```

Link the core and verifier targets. A core-only application can include
`glyphometry/ink.hpp`, call `compare_ink` and save `encode_ink(proof)`.
A program linked to the verifier alone can check those bytes with
`verification::verify_ink_json(a, b, bytes, expected_window)`.

Use `proof.area(RegionOp::added)`, `proof.area(RegionOp::removed)` or
`proof.area(RegionOp::symmetric_difference)` for changes. The other selectors
are `left`, `right`, `intersection` and `set_union`. Use the interval methods
for decisions. The three stored partition values refer to a boundary in
which unresolved arcs have been replaced with chords.

The inputs must be closed and have the same named coordinate frame. The
right coordinates are multiplied by the exact ratio of left to right
units per em. The origin is unchanged. Set
`options.window = InkWindow{399, 0, 401, 1498}` to measure a rectangle
in left design units. Divide its ink area by the rectangle area to bound
geometric coverage. There is no hinting, gamma correction or pixel rounding.

## overlap and decisions

Write I for the shared area and D for the symmetric difference. The union
has area I + D. Both scores rise with I and fall with D.

```text
intersection over union     I / (I + D)
dice                       2I / (2I + D)
```

The lower endpoint uses the smallest I and largest D. The upper endpoint
uses the largest I and smallest D. Two empty regions have score 1.
`min_iou(t)` passes when the lower endpoint is at least t, fails when the
upper endpoint is below t and returns `undecided` otherwise. The threshold
must be in [0,1]. An unresolved threshold can often be decided by asking
for a narrower area interval.

The C11 entry point `gm_compare_ink` takes an optional window pointer, a
nonnegative area tolerance and a result pointer. Each pair of binary64
endpoints is rounded outwards. A failed query leaves the output untouched.
`target_met` describes the rational measurements before conversion.

## how the enclosure is obtained

1. Elevate quadratics to cubic form. Replace collinear excursions by their
   chords. This changes winding only on a line, which has area zero.
   Group equal or reversed pieces and keep both signed multiplicities.
   A clip rectangle contributes a third winding.
2. For each nonlinear piece, project consecutive control differences
   onto the chord. Nonnegative projections and distinct endpoints give a
   strictly increasing projection on the curve interior. If the inner
   controls lie in one closed half-plane of the chord, the noncollinear
   curve stays strictly on that side. The curve and returning chord then
   enclose a simple region.
3. Test for a separating line between its control hull and every other
   active hull or straight edge. Touching along the boundary is harmless.
   If the open hull is isolated, the chord arrangement has constant winding
   inside it. The true winding changes by one signed multiplicity on the
   enclosed region and is unchanged elsewhere. Transfer its exact area
   from the old winding state to the new one.
4. For the remaining pieces, a homotopy from curve to chord stays in the
   convex hull of the controls. A winding change is confined to that hull.
   For a simple region from step 2 its actual area is already an upper
   bound on the affected set. Otherwise use the hull area. A piece whose
   control box misses the window interior needs no error allowance.
5. Split the largest unresolved pieces at one half and repeat. Stop if
   twice the sum E of unresolved areas fits the requested width, or if
   refinement reaches its depth or piece ceiling. Every Boolean membership
   can change only within the union of those patches. Its area error is
   at most E, even with arbitrarily high winding multiplicities. The single
   input bounds use only their own patches. Matching chains up to global
   reversal have zero changed area even if their absolute areas are uncertain.

For the exact transfer in step 3, translate the cubic's first control to
zero and call the other controls u, v and w. With [u,v] denoting the planar
determinant, integration of (x dy - y dx)/2 gives the signed area

```text
3 ([u,v] + [u,w] + 2 [v,w]) / 20
```

The producer cuts the polygon at endpoint heights and chord intersections.
Inside each open slab the order is fixed and the width is affine. Its
midpoint value times slab height is exact. Coincident crossings are applied
together. All these operations use rational coordinates.

## independent replay

The certificate binds both ordered, unscaled outline snapshots by SHA-256.
It includes the window and the leaf depths of each segment in input order.
Replay checks that each leaf starts at the correct dyadic boundary and
each original segment is covered exactly once. The verifier reconstructs
the local cubic from endpoint positions and derivatives. It checks hull
separation by projecting onto control-pair normals and uses five-point
Boole quadrature for the signed area. This rule is exact for the polynomial
integrand of degree at most four.

The verifier splits individual polygon edges at intersections and integrates
-y dx along the faces. It samples the two adjacent windings with an upward
ray. Its interval tree prunes disjoint horizontal projections. It links
without the producer. Both targets share the outline digest, input limits,
value types and encoding. The replay checks the three disjoint areas, all
error allowances and the chain identity. A threshold is a caller policy
and is never trusted from a document.

Only the canonical JSON emitted by `encode_ink` is accepted. Keep the
terminal newline. Replay reads only the bounded depth stream, regenerates
the entire document and compares the bytes. A digest identifies a snapshot.
It does not authenticate a sender or embed the source font.

## limits

The default width is 1/1024 square left design unit. The default depth
is 24 and the largest accepted depth is 40. The default piece budget is
65,536 across both inputs. There is an absolute ceiling of one million
leaves. The depth and piece ceilings can yield a valid wider result with
`target_met == false`. A zero tolerance requests exact area. It cannot
force every algebraic intersection to have rational area.

`ComparisonLimits` also bounds work and rational size. A hard stop or
cancellation produces no certificate. Producer and verifier count different
operations and either can run out of work. Intersecting many edges can cost
quadratic work or more across repeated subdivisions. Replay accepts up to
4 MiB of canonical JSON. Use `compare_representation` for an exact test of
equivalent parameterizations. A non-dyadic split can leave a small positive
upper bound for a zero difference.

## reading

- [Manson and Schaefer, analytic rasterization of curves with polynomial filters](https://doi.org/10.1111/cgf.12070) derives boundary integration for curved shapes.
- [CGAL arrangements](https://doc.cgal.org/latest/Arrangement_on_surface_2/) discusses algebraic intersection coordinates for rational polynomial curves.
- [FreeType scanline conversion](https://freetype.org/freetype2/docs/reference/ft2-raster.html) describes pixel coverage in a rasterizer.
- [OpenType SVG document lists](https://learn.microsoft.com/en-us/typography/opentype/spec/svg) specify which glyph IDs have an SVG description.
