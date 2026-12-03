Glyphometry 0.6.1 validation

This maintenance release reorganizes the C++ sources and fixes three
downstream integration defects. The public geometry headers, input fonts
and historical proof records were compared with the 0.6.0 source archive.
Its SHA-256 is
20340732eb84dacc82505fc0933177fdf551034c4b6c11c777a1d59a9fbb6987.
The original research report is in [validation-0.6.0.md](docs/validation-0.6.0.md).

Downstream integration

| Consumer | Observed in 0.6.0 | Observed in 0.6.1 |
| --- | --- | --- |
| A parent with CTest enabled and its own component_test target uses add_subdirectory | Configuration failed on the duplicate target | The parent built, ran and registered no child tests by default |
| An installed CMake consumer requests the verifier component | Package discovery failed despite the installed verifier archive | The consumer found the component, linked the verifier and ran |
| A consumer force-loads both static libraries | Apple ld rejected duplicate SHA-256 and canonical outline hash symbols | The executable linked with one copy of the neutral support code and ran |

A full installation accepted required core, verifier and motion_weights
components. The core-only installation accepted the core component and
returned a diagnostic for each unavailable required component. Unknown
required components also failed by name. A verifier-only client linked
the verifier, support and JSON archives independently of the geometry
producer. A relocated install was used to build and execute an external
C++ application. See tests/packaging/check.cmake for the executable checks.

```sh
cmake -DSOURCE="$PWD" -DWORK="$PWD/out/package-check" -P tests/packaging/check.cmake
```

Source and release checks

Public headers are in include/glyphometry. Library sources are organized by
domain in src, executable entry points are in apps, and replay implementation
is in verifier. Unit, integration, verifier and package tests have their own
directories. The weighted assignment solver now names its two cost axes and
expresses the crossing and zero-weight cases directly.

Before preparing the public checkout, an independent comparison with 0.6.0 found identical bytes in 14 public
headers, 73 fixture files, 316 historical evidence files, two profiles,
two third-party notices and the project license. The fresh verification
records are in evidence/package-0.6.1. The five real motion cases reproduced
all 20 input, result and certificate files exactly.

The standalone 0.6.1 verifier replayed 616 archived winding witnesses,
20 curved vertical-clearance records, five ordinary motion certificates and
five weight certificates. All 646 verdicts matched the previous release.
The TSV digest is
7e3fb156f6318433bd3a7aabcd428a7aba2fc43c53ca767165ffc89744189af7.
Run this check from the source root after installing the commands.

```sh
cmake -DVERIFY="$PWD/install/bin/glyphometry-verify" -DWORK="$PWD/out/archived-replay" -P tests/packaging/replay-certificates.cmake
```

The native package check completed 19 steps, covering embedded projects,
relocated installations, optional and required components and forced archive
linking. Its output is in evidence/package-0.6.1/validated-packaging.log.

The full motion study regenerated every paired GID from DejaVu and Bangers
and compared all rows, selected packets and the independent enumerator
against the 0.6.0 records. Of 6824 pairs, 6212 had certificates and 612
were incompatible with the translation model. The new run reproduced
the reference bytes. Whole-fill scanning separately retained 576 Bangers
differences, seven equal pairs and zero inconclusive pairs.

```sh
cmake -DWORK="$PWD/out/motion-study-run" -P experiments/motion-study/reproduce.cmake
```

Platform

The local test platform was macOS on Apple Silicon. The release preset
used AppleClang, Boost and the optional FreeType reader comparison. The
Release suite passed 27 of 27 tests. The whole-fill benchmark, production
case driver and independent reader comparison ran. Clang 22.1.8 ran 26 of 26 tests with AddressSanitizer and
UndefinedBehaviorSanitizer, with leak detection disabled. A separate clean
build on a restricted program path without Python passed 26 of 26 tests,
installed the libraries and ran the external C++ client after relocation. The workflow under .github
defines macOS and Ubuntu jobs for future hosted runs.

Absolute project and build paths are remapped during compilation. The
nine installed macOS executables and five static archives were scanned
for the local build location. The C++ sources, build scripts and plain English README were scanned for
generator signatures and tool branding. Clang-Tidy also checked the weighted
solver for core analyzer findings, use after move and range-loop copies. This
was a focused check of one translation unit.

Public checkout

The publication copy shortens machine-specific paths in 47 transcripts and
in eight logs inside the historical baseline archive. Counts and verdicts
remain unchanged. Its internal checksum manifest was updated, and both
archive digests are recorded in experiments/frozen-0.5/README.md. Original
font bytes, outline selections and certificate payloads are preserved.
The MIT notice includes both the repository owner and the prior contributor
notice. Source and binary distributions each carry a SHA256SUMS manifest.
