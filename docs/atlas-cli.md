# atlas sizing at the command line

Find the widest stretch of a weight slider that fits every selected slot.
Use `--span` to ask how much extra room a stretch of a given width needs.

```sh
vf=fixtures/raleway/source/Raleway.ttf
build/glyphometry atlas "$vf" 1043 U+0041 --axis wght=100:900 --padding 2 --span 320
build/glyphometry atlas "$vf" --all --axis wght=100:900 --json > atlas.json
```

In the first query, two font units of padding on each side allow weights
from 2885725/4096 through 900. A stretch of width 320 requires 201/16
units of padding. Covering the entire range takes 609/32 units. Glyph
1043 reaches this maximum on the left.

## inputs

Supply distinct decimal glyph IDs, stored names or Unicode values such
as `U+0041`. Use `--all` alone to include every glyph. By default each
slot encloses its two endpoint drawings. To apply a common rectangle
instead, use `--box XMIN YMIN XMAX YMAX`. Touching the edge is allowed.

Supply one `--axis TAG=MIN:MAX`. Other axes stay at their defaults unless
set with `--at TAG=VALUE`. Coordinates must be in range and exactly
representable as signed 16.16 values. A span is the difference between
the last and first settings. A span of zero covers one setting. The
default span is the full requested width.

`--padding` defaults to zero. Padding and box edges are in font units
on the drawing grid, with 64 steps per unit multiplied by the optional
positive integer `--ppem-scale`. Inputs accept fractions and decimals.
The result covers the unhinted outline. Raster filtering, distance fields
and other sampling effects can require extra space.

## output

`--json` writes one `glyphometry.atlas/1` object. Coordinates and distances
are exact rational strings. User ranges include both ends.

- `slots` records each frame and its tight envelope over reachable settings.
- `runs` partitions the axis by required padding and a limiting glyph and
  edge. Zero-padding runs have no witness.
- `frontier` lists the padding thresholds where the widest interval changes.
  Equal lengths favour the earliest start.
- `widest` is the best interval at the allowed padding, or null when none fits.
- `fit` gives the widest interval at the least padding that meets the span.
  `full_padding` covers the entire axis interval.

With `--ci`, the command returns 1 if the requested span requires more
padding than allowed. A complete query otherwise returns 0. Invalid or
incomplete queries return 2. The default work budget is 500 million visits
for selected glyphs and 16 billion for `--all`, capped at the platform
size limit. Set `--max-work N` to change it.
