# removing a subdivision point

A path editor can split a Bézier segment to add a node. To undo that
operation after other edits, select the node and ask whether the two
pieces still come from one polynomial curve. For a variable design the
split must occur at the same parameter in every master. Removing the
node independently can change the intermediate drawings even when each
individual master looks unchanged.

## example

The two cubic pieces meet at (9, 12). The closing line stays in place.
The call recovers the original four controls and the split parameter
1/3. A second master translates the entire contour upward by five units.

```cpp
#include <glyphometry/unsubdivide.hpp>
#include <array>
#include <iostream>

int main() {
    using namespace glyphometry;
    Outline a;
    a.contours = {{{{0, 0}, {3, 6}, {6, 10}, {9, 12}},
                   {{9, 12}, {15, 16}, {21, 12}, {27, 0}},
                   {{27, 0}, {0, 0}}}};
    auto b = a;
    for (auto &piece : b.contours[0])
        for (auto &point : piece)
            point.y += 5;
    const std::array masters{a, b};
    const auto edit = unsubdivide(masters, 0, 1);
    if (edit.stop_reason != StopReason::none)
        return 1;
    if (!edit.parameter)
        return 2;
    const Segment expected{{0, 0}, {9, 18}, {18, 18}, {27, 0}};
    std::cout << *edit.parameter << '\n';
    return edit.masters[0].contours[0][0] == expected ? 0 : 3;
}
```

## applying the edit

Supply matched, closed outlines in one coordinate frame with identical
units per em, contour order, segment order and degrees at corresponding
indices. For unmatched inputs see [master matching](library.md).
`contour` and `seam` are zero based. The selected point starts segment
`seam`. Its predecessor and this segment become one segment of the
larger stored degree. A join across the start of a contour uses
`seam = 0`. The merged segment then ends the contour and the old
second node becomes the start. Point indices can change. Update
external references such as component anchors and hinting instructions
before writing a font.

A successful edit returns one new outline per master. Inputs stay
unchanged. An empty result with `StopReason::none` means the requested
common rational split is impossible. An invalid index or a contour
with fewer than two segments gives `StopReason::invalid_outline`.
The comparison limits apply to every input, and
`max_certificate_pieces` bounds the total number of output segments
across masters. Any stop discards the entire edit.

## recovering the cut

Write A and B for the pieces on either side of the selected point.
If the parent is P and its split parameter is t, then

```text
A(u) = P(t u)
B(v) = P(t + (1 - t) v)
A(1 + s) = B(r s)      where r = t / (1 - t).
```

Compare the Taylor coefficients of both sides at s = 0. The first
nonzero coefficient of order k gives rᵏ from any nonzero coordinate.
For lines, quadratics and cubics, k is at most three. Taking exact
integer roots of the numerator and denominator of this positive ratio
also handles stationary joins. A nonrational root fails the rational
cut requirement. Check every coefficient in both coordinates, recover
t = r/(1 + r) and extend A to 1/t by de Casteljau extrapolation.
Two constant pieces meeting at the same point permit any cut. An
entirely constant set of selected pairs uses 1/2.

All nonconstant pairs must agree on t. Split every recovered parent at
that common value and verify the controls exactly, elevating the lower
degree where needed. Both degree elevation and subdivision at fixed t
are linear in the controls. The equations therefore persist in any
affine blend of the input masters, including extrapolation. This
guarantee concerns the rational outlines before any further coordinate
rounding, hinting or point-dependent variation processing.
