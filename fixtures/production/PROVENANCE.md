# fixture provenance

`cases.json` lists the primary file paths and sha-256 digests. `supplement.json` lists the snapshot hashes for the supplement added after the holdout was opened. the `Source Code Pro` and `Source Sans` fonts use the sil open font license 1.1 with a reserved font name. the two distributed code pro files are unmodified. the generated sans files use the family name `Glyphometry Component Pilot`. each font directory includes its notice.

## release and distribution pairs

### dejavu sans

the `DejaVu Sans Book` files come from the upstream 2.35 and 2.36 releases. the tags are `version_2_35` and `version_2_36`. the commits are `e055422f2643c8dc4718fb2269daeb3f707ccc4b` and `fd97ab8eb2b5f5bc41af2cce4583954b7d0903c2`. `../historical/provenance.json` records the archive hashes, member names, byte counts and license hashes.

the maintainers describe a contour direction correction to qof, a change to the lira's vertical position and the restored three-dot placement in the initial and medial forms of `U+06BD`. the selected initial form is unencoded. harfbuzz 15.2.0 shaped the sequence `U+06BD U+06BD U+06BD` in arabic, right to left, with language `und` and default features. cluster 0 selected gid 6199 in 2.35 and gid 6211 in 2.36. both fonts store the name `uni06BD.init`. replay selects the gids directly and compares their local outlines. [maintainer change log](https://dejavu-fonts.github.io/NEWS.html), [2.36 release](https://github.com/dejavu-fonts/dejavu-fonts/releases/tag/version_2_36)

### bangers

roblox for macos 0.745.0.7451137 supplied the unmodified `Bangers Regular` 2.000. google fonts distributed the versioned 2.100 ttf. both credit `Bangers Project Authors` and use sil ofl 1.1. `../bangers` contains both complete binaries, the license and the distribution metadata. the source commits and build comparability are unknown. an earlier independent point-membership check of these files motivated the selection of kra. [versioned 2.100 binary](https://fonts.gstatic.com/s/bangers/v25/FeVQS0BTqb0h60ACL5la2bxii28.ttf), [bangers project](https://github.com/googlefonts/bangers)

### source code pro

the holdout uses unmodified static `Source Code Pro Regular` 2.030 otf and ttf files from adobe illustrator 2027, `CFBundleShortVersionString` 31.0.0, in `dvaui.framework/Versions/A/Resources/{otf,ttf}`. both name hotconv 16.6.51, makeotf.lib2.5.65220 and the same adobe unique name. the individual versions include `PS 1.0` and `PS 1.000`. `source-code/OFL.txt` contains the name-id 0 copyright and the license. the adobe tag is `2.030R-ro/1.050R-it`. comparison with an upstream archive was outside this study. both fonts contain an svg table, which excludes the entire face from the strict sfnt reader. both direct selections, `H` and `o`, retain that result. [adobe source and releases](https://github.com/adobe-fonts/source-code-pro/releases)

## production processing

### raleway

the `Raleway Regular` 4.026 variable font has sha-256 `8bbcc3eb8275c388f4bcd998832f8a4b943eadbaf6a595205312774b5951aefb`. its distribution commit is `06bfe0d62a98375cb09c942fa18e68bd32cff057`. its metadata identifies design commit `938ac770222935d0d9d7b7b60e9373afd0cc5543`. the selection uses `wght=100`, character `U+04A0`, variable gid 567, output gid 1, 1000 units per em and advance 683.

harfbuzz `hb-subset` 15.2.0 pinned the weight and retained two contours. fonttools 4.62.1 and skia-pathops 0.9.2 instantiated the same selection and united it into one contour. both outputs carry derivative family names. `raleway/pair.json` records the commands, table hashes and font hashes. its one-node negative control belongs to an earlier study.

the second workflow reconstructed the seven-file `raleway/MarkGeomPilot.ufo` from that same selection. the native fontc 2.0.1 release, tag `fontc-v2.0.1`, commit prefix `c0e4f83`, compiled it. a separate workflow read the ufo with fonttools, used skia for the union and compiled the font with `FontBuilder`. `raleway/native_pair.json` pins every ufo file and both font hashes. both rows reuse the same design geometry and use previously generated files as frozen inputs. the input to both workflows was the reconstructed ufo. [pinned raleway binary](https://github.com/google/fonts/blob/06bfe0d62a98375cb09c942fa18e68bd32cff057/ofl/raleway/Raleway%5Bwght%5D.ttf), [rust compiler release](https://github.com/googlefonts/fontc/releases/tag/fontc-v2.0.1)

### shantell sans

the original `Shantell Sans` 1.011 font, revision `c5ecc13dd`, has 1000 units per em and sha-256 `f180782c44af5e4f31264512b426dc010fffeb728b3cfb5689541b469f37cdfd`. fonttools 4.62.1 and skia-pathops 0.9.2 extracted gid 917, `hyphen_line.3`, at `wght=400`, `INFM=0`, `BNCE=0` and `SPAC=0`. the workflow expanded the components, simplified the nonzero fill with skia and saved that outline. it then passed the result through `TTGlyphPen` and read it back on the truetype grid.

`../shantell` contains the exact coordinates from both stages. each outline has 39 segments. both searches ran without access to the independent earlier witness. the original authors' ofl accompanies the snapshots. [versioned binary](https://fonts.gstatic.com/s/shantellsans/v13/FeVWS0pCoLIo-lcdY7kjvNoQs250xsQuLFg.ttf)

### source sans

the `Source Sans 3` v3.052 selection comes from the variable truetype font in `source-sans`, distribution commit `06bfe0d62a98375cb09c942fa18e68bd32cff057`, sha-256 `042fe2cc0b933e328410d7acbd0aa6a1873dca5aef81875f4bc214b08825c7b9`. the family metadata identifies design commit `272b22b02e097e8eff1372111f88b5ab6063499f`. the default weight is 200, with 1000 units per em. `U+0130` is gid 150 in the source.

the optional c++ exporter reads simple points and two component references with freetype 2.15.0 at the default master, writes ufo point tags and reverses contour direction. it keeps the dot translation `(+116,0)`. the small ufo holds the extracted glyphs and a new blank `.notdef`. the same native fontc 2.0.1 executable, sha-256 `a05e8fb36d32f156ba9f8b371c1f889cd17bb7b0394a1bee145c37959f19c624`, compiled the source with default options and with `--decompose-components`. both builds repeated byte for byte in fresh directories. the output gid is 3 and its advance is 232. [pinned source binary](https://github.com/google/fonts/blob/06bfe0d62a98375cb09c942fa18e68bd32cff057/ofl/sourcesans3/SourceSans3%5Bwght%5D.ttf), [3.052 release](https://github.com/adobe-fonts/source-sans/releases/tag/3.052R)

## constructed and supplemental inputs

the controlled split divides the first line of raleway's `keep.ttf` at its exact midpoint with the native implementation. it then rotates each contour start and reverses the contour list. the right side has its own canonical snapshot hash. the same-file control reads `keep.ttf` twice.

the separate code pro supplement uses freetype 2.15.0 on each original font with `NO_SCALE`, `NO_HINTING`, `NO_BITMAP`, `IGNORE_TRANSFORM` and `NO_SVG`. decomposition uses `shift=1` and divides emitted coordinates by two to retain implied half-unit points. each snapshot represents the unshaped outline delivered by freetype, in the original units per em, without color layers. the scope ends at outline geometry. pixel rendering and source-master identity are outside the comparison. `export-outline.cpp` reproduces the four files. the font-to-snapshot adapter sits outside the independent mathematical verifier. the original font hashes, snapshot hashes and selected gids bind this experiment to its inputs.
