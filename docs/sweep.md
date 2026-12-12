# continuous clearance

`sweep_clearance` encloses the minimum Euclidean distance between two
moving outline boundaries over an entire linear interpolation. Both
outlines use the same axis value. This matters when shapes move together.
Their swept regions can overlap while the shapes stay apart at every
instance.

The inputs are four closed outlines in the same frame and design grid.
Each start/end pair needs matching contours, segments, degrees and control
order. The left and right drawings can have different structures. The
caller supplies the masters and their correspondence. The operation
does not read variation tables or infer how points should move.

## isolated contact

A stationary unit square has lower left corner (0,0). A second unit
square starts at (0,2) and ends at (3,-1). Its lower left corner is
$(3t,2-3t)$. Before $t=1/3$ it is strictly above the first square.
Afterwards it lies strictly to the right. The only contact occurs at
$(1,1)$. All 17 samples at $t=k/16$ are separated.

```cpp
#include <glyphometry/sweep_verifier.hpp>
#include <iostream>

glyphometry::Outline square(int x, int y) {
    using glyphometry::Point;
    const Point a{x, y}, b{x+1, y}, c{x+1, y+1}, d{x, y+1};
    glyphometry::Outline shape;
    shape.contours = {{{a,b}, {b,c}, {c,d}, {d,a}}};
    return shape;
}

int main() {
    using namespace glyphometry;
    const auto fixed = square(0, 0);
    const auto start = square(0, 2);
    const auto end = square(3, -1);
    const OutlineMotion a{fixed, fixed}, b{start, end};
    const auto result = sweep_clearance(a, b);
    if (!result.certificate) return 2;
    const auto& proof = *result.certificate;
    if (!verification::verify_sweep(a, b, proof).accepted) return 3;
    std::cout << proof.witness.axis << '\n';
    return proof.compare(0) == SweepDecision::within ? 0 : 1;
}
```

Link `glyphometry::glyphometry` and `glyphometry::verifier`. The program
prints `1/3`. Each `OutlineMotion` borrows its two outlines. Keep them
alive for the duration of the calls.

## reading a result

- `distance2` is a rational enclosure in squared design units.
  `distance(bits)` rounds the two square roots outwards to a dyadic
  grid with the requested number of fractional bits.
- `witness` records the shared axis value, both contour and segment
  indices, the two local parameters and the attained points. It proves
  the upper bound. A positive-width result can have its true minimum
  at a different axis value.
- `compare(r)` returns `clear` if the lower bound exceeds $r^2$,
  `within` if the upper bound is at most $r^2$, or `undecided` otherwise.
  A zero lower bound alone cannot establish contact.
- `target_met` compares the gap between the two square roots with
  `SweepOptions::tolerance` in design units using rational inequalities.
  The default tolerance is 1/1024. Zero requests an exact result.
- A depth or leaf cap can leave a wider verified enclosure.
  Insufficient space for the initial segment pairs, hard work stops
  and cancellation produce no certificate. Check `status` in that case.

A nested contour can have positive boundary clearance while the filled
regions overlap. This calculation covers one synchronized interpolation
interval and gives a global minimum. It does not enumerate times of
impact or promise a unique minimizer. Use [first contact](contact.md) for
the earliest crossing of a distance threshold. For piecewise linear motion,
split the axis at every breakpoint of either trajectory.

The C11 entry point `gm_sweep_clearance` exposes outward binary64
bounds for the distance, its square and the witness axis. It leaves
the output unchanged on failure. Use the C++ API for proof replay.

## two lower bounds

For a pair of Bézier segments with degrees $m,n$ define the difference
net on the unit cube using endpoint controls $A_{ki}, B_{kj}$.

$$
D(u,v,t)=\sum_{i,j,k} B_i^m(u) B_j^n(v) B_k^1(t)(A_{ki}-B_{kj}).
$$

Here $k$ takes the values 0 and 1. Pairing controls at the same
endpoint keeps the two motions synchronized. All weights are
nonnegative and sum to one. Let $w$ be the projection of the origin
onto the planar convex hull of the control differences. Every control
difference $z$ satisfies $w\cdot z \ge w\cdot w$. The same inequality
therefore holds for $D$. Cauchy-Schwarz gives a lower bound of
$\lVert w\rVert^2$ on the squared distance. A nonzero projection needs
at most two hull vertices to describe it.

The hull can underestimate the norm by combining control differences
whose parameters cannot occur together. On promising cells the search
also expands the squared norm in the two curve parameters.

$$
\lVert D\rVert^2=\sum_{r,s} B_r^{2m}(u) B_s^{2n}(v) Q_{rs}(t).
$$

Each $Q_{rs}$ is quadratic. Compute its minimum on the closed axis
interval from the endpoint values and any interior minimum. The least
of these values is another lower bound. The search keeps the stronger
bound. The verifier recomputes these coefficients from the two squared
position norms and their cross term. It reconstructs the quadratic in
time from evaluations at 0, 1/2 and 1.

For an upper bound, fix candidate curve parameters and project onto the
relative line segment in time. This finds the best axis value for those
parameters exactly. Always evaluate both original paths at a common time.

## subdivision and replay

The priority queue refines a cell with the smallest lower bound. The
largest derivative bound selects a curve parameter or the axis to bisect.
The root count is the product of the two segment counts. Each split adds
one leaf. The certificate stores a preorder tree per root. A verifier
reconstructs the dyadic restrictions using binomial coefficients, checks
every leaf, rejects missing or trailing nodes and evaluates the witness
independently on the original masters. The four outline hashes bind the
proof to the supplied inputs.

```sh
ctest --test-dir build -R continuous_clearance -V
```

The real-font control takes the left dot of DejaVu Sans 2.35 U+00D6
and moves it horizontally by 391 design units over a fixed body. This
synthetic motion reaches an exact minimum of 147 at the midpoint.
That is one attaining axis value. The font supplies the source outlines.

## background

- Chen et al., [Computing the minimum distance between two Bézier curves](https://www-sop.inria.fr/members/Gang.Xu/English/paper/JCAM09_miniBezier.pdf),
  Journal of Computational and Applied Mathematics 229, 2009.
- [Bernstein polynomial-based transcription method for solving optimal trajectory generation problems](https://arxiv.org/abs/2010.09992).
  Background on bounding quantities along continuous trajectories.
