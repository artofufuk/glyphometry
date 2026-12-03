Starting source and observations

The bundled baseline contains the original 0.5.0 source, fonts and results.
Eight historical transcripts use a portable checkout path in this copy.
Its SHA-256 is 0377a47c8c3129b4eab8aac63586c262a6d1e8b7ef5f459c4de9732f08136904.
The original archive recorded before path normalization had SHA-256
7b24abff739052a7dd33e40e7c091b5224ef7205e8c483d53965b47dd0af3fb4. The internal SHA256SUMS verifies the published copy.

evidence/natural-baseline in the current tree is different: its logs, three
version-pair scans, Atkinson identity scan and original Ö explanation were
produced by extracting and building that frozen ZIP during this round.
original-validation.md and source-SHA256SUMS capture the starting documents.

From the extracted baseline run:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_EXPERIMENTS=ON
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
cmake --build build --target check_benchmark
```

Implementation inventory in the starting tree

| Claim in the starting validation | Implementation | Check or limitation |
| --- | --- | --- |
| Unhinted static TrueType and CFF1 in a shared frame | src/font.cpp, src/cff.cpp and src/sfnt_cmap.cpp | experiments/reader/differential.cpp uses FreeType as a separate native reader; variable and unsupported component modes have explicit reader errors. |
| Fill classification and full glyph inventory | src/geometry.cpp and src/scan.cpp | Preferred cmap, names and unpaired GIDs are separate from a geometric decision. tests/native_audit.cpp rechecks signed difference witnesses. |
| Reparameterized curve equivalence | src/representation.cpp and verify/representation_replay.cpp | compare_region calls the representation search after unresolved legacy comparison. Full span coverage and exact polynomial identity are required. |
| Component source, placement and whole-glyph coverage | src/components.cpp, src/font.cpp, src/component_manifest.cpp | tests/component_test.cpp and verify/component_integration.cpp cover graph provenance, roles, independent part evidence, and selected limitations. |
| Filled area, first moments and centroid intervals | src/measure.cpp, verify/measure_replay.cpp | Used by the measurement CLI and morphology profile. The original scan did not call the area integrator when searching for a difference. |
| Raw-trace squared distance and local vertical gap | src/gaps.cpp and verify/gap_replay.cpp | Independent predicates. The original polygon-envelope path returned unsupported for each real DejaVu Ö dot/body pair. |
| Turkish morphology inventory | profiles/tr-morphology-1.json and src/profile | Operation units and manual contour selections are versioned. Unavailable observations remain in the report. |
| Wire identity and proof replay | verify/binding.cpp, wire.cpp, winding_replay.cpp and polygon_replay.cpp | Verifier checks the expected selected inputs and replay payload. The font adapter is a separate trust boundary. |
| Resource limits and native integration | public headers, cmake/replay-native.cmake, experiments/consumer and experiments/fuzz | Fixed work and precision limits are per operation. CMake orchestrates native binaries. |
