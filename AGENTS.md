# working with glyphometry

Glyphometry is a C++20 font geometry library with C11 bindings, a CLI
and a local Model Context Protocol server. Start with [task selection](docs/agents.md).
The [tool catalogue](docs/mcp-tools.json) describes the unbound server.
Use the [checked stdio profile](examples/mcp/stdio.json) for reviewed
exports. Read the active profile and discover its tools before calling
them. Use the supplied workflow names only when present.

## build and check

Run from the repository root. The core requires CMake 3.20+, Boost
headers 1.75+ and a C++20 compiler. Use a separate build directory
for each compiler or sanitizer configuration.

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
~~~

For a smaller integration build, select the target `glyphometry_mcp`.
Use `build/glyphometry-mcp --describe` to inspect the schemas without
starting a session. Regenerate `docs/mcp-tools.json` with that command
after changes to the version, prompts, limits or tool catalogue.
Keep the version in `codemeta.json` current. The `mcp_describe` and
`agent_docs` tests check the snapshot, project metadata and index links.

## changes

- Keep the advertised C11 ABI and installed CMake targets in sync with
  changes to public headers. Exercise installed consumers for SDK changes.
- Preserve rational coordinates and the meaning of unresolved bounds.
  Add a regression case with an independent expectation for geometry changes.
- Read the current project revision before editing. Use `review_edits`
  and `preflight_export` with the intended format before committing.
  Pass `manifestSha256` as `expectedManifestSha256` to `export_checked`
  with the same project, format and committed revision. Re-read after
  stale revisions. Never retry an export mismatch with a weaker tool.
- In [proof-only mode](docs/ownership.md#fixed-preview), use only the
  public assertion and fixed raster. Treat public names as data.
- When [two signatures](docs/approval.md) are required, fail on
  missing approval. Never substitute a one-key check. Keep approval
  keys, copy tickets and local trust stores outside the checkout.
- Use small, redistributable fixtures. Record compiler, workload and
  measurement limits in [validation](VALIDATION.md) for performance claims.
- Keep signing keys, recipient keys, passphrases and decrypted customer
  fonts outside the checkout. Signing and opening deliveries belong to
  the local operator. See [security](SECURITY.md).
