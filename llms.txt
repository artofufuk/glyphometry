# glyphometry

> C++20 font geometry and production library with C11 bindings, exact outline measurements, variable font analysis, a local MCP server and verifiable font delivery.

Use the task guide and the JSON catalogue to plan a job. Inspect the running server's profile and tools before calling them. Signed publications add tools. Checked exports and limited reviews restrict the available tools.

## agent integration

- [Build and test](https://raw.githubusercontent.com/artofufuk/glyphometry/main/AGENTS.md) gives the native build, checks and key handling rules.
- [Software metadata](https://raw.githubusercontent.com/artofufuk/glyphometry/main/codemeta.json) identifies the project, version, license and dependencies.
- [Task guide](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/agents.md) covers operation selection, prerequisites and result handling.
- [Checked stdio configuration](https://raw.githubusercontent.com/artofufuk/glyphometry/main/examples/mcp/stdio.json) starts the editor with --require-preflight when glyphometry-mcp is on PATH.
- [MCP schemas](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/mcp-tools.json) lists the unbound tools, parameters, prompts and protocol versions.
- [MCP transport](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/mcp.md) covers stdio, reference fonts and local requests.
- [Font studio](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/studio.md) describes revisions, proposals, kerning, preflight_export and export_checked for UFO, JSON and TrueType files.
- [Example project](https://raw.githubusercontent.com/artofufuk/glyphometry/main/examples/typeface/studio.json) is a runnable run_recipe request.

## geometry and integration

- [C++ and C API](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/library.md) maps public interfaces to operations.
- [Font access](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/font-access.md) covers supported containers, coverage and lifetime.
- [Shaping](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/shaping.md) lays out text with GSUB, GPOS and GDEF and lists what is and is not applied.
- [Color](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/color.md) reads palettes, COLR layers and paints, bitmap pictures and SVG documents.
- [Subsets](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/subset.md) writes a font with some of its characters or glyphs.
- [Variable fonts](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/variable.md) explains axes, instances, fitting and interpolation error.
- [Geometry limits](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/geometry.md) describes supported inputs and numerical guarantees.
- [Native plugins](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/native-plugins.md) documents the C11 host interface.

## publication and verification

- [Two-key approval](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/approval.md) covers Merkle proofs, copy tickets, withdrawal and local trust stores.
- [GMOW](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/ownership.md) covers signed font ownership claims, per-copy identifiers and restricted PNG review.
- [TYQ](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/tyq.md) specifies signed optical spacing and release history.
- [TTS](https://raw.githubusercontent.com/artofufuk/glyphometry/main/docs/tts.md) specifies encrypted single-recipient font deliveries and receipt checks.
- [Security](https://raw.githubusercontent.com/artofufuk/glyphometry/main/SECURITY.md) describes key custody and private reporting.
- [Validation](https://raw.githubusercontent.com/artofufuk/glyphometry/main/VALIDATION.md) records tests, benchmark scope and limitations.
