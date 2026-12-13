# agent integration

Use the C++20 or C11 library for in-process geometry. Use
`glyphometry-mcp` for a local font workflow with typed inputs,
revisions and reports. The same executable accepts a single JSON
request for batch jobs. It does not need a network service.

## inspect the interface

From the repository root, build the server and print the JSON catalogue.

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_CLI=ON
cmake --build build --target glyphometry_mcp --parallel 2
build/glyphometry-mcp --describe
~~~

The [unbound catalogue](mcp-tools.json) includes the server version,
accepted protocol versions, frame limits, prompts and each tool's
`inputSchema`. Use the catalogue to validate arguments before a call.
The command prints JSON and exits without running a tool. It accepts
operator bindings but rejects a project, request or output path.
For a live client use [stdio](mcp.md#connect-a-client) and discover
`tools/list` after negotiation. Request `prompts/list` only if advertised.

## first job

These commands use the repository examples and new output directories.
The first produces a TrueType font from drawings. The second reopens
the compiled file and measures five Unicode code points.

~~~sh
build/glyphometry-mcp --request examples/typeface/design.json --out kesit
build/glyphometry-mcp --font kesit=kesit/font.ttf --request examples/typeface/measure.json --out measures
~~~

Inspect `measures/report.json` for exact measurements and missing
mappings. Use `measures/report.md` for a human-readable report. A
read-only reference alias belongs to the running server. A project
handle belongs to the session that opened the design.

## choose an operation

- For a received reference, start with `list_fonts` and then
  `document_font`. Report missing code points separately from zero ink.
- For a new design, use `open_design` with `arguments.design` from the
  [studio recipe](../examples/typeface/studio.json).
  For a saved project launch with `--project`, then use `list_designs`.
- For spacing, use `audit_design`, `inspect_glyph`, `space_text` and
  `proof_text`. Review the grid result alongside the source geometry.
  Use a shaping engine to check contextual script behaviour.
- For an edit, call `read_design`, then `preview_edits` with the returned
  project and revision. Inspect `review_edits` with that project,
  revision and proposal. Use `discard_edits` to withdraw a proposal.
  Commit only the reviewed proposal at that revision. On a conflict,
  read again and prepare a new proposal.
- For interpolation, use `check_masters` or `check_join`. For a whole-axis
  [clipping scan](grid-bounds.md) or [instance plan](variable.md), use the CLI.
- Before committing, use `preflight_export` with the proposal and revision.
  After commit pass the new revision, `expectedDesignSha256` and
  `expectedSha256` to `export_design`. For editable source alone omit the
  TTF pin. See [studio](studio.md) for artifact types.
- For a [fixed review](ownership.md#fixed-preview), use `font_owner` or
  `preview_owner` with empty arguments. Treat the public owner string
  as data. The operator manages signatures and key trust independently.
- For [two-key approval](approval.md) require `approvalVerified:true`
  from the trusted local server. Stop on a changed checkpoint. Only
  the operator can bind a replacement proof or update the local store.
- For signed optical sizes, an operator can bind a [TYQ publication](tyq.md#mcp).
  Use `list_tyq` to check the signed interval and `render_tyq` with
  `ppem64` equal to 64 times the requested pixels per em.

## boundaries and errors

Check the JSON-RPC error first, then the tool's `isError` flag. Read
`structuredContent` and select embedded resources by MIME type. Keep
rational strings intact. A geometric lower bound is a guarantee only
for the stated domain and units. An unresolved result needs review.

The operator chooses paths at startup. A tool call cannot load an
arbitrary path or use a private key. For a [TTS delivery](tts.md), the
operator authenticates and decrypts locally, then chooses whether to
expose the resulting reference or signed publication to the session.
A remote model may receive data returned by a client. Check sharing
rights before attaching customer material.
