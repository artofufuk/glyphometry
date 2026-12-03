glyphometry

glyphometry is a C++20 library for comparing the geometry of two font
revisions. It measures supported outlines in font units and writes
certificates that a separate executable can check. Inputs can be static
TrueType fonts, a subset of CFF1, or outlines supplied by a C++ application.

How much space is above Ö?

In DejaVu Sans the bounding boxes give a gap of 147 font units. Measuring
vertically from the curved body to the dots at a shared horizontal position
gives about 151.99 units on the left and 152.02 on the right. Each certified
interval is narrower than 0.008 font units at the selected depth. The example
uses the actual body and dots of Ö and the font's original coordinate frame.

Build from source

Use CMake 3.20 or later, a C++20 compiler and Boost headers 1.75 or later.
Run the following commands in the source directory.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/install"
```

Generate the Ö measurements and verify the left dot from release 2.36.

```sh
install/bin/glyphometry-natural-vertical fixtures vertical-run
install/bin/glyphometry-verify vertical-run/2.36-left_dot-inputs.json vertical-run/2.36-left_dot-depth-24.json
```

What moved between two revisions?

The initial form of U+06BD in DejaVu Sans has three similar dots. Given the
two files and their glyph IDs, glyphometry finds six whole-glyph assignments
that preserve the directed contours under translation. At equal axis weights,
two assignments tie for least movement. Increasing the horizontal weight
above four leaves one optimal assignment in which each dot moves straight
down. The certificate retains ties at the exact transition.

```sh
install/bin/glyphometry-motion fixtures/historical/DejaVuSans-2.35.ttf fixtures/historical/DejaVuSans-2.36.ttf 6199 6211 motion-run --weights
install/bin/glyphometry-verify motion-run/inputs.json motion-run/proof.json
install/bin/glyphometry-verify motion-run/inputs.json motion-run/weights.json
```

See the [one-page drawing](evidence/motion-release/three-dot-motion.pdf) for
the original outlines and three of the assignments. The ordinary solver
supports up to 128 contours per side. The optional weight analysis supports
up to six, with further coordinate and segment limits. The output identifies
geometrically possible movements. Recovering a designer's editing history
requires production records.

Use the CMake package

```cmake
find_package(glyphometry 0.6.1 CONFIG REQUIRED COMPONENTS core verifier)
target_link_libraries(my_program PRIVATE glyphometry::glyphometry glyphometry::verifier)
```

The motion_weights component provides the optional weight certificate producer.
The build, tests, fixture generators and installed commands run without Python.

Documentation

- [Usage](docs/usage.md) covers whole-font scans, component roles, area, the Turkish profile and corpus replay.
- [Validation](VALIDATION.md) records tested configurations, reference results and current limits.
- [Contributing](CONTRIBUTING.md) describes the source layout, build presets and external consumer checks.
- [License](LICENSE) covers the library. Font licenses are next to the inputs in fixtures. Other dependency notices are in notices.
