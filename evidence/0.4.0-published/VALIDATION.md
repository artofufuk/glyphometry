glyphometry 0.4.0

The native implementation was built with Apple Clang 17, CMake 4.4 and Boost 1.92 on macOS arm64. The compiler, application, parser, geometry engine and test executables do not invoke a scripting interpreter. Building from source requires the Boost development headers. The packaged macOS executable links only the system C++ library and libSystem.

Measured results

The release was checked on 6831 matched glyph pairs across three comparisons.

| Input | Equal | Different | Inconclusive | Unpaired, reference / candidate |
| --- | ---: | ---: | ---: | ---: |
| DejaVu Sans 2.35 and 2.36 | 6200 | 37 | 4 | 0 / 12 |
| Bangers 2.000 and 2.100 | 7 | 153 | 423 | 3 / 10 |
| Fira Sans controlled subset | 4 | 3 | 0 | 0 / 0 |

DejaVu Sans moved all 27 points of its Turkish lira sign downward by five units. glyphometry found a point at (805, 191/4) with winding 0 in version 2.35 and -1 in version 2.36. Horizontal advance remained 1303 font units.

In the Fira Sans control, S moved one unit left, o moved one unit up and g moved one unit right and two down. The four unchanged controls compared equal. This is a deliberately modified subset of the original family.

The Bangers comparison still leaves 423 pairs undecided. An inconclusive pair is included in the report and in the denominator.

Verification

The C++ audit calculates winding at every reported difference point using its own horizontal-ray checks on independently traversed segments. It starts from the outlines returned by the font reader. It also compares point data after inverse translation, checks both inventories against the input font hashes, and exercises intentionally incorrect winding, witness and translation claims. Run the check_reports CMake target to reproduce the scans and audit.

Independent unhinted CFF1 decoding checks against FreeType 2.15.0 matched all 465 glyphs of Miriam Libre Regular and all 511 glyphs of Frank Ruhl Hofshi Regular, including names and curve commands. These font files are not part of the fixtures. FreeType was used only to compare these experimental results. The application and the build use the project's C++ font readers.

Reader and geometry limits

The TrueType reader supports static quadratic outlines and components with explicit offsets. It reports point-attached components and cubic glyf records as unsupported. Unicode cmap formats 0, 4, 6, 10, 12 and 13 and format 14 variation sequences are supported. The static CFF1 reader handles supported name-keyed Type 2 charstrings, local and global subroutines and common font matrices. CID-keyed CFF, CFF2, legacy composite endchar and unsupported font matrices do not yield a certified outline. The parser does not unwrap webfont containers or font collections.

Only contours in the same units and coordinate frame are compared. Geometry decisions allow up to 256 segments per outline. A point query can use 8192 nodes and 24 levels of subdivision. Polygon comparison has separate limits for edge pairs and slab visits. Exhausting a search budget leaves the comparison inconclusive. The tool does not evaluate kerning, hinting, shaping or output pixels.

Instrumented builds

All six CTest groups and the full check_reports target passed in two additional builds, one with upstream Clang 22 AddressSanitizer and one with Apple Clang 17 UndefinedBehaviorSanitizer in trap mode. Leak detection was disabled for the AddressSanitizer run. The packaged binary is the regular release build.
