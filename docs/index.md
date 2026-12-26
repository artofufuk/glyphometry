# documentation

C++20 font geometry and production library with C11 bindings, exact outline measurements, variable font analysis, a local MCP server and verifiable font delivery.

Use the task guide and the JSON catalogue to plan a job. Inspect the running server's profile and tools before calling them. Signed publications add tools. Checked exports and limited reviews restrict the available tools.

## MCP server

- [Build and test](../CONTRIBUTING.md) gives the native build, checks and key handling rules.
- [Software metadata](../codemeta.json) identifies the project, version, license and dependencies.
- [Task guide](mcp-guide.md) covers operation selection, prerequisites and result handling.
- [Checked stdio configuration](../examples/mcp/stdio.json) starts the editor with --require-preflight when glyphometry-mcp is on PATH.
- [MCP schemas](mcp-tools.json) lists the unbound tools, parameters, prompts and protocol versions.
- [MCP transport](mcp.md) covers stdio, reference fonts and local requests.
- [Font studio](studio.md) describes revisions, proposals, kerning, preflight_export and export_checked for UFO, JSON and TrueType files.
- [Example project](../examples/typeface/studio.json) is a runnable run_recipe request.

## geometry and integration

- [C++ and C API](library.md) maps public interfaces to operations.
- [Font access](font-access.md) covers supported containers, coverage and lifetime.
- [Shaping](shaping.md) lays out text with GSUB, GPOS and GDEF and lists what is and is not applied.
- [Color](color.md) reads palettes, COLR layers and paints, bitmap pictures and SVG documents.
- [Subsets](subset.md) writes a font with some of its characters or glyphs.
- [Variable fonts](variable.md) explains axes, instances, fitting and interpolation error.
- [Geometry limits](geometry.md) describes supported inputs and numerical guarantees.
- [Native plugins](native-plugins.md) documents the C11 host interface.

## publication and verification

- [Two-key approval](approval.md) covers Merkle proofs, copy tickets, withdrawal and local trust stores.
- [GMOW](ownership.md) covers signed font ownership claims, per-copy identifiers and restricted PNG review.
- [TYQ](tyq.md) specifies signed optical spacing and release history.
- [TTS](tts.md) specifies encrypted single-recipient font deliveries and receipt checks.
- [Security](../SECURITY.md) describes key custody and private reporting.
- [Validation](../VALIDATION.md) records tests, benchmark scope and limitations.
