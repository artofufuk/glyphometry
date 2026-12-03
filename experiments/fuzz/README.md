# Native input fuzz smoke

These libFuzzer drivers exercise glyphometry's own C++ code with AddressSanitizer and UndefinedBehaviorSanitizer. The font driver uses the public owning memory reader, parses the sfnt inventory and expands a bounded selection of GIDs. The verifier driver takes input JSON on its first line and evidence JSON on the remaining lines. The seeds exercise an inside/outside witness, a representation proof, the fused-cedilla area certificate, squared trace distance and vertical clearance. Each must pass the independent verifier with the same limits before mutation. The role driver uses the profile command's byte-limited JSON and contour-partition parser, with complete, missing and malformed assignments reachable. Its fixed profile role setup has four contours and GID 152. Each byte stream also goes through the two-font component-manifest parser, seeded with the controlled Ö mapping. The full profile measurement pipeline is covered by the profile replay test.

## Reproduce

The compiler must provide libFuzzer and its ASan and UBSan runtimes. On the recorded arm64 Mac the Homebrew LLVM compiler provided these runtimes. Run these commands from the source root.

```sh
cmake -S . -B build-fuzz -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_CXX_COMPILER=/opt/homebrew/opt/llvm/bin/clang++ \
  -DBUILD_TESTING=OFF -DGLYPHOMETRY_BUILD_CLI=OFF \
  -DGLYPHOMETRY_BUILD_BENCHMARK=OFF -DGLYPHOMETRY_BUILD_FUZZ=ON
cmake --build build-fuzz --target fuzz_parser fuzz_role fuzz_verifier fuzz_verifier_seed
cmake -DBIN="$PWD/build-fuzz" -DOUT="$PWD/fuzz-run" -P experiments/fuzz/smoke.cmake
```

Use a fresh output directory for each run. Each target starts with its fixed seed files and random seed 20261203. The script caps each run at 2000 executions, 10 seconds per input and a 1024 MiB process RSS limit. Parser inputs are capped at 65536 bytes. Role and verifier inputs are capped at 16384 bytes. The verifier additionally bounds JSON nodes, segments, pieces, winding visits and input number size. The harness stores mutations and complete runtime logs in the run directory. Production builds omit libFuzzer and sanitizers by default. This smoke samples a small part of the input space.

## Recorded run

The recorded platform was macOS 26.5.2 arm64 with Homebrew Clang/libFuzzer 22.1.8. All three targets reached 2000 executions with zero sanitizer findings in this run. The complete libFuzzer logs retain coverage counters, seed counts, timings and final process RSS. The run-directory prefix in the logs is shortened to `fuzz-run`.

- [Font reader log](logs/parser.log)
- [Profile role-manifest log](logs/role.log)
- [Certificate verifier log](logs/verifier.log)
