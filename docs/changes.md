changes

0.37.0 (unreleased)

- place glyphs with Apple's `kerx` and `ankr` tables in `Shaper`: pairs and
  classes, kerning in a context, movement across the line and marks on
  anchors. A script keeps its rules for marks in a font with `morx`. Random
  texts in 151 fonts of macOS give the glyphs and positions of HarfBuzz in
  142 of them. The others differ in a few unusual sequences, in the tracking of
  a `trak` table, and in the direction of Old Hungarian.
- read the colors of fonts with `ColorFont`: palettes, COLR layers and paints
  at any location of a variable font, pictures of CBDT and sbix, and SVG
  documents. `glyphometry-color` writes a glyph as SVG. The colored
  glyphs of 14 fonts equal what HarfBuzz and fontTools read, apart from two
  emoji whose last layers HarfBuzz leaves out. See [color](color.md).
- write a font with some of its characters or glyphs with `subset_font` and
  `glyphometry-subset`. Glyphs keep their numbers, so that features, colors
  and axes go on working, or move together for a document. Random subsets of
  231 font files draw, measure and shape like the full fonts in HarfBuzz. See
  [subsets](subset.md).
- read CFF fonts whose font matrix is one over the em rounded to a few
  digits, such as the OpenType files of Inter. They were rejected.
- accept the outlines of fonts with COLR, CBDT or sbix, as before for SVG.
  Glyphs that these tables draw are rejected one by one, and
  `Font::stored_outline` gives their outlines all the same. Fonts with black
  and white bitmaps besides their outlines are read as if they had none.
- apply Apple's `morx` table in `Shaper`: rearrangement, contextual and other
  substitutions, ligatures and insertion. Random texts in 14 test fonts of
  Unicode and in two fonts with the table give the glyphs of HarfBuzz.
- shape the scripts whose syllables are reordered: nine scripts of India,
  Khmer, Myanmar and more than 80 others that OpenType gives to one universal
  engine, such as Sinhala, Tibetan, Javanese and Mongolian. 200 random texts
  in each of 188 Noto fonts give the glyphs and positions of HarfBuzz, apart
  from Syriac texts with an abbreviation mark.
- shape Arabic, Syriac, Hebrew, Thai, Lao and Hangul text with `Shaper`, in
  every direction and at any location of a variable font. Text is normalized
  to what the font has, joiners stay invisible, digits around a fraction
  slash become a fraction, and fonts without GPOS or GDEF get kerning, mark
  placement and glyph classes from elsewhere. The source of the shaper moved
  to `src/shaping/`. Random text in 60 fonts gives the glyphs and positions
  of HarfBuzz. See [shaping](shaping.md).
- change `ShapeOptions`: `features` holds settings with a value and a range,
  `default_features` turns off everything else, `script` may be empty and
  `direction` is new. `alternate` is gone; the value of a feature picks the
  alternate, from 1. `glyphometry-shape` has `--set`, `--direction` and
  `--location`.
- fix cursive attachment in `Shaper` without the `RightToLeft` flag. The
  first glyph stays on the baseline and not the last.
- add character data from Unicode 17 (categories, joining types, syllable
  roles, canonical decompositions, mirrored shapes), written by
  `experiments/unicode/tables.py` and used by the shaper. Its license is in
  `notices/unicode.txt`.
- read names with `FontNames`, in a language with a fallback, and metrics
  with `FontMetrics` and `GlyphMetrics`, at any location of a variable font:
  line metrics, x-height, underline (MVAR), horizontal and vertical advances
  (HVAR, VVAR), vertical origins (VORG) and glyph boxes. They equal those of
  HarfBuzz on nine font files, up to one unit of rounding in vertical origins.
- draw glyphs of CID-keyed CFF fonts, such as the CJK fonts of Adobe and
  Google, and of CFF2 fonts, static or at a location of a variable font.
- normalize locations with `avar` version 2, whose deltas move an axis by
  the positions of the others. `AxisSpace::independent()` tells such fonts
  apart; range queries, which need independent axes, reject them.
  `FixedFont::normalize` takes a whole location.
- read WOFF 1.0 fonts and Mac data fork suitcases (`.dfont`) wherever a font
  is opened, with a DEFLATE decoder of glyphometry's own. A WOFF2 file that
  transforms hmtx and stores glyf as it is opens too.
- fix five wrong results. `curve_distance` and `fill_distance` could stop
  with a lower bound above the distance, so that crossing outlines were
  reported as separate. Boolean operations placed crossings up to 0.3 units
  off at the default tolerance, which also moved offsets, overlap areas and
  studio edits. Crossing directions could be zero beside an exact root.
  `combine` and `remove_overlaps` rejected outlines with repeated points.
  The `OS/2` Unicode ranges of written fonts were incomplete.
- fix contextual rules in `Shaper` that remove a glyph and then name it
  again, or form a ligature beyond the glyphs they match. A chained rule
  may leave out its backtrack or lookahead ClassDef.
- fix a crash in `Shaper` on a cursive chain through a very long run.
- `Shaper` made from a face throws `std::runtime_error`, as documented, when
  a damaged GSUB names a glyph outside the font. It threw
  `std::out_of_range`, which a caller may not expect.
- find polynomial roots with integers instead of fractions. Offsetting three
  glyphs of DejaVu Sans takes 0.21 s instead of 4.4 s with the same outlines.
- fuzz the shaper and the MCP server, and compile the sanitizer preset with
  warnings.
- shape text with `Shaper`: GSUB types 1 to 6 and 8 and GPOS types 1 to 8
  with lookup flags, GDEF classes, mark filtering sets, ligature components
  and cursive chains. On 982 runs across 88 fonts the glyphs and positions
  match HarfBuzz. See [shaping](shaping.md) and the
  `glyphometry-shape` example.
- `LayoutTable::Lookup` reports its mark filtering set and `LayoutTable`
  exposes its bytes. A required feature index beyond the feature list is
  treated as none, as shapers do, instead of rejecting the table.
- read WOFF 2.0 fonts and collections wherever a font is opened: `Font`,
  `FontFace`, `FontCoverage` and `VariableFont`, from a path, bytes, an
  adopted, borrowed or mapped buffer. Transformed glyf, loca and hmtx
  tables are rebuilt; FreeType is no longer needed for WOFF2.
- decode Brotli (RFC 7932) with a decoder of glyphometry's own, the
  first step to reading WOFF2 without other libraries. Every length, code
  and distance is checked; damaged, truncated or oversized streams are
  rejected before anything is read or written out of bounds.
- read GSUB and GPOS with `LayoutTable`: language systems, features,
  lookups (Extension lookups resolved), single and ligature substitutions
  and pair adjustments, as a shaper applies one lookup. Every offset is
  checked and listing stops at a fixed amount of work. The
  `glyphometry-layout-info` example prints them line by line.
- preflight source, TrueType or combined output. Verify the requested
  files against a project, revision and proposal with `export_checked`.
- add `--require-preflight` for editing sessions that disable direct
  exports. Expose profile names and recovery codes to MCP clients.
- test live tool and prompt discovery against all five launch profiles.
  Include a [client configuration](../examples/mcp/stdio.json).

0.36.0 (unreleased)

- require an independent release signature in the new [approval](approval.md)
  profile. Verify individual copies against signed sets with Merkle proofs.
- record successive checkpoints in an operator-managed store. Reject
  stale proofs and recheck the active edition during limited review.
  Guarded checks require expiry and an external minimum checkpoint.
- add approved TTS sealing and opening, detached claim support and an
  independent approval signature fixture. Preserve the GMOW and TTS bytes.

0.35.0 (unreleased)

- sign [owner claims](ownership.md) for standalone fonts. Issue a
  detached record, stamp a copy or seal a new copy per delivery.
- expose a fixed PNG and verified claim in a separate MCP profile.
- review and discard staged edits, remap glyphs with their references,
  change names and vertical metrics and check export digests.

0.34.0 (unreleased)

- add [TTS v1](tts.md) for signed, encrypted delivery of one font to
  one recipient. require a separate trusted publisher and pin the
  source and envelope digests. keep the TYQ wire format unchanged.
- expose the local MCP catalogue with [--describe](mcp-guide.md), including
  the tools enabled by verified TYQ bindings. check the unbound schemas
  against the executable.
- add an optional installed C++20 delivery component and check both
  signing and recipient key records at the archive boundary.

0.33.1 (unreleased)

- check the simple TrueType glyph profile throughout a signed publication.
  honour cancellation during horizontal separation and after signing.
- reuse verified GPOS offsets and update checksum differences in each
  instance. preserve the TYQ v1 wire format.
- report release pinning, ancestry and size-specific clearance in MCP.
- unlock a local signing key once per publication. protect output creation
  and reject renamed signing keys when packaging distributions.
- keep core and C clients usable when optional TYQ dependencies are absent.

0.33.0 (unreleased)

- add [TYQ](tyq.md) publication, verification and size-specific TrueType
  rendering, with an optional link to the previous signed release.
- bound rounded cubic pair adjustments over the full optical interval.
  check them against the horizontal separation of decoded outlines.
- expose verified publications through two read-only MCP tools.
  keep the local signing key encrypted outside the publication.

0.32.0 (unreleased)

- add [project editing](studio.md) with reviewable proposals, revision
  checks, undo and redo, nominal proofs and reloadable source files.
- export UFO 3 ZIP with editable curves, anchors and pairs. compile
  horizontal pair adjustments into GPOS and compare against HarfBuzz.
- inspect counters, stems and interpolation hazards. fit spacing to a
  reference and check horizontal limits on source and decoded outlines.
- embed the same design tools through a [C11 interface](../include/glyphometry/studio.h).

0.31.0 (unreleased)

- compile closed paths into a static TrueType font from C11 and C++20.
  check the encoded curves and bound nonzero-fill change after grid fitting.
- add a [local MCP server](mcp.md) for original drawings, font measurement
  and variable node checks. export the same requests locally with JSON and
  Markdown reports.
- add [page-coordinate examples](../examples/typeface) and compare the
  generated font with FreeType, HarfBuzz and Core Text when available.

0.30.0 (unreleased)

- check a [subdivision over a variation box](variation-join.md) in C++20
  and C11. report a failed join or two conflicting cuts in axis coordinates.
- preview a selected node in a variable TrueType font with the
  [C11 host](native-plugins.md#preview-a-variable-font). check internal
  variation peaks before loading the module. existing v1 modules still work.

0.29.0 (unreleased)

- add a [native C11 plugin interface](native-plugins.md). preview
  multi-master changes on immutable drawings and publish them as one
  undoable edit. reject stale and incomplete proposals.
- import and export [anchors and handles](anchors.md) in contour order.
  opt into cubic degree elevation and reject precision loss on export.
- [remove subdivision points](unsubdivide.md) at a common rational cut
  after checking every reconstructed control. expose the operation to
  native plugins.
- expose [shared TrueType point planning](grid.md) and interpolation
  hazards to C clients. build the example host and three modules with
  a C compiler against the installed package.

0.28.0 (unreleased)

- convert matched cubic masters to [quadratics](quadratic-plan.md)
  with a common partition. minimize the segment count for a distance
  tolerance or the maximum error for a segment budget.
- plan [stored TrueType points](truetype-plan.md) on that partition.
  verify the error after rounding, including the closing segment.
  read contours that begin off curve or contain only controls.
- align static TrueType components by stored point numbers, including
  nested components. expose the original pair in C++ and in the CLI.
  rebuild C++ consumers because the layout of `ComponentInstance` changed.

0.27.0

- measure control and tight trace boxes for a batch of glyphs at one
  [location](fixed-font.md#measuring-a-batch). stream active variation
  data and reuse scratch space within a call. preserve point attachment,
  component rounding and limits on work for each glyph.
- [fit positioned text](placement.md) in a viewport, identify the glyph
  at each limiting edge and lock a box anchor across weight changes.
  minimize uniform atlas padding with a limit on how many origins move.
- [open variable fonts](font-access.md#choose-who-owns-the-bytes) from
  a transferred buffer, borrowed bytes or an immutable file. share the
  table directory and compact format 4 mappings. reject nonregular files
  for snapshot reads on macOS and Linux.
- accelerate packed point decoding and offset checks on supported Arm
  targets. keep scalar paths and test them against the same data.

0.26.0

- find the widest safe axis interval for a set of [atlas slots](atlas.md)
  and the minimum padding for a chosen span. report exact user ranges,
  limiting glyphs, edges and per-glyph envelopes in C++ and on the CLI.
- precompute scalar-independent point displacements and specialize
  the common case of one active dense variation tuple at unit scale.
  keep the rounded slope calculation for interior interpolation.
- share a standalone FontFace with the full Font reader. retain the
  ownership contract of the face. check format 4 glyph spans before
  reading them and accelerate PostScript name checks on arm64.

0.25.0

- add [FixedFont](fixed-font.md) for variable TrueType glyphs by ID.
  evaluate one location, compile a reusable drawing or read the base
  outline directly.
- find every signed 16.16 user value that maps into an inclusive range
  of F2DOT14 ticks, including flat avar segments and unreachable ticks.
- add an opt-in read-only mapping for immutable files on macOS and
  Linux. path and byte constructors retain their snapshot semantics.
- compare single locations and complete weight sweeps against FreeType
  with file and memory inputs. check quantized ranges against rational
  normalization on every axis in the variable font corpus.

0.24.0

- add [FontFace](font-access.md#read-a-collection) for selected faces,
  checked table views and standalone extraction from TTC and OTC files.
- compile compact Unicode coverage into a [paged GlyphMap](font-access.md#map-a-stream-of-characters)
  for allocation-free nominal lookup. add an optional FreeType adapter.
- compile fixed glyphs directly from integer points and tuple deltas.
  preserve sparse reference order and accumulate repeated indices in
  signed 64-bit storage before checking the fixed range.
- retain validated loca, gvar and hmtx arrays in the source snapshot.
  share rational HVAR supports on first use.

0.23.0

- compile directly for the 26.6 grid with `VariableFont::fixed_glyph`.
  use this path for clip profiles and lattice deviation scans.
- add [`FontCoverage` and `Font::glyph_id`](font-access.md) for direct
  character lookup. use the same compact index in C11 and CLI selection.
- validate character ranges and post names on open. share the full
  mapping tree, names and digest across copies on first request.
- use hardware SHA-256 instructions where the Arm target enables them.
- add `control_bounds` for stored point extrema with an Arm64 vector
  path and a portable implementation. keep `grid_bounds` for the trace.

0.22.0

- add [`grid_bounds` and `clip_profile`](grid-bounds.md) for unhinted
  quadratic outlines. keep implied joins exact and round the enclosing
  rectangle outward only at the grid boundary.
- add `clip` for one glyph or the entire font. check a supplied frame or
  the union of the endpoint boxes and return the affected tick ranges.
- compare each side with a separate polynomial sign test. include
  FreeType and optional Core Graphics measurements in the experiments.

0.21.0

- correct the two off-diagonal coefficients of component transforms in
  26.6 and binary32 outlines. the exact transform was already correct.
- preserve the order of binary32 displacement accumulation, component
  translation and matrix rounding for mixed variation tuples.
- add [`FixedGlyph` and `lattice_deviation`](variable.md#every-encoded-position-on-one-axis)
  for allocation-free point evaluation and exhaustive checks of a
  single post-avar F2DOT14 interval with continuous curve parameters.
- add `deviation --lattice`, independent FreeType replay and offline
  regressions for rotations, rounding plateaus and missed crossings.

0.20.0

- reproduce the effect of fixed-point and binary32 arithmetic on
  [sampled outlines](variable.md#sampled-outlines). keep continuous
  interpolation, advance fitting and knot planning exact.
- add `VariableGlyph::sample`, `sampled_deviation` and the `--sampled`
  option for `instance` and `deviation`. sampled reports have separate
  schemas and can include additional normalized axis positions.
- check curve displacement against FreeType and HarfBuzz using an
  independent subdivision algorithm. include offline regressions for
  stored points, component offsets and implied quadratic endpoints.

0.19.0

- read [variable TrueType outlines](variable.md) and horizontal advances
  directly from the font. expose axes, normalization, instances and
  advances through C++20 and C11.
- find every interval along one axis where a fixed run of glyphs has
  an advance in the requested band. include isolated points, plateaus
  and disjoint solutions.
- bound continuous outline error when replacing intermediate variation
  regions with a corner blend. choose a smallest common set of knots
  on one axis for a glyph selection and an error tolerance.
- compute [directional extrema](support.md) and compare projected widths
  exactly for lines, quadratics and cubics, including tied extrema.
- add `axes`, `instance`, `fit`, `deviation` and `plan` commands. reproduce
  the six-font comparisons with FreeType and optional HarfBuzz.

0.18.0

- [audit joins](joins.md) across a bilinear cell in C++20, C11 or
  `glyphometry joins`. locate new stationary derivatives and angle
  failures. bound the maximum tangent of acute turns.
- include isolated cubic events and all distinct control reversals
  along a single axis. distinguish antiparallel tangents from right
  angles and simultaneous handle retractions.
- require matching units and frames when pairing or interpolating
  masters. check segment lengths before accessing controls.
- split horizontal distance queries at rational extrema. retain
  conservative bounds when the search reaches a resource limit.
- replay measured join failures on rebuilt outlines. compare selected
  positions with normalized FreeType instances in the optional inventory.

0.17.0

- model each contour's signed area over a bilinear design cell with
  [`area_model`](area.md). query exact threshold relations, enclose a
  matching location and bound both extrema.
- replay the model with `verify_area_model` using exact quadrature.
  expose level and extrema queries through `gm_area_level` and
  `gm_area_extrema` in C11.
- compute `signed_area` and single-axis area hazards directly from
  Bézier control pairs. avoid building intermediate outlines and
  computing unused moments.
- add an optional two-axis font inventory and signed area benchmark.
  remove duplicate JSON linkage from the profile tool.

0.16.0

- find the earliest time two interpolating outline boundaries reach a
  clearance threshold with `first_contact` or `gm_first_contact`.
- retain exact rational times, including double roots. return a proved
  clear prefix and an attained witness for bounded entries.
- independently check each prefix with `verify_contact`. distinguish
  complete separation from an unresolved interval.
- share the sweep partition, input checks and work budgets between
  minimum distance and first contact.

0.15.0

- bound the minimum distance between moving outline boundaries along
  a shared interpolation axis with `sweep_clearance`.
- combine convex hull supports with quadratic minimization of the
  squared-distance Bernstein coefficients. report an attained witness.
- verify the complete parameter partition and witness with `verify_sweep`.
  expose outward distance bounds and the witness axis to C11 callers
  with `gm_sweep_clearance`.

0.14.0

- search one font or a second font for affine copies of an outline with
  `glyphometry find`. enumerate repeated families with `glyphometry shapes`.
- recover all invertible maps with `match_shapes`. preserve exact degree
  elevation, rational subdivision and simultaneous contour reversal.
- replay the restrictions on the original curves with `verify_shape`
  or save a certificate with `glyphometry match --proof`.
- expose keys and outward bounded coefficients to c11 callers with
  `gm_outline_shape_key` and `gm_match_shapes`.
- build a working example with the `demo` target and rerun the complete
  dejavu sans 2.35 inventory with `check_shapes`.

0.13.0

- measure shared, added and removed ink on a whole glyph or inside a
  rectangle with `compare_ink`, `gm_compare_ink` and `glyphometry-ink`.
  compare faces on different design grids using the exact upm ratio.
- integrate isolated bézier arcs analytically. bound unresolved crossings
  and derive rational overlap and dice intervals under nonzero fill.
- replay an ink certificate by reconstructing its subcurves, integrating
  polygon boundaries and checking the area transferred by each isolated arc.
- use unicode selectors and an inclusive iou threshold in build scripts.
- check svg coverage by glyph id so ordinary cff1 and truetype outlines
  remain accessible in mixed fonts.
- run the ink comparison and replay on the paired corpus with `check_ink`.

0.12.0

- compare nonzero fills along any oriented line with `compare_section` and
  `glyphometry-section`. the result bounds added and removed ink separately.
- resolve the medium shade change in dejavu sans by considering only edge
  pairs whose open height intervals overlap.
- use exact winding near curves and preserve interval bounds across the c
  interface. inverse arc length returns no result for an unproved bracket.
- reject inconsistent unicode variation records and out-of-range glyph ids.
  check raster capacity with `gm_fast_render_sdf_into`.
- install the paired clearance headers and the optional shared c library.
  test it from a separate c11 project after relocation.

0.11.0

certified distances, hausdorff metric, parallel curve and outline offsetting,
and complete cubic path singularity checks for variable glyphs:

- `curve_distance`, `fill_distance` and `horizontal_distance` measure minimum
  euclidean curve distance, nonzero fill distance (with overlap detection) and
  horizontal kerning separation across shared heights with rational enclosures.
- `directed_hausdorff` and `hausdorff_distance` compute certified one-sided
  and symmetric hausdorff distances using convex witness and chord-tube upper
  bounds alongside exact `nearest` lower bounds.
- `offset_curve` and `offset_outline` produce parallel curves proved within
  tolerance over `[0,1]` by exact bernstein positivity certificates, supporting
  `round`, `miter` and `bevel` joins and minkowski band subtraction on inward
  erosion so thin stems collapse cleanly.
- `self_intersection` locates the loop or cusp of a cubic in closed form;
  `match_masters` pairs contours by an exact minimum cost assignment and
  aligns start points and directions; `interpolation_hazards` checks the full
  master path including `cubic_cusp`, `cubic_loop` and `name(HazardKind)`.
- `glyphometry-glyph-info` now prints the certified hausdorff deviation of
  quadratic conversions and accepts a second `font gid` pair to report all
  four inter-glyph distances.
- fixed `nearest` hanging when three collinear controls made the hull test
  accept any query along their line; fixed a null dereference in `boolean`
  when two already merged collinear line runs were joined again.
- added `outline_math_smoke` so every ctest run replays the outline fuzz
  target on stored findings and 200 generated inputs without libFuzzer.

0.10.0

outline math for font tools grew into a full library. new are exact curve
intersections by implicitization, overlap removal and boolean operations on
fills, a floating point path with exact fallback for interactive hit tests
and nearest points, quadratic conversion that keeps tangent directions,
compatibility checks, exact interpolation and instance checks for variable
glyph masters, and the `glyphometry-glyph-info` example program.

the fill certificate now accepts handles retracted onto their node, straight
continuations between segments and cusps, which made it fail on ordinary
editor output before. it succeeds on every glyph of atkinson hyperlegible
and bangers and on all but one glyph of dejavu sans 2.35, which really
touches itself.

a new fuzz target, `fuzz_outline_math`, drives the outline functions with
random segments.

0.9.0

paired clearance of two marks on an asymmetric body, with an independent
verifier. see the 0.9.0 validation.
