# contributing

A useful first contribution is a small outline that disagrees with a
documented result. A failing C++ test is welcome on its own. For issues
that could affect the safety of a font reader, see [security](SECURITY.md).

## reproduce a result

Use a C++20 compiler, Boost headers 1.75 or later and CMake 3.20 or later.
The default tests use files in the repository.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
```

To run the outline comparisons, install the FreeType development files
and configure with `-DGLYPHOMETRY_BUILD_EXPERIMENTS=ON`. Build the
`check_reader` target. Record the FreeType version and the coordinate
frame when reporting a difference. For the grid conversion tests use

```sh
ctest --test-dir build --output-on-failure -R 'quadratic_plan|truetype_|conversion_replay'
```

For a change to the [native SDK](docs/native-plugins.md), also test an
installed C-only host and a module built with `BUILD_PLUGIN_HOST=OFF`.
Keep the published prefix of a versioned table intact. Check cancellation,
a stale document revision and ownership of results after module unload.

After a change to the version, prompts, limits or tools of the MCP server,
write `docs/mcp-tools.json` again with `build/glyphometry-mcp --describe` and
keep the version in `codemeta.json` current. The `mcp_describe` and `docs`
tests check both, and the links of the [documentation](docs/index.md).

Keep signing keys, recipient keys, passphrases and fonts of customers outside
of the checkout. See [security](SECURITY.md).

## find the code

- `include/glyphometry/` holds the public C++ and C headers. Everything in a
  `detail` namespace or under `src/` may change without notice.
- `src/font/` reads and writes font tables, `src/shaping/` sets text,
  `src/geometry/` works on exact outlines, `src/motion/` matches contours,
  `src/tyq/` signs and encrypts, and `src/c_api/` wraps them for C.
  `src/support/` has the small helpers they share.
- `verifier/` replays certificates. It repeats some arithmetic of
  `src/geometry/` on purpose, so that both would have to be wrong at once.
- `apps/` has one directory per program, with the MCP server in `apps/mcp/`.
- `tests/unit/` calls the library, `tests/integration/` and `tests/cli/` run
  whole programs, and `experiments/fuzz/` has the fuzz targets.

## describe a change

- State the observable result and the command or API call that shows it.
  Include a glyph ID, face index and axis coordinates if applicable.
- Prefer a few rational controls in a test over a font binary. For a
  public font, give a pinned source URL, license and SHA-256. Only attach
  files you have permission to distribute.
- For geometry, state the units, parameter correspondence and boundary
  cases. Test equality at the bound and a value just outside it. An
  independent calculation makes a good regression test.
- For speed changes, include the baseline revision, machine, build flags,
  data set and repeated timings. Compare identical work and verify the
  outputs first.
- Keep the core usable without the optional reference libraries. For a
  public header change, try an installed consumer such as the
  [outline conversion example](examples/outline-conversion).
