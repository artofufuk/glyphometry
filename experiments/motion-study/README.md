Contour motion on frozen font revision pairs

From the source root, this command builds the C++20 study and verifier in a
new directory, recovers the entire paired corpus, checks the recorded
certificates, compares each row against its archived bytes, and checks the
public CLI with separate verifier processes.

```sh
cmake -DWORK="$PWD/motion-reproduction" -P experiments/motion-study/reproduce.cmake
```

Ninja, a C++20 compiler, Boost headers and CMake are required. The run uses
the included licensed fonts. It writes reports under WORK and leaves the
shipped evidence untouched. Inspect evidence/motion-study/README.md for the
selection, scope and measured results.

study.cpp obtains the ordered pairs and expected input/font digests through
the same frozen corpus reader used by the 0.5.0 experiment. For each
certified pair it serializes the full argument, sends it and the expected
input to the separately compiled verifier, then records the certificate.
With the replay command, it reconstructs inputs from the real fonts and
rechecks each recorded wire in inventory order. Rows without a certificate
carry the producer's stop and a null cost. Full regeneration checks those
stops again. For three small DejaVu specimens oracle.cpp independently tests
all permutations and all possible seams against the original directed
controls. It uses the native font reader with a separate exhaustive
optimizer and no Hungarian or dual code.
