# font production and measurement

A host can send original drawings to `glyphometry-mcp` and receive a
static TrueType font, a machine-readable report and a Markdown report.
The same compiler runs in process through the [C++20](../include/glyphometry/typeface.hpp)
and [C11](../include/glyphometry/typeface.h) interfaces. The server links the same
Boost.JSON implementation as the other command line tools.

For incremental editing, project handles, named anchors, kerning,
proof images and UFO output, see the [studio workflow](studio.md).
Use the [checked configuration](../examples/mcp/stdio.json) for
revision-bound file export. `--require-preflight` accepts reference
fonts and projects. It cannot be combined with TYQ or limited review.
Check the [active profile](mcp-guide.md#select-a-profile) before choosing
a workflow.

With a [verified TYQ publication](tyq.md#mcp) at startup, two more
tools expose program bounds and render signed-source TTF instances.

For a limited review, [proof-only mode](ownership.md#fixed-preview)
offers just `font_owner` and `preview_owner`. It accepts a signed font
and fixed text from the operator. Studio calls and prompts are disabled.
For [two-key review](approval.md#limited-review) use `--approved-preview`
with a local approval store. A changed checkpoint invalidates the
running preview. A tool request cannot select the store, key or proof.
For offline review select [guarded verification](approval.md#guard-against-a-restored-backup)
to require a signed expiry and a separately retained minimum checkpoint.

For offline discovery, run `glyphometry-mcp --describe`. The
[checked-in JSON](mcp-tools.json) covers the unbound server. See the
[task guide](mcp-guide.md) for tool selection, error handling and the
boundary between local key operations and the client.

## build and try a font

From a checkout with CMake 3.20+, Boost 1.75+ and a C++20 compiler, run

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_CLI=ON
cmake --build build --target glyphometry_mcp --parallel 4
build/glyphometry-mcp --request examples/typeface/design.json --out kesit
build/glyphometry-mcp --font kesit=kesit/font.ttf \
  --request examples/typeface/measure.json --out measures
build/glyphometry-mcp --font raleway=fixtures/raleway/source/Raleway.ttf \
  --request examples/typeface/join.json --out join
```

Each destination must be new and have an existing parent directory.
Use a trusted local parent. The command runs the tool before creating
the directory. A disk failure can leave a partial directory. Start
another attempt in a fresh directory.

The [sample](../examples/typeface/design.json) draws 13 characters
including space and U+0130. Try `FONT ANALİZ MATEMATİK`. Inspect
`kesit/report.md` and `kesit/report.json` before using `kesit/font.ttf`.
The [measurement request](../examples/typeface/measure.json) deliberately
includes a lowercase a that has no mapping. The [join request](../examples/typeface/join.json)
returns an interior weight that rules out a proposed edit.

## connect a client

Start the executable as a child process over stdin and stdout. One
example for clients with a local `mcpServers` configuration follows.
Replace both absolute paths. Omit `args` to work only with new drawings.

```json
{
  "mcpServers": {
    "glyphometry": {
      "command": "/absolute/path/to/glyphometry-mcp",
      "args": ["--font", "raleway=/absolute/path/to/Raleway.ttf"]
    }
  }
}
```

The server opens up to 16 operator-selected font snapshots at launch.
Aliases have 1 to 48 ASCII letters, digits, underscores or hyphens. Restart
to refresh the snapshots. No tool accepts file paths, downloads fonts,
loads plugins, installs fonts or writes to disk. The operator controls
the client, including where it sends drawings or saves results.

Each example JSON file is a `tools/call` parameters object. Discover
the inputs with `tools/list`. The [stdio transport](https://modelcontextprotocol.io/specification/2026-07-28/basic/transports)
uses one UTF-8 JSON-RPC message per line. The server supports
[discovery](https://modelcontextprotocol.io/specification/2026-07-28/server/discover)
and per-request metadata for 2026-07-28. Clients using 2025-11-25 or
2025-06-18 send `initialize` and `notifications/initialized` first.

```json
{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"list_fonts","arguments":{},"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientCapabilities":{}}}}
```

Incoming messages and local request files are limited to 1 MiB with nesting
depth 32. Use unique request IDs. One worker processes geometry with
up to 16 calls waiting. `notifications/cancelled` takes a `requestId`.
Cancellation is cooperative. Responses can arrive out of order. The
server drains accepted jobs on EOF.

On success read `structuredContent` or parse the first text item as
JSON. Exact measurements are strings such as `"1261/6720"`. For
[embedded resources](https://modelcontextprotocol.io/specification/2026-07-28/server/tools),
select by `resource.mimeType`. Read `text/markdown` from `text` and
decode the `font/ttf` Base64 `blob` into bytes. Check the byte length
and SHA-256 against the structured result. The URI labels the embedded
data. There is no follow-up fetch. For clients that discard binary
content, save the tool parameters and use the local `--request` command.
Check both JSON-RPC errors and tool results with `isError` set.

## draw in design units

`build_font` takes a UTF-8 family (1 to 120 bytes), a PostScript name
(1 to 63 ASCII letters, digits or hyphens), units per em (16 to 16384),
positive ascent, nonpositive descent, tolerance and glyphs. Each mapped
glyph has a unique integer Unicode scalar, an unsigned 16-bit advance
and either `contours` or `drawing`. Scalars start at U+0020. Surrogates
and U+FFFF are excluded. The writer reserves GID 0 for a visible
`.notdef` and assigns remaining IDs in scalar order.

For `contours` use a baseline at y = 0, x right and y up. List each
contour in path order. Start with one coordinate pair. A subsequent
command contains one, two or three pairs for a line, quadratic or
cubic respectively. The final pair is always the destination. A
missing closing edge becomes a straight line. Use an empty array for a
blank glyph. Coordinates and tolerances use a 1/64 design unit grid.
The tolerance is between zero and one em. Use clockwise outer contours
and counterclockwise holes. The compiler preserves each orientation.

The tool accepts 1 to 256 glyphs, up to 64 contours per glyph and 4096
segments across the request. The native compiler accepts up to 4096
mapped glyphs and 32768 original segments. Controls are within
[-32768,32767] and individual rational numerators and denominators fit
in 128 bits. The integer grid, coordinate deltas, derived metrics,
arithmetic budgets and TrueType field sizes can restrict a design
further. An unsuccessful fit does not prove that no other partition
could meet the tolerance.

## import drawing paths

The [drawing example](../examples/typeface/drawing.json) represents
the same O in page coordinates. A host adapter can copy the absolute
[PathPoint](https://ai-scripting.docsforadobe.dev/jsobjref/PathPoint/)
values from closed, filled Illustrator paths. Supply the baseline origin
in the same coordinate system as the nodes, the positive conversion
factor `unitsPerPoint` on a 16.16 grid, and the actual
[vertical direction](https://ai-scripting.docsforadobe.dev/scripting/positioning/).
For a document with y increasing downwards the transformation is

```text
x =  (pageX - originX) * unitsPerPoint
y = -(pageY - originY) * unitsPerPoint
```

The map applies to anchors and both handles. The segment to the next
anchor uses this node's `rightDirection` and the next node's
`leftDirection`, wrapping to the first node. Two handles collapsed
onto their respective anchors describe a line. Page coordinates are
parsed as binary64. All subsequent arithmetic uses their exact
rational values. Set `reverse` on an individual path to reverse the
order and exchange handles after the transform. Check the winding of
outer contours and counters in the transformed coordinate system.

Resolve strokes, compound path semantics, clipping and live effects
in the host before passing contours. This interface includes no
Adobe SDK, installer or application-specific command. An in-process
adapter can instead import [absolute handles](anchors.md) into
`gm_outline_t` and call `gm_typeface_compile`. Copy the bytes returned
by `gm_typeface_data` before freeing the handle. Report index zero
refers to GID 1. C returns outward-rounded intervals. See the
[compiled C client](../tests/unit/typeface_test.c).

## interpret a transfer report

The compiler partitions cubics with the [quadratic planner](quadratic-plan.md),
then searches the [integer grid](truetype-plan.md). For an infeasible
grid it can halve the positive partition tolerance and retry, for at
most six attempts. It never relaxes the requested distance. The
[writer](../src/font/sfnt_writer.cpp) encodes ten base
[OpenType tables](https://learn.microsoft.com/en-us/typography/opentype/spec/otff)
with fixed timestamps. The compiler reopens the resulting bytes and
checks the mapping, advance, contour and piece counts, nonzero contour
area signs and error limits before handing the font to the caller.

For one source segment with `n` decoded pieces, let `p(t)` be the
source evaluated at `(i+t)/n` on piece `i` and `q(t)` the decoded
curve, with `0 <= t <= 1`. The squared residual `e = |q-p|²` has
degree at most six.

- `meanSquared` integrates every polynomial coefficient exactly,
  divides each piece integral by `n` and averages over original
  segments. A blank glyph has zero error. Splitting a source drawing
  differently can change the weighting.
- `peakSquared` brackets the maximum at corresponding parameters.
  The lower bound is attained. A positive lower bound includes the
  source contour, segment and parameter. Bernstein coefficient bounds
  and up to twelve bisections refine the upper bound per piece. If the
  hull crosses the threshold, two signed remainder queries count
  stationary points above the threshold. Equality is admissible.
- `sourceArea` and `outputArea` integrate signed winding. Equal areas
  can hide two disjoint regions of change. `fillChangeUpper` bounds
  the area where the two nonzero fills disagree, in square design units.

The last bound uses the straight interpolation `H(t,s) = p(t) + s d(t)`
with `d = q-p`. Away from the swept image, winding cannot change.
The area of that image is bounded by the integral of the absolute
Jacobian. It can count a covered point more than once. The Jacobian
is affine in `s`, so its absolute integral over `s` is at most

```text
( |det(p',d)| + |det(q',d)| ) / 2
```

For each determinant polynomial of degree `m`, the integral of its
absolute value is at most the sum of the absolute Bernstein coefficients
divided by `m+1`. Each basis function is nonnegative with integral
`1/(m+1)`. Subdivide twice where signs mix, account for the interval
lengths and sum over pieces. The calculation uses one explicit motion.
For the related minimum-area problem see
[Chambers and Wang](https://arxiv.org/abs/1303.7427).

A rectangle of height 400 shifted horizontally by 1/4 unit has
unchanged signed area. The two strips together measure 200 square
units. The [regression test](../tests/unit/transfer_integral_test.cpp) recovers
this value and checks the mean squared error of a cubic independently
by seven-node quadrature.

The bound does not certify identical topology or rendering at a given
pixel size. Output is a new, unhinted, static Regular TrueType font
with nominal mappings. There is no editing of existing font tables,
general shaping engine, variable-font export or automatic licensing metadata.
Horizontal kerning is optional. Supply the same pair array as in the
[studio project](studio.md#edit-vocabulary) to compile GPOS.

## measure an existing font

`list_fonts` returns aliases, snapshot digests, glyph counts, units per
em and available variation axes. `document_font` takes an alias and
1 to 64 codepoints, with an optional `location` object such as
`{"wght":500}`. Omitted axes use defaults. The measurement budget is
16384 segments. Missing mappings yield `gid: null`. The report gives
advances, line and curve counts, bounding boxes, signed moments through
degree two and a winding centroid when defined. Overlapping contours
can contribute multiple times. Inexact boxes enclose the outline with
at most 1/1024 design unit of slack per side.

`check_join` runs the [variable join check](variation-join.md) over a
box of user-coordinate `ranges`. Omitted axes span their entire ranges.
Axis inputs use the 16.16 grid. Unknown tags, reversed intervals and
out-of-range coordinates are rejected. An inconclusive decision gives
no authorization to remove a node. For a negative result the witness
includes normalized coordinates and user-coordinate preimages clipped
to the requested box. A flat axis map can give more than one user value.
