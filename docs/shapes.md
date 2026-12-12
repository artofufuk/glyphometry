# affine shape search

A font editor can move a drawing, split a path, reorder contours or
reflect a symbol. A point-by-point diff can then report changes across
the entire drawing. A shape match gives a coordinate map and a proof
that accounts for every original curve.

## search a font

```sh
old=fixtures/historical/DejaVuSans-2.35.ttf
new=fixtures/historical/DejaVuSans-2.36.ttf

build/glyphometry find "$old" U+0041
build/glyphometry find "$old" U+20BA "$new" --json
build/glyphometry shapes "$old" --json > families.json
```

The first query includes A itself. The second locates the lira sign
after a change in both its glyph id and its position. It finds gid 2960
from gid 2959 with the map `(x, y - 5)`. The last command indexes the
whole font. Each repeated family uses its lowest glyph id as the source
and lists the remaining glyphs as members.

Selectors accept a Unicode scalar such as `U+2200`, a decimal glyph id
or a stored glyph name. A label gives one Unicode mapping, or the glyph
id when there is no single-scalar label. Use the font hash and glyph id
to identify a record unambiguously.

## check the actual curves

```sh
build/glyphometry match "$old" U+27A1 "$old" U+2B06 --proof arrow --json
build/glyphometry-verify arrow/inputs.json arrow/proof.json
```

Two maps take the right arrow to the up arrow. One is a quarter-turn,
`(1500 - y, x - 117)`. The other is a glide reflection, `(y + 216, x - 117)`.
The JSON contains both. The optional directory must be new and receives
the first proof. Independent replay checks that map against the two stored
outlines. A successful replay establishes existence. To check the font
selection and enumerate all maps again, rerun the command with the fonts.

In the JSON, each row holds the x coefficient, y coefficient and offset,
as rational strings. Multiply the two rows by the column vector
`(x, y, 1)`. Both glyphs are expressed in the first font's design units.
The `reversed` flag concerns traversal of the paths. It is independent
of the sign of the matrix determinant. The optional `changed_area`
interval measures the unaligned symmetric difference in square design
units. It is null if no independent ink measurement was verified.

Exit codes are 0 for success, 1 for a completed search without a match,
2 for an error and 3 for an incomplete result. The inventory counts
empty and collinear outlines separately. Inspect `complete` before
using a negative result.

## use it from c++

```cpp
#include <glyphometry/shape_verifier.hpp>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    glyphometry::Font font(argv[1]);
    const auto a = font.outline(font.mappings().at({0x41}));
    const auto b = font.outline(font.mappings().at({0x2200}));
    const auto result = glyphometry::match_shapes(a, b);
    if (result.status != glyphometry::ShapeStatus::complete) return 3;
    for (const auto& map : result.matches) {
        if (!glyphometry::verification::verify_shape(a, b, map).accepted) return 2;
        const auto& m = map.transform;
        std::cout << m.xx << ' ' << m.yx << ' ' << m.dx << '\n'
                  << m.xy << ' ' << m.yy << ' ' << m.dy << '\n';
    }
    return result.matches.empty() ? 1 : 0;
}
```

Link the example to `glyphometry::glyphometry` and `glyphometry::verifier`.
For repeated queries, build `index_shapes(font)` once and look up each
`shape_key(outline)` in its buckets. Always confirm a candidate with
`match_shapes`. The key format here is `glyphometry-shape-v1`.
The index records excluded glyphs with individual reasons. Work limits
apply per glyph. Cancellation returns no partial index. A comparison
that exhausts its budget returns no partial list of transformations.

The C11 functions `gm_outline_shape_key` and `gm_match_shapes` return 1 on
success. A successful match call returns the full count and outward
bounds for the first matrix when the count is positive. A zero count
means the shapes are distinct. On failure the destination is unchanged.

## which changes preserve the key?

A shape consists of closed, piecewise polynomial paths of degree at
most three. The following operations preserve the canonical paths.

- Apply one invertible affine map to every contour.
- Permute contours or move their cyclic starts.
- Reverse the traversal of all contours together.
- Elevate the degree exactly, or split and rejoin a polynomial at
  rational parameter values.

The test preserves contour multiplicity and the relative orientation of
holes. Consecutive constant spans at a point reduce to one constant span.
Arbitrary nonlinear reparameterizations and rounded control points can
change a key. Equal nonzero fills can also have different paths. Use an
ink comparison for questions about covered area.

A shape requires at least three noncollinear control points. All triangles
with three straight edges are affine copies of each other, as are all
nondegenerate parallelograms. The resulting groups say nothing about
Unicode equivalence, legibility, metrics or who drew a glyph.

## how the index works

First reduce exact degree elevations and extend adjacent polynomial arcs.
At a joint of two segments $A$ and $B$, test the polynomial identity

$$
A(1+s) = B(r s), \qquad r > 0.
$$

The first nonzero Taylor coefficient determines the candidate $r$.
For a stationary joint this can require an exact square or cube root of
a rational number. Check both coordinates at every order, then extend
$A$ to $1 + 1/r$. This also works when the knot lies across the cyclic
start. A common tangent by itself is insufficient.

Let $c$ be the mean of the distinct control points of the resulting
maximal arcs. For their offsets $v_i$ define

$$
S = \sum_i v_i v_i^{\mathsf T}, \qquad
h(p,q) = p^{\mathsf T}\operatorname{adj}(S)q.
$$

Under $x \mapsto Mx+b$, the offsets become $Mv_i$ and the scatter matrix
becomes $MSM^{\mathsf T}$. Consequently the new product of $Mp$ and $Mq$
is $\det(M)^2 h(p,q)$. Twice the unsigned triangle area scales by
$|\det(M)|$. Both scale factors are positive.

Choose every offset $p$ maximizing $h(p,p)$. For each one, retain every
$q$ that maximizes the ordered pair
$(|\det[p,q]|, h(p,q))$ lexicographically. For a fixed signed determinant
and product the two linear equations determine $q$ uniquely. This leaves
at most two partners per anchor. Ties matter for symmetric shapes.

Express the paths in each frame with origin $c$ and columns $p,q$.
Rotate each contour to its least cyclic sequence and sort the contours.
Take the least sequence over the two global traversal directions and
every candidate frame. Hash that sequence with SHA-256 for indexing.

Every admissible map carries minimizing frames to minimizing frames.
Fix one left frame $F$ and compose each minimizing right frame $G$ with
$F^{-1}$, then convert the result to the left design grid. These are all
possible maps. The comparison uses the complete normalized sequences.
For every returned map it also builds a partition of the original
segments into matching polynomial restrictions. The verifier checks
the restrictions and coverage without using the frame search or the key.

## reproduce the study

```sh
cmake --build build --target check_shapes
cmake --build build --target shape_study
```

The first command checks the entire inventory against the included
DejaVu Sans 2.35. The second produces a zip with the catalog, the family
of A, four replayable outline proofs, an ink certificate and a script
to compare the reports against the font again.

```text
glyphs                       6241
empty                          63
two-dimensional outlines     6178
distinct keys                4748
repeated families             745
glyphs in those families     2175
representative/member pairs  1430
verified maps                3109
unresolved                      0
```

## background

- Grimson, Huttenlocher and Jacobs, [Affine matching with bounded sensor error](https://dspace.mit.edu/entities/publication/7796e27b-6c12-42e5-ac85-6afe818b362e),
  MIT AIM-1250, 1991. Background on geometric hashing and alignment.
- Laurent Busé, [Computer-aided geometric design](https://www-sop.inria.fr/members/Laurent.Buse/GM/CAGD-Course-2026.pdf#page=11),
  slides 10 to 16 on parameter changes, subdivision and degree elevation.
