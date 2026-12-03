# Exact representation certificates

The public entry point is `compare_representation` in
`<glyphometry/representation.hpp>`. Inputs are closed, continuous contours of
two to four exact rational controls per segment. Both drawings use the same
coordinate frame and positive UPM. The caller owns the inputs and keeps them
immutable throughout the synchronous operation. Each call owns its working
storage. Concurrent calls can read the same outlines.

## Proposition and certificate

For every contour on the left the producer gives one contour on the right.
Every segment on both sides participates. Each record gives two original
segment indices and two rational parameter intervals. Left intervals advance.
Right intervals all advance or all retreat according to one global flag.
The records traverse each cyclic contour exactly once. Their interiors are
disjoint in the parameter domain and adjacent intervals share endpoints.

For a paired interval `[a,b]` and `[c,d]`, the equality is

    L(a + (b-a)t) = R(c + (d-c)t)    for 0 <= t <= 1.

Both sides are vector polynomials of degree at most three. This relation
preserves the directed traversal on each open piece, up to the global sign.
Winding off the traces is consequently identical or negated everywhere.
The closures of the nonzero filled interiors agree, including when holes,
self-intersections or coincident curves are present. Constant segments are
explicitly covered. Reversing just one contour may change winding inside a
nested contour. The certificate therefore cannot encode independent reversals.

## Finding the intervals

A contour pair needs at least one common original knot in the current search.
The producer indexes right segment starts (ends in the reversed traversal).
For a shared knot it tries to walk both contours. It trims a partly consumed
segment by de Casteljau, then converts the remaining Bernstein coefficients to
power coefficients using forward differences and binomial factors. The local
parameter is rescaled to run from zero to one on each remaining segment.

If P and Q start together and agree after an increasing affine time change,
P(t) = Q(s t) for some positive s. For the first nonzero order k in 1, 2, 3,
a nonzero coordinate gives s^k = P[k]/Q[k]. An integer perfect-power check
on the reduced numerator and denominator recovers a rational candidate. The
producer then checks *both* coordinates at *all* orders. Two constant maps at
the same point can advance together. A polynomial with nonconstant speed
along a straight line cannot pass the degree-reduction test unless it has the
required affine relation. This handles stationary starts and rejects casual
reductions of collinear retracing curves.

Each successful step consumes the rest of at least one segment, recording the
exact interval on the other side. Degree elevation and exact degree reduction
compare as identical polynomials. Subdivision and inverse merging need no
stored history of the edit. The same procedure can match partitions whose
interior cuts do not occur at the same parameters. Cyclic starts, permutation
of contours and a single global reversal are included. Ambiguous contour
assignments are attempted in input order without exponential backtracking.
Lack of a shared original knot, unmatched inserted constant segments,
alternative winding-equivalent contour groupings, non-affine reparameterizations
and generic Boolean edits can remain unresolved.

## Comparison and resource limits

`compare_region` also runs the legacy fill methods. It records the proposition,
decision, proof kind, input status, stop reason and verification status, with
the old winding/translation details when available. For explicit transformation
evidence alone, `compare_representation` avoids the fill search entirely.
`compare` retains the legacy string labels and invalid-input exception. Its
new method `exact_bezier_representation` identifies a recovered match. Exact
identical inputs pass before the expensive-search segment gate. Bounds on
accepted input still apply. Unresolved curve searches record whether a grid
was searched or exceeded the 100-cell limit, whether the candidate cap was hit,
and whether any membership evaluations were ambiguous.

ComparisonLimits bounds contours and segments per outline, the expensive
fill-search segment count, rational operand sizes, charged work and the total
number of certificate pieces. A piece holds two indices and four rational
endpoints. Together the piece limit and rational bit limit bound certificate
storage. The verifier separately bounds the serialized byte count. Counted
work includes visits during input validation, contour indexing and alignment,
checked representation arithmetic, polygon intersection/slab traversal and
winding subdivision. Each underlying container comparison, multiprecision
limb operation and sort comparison is internal to one of these bounded stages.
The counter is a deterministic work unit, never a wall-clock deadline.
A stop token is checked at work boundaries. The producer returns incomplete
on cancellation or exhausted resources.

For representation arithmetic every newly constructed rational in polynomial
conversion, scale composition and endpoint updates is checked against the
intermediate bit budget. Multiprecision can use temporary products up to a
small constant multiple of the permitted operand length during reduction.
The fill search admits work conservatively using 128B + 1024 bits, where B
is the largest numerator/denominator bit length of the input controls and
admitted witness coordinates. For two values with component lengths u and v,
a product or quotient needs at most u+v bits, an addition at most u+v+1.
Thus line directions need at most 2B+1, their cross products 8B+5,
intersection parameters 16B+10, event heights 19B+13 and between-event
heights 38B+28. Projecting to an edge and taking a between-edge midpoint
stays under 90B+80. For depth-24 cubic bisection, each subcurve control is an
original-control barycentric combination with a common dyadic denominator
at most 2^72. Multiplication by the four original coordinate denominators
bounds a reduced control's bit length by 5B+74. Translation bisection uses
at most a 64-bit integer offset. Forming orientation determinants or box
seeds from these controls and translated queries remains inside the stated
allowance. Charge limits and rational-size limits are independent.

The producer always sets verification to `not_run`. The separately linked
verifier binds evidence to input identity and checks its complete coverage and
polynomial identities. A legacy primitive-chain or polygon-slab equality may
succeed without a representation certificate. The callers can see its actual
proof kind. No exact equality follows from exhausting the point search.

## Exercised cases

The historic midpoint fixture in geometry_test calls the public compatibility
API. representation_test includes exact cuts at 1/2, 1/3, 5/7 and 14/31,
degree elevation in both comparison directions, cross-cut rotated/reversed
partitions, stationary quadratic and cubic starts, constant maps, empty
outlines, nested opposite windings, retracing collinear controls and a
1/65537 perturbation. Valid transformed pairs are also replayed from serialized
evidence when the independent verifier is enabled. Resource and malformed-input
cases check the typed stop reasons.
