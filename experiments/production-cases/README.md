# Reproduce the production and revision study

Build the source with C++20, Boost 1.75+, CMake, the verifier and benchmarks enabled. All cases replay offline using shipped fonts and snapshots. Old and new refer to producer implementations. Before and after refer to the two geometry inputs within a case. See the [case table](../../evidence/production-cases/README.md) and [provenance](../../fixtures/production/PROVENANCE.md).

From the source root, run the frozen source manifest check according to the main experiment instructions. Build and invoke the study target, then replay every candidate certificate alongside the recorded baseline.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target check_production_cases glyphometry_verify
cmake -DROOT="$PWD/fixtures" -DOLD="$PWD/evidence/production-cases/old" \
  -DCURRENT="$PWD/build/production-cases" -DVERIFY="$PWD/build/glyphometry-verify" \
  -DREPORT="$PWD/build/production-paired.json" -P experiments/production-cases/audit.cmake
```

To rebuild the baseline, extract the project's frozen 0.5.0 source into OLD_SOURCE (the directory containing its CMakeLists.txt). Build and install those exact headers and libraries. Use the same case runner against that installation. Pass the old build's glyphometry-verify to the audit command above to repeat the separate frozen-checker run.

```sh
cmake -S "$OLD_SOURCE" -B old-build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PWD/old-install"
cmake --build old-build
cmake --install old-build
cmake -S experiments/production-cases -B old-cases -DCMAKE_BUILD_TYPE=Release \
  -DCODE="$OLD_SOURCE" -DCMAKE_PREFIX_PATH="$PWD/old-install"
cmake --build old-cases
cmake -DRUNNER="$PWD/old-cases/production-case" -DROOT="$PWD/fixtures" \
  -DOUT="$PWD/old-results" -P experiments/production-cases/run.cmake
```

Each invocation of the runner handles one case in a fresh process. run.cmake covers the twelve primary selections and the two explicitly supplemental snapshots. audit.cmake checks keys, input identities, expected decisions and certificate counts. A second, standalone verifier process reads the selected outlines and mathematical evidence. Source binding to a physical font/GID is checked by regenerating the selected outlines from its pinned bytes. Exact winding evidence certifies membership at the given point. Representation proof replay certifies the transformed constituent fill; directed-control preservation is also checked in the source-bound experiment.

## Optional compiler and extraction reproduction

The shipped historical Raleway and Shantell stages are frozen outputs of external tools. Native verification starts at those output files. To repeat the additional native Source Sans compiler pair, use fontc 2.0.1. Both independent runs of each command produced the shipped SHA-256 values.

```sh
SOURCE_DATE_EPOCH=946684800 fontc --build-dir build/ref \
  --output-file build/components.ttf fixtures/production/source-sans/Pilot.ufo
SOURCE_DATE_EPOCH=946684800 fontc --decompose-components --build-dir build/flat \
  --output-file build/decomposed.ttf fixtures/production/source-sans/Pilot.ufo
cmake -E compare_files build/components.ttf fixtures/production/source-sans/components.ttf
cmake -E compare_files build/decomposed.ttf fixtures/production/source-sans/decomposed.ttf
```

To regenerate the three Source Sans GLIFs into an empty directory, compile export-source-sans.cpp with C++20 and FreeType 2.15.0. Invoke it with the shipped SourceSans3-Roman.ttf and that output directory. To regenerate Source Code Pro snapshots, compile export-outline.cpp with the same FreeType, Glyphometry's include directory and Boost.JSON (the source build's glyphometry_json library also supplies Boost.JSON). Run export-outline with one of the two unmodified font paths, 0048 or 006F, and an output JSON path. All runtime comparisons use the already frozen inputs.
