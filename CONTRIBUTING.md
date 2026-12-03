Contributing to glyphometry

Use C++20 and the existing native test tools. Public interfaces live under
include/glyphometry. The library implementation is in src. Each executable
has a main file under apps, with shared command-line code in apps/common.
The verifier reconstructs its checks under verifier. Keep its decisions
independent of the producer's geometry algorithms.

Build and test

With CMake 3.20 or later, Ninja, Boost and FreeType installed, run these
commands at the source root.

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release
cmake --build --preset release --target check_reader check_benchmark
```

Use the sanitize preset with Clang or GCC for AddressSanitizer and
UndefinedBehaviorSanitizer. The core preset builds the library on its own.
The basic build in README.md works without the optional FreeType comparison.

Tests

Put algebra and reader regressions in tests/unit, independent certificate
checks in tests/verifier and command-line or multi-component checks in
tests/integration. Native fixture generators and data shared by test programs
are in tests/fixtures. Original font inputs and licenses live in fixtures.
Distribution checks under tests/packaging build external consumers in a new
tree. Run them after changing target dependencies or installation rules.

```sh
cmake -DSOURCE="$PWD" -DWORK="$PWD/out/package-check" -P tests/packaging/check.cmake
```

For a change to a geometric decision, include the smallest input that
distinguishes the old and new results. Replay the certificate on the bound
outlines. Preserve unsupported and inconclusive outcomes in reported totals.
The experiments directory holds the study drivers. Keep historical records
under evidence intact and save fresh observations in a separate directory.

Use lowercase glyphometry for executable names and build targets. Keep README
headings on plain lines and describe each public limit in the units used by
the corresponding API.
