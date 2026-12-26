# glyphometry

Glyphometry is a C++20 font geometry library and a local Model Context
Protocol (MCP) server for type design. Measure Bézier outlines, compare
glyphs across releases, check kerning in variable fonts and export
editable UFO 3 sources or static TrueType fonts. The C11 interface and
command line tools use the same geometry engine. A separate verifier
replays geometric certificates.

To drive it from another program start with the [task guide](docs/mcp-guide.md),
[stdio configuration](examples/mcp/stdio.json) and
[machine-readable tool catalogue](docs/mcp-tools.json).

- [Read fonts](docs/font-access.md) including WOFF and WOFF 2.0 and select faces in TTC and OTC collections.
  The reader supports static and variable TrueType, CFF and CFF2.
- [Shape text](docs/shaping.md) of any script with the font's GSUB, GPOS and GDEF tables, checked against
  HarfBuzz.
- [Read colors](docs/color.md): palettes, layers, gradients, pictures and SVG documents of glyphs.
- [Make a font smaller](docs/subset.md) by keeping the characters that a page or document uses.
- [Build a font](#build-a-font) from drawings or [edit a design and export UFO](docs/studio.md)
  through the local studio.
- [Check an export](docs/studio.md#verify-an-export) against the reviewed revision and file digests.
- [Sign an ownership claim](docs/ownership.md) or share a fixed PNG preview.
- [Require two independent keys](docs/approval.md) and withdraw a particular copy.
- [Sign optical sizes](docs/tyq.md) and [encrypt a font for one recipient](docs/tts.md).

## build

Requires CMake 3.20 or later, a C++20 compiler and Boost headers 1.75 or later.
The optional signing and encryption components use OpenSSL.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/install"
```

## use with cmake

```cmake
find_package(glyphometry 0.37 CONFIG REQUIRED COMPONENTS core)
target_link_libraries(my_program PRIVATE glyphometry::glyphometry)
```

Request the `verifier` component and link `glyphometry::verifier` for
independent replay. Set `GLYPHOMETRY_BUILD_SHARED_C_API=ON` to build the
shared C11 library.

## edit through the local server

The [studio](docs/studio.md) exposes 23 MCP tools and three review prompts.
A client can inspect stems and counters, stage node edits, attach marks,
fit pair spacing, remap characters and compare proofs before committing.
Review the source changes and preflight the intended output format.
`export_checked` verifies the project, revision and file digests before
returning the font or source. Use `--require-preflight` to disable
direct exports. This leaves 20 tools for editing and checked delivery.

~~~sh
build/glyphometry-mcp --describe
build/glyphometry-mcp --request examples/typeface/studio.json --out trial
build/glyphometry-mcp --require-preflight --project trial/project.json
~~~

The first command prints the default workflows and schemas as JSON.
The last starts the checked studio. Discover its active tools with
`tools/list` or run `--require-preflight --describe` separately.
For in-process calls, enable
both the CLI and shared C API and link the [C11 client](examples/studio-client)
with `glyphometry::studio`.

## publish a signed font

For controlled releases use [two-key approval](docs/approval.md).
One key signs the owner and font. A second key approves the exact
copies that may be accepted. Check a recipient's ticket against the
current approval list with a compact Merkle proof. An approved preview
checks the local approval store on each call. Withdrawals take effect
when the verifier receives the new signed checkpoint.
Use [guarded verification](docs/approval.md#guard-against-a-restored-backup)
to require an expiry and reject a restored history that lacks a
separately pinned checkpoint.

[GMOW](docs/ownership.md) binds a public owner name and a fresh copy ID
to one exact font under a trusted publisher key. Embed the record in a
TTF or OTF, keep it separately, or use `glyphometry-tts seal-copy` to
issue an encrypted copy for a recipient. For a review without delivering
the font, [send a fixed PNG](docs/ownership.md#fixed-preview).

Use the publisher's independently confirmed address. A signature
authenticates their claim. It cannot settle disputed ownership or
prevent redistribution of an opened file.

[TYQ](docs/tyq.md) stores a compiled font and a bounded optical spacing
program in one signed `.tyq` file. Verify the publisher address and
release history offline. Render a static TrueType instance at any
supported size or check one against its signed source. The runtime
checks the minimum horizontal clearance across the full size interval.

Enable `GLYPHOMETRY_BUILD_TYQ` with OpenSSL 3 or later. A server started
with a verified publication also exposes `list_tyq` and `render_tyq`.
Signing stays in the local publishing tool or a native host callback.

## encrypt a font for one recipient

[TTS v1](docs/tts.md) encrypts a standalone TTF, OTF or signed TYQ
for a recipient's X25519 key. Every delivery gets a fresh HPKE context
and an Ed25519 signature. The receipt identifies the exact font bytes
and one encrypted file. Supply the trusted publisher address separately.

~~~sh
cmake -S . -B build -DGLYPHOMETRY_BUILD_TYQ=ON -DGLYPHOMETRY_BUILD_TTS=ON
cmake --build build --target glyphometry_tyq_cli glyphometry_tts_cli --parallel 2
build/glyphometry-tts --help
~~~

Requires OpenSSL 3.2 or later with HPKE. Follow the [delivery example](docs/tts.md#send-and-open)
to create keys outside the checkout. Only the recipient needs to unlock
a key to open the file. Once opened, the original font can be copied.

## build a font

Compile original drawings into a static TrueType font from [C++20](include/glyphometry/typeface.hpp),
[C11](include/glyphometry/typeface.h) or a [local MCP client](docs/mcp.md).
The compiler reopens the bytes and bounds both curve displacement and
the area where the nonzero fill changes.

```sh
build/glyphometry-mcp --request examples/typeface/design.json --out kesit
build/glyphometry-mcp --font kesit=kesit/font.ttf --request examples/typeface/measure.json --out measures
```

The [drawing example](examples/typeface/drawing.json) accepts absolute
anchors and handles in page coordinates. Each output directory must be new.

## editor plugins

An editor can [load C11 modules](docs/native-plugins.md) and preview changes
to every master of a glyph as a single edit. Commit the proposal only
while its source revision is current. The [sample host and modules](examples/native-plugins)
remove a subdivision point, plan TrueType points and inspect interpolation
between masters. Plugins use a function table supplied by the host.

Before removing a node in a variable TrueType glyph, [check the full
axis range](docs/variation-join.md). If a single Bézier segment cannot
replace the pair at one common split, the check returns the location
or pair of locations that rules it out.

Use [anchor arrays](docs/anchors.md) to exchange paths with a drawing
application. [Restore a Bézier segment](docs/unsubdivide.md) when a node
can be removed exactly across all masters, or [export stored grid points](docs/grid.md)
with an explicit error limit.

## example

```cpp
#include <glyphometry/font.hpp>
#include <glyphometry/shape.hpp>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const glyphometry::Font font(argv[1]);
    const auto a = font.outline(font.mappings().at({0x41}));
    const auto b = font.outline(font.mappings().at({0x2200}));
    const auto result = glyphometry::match_shapes(a, b);
    if (result.status != glyphometry::ShapeStatus::complete) return 3;
    return result.matches.empty() ? 1 : 0;
}
```

With `fixtures/historical/DejaVuSans-2.35.ttf`, this returns 0. The one
exact map from A to ∀ is `(x, 1493 - y)`. Each match includes a matrix
and a partition of both input paths into corresponding Bézier pieces.

## outline conversion

For matched cubic masters, choose a [shared quadratic partition](docs/quadratic-plan.md)
by error tolerance or segment budget. Then [round to the TrueType grid](docs/truetype-plan.md)
and minimize the number of stored points while checking the entire curve
against each original. The [C++ example](examples/outline-conversion) counts
the points needed by each font.

## variable fonts

[Size an atlas](docs/atlas.md) for a weight slider. Each glyph starts with
a slot enclosing its endpoint drawings. This query finds the widest
shared interval at two units of padding and the minimum padding for a
span of 320 weight units.

```sh
vf=fixtures/raleway/source/Raleway.ttf
build/glyphometry atlas "$vf" 1043 U+0041 --axis wght=100:900 --padding 2 --span 320
```

The minimum is 201/16 font units on each side. The [command](docs/atlas-cli.md)
also reports the limiting glyph and edge for the full range.

Use [FixedFont](docs/fixed-font.md) to draw one glyph at a chosen
weight or compile it for a sweep. Given a run of normalized ticks,
`preimage` returns the full range of user coordinates that reaches it.

For one location, [measure a batch](docs/fixed-font.md#measuring-a-batch)
of glyphs and [fit a positioned run](docs/placement.md) inside a viewport.
For a slider, `fit_slots` finds the minimum shared padding when only a
limited number of atlas origins can move.

Use the bundled Raleway font to find all weights where the unpositioned
advances of A, V and A add up to 2028 through 2030 font units.

```sh
vf=fixtures/raleway/source/Raleway.ttf
build/glyphometry fit "$vf" U+0041 U+0056 U+0041 --axis wght=100:900 --target 2028:2030
```

There are two weight ranges. The advance reaches a maximum at 500.
The [C++ example](docs/variable.md) also checks how far an interpolated
outline can move if the intermediate drawing is omitted. To examine
rounding at individual variation knots, use
[`sampled_deviation`](docs/variable.md#sampled-outlines).

To check [every encoded position on one axis](docs/variable.md#every-encoded-position-on-one-axis),
run the following query. Glyph 662 crosses one font unit of error at
weight tick 6555, one step past the intermediate knot.

```sh
build/glyphometry deviation "$vf" 662 --axis wght=100:900 --lattice --threshold 1
```

To size a glyph atlas, check whether the two endpoint drawings leave
enough space for every intermediate weight. In Raleway, glyph 1043
crosses the bottom edge for just 13 of 16385 positions.

```sh
build/glyphometry clip "$vf" 1043 --axis wght=100:900 --endpoints
```

Use `--all` in place of the glyph ID to check the entire font. Supply
`--box XMIN YMIN XMAX YMAX` in place of `--endpoints` to check a fixed slot.

## reference

- [Font collections, Unicode lookup and web font import](docs/font-access.md)
- [Tight grid bounds and clipping across weights](docs/grid-bounds.md)
- [C++ geometry and C11 interface](docs/library.md)
- [Variable outlines, width fitting and interpolation error](docs/variable.md)
- [Directional extrema and projected widths](docs/support.md)
- [Tangent continuity and new corners across two design axes](docs/joins.md)
- [Signed area and orientation across two design axes](docs/area.md)
- [Minimum clearance](docs/sweep.md) and [first contact along an interpolation axis](docs/contact.md)
- [Affine equivalence and outline indexing](docs/shapes.md)
- [Area, overlap and ink changes](docs/ink.md)
- [Font comparisons and mark placement](docs/examples.md)
- [Supported geometry and limits](docs/geometry.md)
- [Experiments](docs/experiments.md) and [validation](VALIDATION.md)
- [Contributing](CONTRIBUTING.md) and [security reporting](SECURITY.md)
- [Changes](docs/changes.md) and [MIT license](LICENSE)
