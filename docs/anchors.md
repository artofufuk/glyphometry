# editor anchors

An editor commonly stores a node with an incoming handle and an outgoing
handle. The [C11 bridge](../include/glyphometry/anchors.h) exchanges an
entire closed contour in this form. Each position is absolute in the glyph
frame, x right and y up. Convert relative handles and document coordinates
in the host adapter.

Each anchor starts one segment. Its degree selects a line (1), quadratic
(2) or cubic (3). The last anchor connects to the first. Supply the first
node once. Repeating it appends a separate segment, even for a line of
length zero. Preserving these segments keeps the node indices stable
when one master has coincident nodes.

- For a line, the start's outgoing and end's incoming handles are
  ignored on input. Each reads back at its own node.
- For a quadratic, set both handles to the same control position. An
  unequal pair is rejected.
- For a cubic, set the outgoing handle to the first control and the
  next incoming handle to the second control.

## cubic output

This C11 program prepares a line, a quadratic arch and a closing cubic
for an editor that accepts only cubics.

```c
#include <glyphometry/anchors.h>
#include <stdio.h>

int main(void) {
    const gm_anchor_t source[] = {
        {{0, 0},    {0, 60},   {0, 0},    1},
        {{120, 0},  {120, 0},  {120, 90}, 2},
        {{60, 120}, {120, 90}, {0, 120},  3}
    };
    gm_outline_t *drawing = gm_outline_new(1000);
    gm_anchor_t cubic[3];
    if (!drawing || !gm_outline_append_anchors(drawing, source, 3) ||
        !gm_outline_read_anchors(drawing, 0, GM_ANCHORS_CUBIC | GM_ANCHORS_EXACT, cubic, 3)) {
        fprintf(stderr, "%s\n", gm_last_error());
        gm_outline_free(drawing);
        return 1;
    }
    gm_outline_free(drawing);
    printf("%g %g\n", cubic[1].outgoing.x, cubic[1].outgoing.y);
    printf("%g %g\n", cubic[2].incoming.x, cubic[2].incoming.y);
    return 0;
}
```

The two lines read `120 60` and `100 100`. For a quadratic from P to Q
with handle H, the cubic controls are (P + 2H)/3 and (Q + 2H)/3. A line
uses controls at one third and two thirds of its length. In both cases
degree elevation preserves the point at every parameter before conversion
to binary64. An existing cubic keeps its controls.

## precision and ownership

For each contour, `gm_outline_anchor_count` gives the number of slots to
allocate. Contour indices start at zero. All three functions require a
closed outline. The append call copies its input and adds one contour
on success. The read call writes into caller-owned storage. A failed
append or read leaves its destination unchanged. Inspect `gm_last_error()`
before making another call.

Use flags 0 to retain mixed degrees with binary64 output. Set
`GM_ANCHORS_EXACT` to require every exported coordinate to round trip
exactly. This can fail even for integer source nodes when cubic
conversion introduces thirds. For example, elevating a unit line gives
controls at 1/3 and 2/3, neither representable as a binary64 number.
For a lossless edit, keep the original rational drawing until the host
has accepted all contours.

The anchor array describes the expanded path. It includes on-curve
midpoints implied by TrueType controls. Keep the original stored point
indices, component references, instructions and editor metadata separately.
