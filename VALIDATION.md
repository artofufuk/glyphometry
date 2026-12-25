# glyphometry 0.37.0 development checks

All 136 Release tests passed on macOS arm64 with Apple Clang 17,
Boost 1.92 and OpenSSL 4.1.0, including the shared C API and experiments.
Six installed SDK configurations passed seven consumer checks.
A second build with Clang 22.1.8 and OpenSSL 3.6.3 passed 18 focused
checks under AddressSanitizer and UndefinedBehaviorSanitizer with leak
detection disabled.

The [workflow tests](tests/unit/design_workflow_test.cpp) check the
three export formats, a staged preflight, missing fields, superseded
proposals, cross-project mixups, reloading, undo and redo. The
[discovery checks](tests/cli/profile.cmake) compare live tools and
prompts with the local catalogue, both MCP negotiation paths and the
profile counts in the task guide. They cover studio, studio-checked,
studio-tyq, proof-only and approved-preview.

A separate local stdio client started two fresh checked servers using
the [example configuration](examples/mcp/stdio.json). It opened the
design from the [studio example](examples/typeface/studio.json),
staged its edits, reviewed and preflighted all three files and committed
the proposal. The client decoded each resource and independently
recomputed SHA-256 over the bytes and both manifest representations.
Both runs had identical content and distinct session manifests.

~~~text
font.ttf       1612 bytes
project.json   2416 bytes
source.ufoz   11035 bytes
contentSha256 305078d00001784529ec710ae488bc8f04c8730590391bcf7e118ba2631da04b
~~~

The same client saw STALE_REVISION before commit, STALE_PROPOSAL for
an unknown proposal and MANIFEST_MISMATCH for a changed or previous
session digest. Each error response contained no files.

## Refactoring and root finding

The geometry, shaping, font writing and MCP code was reorganized; five
wrong results and a crash were fixed. Every step was compared with the
revision before it on Linux x86-64 with GCC 13:

- About 17,200 lines of results from the public C++ API and 78 runs of the
  command line programs. The differences are those of the fixes listed in
  the [changes](docs/changes.md).
- 80,000 random polynomials of degree 1 to 10, with repeated, dyadic and
  rational roots, gave the same exact roots and enclosures after the root
  search moved from fractions to integers.
- 2,700 random clearances of font glyphs and curved shapes gave the same
  bounds, visited cells, locations and certificates.
- 60,000 random runs of glyphs in six fonts, and 8,400 with damaged layout
  tables, were shaped the same but for one: a font with a damaged Coverage
  table that was refused before and is shaped now.
- 120,000 random GSUB tables with nested contextual rules, deletions,
  insertions, ligatures and missing ClassDefs gave the same glyphs and
  clusters, or the same error.
- 1,000 random proofs of four fonts gave the same PNG and SVG bytes.
- 200 random MCP sessions of 120 frames got the same 21,390 replies, and
  12,200 calls in 200 random editing sessions the same results, except in
  three sessions that the boolean fix changes.

Of 17,717 random boolean operations on curved outlines all have the
winding of their inputs at sampled points. Before the fix 8 of 2,712 did
not. The Unicode range bits agree with fontTools 4.69.1 for every scalar
value.

The fuzz targets for fonts, shaping, outlines and the MCP server each ran
for a minute under AddressSanitizer and UndefinedBehaviorSanitizer, 110,152
inputs in total, without a finding. A later run of the shaping target
found a damaged font that raised the wrong exception; after the fix
another 865,781 inputs gave no finding.

All 133 tests pass with GCC 13 in the release build and with Clang 18 under
AddressSanitizer and UndefinedBehaviorSanitizer. The editor, grid, anchor,
plugin and MCP transport tests also pass under ThreadSanitizer. The checks
of installed packages, FreeType outlines, shapes, ink and production cases
pass in the release build. The two TTS tests need OpenSSL 3.2 and were not
run, and neither was macOS.

## Layout, color and subsets against other engines

Checked on Linux x86-64 with GCC 13 against HarfBuzz 12.1 (uharfbuzz 0.53),
fontTools 4.69.1 and fontkit 3.1.1, on 25 December 2026:

- 1,380 random sequences of common letters and marks in 23 fonts of 16
  scripts: `Shaper` gave the glyphs and positions of HarfBuzz for all,
  fontkit for 1,321. On 181 real words the counts are 181 and 180. A line of
  64 Latin glyphs took 31 microseconds, against 454 in fontkit and 4 in
  HarfBuzz.
- 200 random texts in each of 188 Noto fonts gave the results of HarfBuzz,
  but for two Syriac texts with an abbreviation mark. 1,200 more in each,
  with random features, differed in nine texts outside Syriac: joiners
  beside features set by hand, or marks before any letter.
- 400 random texts in each of 16 fonts with `morx`, 14 of them tests of
  Unicode, gave the results of HarfBuzz.
- Palettes, layers and paints of 10 fonts, some at several locations of
  their axes, and 7,507 emoji pictures of two fonts equal those HarfBuzz
  reads. Two emoji differ, since HarfBuzz stops after 2,048 paints. Negative
  radii of gradients are zero here and negative there. SVG documents equal
  those fontTools reads.
- Four random subsets of each of 231 font files gave the outlines, advances
  and shaped text of the full font in HarfBuzz, at random locations of
  variable fonts, and could be read by fontTools.
- 45,850 calls on 8,750 copies of 18 fonts with random damage to their
  tables ran under AddressSanitizer and UndefinedBehaviorSanitizer with
  Clang 18 without a finding. The fuzz targets for fonts, which now read
  colors too, and for shaping ran 1,609,399 inputs without one.

HarfBuzz 15.0 places some stacked marks elsewhere than versions 8.3 to 12.1
do; the shaper follows the older ones. macOS was not tried.

## Brotli decoding

The [Brotli decoder](src/font/brotli.cpp) was checked on Linux x86-64
with GCC 13 against the reference decoder (Python brotli 1.2.1):

- 3,840 streams from the reference encoder agreed byte for byte: empty,
  random, repetitive, UTF-8 text and font data up to 5.8 MB, at nine
  qualities from 0 to 11, windows from 1 KiB to 16 MiB and the generic,
  text and font modes.
- All 10,016 tested pairs of dictionary word and transform decoded the
  same: four words of each length from 4 to 24 with all 121 transforms.
- 24,000 streams with flipped, replaced, inserted or deleted bytes, or
  cut short, ran under AddressSanitizer and UndefinedBehaviorSanitizer.
  The decoder accepted exactly the streams the reference accepted, with
  the same output, and rejected the rest.

On a 5.8 MB mix of source code and TrueType fonts, decoding took 27 to
31 ms at quality 5 and at quality 11, about 190 MB/s. The reference C
decoder took 19 and 24 ms on the same machine.

## WOFF2 reading

The [WOFF2 reader](src/font/woff2.cpp) was compared with fontTools
4.69.1 on 54 files that fontTools made from the TrueType and CFF
fixtures: with the default transforms, with the hmtx transform, with no
transforms, and with the overlap flag on a third of Raleway's glyphs.
For 50 of them every table other than glyf, loca and the head checksum
was identical to what fontTools decoded, and every glyph had the same
contours, points, flags, instructions, components and bounding box.
fontTools could not parse the maxp of the other four sources; stored
without transforms, they decoded to exactly the tables in the file. fontTools cannot
write WOFF2 collections, so two collections were built from its files,
sharing tables; each face matched the same font decoded alone.

4,200 files with damaged glyf, hmtx or other tables, compressed again,
ran under AddressSanitizer and UndefinedBehaviorSanitizer without a
fault. Decoding DejaVu Sans (257 KB WOFF2, 757 KB TrueType) took 17 ms
including process start, against 470 ms for fontTools in Python.

## Text shaping

`Shaper` (`src/shaping/shaper.cpp`) was checked against HarfBuzz 11 on 982
runs of Latin, Turkish and Vietnamese text across 88 fonts (fixtures and
a Debian font set), matching glyphs, advances and offsets. `shaper_test`
covers real-font runs (`DejaVuSans-2.35.ttf`, `Raleway.ttf`,
`AtkinsonHyperlegible-Regular.ttf`), empty-feature and bare-table paths,
300 randomly damaged copies of `GSUB`, `GPOS` and `GDEF`, and synthetic
regression cases for nested contextual deletion/ligature index shifting
and optional null `ClassDef` offsets under AddressSanitizer and
UndefinedBehaviorSanitizer (Clang 22.1.8).

# glyphometry 0.36.0 development checks

All 132 Release tests passed locally on macOS arm64 with Apple Clang 17,
Boost 1.92 and OpenSSL 4.1.0. Experiments and the shared C API were
enabled. With Clang 22.1.8 and OpenSSL 3.6.3, 14 focused tests passed
under AddressSanitizer and UndefinedBehaviorSanitizer with leak detection
disabled. Five installed client configurations exercised the SDK.

~~~sh
ctest --test-dir build --output-on-failure \
  -R '^(approval|approval_cli|ownership|ownership_vector|tts|tts_cli|tts_vector|tyq|tyq_crypto|tyq_cli|mcp_transport|mcp_describe|design_workflow|agent_docs)$'
~~~

The [approval tests](tests/unit/approval_test.cpp) check all proof
positions for tree sizes 1 through 9, 15 through 17 and 31 through 33.
They alter each byte of a five-copy list, change and truncate proofs,
swap valid copies, mix record modes and check duplicate entries,
expiry, key roles, wrong parents and replay. The [CLI checks](tests/cli/approval.cmake)
cover encrypted delivery, withdrawal and the restricted preview. They
also remove the latest signed update and check that an independent
minimum checkpoint prevents acceptance of the restored older copy.
The guarded profile rejects unbounded approvals in the CLI, MCP and
both directions of encrypted delivery.

Apple CryptoKit signed the [public example](docs/approval.md#check-the-public-example)
with disposable keys. In a separate local check, CryptoKit verified a
five-copy list produced by the C++ implementation. An iterative tree
calculation reproduced its signed root. In a live stdio session the
same preview request returned a PNG before withdrawal and an error
after updating the local store without restarting the server.

These checks cover local verification with protected state. They do
not establish that every verifier has the latest checkpoint.

# glyphometry 0.35.0 development checks

All 130 Release tests passed locally on macOS arm64 with Apple Clang 17,
Boost 1.92 and OpenSSL 4.1.0. Experiments and the shared C API were
enabled. A second build with Clang 22.1.8 and OpenSSL 3.6.3 passed 12
focused tests under AddressSanitizer and UndefinedBehaviorSanitizer
with leak detection disabled.

~~~sh
ctest --test-dir build --output-on-failure \
  -R '^(ownership|ownership_vector|tts|tts_cli|tts_vector|tyq|tyq_crypto|tyq_cli|mcp_transport|mcp_describe|design_workflow|agent_docs)$'
~~~

The [ownership test](tests/unit/ownership_test.cpp) changes one bit
per byte in the 240-byte detached record and the 1,384-byte stamped
fixture. It also checks a change that preserves the whole-font sum,
the wrong publisher, another source, the variable Raleway fixture
and detached verification for an OTF with an existing DSIG.
The [delivery tests](tests/cli/tts.cmake) check two separate issuances
of the same font, recovery of both copy IDs and receipt substitution.

In a separate local check, Apple CryptoKit verified the embedded
Ed25519 signatures from OpenSSL. OpenSSL verified three detached
signatures made with CryptoKit. The [public sample](docs/ownership.md#verify-a-public-example)
retains one such record. CoreText returned equal paths before and
after stamping at 48 points for 12 studio glyphs, 1,071 default
Raleway glyphs and seven component fixture glyphs. HarfBuzz output for
`İZ AVA` matched on each pair. These comparisons cover the tested
inputs, including missing mappings, at the stated settings.

The [MCP checks](tests/cli/ownership.cmake) exercise stdio and local
requests. The restricted profile advertises two tools and no prompts.
The standard catalogue has 22 tools and three prompts. A verified TYQ
binding adds two tools. [Studio tests](tests/unit/design_workflow_test.cpp)
cover edit cancellation, remapped references, discarded proposal reuse,
failed batches and matching or incorrect export digests. Installed
consumers exercised the TYQ ownership header, TTS, optional discovery
without OpenSSL, core-only installation, C11 bindings and the plugin host.

These checks do not constitute an independent security audit. Linux
and Windows were not exercised locally for this revision.

# glyphometry 0.34.0 development checks

On macOS arm64 with Apple Clang 17, Boost 1.92 and OpenSSL 4.1.0,
128 of 128 Release tests passed with experiments and the shared C API
enabled. A second build used Clang 22.1.8 and OpenSSL 3.6.3. Eight
focused tests passed under AddressSanitizer and UndefinedBehaviorSanitizer
with leak detection disabled. Run the focused selection with

~~~sh
ctest --test-dir build --output-on-failure \
  -R '^(tts|tts_cli|tts_vector|tyq|tyq_crypto|tyq_cli|mcp_describe|agent_docs)$'
~~~

The [delivery tests](tests/unit/tts_test.cpp) seal the same design twice
and for two recipients, then change an advance by one unit. They check
the stable source digest and distinct encapsulations. For one generated
envelope they reject every shorter prefix and change one bit in each
byte separately, recomputing the file digest each time. Other cases
cover a valid delivery from a different publisher, an incorrect signer
callback and a signed message that fails authenticated decryption.
The [CLI checks](tests/cli/tts.cmake) compare recovered Raleway TTF
and Source Code Pro OTF files byte for byte. They check the order of
public and private operations, refusal to replace outputs, archive
exclusions and separation from the MCP server.

In a separate local interoperability check, Apple CryptoKit and OpenSSL
each signed and sealed [before.ttf](fixtures/components/before.ttf).
Both opened the other's delivery and recovered all 1,128 bytes.
The [public vector](fixtures/tts/parcel.tts) is the 1,288-byte
CryptoKit output. The permanent [vector test](tests/cli/tts_vector.cmake)
checks the source and envelope digests and the Ed25519 signature without
retaining any private key. Repeat public verification with the
[sample commands](docs/tts.md#verify-a-public-sample).

The installed SDK checks passed for required and default TTS discovery,
optional crypto without OpenSSL, a C11 consumer, the plugin host, a
studio client and a core-only installation. The unbound MCP catalogue
matched 19 tools and three prompts. A verified TYQ binding advertised
21 tools. The index check resolves local paths for the published links.

These are local regression and interoperability checks. They do not
establish security against every input or constitute an independent
cryptographic audit. Linux and Windows were not tested for this revision.

# glyphometry 0.33.1 development checks

The macOS arm64 Release build used Apple Clang 17, Boost 1.92 and
OpenSSL 4.1.0. All 123 tests passed in Release and in a second build
with AddressSanitizer and UndefinedBehaviorSanitizer. Leak detection
was disabled. These checks cover this host and the listed fixtures.

## signed font checks

The [profile tests](tests/unit/tyq_profile_test.cpp) check glyphs outside
the pair program. The [publication tests](tests/unit/tyq_test.cpp)
compare 129 concurrent renders from one snapshot with fresh compiles.
They cover two GPOS pair sets, four rules and both signs of adjustment.
A separate cubic reaches a rounded minimum of -1 between grid points.
All 65 addressable sizes would pass a gap of 100, but signing refuses
that limit and accepts 99. The [curve tests](tests/unit/tyq_curve_test.cpp)
also check 4096 deterministic cases against unbounded integer de Casteljau
interpolation, including denominators in the upper half of uint32.

The [CLI tests](tests/cli/tyq.cmake) check a renamed test key at the
archive boundary and distinguish a release pin from publisher trust.
On a local pseudoterminal, 12 and 1024 byte test passwords round-tripped.
An oversized password, failed confirmation and Ctrl+C created no key.
All five cases restored terminal settings without echoing input.
A file size limit interrupted a TTF write without leaving output. Eight
simultaneous writers to one new name produced one complete TTF and seven
refusals. The Windows terminal and filesystem paths were not exercised.

Installed consumers covered required TYQ, default discovery, optional
TYQ without OpenSSL and a C11 client without either Boost or OpenSSL.
With TYQ disabled, the MCP executable had no libcrypto dependency and
reproduced the studio design's original TTF. MCP SDK 1.32.2 checked
21 tool schemas and four signed-source TTFs against saved instances.

## rendering an open publication

The [standalone driver](experiments/benchmark/tyq/main.cpp) links one
installed SDK at a time. It opens and verifies a publication once,
warms up with a complete sweep, then times rendering in memory. The
measurement includes pair evaluation and the resulting TTF allocation.
It excludes opening, verification, disk writes, shaping and rasterization.

The input was the three-pair studio example described below. Both builds
used Release settings on the same Mac. Nine trials per build alternated
the order of each pair. Each trial ran 16 sweeps of all 5377 sizes
from 12 to 96 ppem. Each TTF was 1612 bytes.

~~~text
version    median ns/render      min       max
0.33.0              1357.22  1325.09   1529.54
0.33.1               170.52   163.82    207.88
~~~

The 7.96x ratio applies to this workload. The two complete streams
matched byte for byte. The SHA-256 of the 8667724 bytes was
`adc7af3bf78262c32ab6dd60b5896302877cf48368eb92f81c27f9dc83830051`.

To repeat the comparison, [publish the example](docs/tyq.md#publish-a-design)
once, then use the same file and trusted publisher for both installations.
Set `old` and `new` to their absolute install prefixes.

~~~sh
cmake -S experiments/benchmark/tyq -B out/old -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$old"
cmake -S experiments/benchmark/tyq -B out/new -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$new"
cmake --build out/old
cmake --build out/new
for build in out/old out/new
do
    "$build/tyq-render" "$pub" trial.tyq
    "$build/tyq-render" "$pub" trial.tyq --bytes > "$build/instances.bin"
done
cmp out/old/instances.bin out/new/instances.bin
~~~

# glyphometry 0.33.0 development checks

## signed optical programs

On macOS arm64 the Release and combined AddressSanitizer and
UndefinedBehaviorSanitizer builds each passed all 122 tests. Leak
detection was disabled. A separate consumer linked the installed
`glyphometry::tyq` target and reproduced the four instances. A build
with TYQ disabled reproduced the original studio font without libcrypto.

The [TYQ tests](tests/unit/tyq_test.cpp) compare the first and middle
instances with independent compilations, visit all 5377 representable
sizes in a 12 to 96 ppem domain, and reject a one-bit change at every
byte position and truncation at every length of their test file.
A separately signed invalid program fails the geometric check even
with a valid signature. The checks also cover wrong publisher, altered
address, stale release pin, missing link and reversed history.

The [key tests](tests/unit/tyq_crypto_test.cpp) check the empty-message
Ed25519 vector from RFC 8032 and compare the publisher address with
a separate Bech32m encoder. They exercise damaged headers, salt, nonce,
ciphertext and tag, and wrong passwords. The [curve suite](tests/unit/tyq_curve_test.cpp)
covers exact half ties, irrational stationary ordinates, degree drops
and intervals whose extrema lie between sampled sizes.

For the [studio design](examples/typeface/studio.json) and its
[optical program](examples/typeface/optical.json), two linked files
were signed with one temporary identity. Each file had 1824 bytes.
The latest signature verified separately with OpenSSL pkeyutl. A stdio
client using MCP SDK 1.32.2 listed 21 tools with the publication bound.
It reproduced each CLI font byte for byte. HarfBuzz returned the
following first-glyph advances for the text AVA TO with kerning enabled.

~~~text
ppem             AV     VA     TO
  12            630    635    574
  24            613    621    566
  54            564    572    543
  96            540    550    532
~~~

The 12 ppem instance matched the starting font exactly. The all-size
horizontal lower bounds were 112 for AV, 120 for VA and 7533283/115888
for TO. These are geometric bounds for the three programmed pairs.
They do not predict the coverage of hinted pixels or identify the
person controlling a key. See [the verification model](docs/tyq.md).

# glyphometry 0.32.0 development checks

## font editing and proofing

Run the [studio recipe](examples/typeface/studio.json) in a fresh
directory. The [export test](tests/cli/studio.cmake) compares the font,
editable source, saved project and Markdown report after reopening the
project. It also checks the embedded SHA-256 values against the files.

~~~sh
build/glyphometry-mcp --request examples/typeface/studio.json --out trial
hb-shape trial/font.ttf 'AVA TO İZ' --features=kern
hb-shape trial/font.ttf 'AVA TO İZ' --features=-kern
~~~

The installed macOS arm64 build produced 11 mappings plus GID 0.
HarfBuzz returned the following first-glyph advances in design units.

~~~text
pair             AV     VA     TO
kern disabled   700    700    604
kern enabled    630    635    574

font.ttf      343ee5da3f3813ceff39045818f07a2897ac062bea1852d9c043e2d88f2aa4bb
source.ufoz   c04a9d91d5ec9a1b24c1dabd7038c9f9a2b3edd2dcc1b6744d586e6b3c07c848
~~~

The independent norad 0.16.1 reader opened the extracted UFO 3
directory. It found 11 glyphs and three kerning rows. U+0130 had two
contours, width 280 and one anchor at y = 762.

The [workflow test](tests/unit/design_workflow_test.cpp) measured the
left stem of O at y = 350 as 160 and the lower curve at x = 372 as 138.
For AV the unadjusted gap is 276. Matching NN yielded a proposed
adjustment of -160 and a horizontal lower bound of 116. Requesting a
target of 10 with minimum 50 limited the adjustment to -226. The
optical target is a heuristic. The exported font keeps the designer's
-70 for AV. A blank right glyph produced no adjustment.

An external stdio client using MCP TypeScript SDK 1.32.2 listed 19
tools and retrieved three prompts. All 19 input schemas compiled with
a draft 2020-12 validator. The client checked isolated projects, stale
proposals, undo and redo, a Raleway import at wght 500 and byte equality
between the staged PNG proof and the recipe output. The AV proposal
changed total advance from 1330 to 1240. At 24 and 128 ppem the
preview changed and the original PNG stayed byte-identical. The installed
[C11 host](examples/studio-client) used no Boost headers. It reopened
the 1612-byte font in memory and read advances of 700, 744 and 280
for A, O and İ respectively.

These checks cover a small static Latin design. They do not establish
general shaping correctness or compatibility with every font editor.
See [studio limits and proof semantics](docs/studio.md).

## local test runs

On macOS arm64, 117 tests passed in Release and 117 in a separate
AddressSanitizer and UndefinedBehaviorSanitizer build with leak
detection disabled. One earlier run timed out in `outline_math_smoke`
during concurrent builds. The same 200-input test passed in isolation
and again in the full suite with the original 300-second limit.
ThreadSanitizer ran the transport, proof and design workflow tests five
times each. All 15 runs passed. These runs do not cover every input.

The packaging checks included the core-only install, relocated CMake
consumers and the shared studio library. The C11 sample also compiled
from a freshly unpacked arm64 archive with Boost discovery disabled.
The packaged CLI reproduced all seven recipe outputs byte for byte.

# glyphometry 0.31.0 development checks

## generated typeface

The [design](examples/typeface/design.json) gives 13 mappings plus
GID 0. The encoder wrote 1580 bytes with SHA-256
`2bc1fed29f6c2d2ac8f0fde9b0b59a935ccd00c85f88df28fcc5e5fdcedad302`.
Decoding the embedded MCP resource reproduced the local export byte for
byte. The [transport tests](tests/unit/mcp_transport_test.cpp) cover
both protocol lifecycles, framing, queue limits and cancellation.

The [reader comparison](experiments/reader/typeface.cpp) matched every
decoded contour against FreeType, including the empty space and the
missing-glyph rectangle. FreeType, HarfBuzz and Core Text each returned
the expected 13 character mappings and 13 advances. This check covers
one generated font on macOS arm64. No host application or Adobe plugin
was involved.

The two [page paths](examples/typeface/drawing.json) and the equivalent
design-coordinate O yielded the same report after accounting for GID.

```text
source cubics                    8
decoded quadratics              16
stored points                   20
implied points                  12
signed area before       -1317644/5
signed area after          -263522
squared peak distance        [1,1]
mean squared distance     1261/6720
fill change upper bound  1338713/1920
```

The [transfer tests](tests/unit/transfer_integral_test.cpp) use de Casteljau
evaluation and closed Newton-Cotes quadrature to check a separate
cubic. A translated rectangle checks a tight swept-area bound when
the signed area change vanishes. See the [derivation](docs/mcp.md#interpret-a-transfer-report)
for units, correspondence and limitations.

## build checks

Release and combined AddressSanitizer and UndefinedBehaviorSanitizer
builds each passed 111 tests with experiments and the shared library
enabled. The MCP transport passed ten consecutive ThreadSanitizer
runs. All 26 packaging checks passed. The shared library retained
all 84 C symbols from 0.30.0 and added five typeface functions.
An editor test compiled against the 0.30.0 headers passed with the
new library.

# glyphometry 0.30.0 development checks

## variable node preview

The [join check](docs/variation-join.md) takes a glyph, a contour, an
outgoing segment and an axis box. The sample host calls the C11 check
before loading the removal module. The host only previews the lower
corner of a successful request. It does not write font files.

In Raleway glyph 555, contour 0, segment 1, the drawings at weights 100
and 900 pass together at a cut of 1/2. Checking the full interval finds
a counterexample at weight 500 (normalized 3277/8192). The rejection
test deliberately passes a nonexistent module path. Processing succeeds
without trying to load the module.

The two-axis test stem has a straight top edge at all four corners.
At weight 800 and width 112.5 an intermediate tuple displaces its
middle point. The [box tests](tests/unit/variation_join_box_test.cpp)
also cover a flat axis map, a translated component, a late work stop
and a one-sided jump outside the requested slice.

## corpus replay

On macOS arm64 we scanned every join of every contour with at least two
segments in the [18 original](experiments/variation/lattice-fonts.txt)
and [12 additional](experiments/variation/box-fonts.txt) variable
TrueType fonts. Each request spanned all reachable axes.

```text
font set              seams     local rejection    cut conflict    merge    limited
30 pinned fonts     1443823             1443419             333       71          0
Raleway               27655               27651               4        0          0
```

Each rejection records the first obstacle encountered. A different
traversal can change which obstacle is reported. A local rejection
means one vertex lacks a rational split. A cut conflict identifies two
vertices that require different splits.

The [replay program](experiments/reader/variation_join.cpp) elevates
lines to quadratics, recovers the cut from the incident controls and
checks both reconstructions of the parent control. At a stationary
join it checks a squared ratio. It replays the returned witness or
witness pair for a rejection. For an acceptance it visits the full
product of per-axis breaks and one extra position. This calculation
uses the same glyph decoder and rational arithmetic as the solver.
All decisions matched. This comparison cannot detect a shared decoding
error.

The [71 accepted selections](experiments/reader/variation-joins.txt)
come from eight families. There were 69 cuts at 1/2, one at 5/9 and
one at 18/19. Each selection produced a preview with one fewer anchor
and revision 1. These are individual proposals. They have not been
applied in sequence or serialized to a new font.

## reproduce the scan

The optional experiments build needs FreeType. The script downloads
the pinned inputs into WORK if missing and verifies their SHA-256
digests. The module argument must identify a trusted local build.
The example uses a single-configuration generator on macOS or Linux.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_EXPERIMENTS=ON
cmake --build build --parallel 3 --target reader_variation_join glyphometry-host gm_remove_node
plugins="$PWD/build/examples/native-plugins"
build/reader_variation_join --all fixtures/raleway/source/Raleway.ttf
cmake -DREADER="$PWD/build/reader_variation_join" -DWORK="$PWD/build/join-fonts" \
  -DHOST="$plugins/glyphometry-host" -DMODULE="$plugins/gm_remove_node.so" \
  -DEXHAUSTIVE=ON -P experiments/reader/variation_join.cmake
```

Omit HOST and MODULE for geometry alone. Without EXHAUSTIVE, the
program filters at the default drawing and also checks one unfiltered
seam per eligible glyph. The shorter run replayed 41,524 decisions
and returned the same 71 proposals.

## build and compatibility

The Release and combined AddressSanitizer and UndefinedBehaviorSanitizer
builds each passed 104 tests on macOS arm64. A separate ThreadSanitizer
build passed eight selected tests including fixture creation. The
editor concurrency test passed another 20 runs. All 26 packaging checks
passed. The shared library retained all 83 exported C symbols from
0.29.0 and added `gm_font_check_join`. An editor client built with
0.29.0 headers passed with the new library. The previous removal
module ran in the new host on Lora and previewed 215 to 214 anchors
at the lower corner of the full weight range.

These local tests cover the sample host. They do not establish
third-party editor compatibility, file round-trip fidelity or latency
under an interactive workload.

## glyphometry 0.29.0 development checks

## editor transactions

The C11 [sample host](examples/native-plugins/host.c) loads a module,
requests a preview and unloads the module before reading the findings
or committing the edit. Tests use two cubic arches of opposite heights
with a node at the midpoint of each arch.

```text
remove_node    recovered t = 1/2 and reduced both contours from 3 to 2 anchors
grid_fit       stored 8 points per master and implied 5 at one unit of tolerance
inspect        reported zero area and two control collapses at t = 1/2
```

The two edits finished at revision 4 after commit, undo and redo.
Inspection left the original revision unchanged. The [C tests](tests/unit/editor_test.c)
also check truncated descriptors, incomplete edits, incompatible
topology, errors ignored by a plugin, invalid finding indices, rollback,
cancellation, bounded history and cross-document commits.

In the [concurrency test](tests/unit/editor_concurrency_test.cpp),
eight threads race to publish one preview. One succeeds and seven
observe a stale revision. A second test pauses a worker while the host
replaces the drawing. Undo restores the previous geometry but the old
preview stays invalid. The Release run passed 100 repetitions.

On macOS arm64, the 0.29.0 shared library exported all 52 C symbols
from 0.28.0 and 31 additional C symbols. A client built against the old
C header passed the static and variable font tests with the new shared
library. The three C modules linked only to the system runtime. The
[packaging test](tests/packaging/check.cmake) builds them against a
relocated core-only installation with Boost discovery disabled. It also
runs the C host against a relocated shared library.

The Release and combined AddressSanitizer and UndefinedBehaviorSanitizer
builds each passed all 98 tests with the shared C library and experiments
enabled. A separate LLVM 22 ThreadSanitizer build ran the static editor,
grid, anchor, inverse subdivision and three plugin tests. The editor
concurrency test passed another 20 repetitions in that build. These are
local arm64 results. The sanitizer runs exercise specific paths and do
not establish absence of defects on other inputs or platforms.

## editor geometry

These checks used the same three CFF fonts and DejaVu Sans 2.36 as the
[conversion study](#rounding-outlines). Empty glyphs count toward the
inventory and have no segment to subdivide.

```text
font                 glyphs    anchors    split pairs    grid points    implied
Source Code Pro        1568      23884           1561          43026      14774
Source Sans 3          2478      41697           2469          77591      25737
Source Serif 4         1464      32233           1453          56492      16287
DejaVu Sans 2.36       6253     149683           6190         192968      32154
total                 11763     247497          11673         370077      88952
```

- [Anchor replay](experiments/reader/anchor_roundtrip.c) exported each
  contour with exact binary64 conversion, imported it again and compared
  the path callbacks in order. No coordinates or segment types differed.
- [Inverse subdivision](experiments/reader/unsubdivide.cpp) selected a
  segment in each nonempty glyph and made a second master by rational
  affine transformation. Endpoint values and tangents determined the
  split pieces independently of the recovery code. All 11,673 pairs
  recovered the original controls and cut parameter, including 5,838
  cases at the contour start. The second masters are synthetic.
- [Grid replay](experiments/reader/grid_roundtrip.c) expanded the stored
  points independently, compared the decoded anchors and repeated the
  export with zero grid tolerance. Stored coordinates, on-curve flags
  and implied counts agreed across 27,040 contours.

## reproduce the editor checks

Use the [native build instructions](docs/native-plugins.md#build-the-example)
for the installed example. The corpus checks require the optional
experiments build, including the FreeType development files. The
conversion script checks pinned font hashes before use.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_SHARED_C_API=ON -DGLYPHOMETRY_BUILD_EXPERIMENTS=ON
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
ctest --test-dir build -R '^editor_concurrency$' --repeat until-fail:100
cmake -DBIN="$PWD/build" -DWORK="$PWD/build/fonts" -P experiments/conversion/reproduce.cmake
for tool in reader_anchor_roundtrip reader_unsubdivide reader_grid_roundtrip
do
    "build/$tool" build/fonts/*-Regular.otf fixtures/historical/DejaVuSans-2.36.ttf
done
```

For a separate ThreadSanitizer build, choose a Clang toolchain with
the corresponding runtime. Leave the shared library off here to
exercise the statically linked host.

```sh
flags="-O1 -g -fsanitize=thread -fno-omit-frame-pointer"
cmake -S . -B build-thread -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_C_FLAGS_RELWITHDEBINFO="$flags" -DCMAKE_CXX_FLAGS_RELWITHDEBINFO="$flags"
cmake --build build-thread --parallel 3 --target editor_concurrency_test editor_test \
    grid_test anchors_test unsubdivide_test mcp_transport_test make_variable_font \
    gm_inspect gm_remove_node gm_grid_fit glyphometry-host
ctest --test-dir build-thread -R '^(editor|grid|anchors|unsubdivide|mcp_transport|variable_fixture|plugin_.*)$' --output-on-failure
ctest --test-dir build-thread -R '^editor_concurrency$' --repeat until-fail:20 --output-on-failure
```

## glyphometry 0.28.0 development checks

## rounding outlines

How many points can be omitted while keeping every rounded piece within
one design unit of its source? The [conversion example](examples/outline-conversion)
uses a quarter unit before rounding and one unit afterwards. The error
is Euclidean distance at corresponding parameters. Each font is treated
as a separate, single master. Counts include empty glyphs.

```text
font                glyphs   pieces   explicit   exact   planned
Source Code Pro       1568    35975      57800   53366     43026
Source Sans 3         2478    63631     103328   95726     77591
Source Serif 4        1464    45941      72779   68819     56492
CFF total             5510   145547     233907  217911    177109

DejaVu Sans 2.36      6253   149683     225122  215810    192968
```

All three point counts use the same partition and rounded handles.
`explicit` stores every node. `exact` omits a node only if its rounded
position coincides with the midpoint of adjacent rounded handles.
`planned` allows a node to move to that midpoint if both incident
curves remain within the bound. This removed 40,802 additional points
(18.72%) in the three CFF fonts. These counts describe flattened
outlines. Component reuse, instructions, variation data and binary
compression affect file size separately.

The [replay](experiments/conversion/check.cpp) reads the emitted point
lists, including wraparound joins. It evaluates the difference from the
original at thirds and inverts the cubic Bernstein evaluation matrix.
Four values determine the entire residual polynomial of degree at most
three. Acceptance requires a bound on the full interval. The replay
uses convex hulls, Bernstein coefficients of squared distance and exact
bisection. Exhausting the subdivision depth fails the run. All 295,230
pieces passed. The replay shares the font reader and rational evaluation
with the planner and uses a different error test.

## shared masters

The [partition test](tests/unit/quadratic_plan_test.cpp) compares 875
budget queries with exhaustive allocations. The [point test](tests/unit/truetype_oracle_test.cpp)
enumerates 70,784 masks in 1,694 queries on 242 sets of two to four
masters. An independent integer calculation checks each contour in
eighths of a design unit. Of 841 feasible queries, all matched an
optimal mask. Of the 853 infeasible ones, 13 admit a solution in each
master separately but no common solution. A [cubic test](tests/unit/truetype_plan_test.cpp)
checks tolerance 20/9 and perturbations of 2⁻¹²⁰ at an interior extremum.

## reproduce the conversion

The optional build needs FreeType. The script retrieves the three CFF
files from the [pinned revisions](experiments/variation/nominal-fonts.txt)
and checks SHA-256 before use. It also accepts an existing directory
containing those files. DejaVu Sans ships in the repository.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_EXPERIMENTS=ON
cmake --build build --parallel 3
ctest --test-dir build -V -R 'quadratic_plan|truetype_|conversion_replay|reader_point_attachments'
cmake -DBIN="$PWD/build" -DWORK="$PWD/build/fonts" -P experiments/conversion/reproduce.cmake
cmake --install build --prefix "$PWD/build/install"
cmake -S examples/outline-conversion -B build/example -DCMAKE_PREFIX_PATH="$PWD/build/install"
cmake --build build/example
build/example/outline_conversion build/fonts/*-Regular.otf
```

For [component attachments](docs/experiments.md#font-reader-and-fill-comparison)
the FreeType 2.15.0 comparison passed 1,350 generated composites and
21 fixture glyphs. A separate inventory matched 13,687 glyphs from six
files. These checks compare unhinted geometry in design coordinates.

## glyphometry 0.27.0 validation

## one weight

Given known glyph IDs and one normalized weight, open a fresh reader
on borrowed bytes, measure the stored control points, close the reader
and compute outward-rounded 32 ppem slots. The new [batch query](docs/fixed-font.md#measuring-a-batch)
shares work buffers across the glyphs. The direct query calls `draw`
and `control_bounds` separately for each glyph.

The test uses 252 font and glyph pairs from the same 30 variable
TrueType fonts as in 0.26.0. The weight tick is +8192, or -8192 when
the default is at the maximum. Other axes stay at their defaults.

```text
paired median reference time / glyphometry time and fonts won
query                     FreeType          HarfBuzz          Skrifa
0.26.0 direct          2.014 30/30      0.788  0/30      0.521  0/30
0.27.0 direct          2.925 30/30      1.186 30/30      0.778  0/30
0.27.0 batch           4.564 30/30      1.813 30/30      1.175 30/30
```

Each row measures all four libraries in the same process. A ratio
above one favours Glyphometry. Each font has a warm-up followed by
24 timed rounds in balanced order per process. Five processes give
120 samples per method and font. The process order changes between
passes. Each ratio is the median across fonts of reference time
divided by Glyphometry time, using the median of each font's samples.

In the primary batch trial each of the 150 font and process pairs
had a lower median time than all three references. The smallest
pooled margin against Skrifa was a ratio of 1.026. An earlier batch
pilot during concurrent builds had a median ratio of 1.118 against
Skrifa with 29 of 30 fonts and 132 of 150 font and process pairs
faster. Its raw logs are supplied separately under `timing/under-load`.

Raw 26.6 control boxes matched FreeType and Skrifa on every query.
HarfBuzz native extents differed on 54 pairs by up to 32 ticks. The
final pixel boxes matched across all four engines at 32, 48 and 64
ppem. Only 32 ppem was timed. These measurements omit shaping, tight
quadratic bounds, hinting and rasterization. The slot agreement is
specific to these inputs and sizes.

## opening a full variable reader

The [full reader](docs/font-access.md#choose-who-owns-the-bytes)
opens the same 30 fonts. Open reads the glyph count. Inspect adds
the nominal glyph ID for U+0041 and the axis count. Each result must
agree. Both tasks include construction through the final read. The
archive also reports times including destruction. The libraries have
different validation policies. Opening a reader does not decode all
glyphs or materialize all names.

```text
paired median FreeType time / glyphometry time and fonts won
glyphometry source     FreeType source           open            inspect
mapped file            native file           1.0365 22/30    1.057 23/30
borrowed bytes         native memory         1.1796 20/30    1.252 23/30
file snapshot          native file           0.821  2/30    0.823  2/30
memory snapshot        native memory         0.491  1/30    0.536  1/30
file snapshot          file snapshot         1.023 21/30    1.039 24/30
memory snapshot        memory snapshot       1.086 22/30    1.107 24/30
```

For the same full-reader comparison, the 0.26.0 mapped file ratio
was 0.966 with 9 of 30 wins. The 0.26.0 borrowed memory ratio was
0.864 with 4 of 30 wins. In 0.27.0 the default owning file constructor
still took longer than native FreeType opening on 28 of 30 fonts.

File data was warm. Native FreeType file and memory rows use
`FT_New_Face` and `FT_New_Memory_Face`. Mapping requires an immutable
file. Borrowing requires live immutable bytes. The ordinary owning
constructors take a private copy. The last two rows measure an
application that needs an independent snapshot in both cases. They
charge FreeType for the same read or copy helper before opening the
resulting memory face. All four opening methods run in all 24 orders
per input and pass. The small differences can change with system load.

## repeated measurements

Separate trials repeat the 0.26.0 protocol from one through 1025 weight
positions, with three processes and eight measured rounds per font.
At multiple positions the driver compiles each glyph once per trial
and then evaluates it at each tick. The file test opens a warm file
using each library's own API. The Skrifa trial uses borrowed memory.

```text
paired median reference time / glyphometry time
source    positions     FreeType     HarfBuzz draw     HarfBuzz extents     Skrifa
memory            1        4.456             2.118                1.687      1.109
memory           17        3.929             3.365                2.154      1.965
memory           65        5.882             5.123                3.350      2.904
memory          257        6.974             6.288                4.087      3.412
memory         1025        7.289             6.618                4.165      3.543
file              1        1.604             1.162                1.087          -
file             17        2.716             2.286                1.640          -
file             65        4.639             4.138                2.769          -
file            257        6.359             5.670                3.762          -
file           1025        6.862             6.115                4.064          -
```

The separate two-engine Skrifa test alternates the starting engine.
With 24 samples per font it favoured the batch on 27 of 30 fonts at
one position, with a median ratio of 1.109. The five-pass four-engine
trial above used 120 samples per font. Small leads can change across
these schedules. At 17 or more positions every listed comparison
favoured Glyphometry on all 30 fonts. Across the five schedules all
343980 raw boxes agreed with both FreeType and Skrifa. Final slots
agreed at all three tested sizes across all measured engines.

All timings are local to macOS arm64 with Apple Clang 17, FreeType
2.15.0, HarfBuzz 15.2.0 and Skrifa 0.40.0. The Rust adapter is confined
to the comparison download. The C++20 library has no Rust dependency.

## drawing checks

A second program visited all 103567 glyph IDs in the 30 fonts and
face zero of the Noto Sans CJK variable TrueType collection. It ran
856144 queries with repeated IDs, four normalized locations and two
grid scales. Some locations coincide. The streamed and compiled paths
agreed with FreeType on 69663800 stored points, their tags and 7174040
contour ends. Both batch results matched on all queries.

For control boxes the reference is `FT_Outline_Get_CBox`. For tight
trace bounds, decompose the outline at double resolution to preserve
implied half ticks. For a quadratic with signed distances a, b and c
from one edge, containment requires a and c nonnegative and either
b nonnegative or b squared at most a times c. Check every edge and
require containment to fail after moving any edge one tick inward.
The separate character lookup check covered 80068608 Unicode scalar
queries across 72 faces with FreeType and HarfBuzz.

## moving atlas origins

[Slot placement](docs/placement.md#moving-a-limited-number-of-atlas-slots)
keeps endpoint frames and uses a uniform margin. Scale both frames
and full-axis envelopes outwards to pixels before solving. A renderer
compensates each move at lookup. The three full-axis reports reproduced
the 0.26.0 JSON byte for byte.

At 64 ppem, moving just Raleway glyph 1043 one pixel right reduces the
margin from two pixels to one across all 1060 nonempty slots. The sum
of padded rectangle areas falls from 2279159 to 2089197 square pixels
(8.335 percent). At 128 ppem it falls by 4.341 percent. Raleway at
16, 32 and 48 ppem and the five tested sizes of Fraunces and Source
Sans 3 needed no moves. These areas precede packing, filtering and
rasterization. The 0.26.0 area experiment uses a different rounding
order and permits individual margins.

An independent search tried 23096302 translations across 25000
generated sets, checking the chosen moves and minimum padding for
124875 move budgets. All results matched. A second search checked
the three real fonts on the original grid and at five pixel sizes.

## reproduction

The [validation archive](https://github.com/artofufuk/glyphometry/releases/download/v0.27.0/glyphometry-0.27.0-validation.zip)
includes the comparison drivers, raw durations, per-font results,
font manifests, replay programs and local test logs. Start with
README.txt. Recompute the timing summaries with a C++20 compiler
without downloading fonts or installing the reference libraries.

## glyphometry 0.26.0 validation

## full slider coverage

The [atlas planner](docs/atlas.md) gives each glyph the smallest
rectangle enclosing the drawings at the two weight extremes. It checks
all reachable user settings with other axes at default. Each margin
below is the least uniform expansion, in font units per edge, that
contains every unhinted quadratic trace on the 26.6 grid.

```text
font           glyphs    affected     margin   limiting glyph and edge    bands
Raleway          1071          84     609/32   1043 left                   511
Fraunces          698          20      49/64     79 left                    31
Source Sans 3    2478         174          8    479 bottom                 498
```

The weights cover 100 through 900 for Raleway and Fraunces and 200
through 900 for Source Sans 3. Each input has 16385 reachable ticks.
The three scans represent 69587095 glyph and tick pairs. The bands
column counts changes to the optimum as the padding budget increases.
For Raleway the 52428801 signed 16.16 settings collapse into 883 runs
of constant cost and witness. At zero additional padding the longest
safe interval covers just 16400 consecutive settings.

We compared the endpoint frames and full envelopes with the published
0.25.0 clip reports for all 4247 glyphs. For each of the 278 affected
glyphs an independent checker loaded FreeType outlines at every
reachable tick, giving 4555030 drawings. It doubled coordinates before
decomposition and tested the sign of quadratic edge slack in Bernstein
form. It checked the padding, glyph and side and recomputed the optimal
bands by scanning every distinct price. The [unit tests](tests/unit/atlas_test.cpp)
also compare small design spaces with every possible interval by
direct enumeration. A separate check compared 262144 nine-cell
sequences with unequal widths and four prices, including UINT64_MAX.

## sampled control boxes

This separate timing task uses known glyph IDs and normalized positions.
For each of 30 variable TrueType fonts, open the face, obtain control
boxes at the sampled weights, take the union per glyph, round outwards
to integer pixels at 32 ppem and release the face. There are 252
font and glyph pairs. The single position is nonzero. Longer schedules
include both endpoints. No hinting, shaping or rasterization is applied.
Sampling controls does not establish tight bounds between samples.

```text
borrowed memory, paired median reference time / glyphometry time
positions       FreeType    HarfBuzz draw    HarfBuzz extents    Skrifa
        1          1.987            0.941               0.747     0.495
       17          3.912            3.334               2.196     1.936
       65          5.843            5.189               3.342     2.834
      257          6.887            6.204               3.934     3.291
     1025          7.088            6.424               4.098     3.514
```

A ratio above one favours Glyphometry. At 17, 65, 257 and 1025
positions its per-font median was lower for all 30 fonts against
each reference. For a single location Skrifa and HarfBuzz native
extents were faster on all 30. In the separate file-backed test with a
warm cache, at 1025 positions the median ratios were 6.745 for
FreeType, 6.124 for HarfBuzz drawing and 4.000 for HarfBuzz extents.
At one location the corresponding ratios were 1.369, 0.964 and 0.892.

Across the five schedules the 343980 raw control boxes matched FreeType
and Skrifa exactly. HarfBuzz draw differed in 30626 boxes and native
extents differed in 221060. Maximum differences were 32 and 33 grid
steps respectively, at 64 steps per font unit. These are distinct
rounding and outline conventions. All four libraries produced the
same 1260 final pixel slots at each of 32, 48 and 64 ppem. Only 32
ppem was timed. Agreement on these inputs and sizes does not imply
agreement for arbitrary scales.

The timings used macOS arm64, Apple Clang 17, FreeType 2.15.0,
HarfBuzz 15.2.0 and Skrifa 0.40.0. The FreeType and HarfBuzz trials
use balanced four-method order. The Skrifa trial is a separate
two-method comparison with alternating order and one Rust bridge call
per sweep. Skrifa uses its FreeType path style and reusable scratch
space. Each trial has one warm-up followed by eight measured rounds.
Each ratio is the median of per-font ratios of median durations over
three runs, 24 samples per method and font. The optional Rust adapter
is confined to the validation download. The library remains C++20.

## comparison with 0.25.0

The original [control box sweep](experiments/variation/sweep_benchmark.cpp)
using the owning VariableFont reader improved by a paired median
factor of 1.406 at 1025 positions, winning on all 30 fonts. This test
includes setup and teardown with a warm cache and omits the final pixel
envelope. The corresponding one-location factor was 1.027, with
16 of 30 wins. In the [opening test](experiments/variation/access_benchmark.cpp)
the full VariableFont file reader still trailed FreeType on 28 of
30 fonts, with median times of 31.22 and 24.60 microseconds respectively.
The full reader owns a snapshot and validates more tables than the
specialized by-ID path.

## reproduction

The [validation archive](https://github.com/artofufuk/glyphometry/releases/download/v0.26.0/glyphometry-0.26.0-validation.zip)
contains measurements, source for the comparison drivers, SHA-256 input
manifests, C++20 summary programs, the three full atlas reports and
independent checks. See its README.txt for commands. The 0.25.0
instructions below reproduce the standard measurements. Use the
fixture and the two files fetched by the full boxes driver for the
following examples.

```sh
bin="$PWD/out/build/release"
cmake -DBIN="$bin" -DWORK="$PWD/out/replay" -P experiments/variation/boxes.cmake
"$bin/glyphometry" atlas fixtures/raleway/source/Raleway.ttf --all --axis wght=100:900 --json > raleway.json
"$bin/glyphometry" atlas out/replay/fraunces.ttf --all --axis wght=100:900 --json > fraunces.json
"$bin/glyphometry" atlas out/replay/sourcesans3.ttf --all --axis wght=200:900 --json > sourcesans3.json
```

## glyphometry 0.25.0 validation

## variable TrueType drawings

The [sweep](experiments/variation/sweep_benchmark.cpp) selects 252
font and glyph pairs across 30 variable TrueType files. For each file
it starts with known glyph IDs and normalized weights. Each timed
sample opens a face, prepares the selected glyphs, computes the control
box of every drawing at every weight and releases the face. FreeType
sets the pixel size to units per em and sets one blend per weight.
Hinting and bitmap loading are disabled. Every box is compared with
FreeType after timing. A mismatch stops the benchmark.

[FixedFont](docs/fixed-font.md) maps a stable file or borrows a buffer.
For one location it reads active tuples directly. For several locations
it compiles each glyph once. The upper endpoint is the default in two
fonts, where the endpoint trial uses the base glyf drawing. The separate
interior trial uses tick 8192, or -8192 when the default is the maximum.
Every interior trial therefore requests a nonzero coordinate.

```text
median microseconds        mapped file                borrowed memory
locations           glyphometry  freetype  ratio   glyphometry  freetype  ratio
1 upper endpoint          33.11     44.06  1.337          9.64     20.23  2.050
1 interior                35.47     45.73  1.339         10.83     20.38  1.868
17                        70.42    177.17  2.604         46.07    151.33  3.353
65                       151.43    581.08  3.874        128.93    556.82  4.319
257                      453.74   2195.83  4.677        442.59   2167.97  4.903
1025                    1701.05   8554.10  5.021       1693.04   8616.53  4.922
```

The pooled per-font medians favoured FixedFont for all 30 fonts on
each row. Across individual runs the mapped endpoint won 89 of 90
pairs and the mapped interior won 88. The other rows and all borrowed
sweeps won 90 of 90. The cache was warm. Disk reads from a cold start,
shaping, hinting and rasterization are outside this test.

The [access test](experiments/variation/access_benchmark.cpp) times
opening separately, ending before destruction. An open by glyph ID
does less work than a complete font reader. The lookup rows also request
Unicode coverage and select one character. Copy rows take a snapshot.

```text
median microseconds        glyphometry  freetype  ratio  faster fonts
mapped open                      16.21     21.17  1.313        30/30
mapped open and lookup           18.20     20.76  1.132        30/30
borrowed open                     1.26      4.72  3.868        30/30
borrowed open and lookup          3.04      4.56  1.380        27/30
FixedFont file copy              25.01     21.17  0.861         8/30
FixedFont memory copy             7.04      4.72  0.711         5/30
VariableFont file open           31.04     22.82  0.759         2/30
VariableFont memory open         12.72      4.95  0.394         0/30
VariableFont file sweep, 1       52.62     44.93  0.892         7/30
VariableFont file sweep, 17      74.10    172.24  2.270        30/30
```

## range and drawing checks

The [axis checker](experiments/variation/axis_check.cpp) queries all
32769 ticks on each of 49 axes, holding the other axes at default.
There were 1064766 nonempty intervals and 540915 unreachable ticks.
The intervals partitioned the design domains, covering 1429930033
representable inputs without gaps or overlaps. We checked 2129532
endpoints against rational normalization. Interior coverage follows
from monotonicity. The [unit tests](tests/unit/fixed_font_test.cpp)
also exhaust a small domain and exercise signed ties, flat segments,
one-sided and constant axes, and the full signed 32-bit span.

For every glyph in the 30 files we compared the direct drawing with
the compiled evaluator at two scales and 17 locations per scale. We
also compared the base drawing at default. The compiled streams matched
the 0.24.0 VariableGlyph conversion byte for byte across 76064 programs,
1293088 locations and 63744016 point pairs, including flags and contour
ends. This is a regression check against the prior implementation.
FreeType supplies the independent control box comparison above.

## nominal selection

The 0.24.0 nominal protocol below was rerun on all 72 faces in 55 files.
FreeType and HarfBuzz agreed with Glyphometry on 80068608 Unicode
scalar queries. In the ordered batch of 32768 covered BMP characters
without variation selectors, the median paired ratios for a prepared
GlyphMap were 40.840 against FreeType, 49.646 against HarfBuzz and
44.556 against Core Text. All 72 faces favoured the prepared map.
The mixed-order covered batch including setup and teardown gave 33.614
against FreeType and 23.430 against HarfBuzz. Web font decompression
is excluded. CFF2 tests cover selection and metrics only.

## reproduction

The timings used macOS arm64, Apple Clang 17, FreeType 2.15.0 and
HarfBuzz 15.2.0. Three serial runs used 14 rounds per access task,
eight per sweep and the nominal round counts described below. Methods
rotate within a run. Each time column is the median of per-face medians
pooled over the three runs. Each ratio is the median of per-face
reference time divided by Glyphometry time. These two ways of combining
results can give different numbers.

Build with FreeType, pkg-config and HarfBuzz. Web inputs require zlib
and Brotli in FreeType. The drivers check the hashes of the fonts.

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release --parallel 4 --timeout 420
cmake --build --preset release --target check_boxes glyphometry-axis-check glyphometry-nominal-benchmark --parallel 4
bin="$PWD/out/build/release"
cmake -DBIN="$bin" -DWORK="$PWD/out/study" -DINVENTORY_ONLY=ON -P experiments/variation/boxes.cmake
"$bin/glyphometry-axis-check" out/study/*.ttf
"$bin/glyphometry-access-benchmark" --fixed out/study/*.ttf
"$bin/glyphometry-sweep-benchmark" --fixed out/study/*.ttf
"$bin/glyphometry-sweep-benchmark" --fixed --interior out/study/*.ttf
"$bin/glyphometry-sweep-benchmark" --fixed-memory out/study/*.ttf
"$bin/glyphometry-sweep-benchmark" --fixed-memory --interior out/study/*.ttf
cmake -DBIN="$bin" -DWORK="$PWD/out/nominal" -DTIMING=ON -P experiments/variation/nominal.cmake
```

Run the access and sweep commands without flags to measure VariableFont.
Use a new study directory for the 30 files. The [validation archive](https://github.com/artofufuk/glyphometry/releases/download/v0.25.0/glyphometry-0.25.0-validation.zip)
includes raw timings, individual run counts, the C++20 summary program
and comparison drivers.

## glyphometry 0.24.0 validation

## nominal glyph selection

We tested 72 faces from 55 files. The set contains 30 variable TrueType
fonts, four static TrueType files, six CFF1 and CFF2 OpenType files,
20 faces in three Noto CJK collections and 12 WOFF or WOFF2 encodings.
Some encodings share designs. Each face has equal weight in the
statistics. The counts describe this sample, not independent families.

The [C++20 comparison](experiments/variation/nominal_benchmark.cpp)
checked every Unicode scalar, including missing mappings. Across
80068608 queries the compact index, compiled page map, FreeType and
HarfBuzz agreed on every nominal glyph ID. There were 954947 present
entries across the faces. The checker reopened each standalone
extraction in FreeType and compared the same scalars. It also checked
every default advance before and after extraction. This tests character
selection. It does not validate CFF2 outline evaluation or shaping.

All measurements used macOS arm64, Apple Clang 17 with optimization,
FreeType 2.15.0 and HarfBuzz 15.2.0. The inputs were in memory. For web
fonts FreeType decoded the container first. Timings exclude decompression.
The standalone web input was also checked against its original FreeType
face. The [optional adapter](docs/font-access.md#import-a-web-font-through-freetype)
uses the decoder supplied by the calling application. On three TrueType
WOFF2 inputs the decoded final loca entry contained an absolute offset.
The WOFF2 import path normalizes that case before timing. A separate
check compared all 11020 glyph pairs in the six WOFF and WOFF2 pairs.
Every contour and default advance matched.

```text
median ns per operation     glyphometry   freetype   harfbuzz   core text
face inventory                   60.58    9380.23     268.25
mixed scalar lookup               1.40      31.56      40.02
covered batch                     0.53      37.50      38.21
covered batch with setup          0.74      38.11      38.38
ordered BMP batch                 0.54      21.68      26.46       23.43

median paired speedup                    freetype   harfbuzz   core text
face inventory                            155.074      4.456
mixed scalar lookup                        22.435     28.357
covered batch                              71.162     73.523
covered batch with setup                   34.570     24.333
ordered BMP batch                          40.508     48.626      43.009
```

Each measured comparison favoured Glyphometry on all 72 faces.
The following distinctions are important when using those numbers.

- The inventory task borrows a buffer, opens a face, reads glyph count
  and units per em, then closes it. It repeats 16 times per clock
  interval. FontFace validates the selected directory and these fields.
  The engines perform different amounts of additional initialization.
  This does not measure opening a full VariableFont.
- Mixed lookup uses 32768 calls, interleaving three draws from covered
  scalars with one draw from all Unicode scalars. The covered batch
  uses only mapped values sampled with replacement, since the HarfBuzz
  bulk function stops on a missing character. Both use seed 0x17c0.
  Every batch checks its entire output against FreeType after timing.
- Batch times are per code point. The row with setup starts from bytes,
  builds a fresh index or font, maps all 32768 characters and destroys
  the object. Other lookup rows reuse prepared inputs. The median cost
  of opening a face and compiling its map was 5822.75 ns. The median payload
  of the two arrays was 13045 bytes. Output arrays are reused. Glyphometry
  writes 16-bit IDs and HarfBuzz writes its native 32-bit IDs.
- The Core Text comparison uses 32768 mapped BMP characters in ascending
  order, cycling as needed. Each fits in one UTF-16 unit. The initial
  Source Code Pro run showed differing values for U+FE0E and U+FE0F
  in the UTF-16 stream. We excluded variation selectors from this
  particular stream for all four engines. The scalar inventory and
  other tests retain them. The Core Text font is created directly from
  the same standalone data. This row measures prepared lookups only.

## variable fonts

A separate test on the original 30 variable TrueType files includes
path opening on a warm filesystem, setup, evaluation at the specified
number of weight locations and teardown. The [sweep](experiments/variation/sweep_benchmark.cpp)
uses one FreeType blend per location, the same 252 selected glyphs
across all fonts and the same control box contract for both engines.

```text
microseconds per font       0.24.0     0.23.0    freetype   vs 0.23   vs ft   gm faster than ft
    1 location               48.97     183.30       40.14     3.091   0.825          3/30
   17 locations              73.82     193.65      166.07     2.426   2.216         30/30
   65 locations             154.21     282.82      542.30     1.760   3.581         30/30
  257 locations             482.12     619.01     2054.66     1.255   4.294         30/30
 1025 locations            1779.09    1948.92     8252.74     1.066   4.668         30/30
```

A full [VariableFont opening](experiments/variation/access_benchmark.cpp)
from a path took 26.91 microseconds, down from 33.66 in 0.23.0. FreeType
opened a face in 20.07 microseconds. Memory times were 12.72, 18.16
and 4.80 microseconds respectively. VariableFont owns a snapshot and
prepares axis and variation data. FreeType borrows memory. FreeType
remains faster at full opening on most files and at a single location.
The sweep outputs matched coordinate by coordinate across 8255520
paired control boxes including repeats. The two Glyphometry versions
also produced identical per-sweep checksums.

## method and reproduction

Three serial runs rotated method order. Inventory and map compilation
used 16 rounds per run, nominal lookups nine and the four-engine test
12. Variable opening used 14 rounds, sweeps eight. Times are medians
of per-face medians across all rounds. Ratios are medians of paired
reference times divided by Glyphometry times for each face. They can
differ from division of the displayed columns.

Build with FreeType, pkg-config and HarfBuzz. The complete nominal set
requires zlib and Brotli in FreeType. Core Text is included on macOS.
The [driver](experiments/variation/nominal.cmake) downloads missing
fonts, checks pinned hashes and writes the inventory and timing files.

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release --parallel 4 --timeout 420
cmake --build --preset release --target check_boxes glyphometry-nominal-benchmark --parallel 4
cmake -DBIN="$PWD/out/build/release" -DWORK="$PWD/out/nominal" \
    -DTIMING=ON -P experiments/variation/nominal.cmake
```

For variable sweeps use the 0.23.0 protocol below with each version's
own release executables. The [validation archive](https://github.com/artofufuk/glyphometry/releases/tag/v0.24.0)
contains per-face records, reference comparisons and local test results.

## glyphometry 0.23.0 validation

## font access

The [access benchmark](experiments/variation/access_benchmark.cpp)
opened the same 30 variable TrueType files used in 0.22.0. A single
FreeType 2.15.0 library was reused. The filesystem cache was warm.
Memory inputs were already loaded. The machine ran macOS 27.2.1 on
arm64. The release compiler was Apple Clang 17 with optimization enabled.

```text
operation                           0.23.0 us    0.22.0 us    paired speedup
file, variable font                     33.53      1611.18           46.374
file, variable font and lookup          33.99      1605.85           45.343
file, all metadata                     273.27      1612.98            5.484
memory, variable font                   18.39      1557.68           77.215
memory, variable font and lookup        18.19      1538.53           78.906
memory, all metadata                   254.80      1558.85            5.725
```

Each row starts by constructing a fresh VariableFont. The lookup selects
U+0041 using the full mapping tree in 0.22.0 and the new direct index
in 0.23.0. The metadata row also requests the SHA-256, all mappings
and all glyph names. The latter comparison charges the work moved
out of the constructor. These operations exclude glyph program
compilation, rendering and destruction of the resulting object.

## comparison with freetype

```text
operation                        glyphometry us   freetype us    paired speedup
file, character coverage                14.93        19.22            1.297
memory, character coverage               2.25         4.56            2.086
file, full open                         33.53        20.04            0.589
memory, full open                       18.39         4.86            0.254
file, full open, lookup and axes        33.99        19.98            0.581
memory, full open, lookup and axes      18.19         5.19            0.273
```

The coverage task starts from a path or byte span and ends with the
glyph ID for U+0041. Glyphometry uses [FontCoverage](docs/font-access.md).
FreeType opens a face and calls FT_Get_Char_Index. FontCoverage reads
only the directory, glyph count and character maps. For full opening,
FreeType was faster on all 30 files. VariableFont owns a snapshot and
parses its variation tables on construction. FT_New_Memory_Face borrows
the supplied bytes. The last two rows also request FT_Get_MM_Var.
Glyphometry already holds its axis space. Neither measurement includes
loading a glyph. These different lifetime and validation contracts
matter when choosing an API.

## control boxes

```text
operation                        glyphometry ns   freetype ns    paired speedup
stored points, static                   18.42        32.70            1.795
stored points, changing weight         171.43       977.52            5.423
continuous trace, static                76.49       125.86            1.653
continuous trace, changing weight      232.53      1060.12            4.312
```

For the first two rows, control_bounds and FT_Outline_Get_CBox both
include every stored point. Each coincident control, off-curve point
and isolated anchor contributes. Empty inputs have no Glyphometry
box. The [comparison](experiments/variation/box_check.cpp) checked the
two control boxes on 113313 nonempty drawings. All four coordinates
matched throughout. The last two rows use grid_bounds and
FT_Outline_Get_BBox. Their rounding contracts differ as detailed in the
0.22.0 results below.

The [box benchmark](experiments/variation/box_benchmark.cpp) selects
252 glyphs in total and 257 locations per glyph, with 64764 measurements
per operation per round. The changing-weight task includes evaluation
from a prepared glyph or blend selection and loading on a prepared face.
The static task reuses the final drawing. All four rows favoured
Glyphometry on all 30 fonts. Each program checks point identity and
the control rectangle before timing. Output checksums consume each
coordinate and the two control methods must match in every round.

## changing weight with setup included

The [sweep benchmark](experiments/variation/sweep_benchmark.cpp)
opens a fresh font for each timed sweep, evaluates all selected glyphs
at each weight and closes the font. It includes compilation through
`VariableFont::fixed_glyph`, evaluation buffers and control boxes.
FreeType sets the blend once per weight for all glyphs. It uses a
shared library instance, unhinted outlines and one pixel per font unit.
Both sides receive the same glyph IDs and normalized locations, with
output arrays allocated before timing. One location uses the high
endpoint. Longer sweeps include both reachable endpoints. A location
is one complete pass over the selected glyphs of a font.

```text
locations    glyphometry us    freetype us    paired speedup    faster fonts
        1            171.92          40.02             0.264            0/30
       17            195.12         165.67             0.943           13/30
       65            278.18         547.98             2.101           30/30
      257            610.77        2082.78             3.416           30/30
     1025           1891.79        8282.76             4.438           30/30
```

Times are per sweep per font. The eight rounds alternate execution
order. Across three runs, 8255520 paired control boxes including
repeats matched coordinate by coordinate. Short sweeps can favour
FreeType because the fixed program has a setup cost. The counts above
are measured samples. They do not establish a universal crossover.

## protocol and checks

Three serial benchmark runs used the same 30 files. For each input,
we rotated the position of each method in the timing order. Access
had 14 rounds per run. The box and sweep benchmarks had eight each.
The 0.22.0
access binary used the same source with GLYPHOMETRY_BASELINE defined,
linked to the published 0.22.0 headers and static libraries. It skips
the new coverage API. The runs alternated the order of the two binaries.
For each font we took the median across all rounds, dividing box times
by the number of queries. Each timing column gives the median of those
30 font medians. The speedup column is the median of the 30 paired
ratios (reference time divided by Glyphometry time). It can differ from
dividing the displayed times. These figures apply to this workload
and host. They do not measure cold disk reads.

The inventory check compared all 1112064 Unicode scalar values in
each font, including missing entries, with FreeType. Across 33361920
lookups we observed zero differences. The ordered inventories of 38032
glyph names, 27386 mappings and all 30 font digests matched 0.22.0
byte for byte. A separate build selected the portable file, SHA-256
and control-box branches. The same inventory matched. For message
lengths 0 through 4096, the Arm and portable digest implementations
also matched an independent SHA-256 calculation.

The direct grid compiler skips interpolation of rational deltas that
would be discarded by the fixed evaluator. The [lattice tests](tests/unit/lattice_test.cpp)
compare both compilation paths and replay sampled rational results.
The three complete axis scans described below were repeated with this
compiler. Their JSON and independent replay reports matched 0.22.0
byte for byte across all 69587095 glyph locations.

## reproduce

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release --parallel 4 --timeout 420
cmake --build --preset release --target check_boxes --parallel 4
cmake -DBIN="$PWD/out/build/release" -DWORK="$PWD/out/access" \
    -DINVENTORY_ONLY=ON -DACCESS=ON -DTIMING=ON \
    -P experiments/variation/boxes.cmake
```

The [driver](experiments/variation/boxes.cmake) verifies the input
hashes in [the original list](experiments/variation/lattice-fonts.txt)
and [the additional list](experiments/variation/box-fonts.txt).
It downloads any missing files. Omit INVENTORY_ONLY for the three full
axis scans. For the published timings run the access binary on all 30
paths in alphabetical order as one process, then the box binary once
per path. Run `glyphometry-sweep-benchmark` with all paths in the same
order. Repeat three times with other work idle. Use the access
binary's --inventory option for the untimed Unicode check. The
[validation package](https://github.com/artofufuk/glyphometry/releases/tag/v0.23.0)
includes the raw timings, inventories, tests and replay results.

## glyphometry 0.22.0 validation

## smallest enclosing grid rectangle

Given stored quadratic points on the same 26.6 grid, which rectangle
contains the entire continuous outline and cannot shrink by one grid
step on any side? This is a test of that specific contract. It says
nothing about the best rasterizer, shaper or general font library.

The [comparison](experiments/variation/box_check.cpp) exercised every
glyph of 30 variable TrueType fonts at three positions each. The two
readers agreed on all 5624472 stored points, tags and contour ends.
Of 114096 instances, 783 were empty and none contained an isolated
on-curve anchor. All 113313 remaining instances entered every column.

```text
method                         minimal     loose    missed part of trace
Glyphometry grid_bounds         113313          0                       0
Core Graphics path box          113265         48                       0
FreeType BBox                   104051          0                    9262
FreeType CBox                    97408      15905                       0
```

A loose box contains the trace but allows at least one side to move
one grid step inward. A miss takes precedence over looseness.
[FreeType CBox](https://freetype.org/freetype2/docs/reference/ft2-outline_processing.html#ft_outline_get_cbox)
deliberately includes controls. FreeType BBox uses integer output.
We tested its returned coordinates directly. Sub-grid misses count
even when a renderer would draw identical pixels.
[Core Graphics](https://developer.apple.com/documentation/coregraphics/cgpath/boundingboxofpath)
received the decomposed path with doubled coordinates, followed by
division by two, floor on minima and ceiling on maxima. No epsilon was
applied. These results concern these conversion rules and versions.

The [18 families](experiments/variation/lattice-fonts.txt) used earlier
contributed 59094 nonempty instances. The [12 additional families](experiments/variation/box-fonts.txt)
contributed 54219. On the additional set Glyphometry returned 54219
minimal boxes, Core Graphics 54189, FreeType BBox 47983 and CBox 43366.
The first probe is the default. The next two use magnitudes
(8817, 5861, 12013) and (3179, 12983, 7541), cycled in axis order.
They prefer positive and negative ticks respectively, reversing
direction for a one-sided axis. This is a fixed corpus, with some
shared designs. The counts are specific to the chosen inputs.

For Alegreya glyph 10 at weight tick 8817 the upper y extremum in raw
grid steps is 56285 + 12/1585. BBox gave 56285, CBox gave 56348 and
the smallest enclosing upper edge is 56286. For glyph 1463 at tick
3179 the exact top is 32332 and the outward-rounded Core Graphics
rectangle ends at 32333.

## independent side test

The library solves the [quadratic stationary equation](docs/grid-bounds.md#why-the-rectangle-is-minimal).
The checker instead asks whether a proposed side bounds each segment.
FreeType decomposes the same outline with a one-bit shift before forming
implied joins. Write A, B and C for the signed slacks of the start,
control and end relative to a side. The slack along the curve is

```text
A(1 − t)² + 2Bt(1 − t) + Ct²,   0 ≤ t ≤ 1.
```

Both endpoints must have nonnegative slack. If B is also nonnegative,
the whole curve is inside. For B negative and A and C positive, divide
by (1 − t)² and minimize A + 2Bs + Cs² over s = t/(1 − t) ≥ 0.
Its minimum is A − B²/C. If A or C vanishes, negative B fails near
that endpoint. Thus containment uses integer signs and B² ≤ AC.
This is the two-dimensional copositivity criterion, including equality
at contact. See [Kannike, equations 1 and 2](https://arxiv.org/abs/1205.3781).
The checker repeats the test one step inward on each side. It uses no
stationary parameter, derivative solver or numerical tolerance.

## complete weight scans

A separate run asked whether a slot computed from only the two endpoint
drawings also encloses every intermediate drawing. The CLI and the
replay used the same unhinted scale of one pixel per font unit.
Other axes stayed at their defaults. Every encoded post-avar tick in
each interval was checked. Each row below is a new scan for this
release.

```text
family          wght       glyphs      instances   affected    outside    runs
Raleway         100..900     1071       17548335         84     417453     271
Fraunces        100..900      698       11436730         20      36044     159
Source Sans 3   200..900     2478       40602030        174     295895    1699
total                        4247       69587095        278     749392    2129
```

The checker matched 2781255440 stored point positions with FreeType
and tested the frame, envelope and violating sides. Every run in the
CLI output agreed with the replay. A run ends on a change of sides
or a return inside. Empty traces accounted for 360470 instances.
A crossing means an endpoint-derived slot was too small for the
unhinted trace. A font may use a larger slot or a different scale.

## repeated queries

The [benchmark](experiments/variation/box_benchmark.cpp) used 252 glyph
selections over the same 30 files. For each font it takes the distinct
available glyphs in the fixed list in the benchmark, including
script-specific letters. It verifies stored point equality for each
of 257 equally spaced weight ticks per glyph before timing. This
makes 64764 queries per method per round. All six timings rotate through
all six slots. Every query consumes all four output coordinates.

```text
operation                    Glyphometry    FreeType BBox    FreeType CBox
changing weight, ns/query          232.3           1038.3            962.1
same drawing, ns/query              74.6            124.0             32.4
```

The changing-weight query uses a compiled glyph and caller-owned
positions, or a prepared FreeType face, blend selection and unhinted
glyph load. The static query reuses the final drawing. No Core Graphics
timing was taken. Three serial process runs per file give 18 rounds.
For each family take the median time divided by the query count,
then report the median across families. The median of the 30 paired
BBox/Glyphometry ratios was 4.35 for changing weights and 1.65 for the
same drawing. Both favoured Glyphometry on 30 of 30 files. Static CBox
was faster on every file when a control rectangle sufficed.

The timed loops exclude initialization. Median observed opening time
was 86 microseconds for FreeType including library initialization
and 1755 microseconds for Glyphometry. Preparing the selected glyphs
took another 296 microseconds per font. Opening used a fixed order,
FreeType first, with no filesystem cache reset. The measurements cover
a repeated-query workload on one macOS arm64 host. They cannot predict
one-off latency or throughput on other CPUs.

## reproduce the box comparison

```sh
cmake --preset release
cmake --build --preset release --parallel 4 --target glyphometry_cli check_boxes
cmake -DBIN="$PWD/out/build/release" -DWORK="$PWD/out/boxes" -DTIMING=ON \
    -P experiments/variation/boxes.cmake
```

The [driver](experiments/variation/boxes.cmake) runs Raleway offline
with `-DOFFLINE=ON`. The full comparison checks SHA-256 for each
download from Google Fonts revision
`97b86ff6f36da243cc5de16185f9e82eebec2970`. Set
`-DINVENTORY_ONLY=ON` to skip the three exhaustive scans.
For the timing table, run `glyphometry-box-benchmark FONT` separately
three times per file with the other checks idle. Use the `*_ns` arrays
in their original order. The [validation archive](https://github.com/artofufuk/glyphometry/releases/tag/v0.22.0)
contains the individual samples, scores, per-glyph reports and replay
logs. The two full runs agreed byte for byte on all three reports and
replays. The comparison used Apple Clang 17, FreeType 2.15.0 and
Core Graphics on macOS 27.2.1. The Apple comparison is omitted on
other platforms. The core
library has no dependency on FreeType or Core Graphics.

Both the optimized build and a separate Clang build with address
and undefined behavior sanitizers passed all 72 tests. The 30
per-family comparison reports and diagnostic logs agreed between builds.
The [unit tests](tests/unit/grid_bounds_test.cpp) also checked the
portable wide product implementation, degenerate contours, all 32
five-point tag layouts and a positive overshoot smaller than the local
binary64 spacing. The previous release results below retain their
original scope.

## glyphometry 0.21.0 validation

## between variation knots

The [lattice query](docs/variable.md#every-encoded-position-on-one-axis)
checks all 16385 weight ticks on a default-to-extreme span. The comparison
uses unhinted 26.6 outlines at one pixel per font unit. All other axes
stay at their defaults. The threshold is strictly greater than one font
unit of displacement from the blend of the two endpoint drawings.

```text
family           weight       glyphs    above    decisions differ    disjoint peaks
Raleway          100..900       1071      987                   0                 0
Source Sans 3    200..900       2478      504                   0                 0
Fraunces         100..900        698        6                   0                 0
```

The earlier fixed-point knot grids found 985 crossings in Raleway and
458 in Source Sans 3. Every one remains above the threshold. Another
48 glyphs pass the knot check and fail on an interior tick. In Raleway
these are glyphs 662 and 762. For glyph 662 the knot peak is about
0.994678. One tick later the error is about 1.003248. This is a
difference in coverage. The sampled reports still describe the
positions they evaluated.

The [independent replay](experiments/variation/check_samples.cpp)
loads 69587095 glyph positions with FreeType 2.15.0. Neither the library
nor its polynomial solver is linked into this checker. It computes
displacements from the stored point lists and walks each closed contour
cyclically. For a quadratic residual with controls a, b and c, the
Bernstein coefficients of its squared norm are

```text
dot(a,a)  dot(a,b)  (dot(a,c) + 2 dot(b,b)) / 3  dot(b,c)  dot(c,c)
```

The largest coefficient bounds the curve from above. Endpoints give
attained lower bounds. The checker subdivides unresolved arcs using
rational arithmetic until the squared interval is at most 2^(-32) wide
and the strict threshold decision is known. It requires overlap with
the reported peak. For each nonzero result it also isolates the reported
segment and restricts the curve to the reported parameter interval.
The restricted upper bound must reach the claimed lower bound. A
crossing needs an attained value above the threshold there. Changing
only the reported tick of Raleway glyph 1 to 1/16384 caused rejection.

## component placement and point rounding

The 0.20.0 fixed-point reader disagreed with FreeType on 3 of 698 glyphs
in Fraunces at post-avar ticks (opsz 0, wght -5861, SOFT 12013, WONK 0).
There were 100 unequal controls out of 69369. The maximum absolute
coordinate difference was 33541/16 font units. The sampled transforms
had interchanged the two off-diagonal coefficients. Correcting the
matrix order removed all 100 differences. The exact path already used
the OpenType order.

At the same location, binary32 drawings also exposed accumulation
order in sparse and dense tuples, the starting offset of a component
and the rounding of a shear product. The [callback comparison](experiments/variation/binary32_check.cpp)
now agrees with HarfBuzz 15.2.0 at all 71176 reported positions for
this font. The mixed-location run across all 18 pinned fonts compared
1221869 positions and found no differences in coordinates or path
commands. It uses one position per font. Floating-point contraction
and different engine builds can affect these results.

The [stored point comparison](experiments/variation/lattice_check.cpp)
uses the [18 pinned revisions](experiments/variation/lattice-fonts.txt)
at 1x and 16x units per em. The inventory pass covers every glyph at
9 or 17 mixed positions per font. The second pass traverses every weight
tick of 29 selected glyphs, including letters from nine non-Latin scripts.
The two passes can visit the same position.

```text
pass                glyph instances     stored positions    differences
inventory                    522072              23446584              0
weight sweeps               1540154              72518402              0
```

The checks compare both point coordinates, on-curve flags and contour
end indices. The 24 earlier reports on six fonts were regenerated and
compared byte for byte with 0.20.0. These are finite experiments on
specific inputs. They do not establish universal engine agreement,
cover hint programs or rank unrelated font operations.

## reproduce

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release --parallel 4 --timeout 420
cmake --build --preset release --parallel 4 --target check_lattice
cmake -DBIN="$PWD/out/build/release" -DWORK="$PWD/out/lattice" \
    -P experiments/variation/lattice.cmake
```

Add `-DOFFLINE=ON` before `-P` for the bundled Raleway replay and
altered-witness test only. The full run downloads fonts with SHA-256
checks. FreeType is required for the optional experiments. The binary32
check runs when HarfBuzz 11.2 or later was found. The core library
requires neither reference engine.

The [benchmark](experiments/variation/lattice_benchmark.cpp) compares
the same 16385 positions of Raleway glyph 662. Run each mode in a
separate process. Each takes five measurements after font loading and
glyph decoding. The timings include building either the sample list
or the fixed program. Both modes must give the exact squared peak
270182149/268435456 and a witness at weight tick 6555.

```sh
vf=fixtures/raleway/source/Raleway.ttf
out/build/release/glyphometry-lattice-benchmark "$vf" sampled
out/build/release/glyphometry-lattice-benchmark "$vf" lattice
```

The [release archive](https://github.com/artofufuk/glyphometry/releases/tag/v0.21.0)
includes per-glyph reports, changed decisions, independent replay results,
benchmark runs and test summaries in `glyphometry-0.21.0-validation.zip`.

## glyphometry 0.20.0 validation

## rounding at variation knots

The [sampled queries](docs/variable.md#sampled-outlines) were compared
with unhinted FreeType 2.15.0 and HarfBuzz 15.2.0 on the six font
revisions and axis ranges listed below. An error strictly above one
font unit fails the comparison. Equality passes.

```text
reference          arithmetic       glyphs    above    decisions differ    disjoint peaks
FreeType, 1x       26.6               7961     4440                   0                 0
FreeType, 16x      26.6               7961     4440                   0                 0
HarfBuzz           binary32           7961     4432                   0                 0
```

Each row compares a new sampled report with its corresponding engine.
The exact continuous reports retain their original 4432 crossings.
Comparing those reports directly with FreeType at 1x gave eight different
decisions and 3240 disjoint peak intervals. HarfBuzz agreed with every
threshold decision but had 263 disjoint peak intervals. The rounded
models change the input drawings to the comparison. The threshold
and the curve solver are unchanged.

The [separate checker](experiments/variation/check_samples.cpp) reads
the font-wide knot grid from raw gvar headers. It obtains the control
points from FreeType or the drawing callbacks from HarfBuzz. It uses
rational de Casteljau subdivision to bound the squared displacement
between corresponding curves. The endpoint norms bound the maximum
from below and the control hull bounds it from above. The checker
requires a squared interval no wider than 2^(-32), a definite decision
on the strict threshold and overlap with the reported bounds. The
checker links neither the Glyphometry reader nor its curve solver.

The tested grids contain at most one interior coordinate per axis.
The Archivo slice has only outer corners. Its 834 residuals are zero
by construction. They supply no interior observations. An overlapping
pair of bounds does not imply bitwise equality or bound rounding
between grid positions.

A separate control-by-control comparison covered 51 font and location
pairs at 1x. All 3286082 control positions across 59750 glyph instances
agreed with FreeType. These totals count a shared endpoint only once.

## regression cases

- In Roboto at normalized width -1 and weight 1421/2048, gid 45 has a
  horizontal ramp of -49 units and a local change of -1. The combined
  displacement rounds to -35. Its distance from the ramp is 2051/2048.
  The same stem occurs in gids 943, 972, 1040 and 1043. Gids 450 and
  478 have a ramp of -6 and a local change of 1, giving 1031/1024.
  All seven exact distances are 1.
- In Source Sans 3 gid 653 the component delta is (98,22) times the
  normalized weight. At 4915/8192 the fixed-point placement rounds to
  (59,13). The squared peak changes from 6735485/8388608 to
  5727725/4194304. The distance crosses from about 0.896065 to 1.168587.
- Source Sans 3 gid 1844 scales a component vertically by 13107/16384.
  The squared peak is 4758583441/68719476736 at 1x and
  1188034985617/17592186044416 at 16x. Matrix products round on the
  scaled grid. Both values stay below the threshold.
- In the binary32 path an implied endpoint must itself be representable
  as a float. The exact midpoint of two representable controls can land
  between adjacent values. The [offline tests](tests/unit/sample_test.cpp)
  exercise this case along with component transforms and threshold ties.

## reproduce the comparisons

The release preset enables experiments. The following commands build
the checkers and run the pinned six-font experiment. The HarfBuzz
comparison needs pkg-config and HarfBuzz 11.2 or newer. Without it the
script reports that it skipped the binary32 check. The script downloads
five fonts on first use and verifies their SHA-256 hashes. Ordinary
builds and tests require no downloads.

```sh
cmake --preset release
cmake --build --preset release --parallel 4 --target check_samples
cmake -DBIN="$PWD/out/build/release" -DWORK="$PWD/out/variation" -DCHECK_SAMPLES=ON -P experiments/variation/reproduce.cmake
```

For a single counterexample, run the following commands from the same
directory. Adding `--ci` makes the first command return 0 and the second
return 1.

```sh
font=out/variation/sourcesans3.ttf
out/build/release/glyphometry deviation "$font" 653 --axis wght=200:900 --threshold 1
out/build/release/glyphometry deviation "$font" 653 --axis wght=200:900 --threshold 1 --sampled 26.6
```

As a negative control, the fixed-point report for gid 653 was changed
in a copy to show zero error. The summary count was adjusted as well.
The checker reported exactly one conflicting decision, one disjoint
peak interval and the correct glyph ID. It returned exit code 1.

## build checks

All 70 tests passed on macOS arm64 in Release with warnings treated
as errors and in a separate Clang build with AddressSanitizer and
UndefinedBehaviorSanitizer. The six continuous inventories match the
0.19.0 outputs byte for byte. Both examples in the variable font guide
compiled and ran against the installed library. The archived verifier
replayed 646 earlier verdicts. These older certificates cover different
measurements.

The [release](https://github.com/artofufuk/glyphometry/releases/tag/v0.20.0)
includes the six continuous inventories, eighteen sampled inventories,
reference comparisons, test summaries and a checksum manifest in
`glyphometry-0.20.0-validation.zip`.

## glyphometry 0.19.0 validation

## intermediate drawings

The [variable font reader](docs/variable.md) was tested on six TrueType
variable fonts. For each glyph, replace all interior variation regions
on the indicated slice by a multilinear blend of the outer drawings.
The last column counts glyphs whose maximum corresponding curve-point
displacement exceeds one font unit. Other axes stay at their defaults.

```text
font            user ranges                       glyphs     above
Roboto          wght 400-900   wdth 75-100          1326      1288
Archivo         wght 600-900   wdth 62-100           834         0
Recursive       wght 300-1000                       1304      1287
Roboto Flex     wght 400-1000  opsz 14-144           948       415
Source Sans 3   wght 200-900                        2478       457
Raleway         wght 100-900                        1071       985
total                                               7961      4432
```

The counts describe the approximation. They do not indicate broken
glyphs. Each threshold uses the font's own units. A one-unit change
does not have a common physical size across fonts.

Recursive U+0031 (gid 540) reaches about 115.96618 units at contour 0,
segment 19. U+0041 (gid 7) reaches about 94.92492 at contour 1,
segment 30. Both witnesses have normalized weight 2481/4096, which
maps back to 3276825/4096 in user coordinates. At that position all
237 controls from the two glyphs matched FreeType in both test modes.
The one-axis plan for all 1304 glyphs at tolerance 1 retains that
intermediate knot and both endpoints. Its remaining error is zero.

In Roboto at width 75, planning U+0041 from weight 100 through 900
with a tolerance of 8 removes the normalized knot -1/2. The other
four positions give a maximum displacement of exactly 8. At tolerance
4 the same glyph requires all five positions. A plan for the entire
font requires all five even at tolerance 16.

## widths and curves

Raleway has 132 glyphs whose advance at weight 500 lies strictly
outside the span of the endpoint advances. For every glyph, the
mean of the three values was used as an exact target. The test
re-evaluated both ends of all 1137 returned solution intervals.
It also evaluated each original segment independently using de
Casteljau at five parameter values at weight 500. All 138275 squared
displacements were inside the reported upper bounds. The control
maximum agreed with a direct evaluation for every glyph.

The synthetic two-axis font places a peak at weight 800 and width
112.5. Moving one off-curve point by 60 units displaces its quadratic
by at most 30. A second test reconstructs 338 simple and composite
instances and checks the points and signed area against formulas.
All 1340 proper byte prefixes of the fixture were rejected. Other
tests cover cycles, implied points, sparse and repeated deltas,
attachment to stored points, active and inactive discontinuities,
HVAR row formats, plateau inverses and stopped queries.

An independent Sturm implementation counts roots of the squared
distance margin instead of locating stationary points. All 3987
decisions agreed. For the axis planner, tests enumerated subsets of
a nine-knot profile to check the minimum cost for 512 prefixes across
64 generated fonts. Direct integer tests checked rejected spans.
An additional 4505 width evaluations compared a sum of individually
queried advances with the slope sweep and its inverse intervals.

For [directional support](docs/support.md), the DejaVu Sans 2.35
inventory contained 6241 glyphs, 63 empty. Three directions gave
18534 nonempty queries. The test replayed 63607 reported locations
including 3692 interior extrema and 20843 flat segments.

## reference engines

FreeType 2.15.0 agreed on 24 axes, 128 stored instances and all 24024
fixed-point coordinate conversions. The coordinate test samples 1001
values per axis and compares normalized 2.14 values. Across six
positions per glyph, 14961 of 47766 horizontal advances were fractional.
None differed from the integer advance of FreeType or HarfBuzz 15.2.0
by more than half a font unit.

The outline test used 51 font and location pairs, covering 59750 glyph
instances per loading mode. Both modes had zero unsupported glyphs and
zero contour, segment or degree mismatches. With hinting disabled at
units-per-em size, 2387326 of 3286082 control positions matched
exactly. The largest single-coordinate difference was 74073/78640
font units, in Raleway gid 12 at normalized weight 7/16. The native
model keeps rational positions. These results do not establish
coordinate identity with a rasterizer.

The previous Archivo U+20A9 measurement used `FT_LOAD_NO_SCALE`.
At normalized weight 1/2 and width -1 this rounded output gives a
tangent of 269/6267. The native program and FreeType's unhinted
26.6 output at units-per-em size agree on all 76 control positions
and give 10/641. That is the earlier four-corner prediction.
[FreeType documents the rounding](https://freetype.org/freetype2/docs/reference/ft2-glyph_retrieval.html#ft_glyphslotrec).
This particular discrepancy is explained by coordinate rounding.

## reproduction

The offline tests include Raleway. The following separate experiment
downloads five pinned fonts from Google Fonts, verifies SHA-256
digests and keeps results under the specified work directory. The
three probes require FreeType. The advance probe also uses HarfBuzz
when pkg-config finds version 2.8.2 or later. No downloads run during
the normal build or tests.

```sh
cmake --preset release
cmake --build --preset release --parallel 4
cmake --build --preset release --parallel 4 --target glyphometry-variable-coordinates glyphometry-variable-differential glyphometry-variable-advances
cmake -DBIN="$PWD/out/build/release" -DWORK="$PWD/out/variation" -P experiments/variation/reproduce.cmake
out/build/release/glyphometry plan out/variation/recursive.ttf --all --axis wght=300:1000 --threshold 1 --json
```

The differential probe's `--at` uses normalized coordinates. The
public CLI uses user coordinates. See the [input revisions and
expected counts](experiments/variation/reproduce.cmake).

## build and regression

The 0.18.0 baseline passed 58 tests. All 69 tests of 0.19.0 passed
locally on macOS arm64 in Release with warnings treated as errors
and with Clang AddressSanitizer and UndefinedBehaviorSanitizer.
The six JSON Lines inventories were byte-identical between builds.
All 52 C11 declarations matched the shared exports. The installed
C11 and C++ consumers, core-only build and 646 archived verifier
verdicts passed. The static reader matched FreeType on 13687 glyphs.
The shape catalog verified 3109 affine maps and the ink inventory
verified 7200 pairs. The archived verifier results concern older
certificates. Variable font reports have no separate verifier.

## glyphometry 0.18.0 validation

## joins across two axes

The [join audit](docs/joins.md) detects a turn with peak tangent 8/15
between two subdivisions of the same cubic. A separate polygon keeps
signed area 50 throughout the square. Its boundary and center pass a
tangent limit of 1/2, but the interior reaches 1. The test accepts
a limit of 1 and rejects 1 - 2^(-100) even at zero refinement bits.
Another example has regular G1 joins on all four edges and loses
continuity in the interior.

A deterministic set of 384 single-join cubics uses independent
incoming and outgoing handles at each of four corners. Their slopes
lie between -1/2 and 1/2 to keep the denominator positive. For each
cell the largest corner tangent sets the threshold. The test rebuilds
and differentiates the interpolated cubics on a 9 by 9 grid. All
31,104 observations lay below or at the reported upper bound or the
accepted threshold. This is a regression check on the exact sign
test. Sampling alone cannot establish a global maximum.

Additional cases include two isolated irrational zeros of the same
derivative, incoming and outgoing stops, a right angle with nonzero
derivatives, axis reversal, degree elevation, work limits, cancellation,
threshold equality and unchanged C11 buffers on failed calls.

## roboto and archivo

FreeType 2.15.0 supplied four unhinted outlines per glyph. Weight
runs from default to maximum, width from minimum to default. Each
model uses the four returned snapshots and a tangent limit of 1/100.
All 2,160 glyphs passed structural checks. The inventory also verified
their signed area models.

```text
                                  Roboto   Archivo
glyphs                              1326       834
nodes within limit                 23579     13843
excluded, zero corner derivative       4         7
excluded, corner outside limit      14938      9199
new angle failures                     0         2
new stationary derivatives             0         2
glyphs with findings                   0         3
```

All four findings replayed by interpolating the original outlines and
differentiating the adjacent segments at the returned rational positions.

- Archivo U+20A9, glyph 645, and glyph 833 share the same local
  geometry at contour 0, segment 16. The center tangent is 295/66073.
  At (1/2, 0) the tangent is 10/641. Only the latter exceeds 1/100.
  The model peak lies in [873857/52428800, 1747813/104857600].
- Archivo U+2229, glyph 671, has stationary incoming derivatives
  on contour 0 at segments 5 and 15. Exact witnesses on the minimum
  width edge are u = 69/119 and 63/173 respectively. A zero derivative
  alone does not establish a visible corner.

For the two acute findings the inventory separately requested an
instance from FreeType at normalized wght = 1/2 and wdth = -1. The
measured tangent was 269/6267 in both cases. This also exceeds the
chosen threshold and is larger than the entire model range. The
reported peak bounds apply only to the supplied bilinear blend.
They cannot be transferred to a font's full variation program or to
rounded instances. The two glyphs represent one repeated local case.
The experiment does not evaluate visual quality.

The [0.17.0 Roboto instructions](#roboto) below identify the other pinned
file and its checksum. Neither variable font is bundled.

```sh
cmake --preset release
cmake --build --preset release --target glyphometry-area-inventory --parallel 4
rev=6c70c829f09ea345d3590406693220ea35c6553f
curl -fLsS "https://raw.githubusercontent.com/google/fonts/$rev/ofl/archivo/Archivo%5Bwdth%2Cwght%5D.ttf" -o out/Archivo.ttf
echo '0e094a7d3c7c4c25cf1310c4b30014f1dae9332220b1c2c88f4fa996f0b05053  out/Archivo.ttf' | shasum -a 256 -c -
out/build/release/glyphometry-area-inventory out/Archivo.ttf
out/build/release/glyphometry-area-inventory out/Roboto.ttf
```

## regression and packaging

Single-axis tests cover several control reversals on one segment,
a loop present only at a repeated root, a persistent loop interrupted
at one point and a cusp on part of an axis. Horizontal separation
tests check 360 variations of rational quadratic contacts, genuine
cubic contacts, flat arcs and a depth-limited irrational bound.

The clean 0.17.0 checkout passed 54 tests. The 0.18.0 suite passed
58 in Release with warnings treated as errors and 58 under Clang
AddressSanitizer and UndefinedBehaviorSanitizer on macOS arm64.
All 47 C11 declarations matched the shared exports. Relocated C11
and C++ consumers, the core-only build and 646 archived verifier
verdicts passed. The reader matched FreeType for 13,687 glyphs from
six fixture fonts. The shape catalog verified 3,109 affine maps.
The archived verdicts exercise earlier certificates. Join reports
have no separate certificate verifier.

## glyphometry 0.17.0 validation

## signed area on two axes

The [area model](docs/area.md) integrates Bézier control pairs. Its
verifier computes the independent integral of x dy at nine axis
positions using exact five-point quadrature. Tests include 80 generated
cells with rational line, quadratic and cubic controls, direct off-grid
integration, axis exchange and rejection of altered coefficients.

The sign test enumerates all 19,683 degree (2,2) Bernstein nets with
coefficients in {-1, 0, 1}. An integer subdivision oracle also tests
squares of bilinear forms to resolve curves of zeros. All 19,683
minimum and maximum sign pairs matched. No case was left undecided.

In a synthetic deformation of DejaVu Sans 2.35 U+00D6 the area scale is

    (u + v - 1)² + (uv - 1/8)²

It vanishes at the two irrational solutions of u + v = 1, uv = 1/8.
The first returned box enclosed the smaller u root and the larger v
root with width 2^(-32) on each axis. Subtracting 2^(-24) from the
scale creates a sign reversal missed by all 289 points of a uniform
17 by 17 grid. The threshold query detected the reversal.

## roboto

FreeType 2.15.0 supplied four unhinted snapshots at the default and
maximum weight and the minimum and default width. The inventory used
every glyph of the pinned Google Fonts Roboto file. The experiment
measures bilinear interpolation between those four outlines.

```text
glyph models verified      1326
empty glyphs                 19
incompatible structures       0
contours                   3635
reaching signed area zero     0
outside corner range          5
```

The five cases are contour 0 of glyphs 179, 284, 519, 528 and 548.
For U+0398, glyph 179, the most negative corner is -81585. The exact
minimum on the cell is -823288249/9648 at (8459/14472, 1).
The offline regression uses the measured coefficients. The font is
optional and is not distributed with the library.

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release --parallel 3 --timeout 300
cmake --build --preset release --target glyphometry-area-inventory glyphometry-area-benchmark
rev=6183fc0d26361f6ddfd6f6b7a736e1467c6d8a43
curl -fLsS "https://raw.githubusercontent.com/google/fonts/$rev/ofl/roboto/Roboto%5Bwdth%2Cwght%5D.ttf" -o out/Roboto.ttf
echo 'd7598e12c5dbef095ff8272cfc55da0250bd07fbdecbac8a530b9b277872a134  out/Roboto.ttf' | shasum -a 256 -c -
out/build/release/glyphometry-area-inventory out/Roboto.ttf
out/build/release/glyphometry-area-benchmark fixtures/historical/DejaVuSans-2.35.ttf
```

## signed area timing

The same benchmark compiled against 0.16.0 and 0.17.0 on macOS arm64
with Apple Clang 17 at -O3. Both runs loaded DejaVu Sans 2.35 once,
then compared each of 6,241 signed areas with the full winding integral.
Each timed pass sums all areas. Parsing and reference integration are
outside the timed section. Five passes per build gave these medians.

```text
0.16.0    1758.69 ms
0.17.0      65.13 ms
sum       -94310377759/24
```

The timing applies to this signed area loop on one machine. To compare
other builds, compile the same driver in `experiments/area/benchmark.cpp`
against their respective headers and static libraries.

## build and replay

The clean 0.16.0 baseline passed 52 tests. The 0.17.0 suite passed
54 tests in Release with warnings treated as errors and 54 under
AddressSanitizer and UndefinedBehaviorSanitizer with Clang 22.1.8.
All 46 C11 declarations matched the shared library exports. The
installed C++ example, relocated C11 and C++ consumers, core-only
build and replay of 646 archived verdicts passed. The reader matched
FreeType on 13,687 glyphs across six fixture fonts.

## glyphometry 0.16.0 validation

## first contact

A direct interval calculation for 256 pairs of translating rectangles
gave 111 contacts and 145 separated pairs. Applying the same invertible
affine transformation to both rectangles preserves their times of
contact. The solver recovered every exact entry time and every clear
decision with curve subdivision disabled. The verifier checked the
prefix and each reported witness independently.

Additional cases cover initial and final contact, a double root, an
irrational entry, multiple contours, axis reversal and a rotating edge.
The tests check that a truncated proof, a later hit substituted for the
first one, a different threshold or changed masters fail verification.
The C11 checks exercise outward rounding and output preservation on error.

In the DejaVu Sans 2.35 U+00D6 control, the left dot moves 391 units to
the right over the stationary body. At 150 units of clearance the first
entry lies in [0.03729332305, 0.03729332316] on the normalized axis.
The 194-node proof passed replay. An independent test uses a supporting
tangent of the explicit quadratic cap to exclude all earlier positions
and a point on that arc to confirm the upper bound. The 146-unit query
proved separation over the full axis.

## build and replay

All 52 tests passed on macOS arm64 with Apple Clang 17 in Release and
with Clang 22.1.8 under AddressSanitizer and UndefinedBehaviorSanitizer.
The shared library exported all 44 functions declared in the C11 header.
The core-only, full C++ and relocated C11 consumer checks passed.
The reader, production fixtures and affine inventory passed. A separate
run reproduced all 646 archived verifier verdicts.

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release --parallel 3 --timeout 300
ctest --test-dir out/build/release -R first_contact -V
cmake --build --preset release --target check_reader shape_study check_production_cases
```

See [first contact](docs/contact.md) for the API and mathematical limits.

## glyphometry 0.15.0 validation

## continuous clearance

- Two unit squares have a single corner contact at axis value 1/3.
  All 17 static instances at k/16 have positive boundary distance.
  The continuous proof gives zero at 1/3 and at 2/3 after axis reversal.
- A rotating edge has squared distance
  `((1-u)^2 + u^2) ((1-t)^2 + t^2)` from the origin. The exact minimum
  is 1/4. The test requires a Bernstein leaf, a matching witness and
  replay at zero tolerance. With subdivision disabled the wider bounds
  leave contact undecided.
- For 128 pairs of translating rectangles, clipping relative displacement
  against the two coordinate intervals reduces the problem to separate
  quadratic minima. Each exact squared result matched that calculation.
- For 24 pairs of moving cubics, the lower and upper curves have fixed
  horizontal supports separated by h. Their extrema align at a prescribed
  non-dyadic axis value. Every verified enclosure contained h²,
  with distance width at most 1/4096 design unit.
- A controlled translation of the left dot of DejaVu Sans 2.35 U+00D6
  by 391 design units gave minimum boundary distance 147. The midpoint
  attained that distance. Replay checked a forest of 112 nodes.
- Altered witnesses, changed masters, wrong bounds, invalid corner indices,
  trailing, truncated and overdeep partitions were rejected.

## toolchains

All 51 tests passed on macOS arm64 with Apple Clang 17 in Release
with warnings as errors and with Clang 22.1.8 under AddressSanitizer
and UndefinedBehaviorSanitizer. The shared library exported the 43
functions in the C11 header. The installed C11 and C++ packages, a
core-only consumer and both documentation examples were exercised.
The reader, production cases and affine inventory passed. The separate
archive replay reproduced all 646 recorded verdicts.

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release --parallel 3 --timeout 300
ctest --test-dir out/build/release -R continuous_clearance -V
cmake --build --preset release --target check_reader shape_study check_production_cases
```

See [continuous clearance](docs/sweep.md) for the proof and API.

## glyphometry 0.14.0 validation

## affine families

A fresh scan of the supplied DejaVu Sans 2.35 indexed 6,178 outlines
from 6,241 glyphs. The 63 exclusions were empty. The 4,748 distinct
keys included 745 repeated groups containing 2,175 glyphs. Comparing
each member to the first glyph of its group gave 1,430 pairs. All
3,109 returned maps passed independent replay on the source curves.
There were no unresolved comparisons in this run.

The study archive contains the inventory and separate certificates
for the reflection of A, its half-turn, the reflection from U+2200
to U+2C6F and the first of two maps from U+27A1 to U+2B06. A fresh
measurement gave 676,093 shared square units, 2,267 added and 2,267
removed for U+2200 and U+2C6F. Rerunning the four comparisons, the
family search and the complete inventory matched the archived JSON.

## independent controls

- Fix the first three vertices of a quadrilateral at (0,0), (1,0)
  and (0,1). Choose the fourth from the integer square [-3,3]²
  excluding the three lines through pairs of fixed vertices. This
  gives 32 paths, including crossings. For each of the 1,024 ordered
  pairs enumerate the eight possible cyclic correspondences. Check
  the last vertex by barycentric coordinates. The search returned
  exactly this set of maps in every case.
- Apply 96 seeded invertible rational transforms to a cubic contour.
  Change its units per em, subdivide twice, elevate a straight edge,
  move the contour start and alternate traversal direction. Each case
  recovered the generating map and passed independent replay.
- Check a stationary split at 2/7, a knot across the contour start,
  a smooth join of different polynomials, opposite hole directions
  and a coordinate perturbation of 2^-85. Altering a matrix or a
  certified parameter interval caused verification to fail.
- The cross-font query located U+20BA in 2.36 at gid 2960 from
  gid 2959 in 2.35. The only recovered map was (x, y - 5).

## build and replay

On macOS arm64 all 50 tests passed in Release with Apple Clang 17
and warnings as errors. The same 50 passed with Clang 22.1.8 under
AddressSanitizer and UndefinedBehaviorSanitizer. The installed C11
library exported all 42 declared functions. Separate consumer builds
covered the core package, verifier and relocated shared C library.
The C++ example in the shape guide compiled against the install.

The reader matched all 20 FreeType controls. Fresh ink measurements
on 7,200 pairs passed replay, including 14,096 additional area checks
by the moments calculation. The production fixtures passed. A separate
run reproduced all 646 archived verifier verdicts. These counts concern
the bundled fixtures and the stated toolchains.

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release --parallel 3 --timeout 300
cmake --build --preset release --target check_reader shape_study check_ink check_production_cases
build=out/build/release
cmake -DVERIFY="$PWD/$build/glyphometry-verify" -DWORK="$PWD/out/replay-014" -P tests/packaging/replay-certificates.cmake
cmake -DSOURCE="$PWD" -DWORK="$PWD/out/package-014" -P tests/packaging/check.cmake
```

[Shape definitions, limits and replay](docs/shapes.md)

## glyphometry 0.13.0 validation

ink measurements

the new run used a maximum interval width of 1/1024 square left design
unit. each pair generated a fresh json certificate. the verifier rebuilt
the partition and checked its areas and bounds. the last column counts
single outlines on which the independent nesting and moments calculation
also completed. every such area lay in its reported interval.

```text
corpus            pairs   replayed   exact areas   changed   moment checks
dejavu sans        6241       6241          6175        38           12321
bangers             583        583            52       576            1047
fira control          7          7             4         3              14
atkinson self       369        369           362         0             714
total              7200       7200          6593       617           14096
```

exact areas means that the joint error was zero. the other 607 pairs
have bounded area intervals. all 617 pairs marked different by the
outline comparison had a strictly positive lower bound for the changed
area. all 6583 equal pairs had an upper bound of zero for that change.
the denominator counts paired glyphs, including the self comparison.
the corpus is a regression set and does not establish coverage of
arbitrary fonts.

for U+20BA in dejavu sans 2.35 and 2.36, the area of the symmetric
difference lies between 21652.55467043 and 21652.555061557. the two
unit strip from x = 399 to 401 and y = 0 to 1498 gives an exact change
of 20, with ten square units added and ten removed. a minimum overlap
of 0.96 passes, 0.97 fails and 0.968720477 remains undecided at the
default width.

the source code pro regular otf and ttf fixtures each have 13 svg
records. the reader now checks their ranges individually. the two
ordinary H outlines give equal fill. for O the intersection over union
lies in [0.997874817, 0.997874819]. both production comparisons were
replayed. the stored reports from earlier releases remain unchanged.

analytic checks

- a parabola clipped at half height gives an area of sqrt(2)/3. the test
  squares the rational endpoints and checks the inequalities directly.
- 128 seeded arrangements of overlapping, reversed rectangles matched
  exact integer cell counts, including clipped and affine images.
- 64 cubic sections matched closed polynomial integrals at rational cuts.
- tests cover cancellation, self-intersection, non-dyadic subdivision,
  unequal upm, zero area, thread determinism, partial results, clipped
  certificates, invalid depth streams and altered claims.

build and replay

on macos arm64, 48 tests passed with apple clang 17 and warnings as
errors. the same 48 passed with clang 22.1.8 under address and undefined
behavior sanitizers. the reader matched 20 freetype controls. the shared
library exported the 40 entry points declared by the c11 interface.
the installed headers and archives were exercised from separate projects.
all 646 archived packet verdicts matched. archived packets are counted
separately from the new ink checks.

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release --parallel 4
cmake --build --preset release --target check_reader check_ink check_production_cases
build=out/build/release
cmake -DVERIFY="$PWD/$build/glyphometry-verify" -DWORK="$PWD/out/replay-013" -P tests/packaging/replay-certificates.cmake
cmake -DSOURCE="$PWD" -DWORK="$PWD/out/package-013" -P tests/packaging/check.cmake
```

the ink target first reruns the paired benchmark. inspect the new
tab-separated measurements in `out/build/release/ink`. use fresh work
directories for replay and packaging. see [ink measurements](docs/ink.md)
for the proof and its limits.

glyphometry 0.12.0 validation

the macos arm64 release build passed 44 tests with apple clang 17, boost
1.92 and freetype 2.15.0. the same tests passed under clang 22.1.8 with
address and undefined behavior sanitizers. the native reader matched all
20 freetype controls. a separate c11 project linked the installed shared
library after relocation. the macos export list matched all 39 declarations
in the c header.

paired outline comparisons

```text
corpus                 paired   equal   different   unresolved   verified
dejavu sans              6241    6203          38            0       6241
bangers                   583       7         576            0        583
fira control                7       4           3            0          7
atkinson self             369     369           0            0        369
total                    7200    6583         617            0       7200
```

the denominator includes only paired glyphs. twelve glyphs in the newer
dejavu face had no partner. bangers had three unpaired on the left and
ten on the right. the benchmark replayed fresh proofs for every pair.
a separate replay of 646 archived packets reproduced every stored verdict.
these are regression checks on the supplied fixtures.

the previous scanner stopped at the polygon pair limit on medium shade
(U+2592). after ordering edges by their minimum y, pairs with disjoint open
height ranges consume no intersection tests. the same limit now permits
the comparison. at (563/2, -1019/2) the old winding is -1 and the new
winding is 0. the verifier accepted the difference certificate.

line sections

the vertical cut at x = 400 intersects the turkish lira stem over [5, 1498]
in dejavu sans 2.35 and [0, 1493] in 2.36. added and removed lengths are
both 5. the test for the parabola y = x(2-x) at y = 1/2 checks the
irrational length by squaring its rational bounds. section tests also cover
axis reversal, diagonal cuts, contours with opposite winding, tangencies,
degree elevation, subdivision, cancellation and work limits. section
results are checked analytically outside the serialized proof benchmark.

reproduction

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release --parallel 4
cmake --build --preset release --target check_reader check_benchmark check_production_cases
build=out/build/release
"$build/glyphometry" --glyph U+2592 fixtures/historical/DejaVuSans-2.35.ttf fixtures/historical/DejaVuSans-2.36.ttf
"$build/glyphometry-section" fixtures/historical/DejaVuSans-2.35.ttf 2959 fixtures/historical/DejaVuSans-2.36.ttf 2960 400 0 0 1
cmake -DVERIFY="$PWD/$build/glyphometry-verify" -DWORK="$PWD/out/replay-012" -P tests/packaging/replay-certificates.cmake
cmake -DSOURCE="$PWD" -DWORK="$PWD/out/package-012" -P tests/packaging/check.cmake
```

use fresh work directories for replay and packaging.

glyphometry 0.9.0 validation

centered marks on an asymmetric body

in dejavu sans 2.35, the two inward dot edges of `Ö` are at x = 713 and
901. their midpoint is 807, exactly the x coordinate of the body's crest.
both dots have the same floor height. even so, the translation that maximizes
the smaller of their two vertical clearances is about 0.14827143 font units
to the left. the maximum clearance is about 152.0063074522 font units.

the experiment moves both original dots together, without changing their
spacing, shape or height. displacements are restricted to [-32,32] in the
original 2,048-unit glyph frame. the source is glyph 152. the role manifest
covers all four contours. the test uses unhinted geometry and measures
clearance at the same horizontal coordinate on the mark and the body.

the 152-unit threshold was selected after inspecting the unshifted glyph.
it is the next integer above the smaller baseline clearance. the following
counts cover all allowed shifts on each zero-origin grid. positive shift
is rightward. these are design-space grids chosen for the experiment.

```text
grid step      positions tested       shifts meeting the threshold
1                           65       none
1/2                        129       none
1/4                        257       none
1/8                        513       -1/8
1/16                     1,025       -3/16, -1/8
```

the continuous feasible set is a closed interval with endpoints near
-0.2055248643 and -0.0908386169. at depth 32 the producer proves that
[-0.20552474,-0.09083875] lies inside it and that nothing outside
[-0.20552488,-0.09083860] lies in it. these decimal bounds were rounded
in the directions appropriate to an inner and an outer interval. the packet
stores rational endpoints. at depth 1 the possible number of integer
solutions was still between 0 and 65. at depth 8 one feasible point was
certified. at depths 16, 32 and 48 the two grid counts matched at every step.

independent derivation

on the two exposed quadratic caps let t run from the crest toward the flank.
the horizontal distances from the crest have the following polynomials.
the vertical clearance at the corresponding inward dot edge has the same
polynomial on both sides. the c++ test checks the original control points.

```text
left distance    630t - (253/2)t²
right distance   628t - 126t²
clearance        147 + (421/2)t²
```

at the optimum the two clearances agree, so the nonnegative parameters
agree. the inward edges stay 188 units apart. adding the distances gives
`505t² - 2516t + 376 = 0`, with a unique root in [0,1]. substituting it
gives the displacement `-t + t²/4`. the slight difference between the
horizontal coefficients accounts for the offset despite exact centering.

at clearance 152, `t = sqrt(10/421)`. the right dot permits shifts greater
than or equal to `-94 + 628t - 126t²`. the left permits shifts less than or
equal to `94 - 630t + (253/2)t²`. intersecting these inequalities gives the
continuous interval. exact rational comparisons after squaring the
nonnegative sides reproduce all 1,989 entries across the five grids.

if the dots can instead be edited independently in integer units, keeping
their heights fixed, the least spacing increase meeting the threshold is
one unit. moving only the left dot one unit left achieves it. if the pair
center must stay fixed, moving each dot one unit outward achieves the
minimum two-unit increase. the test examined all 4,225 integer pairs in
the specified displacement ranges.

comparison with the previous release

a second program uses only the 0.8.0 public scalar clearance interface and
its verifier. compiled against the released 0.8.0 libraries, it checked both
dot measurements at each of the 513 eighth-unit shifts. 512 shifts fell
below 152 and one met it. all 513 rows were decided. compiling the same
program against 0.9.0 reproduced the result file byte for byte. on the
integer grid, zero was the unique best shift. its bottleneck was in
[151.9900299,151.9900339]. the advantage of continuous placement over the
best integer shift is between 0.01627 and 0.01628 font units in this glyph.
the new packet also covers translations between all sampled positions.

scope and controls

the seven additional font and glyph pairs were fixed before running the
corpus probe. three yielded verified measurements. lowercase `ö` in
dejavu 2.35 meets the threshold throughout [-32,32]. in 2.36 the capital
and lowercase outlines each matched the corresponding 2.35 records exactly.
the four atkinson and bangers rows lacked an unambiguous pair of isolated
upper rectangles. all four remain in the corpus output. these results
establish the grid exclusion on one distinct capital outline. the experiment
does not measure perceptual preferences or display rasterization.

the producer and verifier share rational arithmetic, input types, the font
reader and role binding. the verifier derives threshold boundaries independently
from the curves. the analytic test also checks endpoint maxima, a singleton
feasible set and a near tie disturbed by a vertical shift of 2^-100.
[mathematical assumptions and prior work](https://github.com/artofufuk/glyphometry/blob/v0.9.0/docs/geometry.md#common-horizontal-translation-of-two-marks).

reproduction

```sh
cmake --preset release
cmake --build --preset release --parallel 4
ctest --preset release
bin=out/build/release
"$bin/glyphometry-paired-clearance" fixtures placement.json 152 32
"$bin/glyphometry-verify-paired" fixtures placement.json 152 32
"$bin/glyphometry-paired-corpus" fixtures
"$bin/glyphometry-paired-fixed-grid" fixtures/historical/DejaVuSans-2.35.ttf
```

the [evidence directory](https://github.com/artofufuk/glyphometry/tree/v0.9.0/evidence/releases/0.9.0)
contains the placement packet, verifier output, corpus and full grid records,
and local test results. the [0.8.0 validation](https://github.com/artofufuk/glyphometry/blob/v0.8.0/VALIDATION.md)
covers the earlier single-placement localization experiment.

outline math in 0.10.0

the outline functions are checked by `glyph_math_test` and
`winding_moments_test`. they cover intersections of lines, quadratics and
cubics with exact and enclosed points, coincident curves, boolean operations
on squares, rings, a figure eight, shared edges and curved lenses, smooth
quadratic conversion against its error bound, master compatibility and
interpolation, and agreement of the floating point hit test with the exact
winding on a 41 by 41 grid. the fill certificate was run on every glyph of
three fonts: 365 of 365 in atkinson hyperlegible, 589 of 589 in bangers and
6177 of 6178 in dejavu sans 2.35. the remaining dejavu glyph, `ţ`, has a
comma that touches the stem at one point, so refusing it is correct.

all tests passed in a release build and under undefined behaviour sanitizer
on macOS with apple clang. the address sanitizer and the fuzz targets were
not run for this release, and the hosted continuous integration did not run.

outline math in 0.11.0

`glyph_math_test` and `outline_math_smoke` extend coverage to inter-outline
euclidean and horizontal distances, directed and symmetric hausdorff distances,
algebraically certified parallel curve and outline offsets (`round`, `miter`
and `bevel` joins, thin-stem collapse and ring offsets), closed-form cubic
double points, master contour/start repair, and degree-4 cubic cusp and loop
path hazards across master interpolations.

on real font outlines:
- in dejavu sans 2.35 `Ö` (gid 152), `horizontal_distance` between the left
  and right dots is exact `[188, 188]`, and `fill_distance` between the left
  dot and the body lies in `[151.229, 151.229]` (`non-overlapping`).
  `offset_outline` with `round` joins expands the baseline area `868128` to
  `966796` at `+10` and erodes it to `770888` at `-10`, preserving all 4 contours.
- in source code pro (`fixtures/production/source-code`), comparing the cff
  cubic outlines against their truetype counterparts gives a certified
  `hausdorff_distance` of `[0, 0]` on `H` (U+0048) and `[0.321196, 0.321625]`
  on `o` (U+006F); converting the cubic `o` with `to_quadratics(..., 1/2)`
  achieves a certified hausdorff error in `[0.205762, 0.206192]`, well below
  the `0.5` unit target.

all 37 ctest targets, `check_reader`, `check_benchmark`, the packaging
consumer matrix (`tests/packaging/check.cmake`), and `glyph_math_test` plus
`outline_math_smoke 200` under `-fsanitize=undefined` passed on macOS apple
clang with zero warnings in `src/geometry/`. (address sanitizer was omitted
locally because `libclang_rt.asan_osx_dynamic.dylib` stalls in `dyld` on
macOS 26.5.2.)
