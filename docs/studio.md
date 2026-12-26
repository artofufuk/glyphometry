# editing fonts through the local server

The same C++20 engine drives an MCP server, a single-request command
and an optional [C11 host library](../include/glyphometry/studio.h).
The [sample project](../examples/typeface/studio.json) builds a dotted
capital I from two drawings, adjusts three pairs, compiles a TrueType
font and renders a proof from the reopened outlines.

## first run

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_SHARED_C_API=ON
cmake --build build --parallel 4
build/glyphometry-mcp --request examples/typeface/studio.json --out trial
build/glyphometry-mcp --project trial/project.json
```

The last command listens on standard input. To run it through a client,
use [the stdio configuration](mcp.md#connect-a-client). Supply
`--project` and an absolute path to a saved project in the server
arguments if desired. Each optional `--font alias=path` binds a
read-only reference at startup. In an installed tree the examples are
under `share/glyphometry/examples/typeface`.

A job can return seven artifacts. The CLI also writes the structured
fields to `report.json`. In MCP, inspect `structuredContent`, check
`isError` and select content by type and MIME. The server never takes
a file path from a tool call.

```text
font.ttf       font/ttf           static Regular with horizontal kerning
report.md      text/markdown      transfer error and fill bounds
project.json   application/json   reloadable open_design parameters
source.ufoz    application/zip    editable UFO 3 ZIP
proof.png      image/png          inline image, Base64 data
proof.svg      image/svg+xml      path-only vector proof
report.json    JSON fields        structuredContent in MCP
```

Use the ZIP directly where supported, or extract it and open
`source.ufo`. The [UFO 3](https://unifiedfontobject.org/versions/ufo3/)
source keeps lines, quadratic and cubic curves, advances, named
anchors and pair kerning. Each glyph has one scalar and a generated
`uniXXXX` or `uXXXXX` name. The [GLIF](https://unifiedfontobject.org/versions/ufo3/glyphs/glif/)
writer emits each closed start once and places closing off-curves at
the end of the contour. Keep `project.json` to reopen in glyphometry.
The server does not import arbitrary UFO archives.

## working with a client

The server advertises three optional [MCP prompts](https://modelcontextprotocol.io/specification/2026-07-28/server/prompts).
Use `review_typeface`, `space_a_word` or `derive_accent` for a guided
review. Tools work independently of prompt support.

1. Call `list_designs`. For a new project use `open_design` with
   `build_font` parameters, optionally including named anchors and
   kerning. An empty `glyphs` array starts a blank design. Use
   `list_fonts` for registered references.
2. Pass the returned `project` handle to subsequent tools. Read the
   current `revision` with `read_design`. Request selected
   `codepoints` for editable paths, `selectedAnchors` and `relatedKerning`,
   or `full:true` for all
   project fields, including anchors and kerning.
3. Check coverage and geometry with `audit_design`, `inspect_glyph`
   and `check_masters`. Compare a `proof_text` at reading and display
   sizes. `space_text` returns adjustments for review.
4. Send `preview_edits` with the revision and ordered edits. The
   original stays available. Pass the returned `proposal` alongside
   `project` to the read, audit, inspection, master, spacing and proof
   tools to inspect the candidate. Omit it to inspect the original.
5. Use `review_edits` and `preflight_export` to inspect the same proposal.
   Choose `discard_edits` to withdraw it or `commit_edits` to apply it.
   Both require the same revision and proposal.
   Use `undo_edit` or `redo_edit` with the latest revision. Each
   successful change advances the revision, even an undo.
6. Call `export_checked` with the manifest digest, explicit project,
   committed revision and preflight format. The `format` can
   be `source`, `ttf` or `all`. Source export works independently of
   TrueType fitting. Keep the returned project before `close_design`,
   which requires the explicit handle and revision and discards history.

Up to four projects live in each running server or embedded instance.
With a single open project the handle may be omitted except for close
and checked export.
Handles expire at shutdown. Never depend on a client keeping the same
server process alive. For a stateless host use `run_recipe` with
`design`, optional `edits`, `format` and optional `proof` as in the
example. The recipe never changes an open design. Saved projects contain
the current drawings without history, pending edits or source file paths.

A successful preview supersedes the preceding proposal for that project.
A failed batch leaves both the current drawing and the last valid proposal
intact. A commit creates one undo step, invalidates the proposal and
clears redo. There are 16 undo steps per project. Treat a stale revision as
a request to read the latest geometry before constructing a new edit.
Cancellation is cooperative. After an interrupted commit check the
revision before retrying.

## verify an export

`read_design` reports `pendingProposal` while changes are staged.
`review_edits` shows the before inventory, the candidate inventory,
changed glyphs, width changes and added and removed anchor and kerning
rows. A changed pair appears once on each side even when counts agree.
Discarding an edit keeps the current revision and undo history.
Restaging the same change creates a fresh proposal identifier.

`preflight_export` prepares the requested files without releasing them.
`ttf` is the default. Use `source` to check the UFO ZIP and reloadable
project JSON independently of TrueType compilation, or `all` for all
three. Check transfer metrics when a font is included. Keep the JSON
for the original editor state. The UFO describes the editable outlines,
anchors and spacing, and the TTF contains the compiled result.

For a staged proposal, `revision` is the current revision and
`manifest.revision` is the one expected after commitment. For an
existing revision they agree. `export_checked` regenerates the same files
from the committed snapshot. It returns them only if the manifest digest
matches. Compare each decoded file with its name, byte count and SHA-256
in `manifest.files`. Hash the UTF-8 project text including its final
newline. Reports and proof images are outside this set.

The manifest uses compact UTF-8 JSON. Field order for the content digest
is `schema` (glyphometry-export/1), `format`, `designSha256`, `files`.
Each row has `name`, `bytes`, `sha256` in that order. Files appear in
order of font.ttf, project.json and source.ufoz, skipping absent files.
`contentSha256` identifies this reproducible subset. `manifestSha256`
also includes the appended `project`, `revision` and `proposal` fields.
The last is empty for an initial snapshot or after undo or redo.
Copy the exact digest from the preflight result. A reloaded project gets
a new handle and needs a fresh preflight even if all bytes match.

Start with `--require-preflight` for a checked session. Direct
`build_font`, `run_recipe` and `export_design` calls are unavailable.
This prevents accidental unchecked file export. The editor still exposes
drawings, proofs and project data. Use a [restricted preview](approval.md#limited-review)
to withhold outlines. An export digest carries no publishing authority.
For compatibility the default studio retains `export_design`, which
accepts optional `expectedDesignSha256` and TTF `expectedSha256` pins.

## compare a pair before accepting it

Start the server with the sample `--project trial/project.json`. The
following objects are the parameters of successive `tools/call`
requests. Use the actual handle from `list_designs` in place of
`P`, the proposal from `preview_edits` in place of `Q`, and the exact
`manifestSha256` from `preflight_export` in place of `H`.

~~~json
{"name":"list_designs","arguments":{}}
{"name":"read_design","arguments":{"project":"P","codepoints":[65,86,78]}}
{"name":"space_text","arguments":{"project":"P","text":"AV","reference":"NN","minimum":36,"grid":true}}
~~~

On the unmodified sample, `space_text` returns one edit. Check the
lower bound and use that edit with the revision from `read_design`.
Skip preview when the edit list is empty.

~~~json
{"name":"preview_edits","arguments":{"project":"P","revision":1,"edits":[{"op":"kern","left":65,"right":86,"adjustment":-160}]}}
{"name":"review_edits","arguments":{"project":"P","revision":1,"proposal":"Q"}}
{"name":"preflight_export","arguments":{"project":"P","revision":1,"proposal":"Q","format":"all"}}
{"name":"proof_text","arguments":{"project":"P","text":"AV","ppem":24,"grid":true,"guides":false}}
{"name":"proof_text","arguments":{"project":"P","proposal":"Q","text":"AV","ppem":24,"grid":true,"guides":false}}
~~~

Repeat both proofs at 128 ppem. The total advance changes from 1330
to 1240 design units. Compare the inner white space with nearby letters
in context before applying the adjustment. The two proof calls leave
the current design intact. To keep an approved change, send

~~~json
{"name":"commit_edits","arguments":{"project":"P","revision":1,"proposal":"Q"}}
{"name":"export_checked","arguments":{"project":"P","revision":2,"format":"all","expectedManifestSha256":"H"}}
~~~

## edit vocabulary

Each item in `edits` has an `op` field. Send integer Unicode scalars
for glyph references. Use zero-based path, segment and control indices.
Inspect `tools/list` for the complete input schemas.

```text
rename           family, postscriptName
metrics          one or more of ascent, descent, tolerance
remap            codepoint, newCodepoint (moves anchors and both sides of pairs)
draw             glyph, optional replace
import           font, text, optional location
clone            codepoint, source
remove           codepoint
advance          codepoint, advance
transform        codepoint, matrix [xx,xy,yx,yy,dx,dy]
move_node        codepoint, contour, segment, x, y
control          codepoint, contour, segment, control, x, y
split            codepoint, contour, segment, t
merge            codepoint, contour, segment
reverse          codepoint, contour
delete_contour   codepoint, contour
anchor           codepoint, name, x, y
drop_anchor      codepoint, name
attach           codepoint, mark, baseAnchor, markAnchor
kern             left, right, adjustment
mix              codepoint, other, t
direction        codepoint
boolean          codepoint, other, mode
```

`draw` accepts a glyph in [design or page coordinates](mcp.md#import-drawing-paths).
Replacing a drawing preserves its existing anchor and pair records.
Removing a glyph drops those references. `import` copies the distinct
characters of the given text from a registered font at an optional
variation location. It scales to the project em, rounds advances and
snaps controls to 1/64 unit, without copying layout tables, hints or
components. Only import outlines you have permission to reuse.

`clone` copies geometry, advance and anchors to an unused scalar.
`attach` appends a translated copy of the mark outline. It keeps
the base advance and creates no live dependency. Anchor names contain
1 to 48 ASCII letters, digits, underscores, hyphens or periods.
`kern` replaces the total pair adjustment. Zero removes it. The TTF
uses [GPOS PairPos format 1](https://learn.microsoft.com/en-us/typography/opentype/spec/gpos)
in the `kern` feature for DFLT and latn. Named anchors stay in the
editable project and UFO. They do not create mark-positioning lookups.

A node is the start of the selected segment. Moving it translates
the incident handles, including the closing handle. Both controls on
a cubic can be positioned individually. A quadratic has one shared
control. `split` uses de Casteljau at an internal parameter. `merge`
requires an [exact inverse](unsubdivide.md). `transform` maps
`(x,y)` to `(xx*x+yx*y+dx,xy*x+yy*y+dy)` including named anchors.
It leaves the advance unchanged. `mix` interpolates corresponding
controls and rounds the interpolated advance, retaining target anchors.
Check master compatibility and hazards first.

`direction` uses nested simple contours to infer clockwise exteriors.
Review the intended fill before changing winding. Boolean modes are
`union`, `intersect`, `subtract` and `xor`. Intersections may be
approximate. A failed geometry operation rejects the batch.

Editable source uses the 1/64 grid. Explicit `snap:true` rounds the
working drawing and anchors after an operation, with half ties toward
positive infinity. This can alter exact subdivisions. The transfer
report measures error from the resulting design, excluding earlier
editor rounding. Source limits are 256 glyphs, 64 contours per glyph,
4096 segments, 4096 anchors, 4096 pairs and 900000 serialized bytes.
Batches allow 256 edits, at most eight direction or Boolean operations,
each on glyphs of at most 96 segments.

## optical rhythm and clearance

For a pair with intersecting vertical ranges, `space_text` samples
24 mid-row heights. Where both glyphs have nonzero ink, define the
facing gap `g` as the left advance plus the leftmost ink of the right
glyph minus the rightmost ink of the left glyph. The profile score is

```text
s = unitsPerEm / 18
m = min(g)
score = m - s log(mean(exp(-(g - m) / s)))
```

Closer edges carry more weight. Translation by a fixed amount shifts
the score by that amount. The constant is a design heuristic. Calibrate
the target with a reference pair in the actual design. This approach
builds on the use of common-height profiles in
[FontForge](https://fontforge.org/docs/ui/dialogs/autowidth.html).
The profile is approximate and does not certify separation.

Supply either `target` in design units or `reference` as two characters.
A reference includes its existing kerning. The proposed absolute
adjustment is the nearest integer to target minus score, constrained by
a separate horizontal separation calculation over the full contours.
By default the tool also compiles and reopens the design. If `L` is
the smaller of the two unadjusted lower bounds, including the advance,
the constraint is `adjustment >= ceil(minimum - L)`. The ceiling is
computed with rational arithmetic. A wider enclosure can make this
choice conservative. Negative horizontal order is not proof of overlap.

In the example, `NN` sets a target of 116. The unadjusted AV gap is
276. At a minimum of 36 the suggested adjustment is -160. A target of
10 with minimum 50 instead yields -226, leaving a lower bound of 50.
The sample project deliberately keeps different designer adjustments
to make comparison possible.

Blank or unresolved pairs receive no suggested edit. Each study accepts
up to 32 distinct pairs, 256 source segments per glyph and at most 512
segments per reconstructed glyph. Set `grid:false` to inspect only the
drawing. Recheck after any subsequent outline or width edits.

## reading the proof

`proof_text` renders 1 to 96 Unicode scalars in the supplied order.
It applies the project's horizontal pair adjustments. It draws source
curves or, with `grid:true`, curves decoded from a fresh compilation.
PNG is an antialiased preview. SVG preserves path commands. Guides show
origins and vertical metrics. The requested 12 to 192 ppem can be
reduced to fit 2048 pixels per side and 500000 pixels total. This is an
unhinted nominal left-to-right proof. Use a shaping engine for
bidirectional layout, substitutions, mark attachment and script rules.

`inspect_glyph` returns outer sidebearing bounds, indexed nodes, join
types, control lengths, extrema and inflections. Rows and columns give
approximate filled intervals as start, end and width. `audit_design`
treats overhangs as review items and explicitly flags unresolved fill
topology. `check_masters` reports parameter ranges for interpolation
hazards between two corresponding outlines. None of these checks ranks
aesthetic quality.

## embed in a desktop application

Build with both `GLYPHOMETRY_BUILD_CLI` and
`GLYPHOMETRY_BUILD_SHARED_C_API` enabled. The installed
`glyphometry::studio` component exposes C11 and has no Boost header
requirement for the host.

```sh
cmake --install build --prefix "$PWD/install"
cmake -S examples/studio-client -B client -DCMAKE_PREFIX_PATH="$PWD/install"
cmake --build client
client/studio_client < examples/typeface/studio.json
```

The [host example](../examples/studio-client/main.c) passes UTF-8
requests directly to `gm_studio_call`, consumes binary slots without
Base64 and reopens the TTF from memory. A reply owns its data until
`gm_reply_free`. Serialize calls per instance. Only cancellation
may run concurrently. For a native C++ producer see
[FontDesign](../include/glyphometry/design.hpp). A host can feed
Illustrator-style paths through `drawing`, or exchange a UFO with
an editor. The library does not control a live desktop application.
