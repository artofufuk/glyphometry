# first contact

Use `first_contact` to find the earliest axis coordinate where two moving
outline boundaries come within a specified distance. The threshold is
inclusive. Zero asks for boundary contact. For the smallest distance
anywhere on the axis, use [sweep_clearance](sweep.md).

## example

A unit square stays at the origin. Another starts five units to its
right and moves eight units left. The boundary gap first reaches two
units at 1/4. The first contact occurs at 1/2.

```cpp
#include <glyphometry/sweep_verifier.hpp>
#include <iostream>

glyphometry::Outline square(int x) {
    using glyphometry::Point;
    const Point a{x,0}, b{x+1,0}, c{x+1,1}, d{x,1};
    glyphometry::Outline box;
    box.contours = {{{a,b}, {b,c}, {c,d}, {d,a}}};
    return box;
}

int main() {
    using namespace glyphometry;
    const auto fixed = square(0), start = square(5), end = square(-3);
    const OutlineMotion left{fixed, fixed}, right{start, end};
    for (int radius : {2, 0}) {
        const auto result = first_contact(left, right, radius);
        if (!result.certificate) return 2;
        const auto& proof = *result.certificate;
        if (!verification::verify_contact(left, right, radius, proof).accepted)
            return 3;
        if (const auto t = proof.first_axis())
            std::cout << t->lower << ' ' << t->upper << '\n';
        else if (proof.decision == SweepDecision::clear)
            std::cout << "clear\n";
        else
            return 4;
    }
}
```

Link the program with `glyphometry::glyphometry` and `glyphometry::verifier`.
The input outlines must remain alive while their motions are used. Both
pairs share one design grid, coordinate frame and linear interpolation
axis. Within each pair the control points must already correspond.

## result contract

For each boundary pair let $d(t)$ be its Euclidean distance at the shared
axis value $t$. The query concerns the earliest $t$ in the closed interval
$[0,1]$ for which the minimum of these distances is at most $r$.

- `within` gives an interval from `safe_before` to the witness axis. Every
  earlier time is strictly clear. The witness supplies two evaluated points
  at the same time whose squared distance is at most $r^2$.
- `clear` proves strict separation over the entire interval, including 1.
- `undecided` guarantees separation on $[0,\mathrm{safe\_before})$ only.
  There is no first-axis interval in this case.

`target_met` is true for a proof of separation or a hit within the requested
axis tolerance. The default is 1/65536. A zero tolerance requests an exact
time. The lower endpoint is a bound, and the upper endpoint is attained.
A bound can be useful even when the requested width was missed.

Depth and leaf limits can leave a wider interval. A hard work stop,
cancellation, invalid input or an insufficient root budget returns no
certificate. In particular, an isolated irrational contact may have no
rational witness. A near miss at an unresolved cell is never promoted
to contact. Containment alone does not imply boundary contact.

The C11 entry point `gm_first_contact` uses the same decisions. Check
its return code before reading the output. The `first_axis` field is
valid only with `GM_CONTACT_WITHIN`. Binary64 endpoints are rounded
outwards, so a displayed upper endpoint can be just past the witness.

## calculation

For each pair of Bézier pieces, retain the time variable over its full
domain. For fixed curve parameters the relative position is $p+t v$.
The earliest time satisfying the threshold solves

$$
(v\cdot v)t^2+2(p\cdot v)t+p\cdot p-r^2 \le 0.
$$

The producer keeps rational roots exactly, including tangencies. For an
irrational entry it brackets the first root between positive and
nonpositive values, with up to 128 bisections. It never assumes the
distance is monotone from one master to the next.

Two independent lower bounds exclude earlier times. First, the minimum
projection of the control differences at each endpoint interpolates to
a lower bound for the projection throughout the motion. Candidate
directions include the initial closest vector and normals to the two
chords. Second, the squared distance is a Bernstein polynomial in both
curve parameters. Each coefficient is quadratic in time. Its weighted
average can reach the threshold only after at least one coefficient
does. The search bisects the curve parameters of the earliest remaining
cell and keeps the stronger valid lower bound.

The verifier reconstructs the full partition from the original outlines.
It restricts the controls to the reported prefix and checks the signs of
the projections or the minima of the independently reconstructed
quadratics. Equality is allowed at the right endpoint of an open prefix.
An all-clear certificate requires strict separation there too. The
verifier evaluates the witness separately and checks all four outline
hashes and the caller's expected clearance.

## measured control

In DejaVu Sans 2.35, take the first two contours of U+00D6 as the body.
Translate its left dot 391 units to the right. The movement is synthetic.
At a threshold of 150 design units, the first entry is enclosed by
`[0.03729332305, 0.03729332316]`. The minimum distance of 147 is attained
later. The test checks the early bound with a supporting tangent to the
explicit quadratic of the cap and the late bound with a point on the arc.

```sh
ctest --test-dir build -R first_contact -V
```

For background on continuous tests of polynomial signs, see
[Fast and Exact Continuous Collision Detection with Bernstein Sign Classification](https://pubmed.ncbi.nlm.nih.gov/25568589/).
