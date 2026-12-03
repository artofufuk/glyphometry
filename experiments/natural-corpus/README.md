# Reproduce the paired natural corpus benchmark

Use two independent Release builds and the frozen 0.5.0 source archive identified in `evidence/natural-corpus/protocol.json`. The example uses a single-config CMake generator. Set `frozen` to the extracted directory containing its CMakeLists.txt. Set `source` to the candidate source directory. Keep the build and results directories outside both trees.

```sh
source="$PWD"
frozen=/absolute/path/to/extracted/glyphometry-0.5.0
trial=/absolute/path/to/new/corpus-run
cmake -S "$frozen" -B "$trial/old" -DCMAKE_BUILD_TYPE=Release
cmake --build "$trial/old" --target glyphometry glyphometry_verify --parallel 4
cmake -S "$source" -B "$trial/new" -DCMAKE_BUILD_TYPE=Release
cmake --build "$trial/new" --target glyphometry_cli glyphometry-natural-corpus glyphometry-natural-pair --parallel 4
cmake -S "$source/experiments/natural-corpus" -B "$trial/controls" \
  -DCMAKE_BUILD_TYPE=Release -DFROZEN_SOURCE="$frozen" -DFROZEN_BUILD="$trial/old"
cmake --build "$trial/controls" --parallel 4
cmake -DSOURCE="$source" -DFROZEN_SOURCE="$frozen" \
  -DFROZEN="$trial/controls/natural-frozen" -DDIAGNOSE="$trial/controls/natural-diagnose" \
  -DGRID="$trial/controls/natural-grid-control" \
  -DRUNNER="$trial/new/glyphometry-natural-corpus" -DPAIR="$trial/new/glyphometry-natural-pair" \
  -DCLI="$trial/new/glyphometry" -DVERIFY="$trial/old/glyphometry-verify" \
  -DWORK="$trial/work" -DDEST="$trial/results" -P "$source/experiments/natural-corpus/run.cmake"
```

The old and new executables compile the same row harness against their respective headers and static libraries. The old-only secondary grid control recompiles the frozen geometry translation unit after verifying its hash and replacing its intrinsic 100-cell admission threshold with 65,536. Full matched key sets, canonical raw snapshot hashes, deterministic allowances and live default CLI decisions must agree with the comparison cohort. Every conclusive case has independent replay status. The pairing program keeps any verifier rejection visible in its output and returns failure.

The standalone replay script launches the frozen verifier separately on each primary difference claim using the logical GID pair and mapping from the old inventory. Each compressed proof/input bundle can also be replayed directly with `glyphometry-verify INPUTS.json PROOF.json`. Raw runs contain candidate wire sidecars, including the ablations. The paired row files include their checksums, witness points and signed windings. See `evidence/natural-corpus/README.md` for the observed census, operating costs and evidence index.
