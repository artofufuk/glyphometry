Contour motion and horizontal weight

When several contours have the same directed shape, two source files can admit
more than one explanation of where the contours went. The weight certificate
answers a specific question. For a nonnegative number lambda, which whole-glyph
bijections minimize lambda times the sum of squared horizontal displacements
plus the sum of squared vertical displacements? The contours have equal weight.
The units of the cost are squared font units. Lambda is dimensionless.

Input and scope

Use the original common coordinate frame and units per em. Every contour must
be a closed continuous cycle of line, quadratic or cubic segments. An edge is
eligible when a cyclic choice of the first segment and a single translation
makes every directed control record equal. The one-to-one assignment covers
all contours, including repeated records. Reversing a direction, splitting a
segment, or changing the stored control geometry can make the model inapplicable.
Filled-region equality and original component identity have separate evidence.

The weight study admits up to six contours per side, 64 segments per contour
and 256 segments across the pair. Coordinates lie on the 1/65536 font-unit grid
with magnitude at most 2^40. These limits cap permutation enumeration at 720.
The unweighted solver has wider limits and uses an assignment algorithm.
An optional weight request outside the numerical or size limits leaves an
accepted ordinary certificate available in its output directory.

How the certificate works

For each admissible whole-glyph permutation p, define H(p) and V(p) as the
exact sums of squared horizontal and vertical movement. Its cost is the
straight line H(p) lambda + V(p). Permutations with equal coefficients share
a line. The producer constructs the lower envelope in order of decreasing
slope, retaining a line whose two crossing points coincide. It intersects
the result with the nonnegative axis. The certificate lists each active line,
its closed interval and every permutation with those coefficients. A null
right endpoint means positive infinity. At an endpoint use all rows whose
intervals contain it. When the endpoints agree the row still matters.

The verifier reconstructs eligible pairs and integer grid displacements from
the bound raw outlines. It enumerates admissible permutations independently
and intersects the pairwise cost inequalities for every candidate line. It
checks the full list of attained lines, closed endpoints, assignments and
admissible permutation count. Omitting a line that exists only at one
breakpoint is a verification failure. No floating-point sampling is used.

DejaVu Sans initial U+06BD

From release 2.35 GID 6199 to release 2.36 GID 6211, six permutations
preserve the four directed contours. The following are the three cost lines
that win for at least one nonnegative weight.

| H | V | Closed weight range | Assignments on this line |
| ---: | ---: | --- | ---: |
| 0 | 4980000 | 4 to infinity | 1 |
| 31250 | 4855000 | 0 to 4 | 2 |
| 93750 | 4855000 | 0 only | 2 |

With lambda zero, four assignments win. Strictly between zero and four, two
win. At four, three win. Above four, the index-preserving vertical assignment
wins alone. In the two isotropic minima, two dots each have a horizontal
displacement of magnitude 125 and both descend 1350 font units. The remaining
dot descends 1100 units. The body stays fixed. The vertical-only explanation
descends 1600, 1100 and 1100 units. Its squared vertical energy exceeds the
other two by 125000, and their squared horizontal energy is 31250. Their
ratio gives the exact breakpoint 4.

Related work and meaning of the contribution

Contour matching is used in type design. FontTools documents automatic
contour-order checks between masters. FontForge documents comparisons of
points, references and sampled contours with user-defined tolerances.
Diffenator2 documents visual and font-tree comparisons. Parametric assignment
has an established operations research literature. These sources motivate
the narrow question tested here. This release provides exact eligible
directed-record translations, all optimal alternatives, and independently
replayable changes of the optimum with horizontal weight on pinned font
revisions. The measurements do not rank other tools or establish priority.

[FontTools interpolatable](https://fonttools.readthedocs.io/en/latest/varLib/interpolatable.html)
[FontForge CompareGlyphs](https://fontforge.org/docs/scripting/scripting-alpha.html#CompareGlyphs)
[Diffenator2](https://github.com/googlefonts/diffenator2)
[A. Volgenant, A Note on Parametric Analysis in Linear Assignment](https://doi.org/10.1287/opre.1070.0470)
