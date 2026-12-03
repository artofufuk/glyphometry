Package validation

The files in this directory record the 0.6.1 local run on Apple Silicon.
Published transcripts use <workspace> and neutral build-directory names.
The original evidence/motion-study and evidence/motion-release directories
belong to 0.6.0.

consumer/current/matrix.tsv relates each external test to its earlier and
current output. The three logs one directory above that table contain the
original configuration or link failure. Use tests/packaging/check.cmake to
run the new-package checks with an external CMake consumer.

archived-verdicts.tsv contains one line per independently replayed packet.
The preceding and current verifiers returned identical lines. The source
distribution includes tests/packaging/replay-certificates.cmake for this
check. weighted-cases.log compares the five freshly generated sets of JSON
files with their saved originals.

binary-path-check.txt lists the installed commands and static archives that
were inspected for the absolute source and build path. Source comments and
code were inspected separately. Font notices retain their recorded text. Historical logs preserve
verdicts and measurements with machine-specific paths shortened.
