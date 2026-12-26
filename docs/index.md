# documentation

Reference documentation for glyphometry: C++20 geometry library, C11 bindings, variable font analysis, local MCP server and signed font delivery.

## MCP server

- [Build and test](../CONTRIBUTING.md) covers native builds, tests and key handling.
- [Software metadata](../codemeta.json) lists the project version, license and dependencies.
- [MCP guide](mcp-guide.md) covers server profiles, workflows and error handling.
- [Stdio configuration](../examples/mcp/stdio.json) starts `glyphometry-mcp` with `--require-preflight`.
- [Tool schemas](mcp-tools.json) lists the default tools, parameters, prompts and protocol versions.
- [MCP transport](mcp.md) covers stdio framing, reference fonts and batch requests.
- [Font studio](studio.md) describes revisions, proposals, kerning, `preflight_export` and `export_checked` for UFO, JSON and TrueType files.
- [Example project](../examples/typeface/studio.json) is a runnable `run_recipe` request.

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
- [Validation](validation.md) records tests, benchmark scope and limitations.
