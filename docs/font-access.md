# font access

Use `FontCoverage` to find a font that maps a character. Use `Font`
for a full snapshot. Use `VariableFont` for variation axes, instances
or reusable glyph programs. A font already in memory can be supplied
as a `std::span<const std::uint8_t>` to any of the three constructors.

Every way of opening a font also reads web fonts and Mac suitcases,
without FreeType or another library. The decoded font is checked like any
other and owned by the reader, also when it was borrowed or mapped.

- WOFF 2.0: glyphometry's own Brotli decoder and the transformed glyf,
  loca and hmtx tables, also when hmtx alone is transformed. A WOFF2
  collection becomes an sfnt collection.
- WOFF 1.0: glyphometry's own DEFLATE decoder. Table data keeps its order.
- `.dfont`: the `sfnt` resources of the data fork. A suitcase with several
  fonts opens as a collection.

`FontFace::standalone()` returns the TrueType or CFF data, and `sha256()`
is the digest of that data, not of the file it came in. Damaged files, and
files that would decode to more than 128 MiB, are rejected before
anything is read out of bounds.

## choose who owns the bytes

The ordinary path and span constructors take independent snapshots.
For a standalone variable font, three alternatives keep the full reader
and its opening checks while avoiding a second copy.

- `VariableFont::adopt(std::move(bytes))` takes ownership of a
  `std::vector<std::uint8_t>`. Stop using any writable aliases into it.
- `VariableFont::borrow(bytes)` reads a contiguous buffer. Keep the
  storage alive and unchanged for every reader that shares it.
- `VariableFont::map_immutable(path)` maps a regular file on macOS and
  Linux. The file must stay unchanged and untruncated for the same
  lifetime. Use a snapshot when another writer may change the file.

A reader can retain the bytes beyond the scope of the object that
opened them. This includes a copy of the underlying `Font`. On macOS
and Linux both snapshot and mapped opens reject nonregular files
without waiting for a writer to connect to a named pipe.

## share a standalone face

`Font{face}` shares a standalone `FontFace` and its table directory.
The same ownership choices are available on `FontFace`, with an optional
face index for collections. The sharing constructor rejects collection
faces. Call `face.font()` to extract a selected collection face or take
an independent copy.

## select by character

```cpp
#include <glyphometry/font.hpp>
#include <iostream>

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const glyphometry::FontCoverage coverage(argv[1]);
    const auto gid = coverage.glyph_id(U'İ');
    if (!gid)
        return 1;
    std::cout << *gid << '\n';
    return 0;
}
```

For a Unicode variation sequence, pass the base and selector separately.
For example, `coverage.glyph_id(0x2764, 0xfe0f)` asks for the explicit
sequence in cmap format 14. A default sequence resolves to the base glyph.
A non-default sequence uses its recorded alternate. Missing mappings
return `std::nullopt`. Coverage only answers character map questions.
Shaping, positioning and the availability of particular renderers can
affect the text that an application displays.

The file constructor reads the sfnt directory, glyph count and cmap.
It checks directory extents, duplicate tags and the selected character
maps. Other table contents, including glyph data and names, remain
unchecked by this query. The memory constructor uses the supplied bytes
only while building the index. Both retain an owned index. Neither keeps
a file handle or a pointer into the supplied bytes.

## use an open font

Call `font.glyph_id(cp)` on a `Font`, or `variable.font().glyph_id(cp)`
on a `VariableFont`. This uses the existing index and performs a binary
search over sorted ranges. The C11 entry point `gm_font_lookup` and
the command line U+ selector use the same lookup. A contiguous format
13 group can represent many characters with one record. Surrogate code
points are excluded. Use `font.mappings()` to enumerate the complete
ordered inventory, including variation sequences.

A full font owns a snapshot of the original bytes. The constructor
validates the selected cmap and referenced post names as before.
`names()` and `has_stored_names()` share one name cache. The
`mappings()` tree and `sha256()` digest are built separately on first
use. Concurrent callers share the results, including through copies
of the same font. A failed allocation leaves initialization retryable.
These first calls can allocate and should be made ahead of a latency
sensitive rendering loop when the data will be needed.

Keep the snapshot if both selection and subsequent drawing must use
identical bytes. Opening a path twice can observe two different versions
of a changing file. Avoid reopening a variable font for each frame.
Compile a [fixed glyph](variable.md#every-encoded-position-on-one-axis)
once for repeated evaluation.

## read a collection

Use `FontFace` for a directory, face metrics or raw table access. Select
a zero-based face index in an OpenType collection, including collections
with shared tables. A standalone font has one face at index zero.

```cpp
#include <glyphometry/font.hpp>
#include <iostream>

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const glyphometry::FontFace file(argv[1]);
    for (std::size_t i = 0; i < file.face_count(); ++i) {
        const auto face = file.select(i);
        if (const auto id = face.coverage().glyph_id(U'İ'))
            std::cout << i << ' ' << *id << ' ' << face.default_advance(*id) << '\n';
    }
}
```

A path creates one owned snapshot, shared by selected faces. The short
form `FontFace::borrow(bytes, index)` avoids copying an existing buffer.
Keep that buffer alive and immutable until all derived faces and all
spans from `table(tag)` are gone. Keep an owning face alive when using
spans from a file. Table tags have exactly four bytes, including spaces.
A missing table returns an empty optional. A missing face throws
`std::out_of_range`.

Opening a face checks the collection header, selected directory,
table extents, glyph count and units per em. Other directories are
checked when selected. The selected cmap is validated when calling
`coverage()`. The returned coverage owns its index and can outlive
the face. This interface supports SFNT metadata and Unicode selection
for TrueType, CFF1 and CFF2. Outlines are drawn from static and variable
TrueType, CFF with names or CIDs, and static and variable CFF2.

`face.standalone()` returns an owned sfnt. A standalone input keeps
its original bytes. For TTC or OTC input, the extractor rewrites
the selected directory with sorted tags, aligned table offsets and
new checksums. It drops the collection signature. It does not verify
signatures or repair invalid table contents. Both the input and the
extracted file have a 128 MiB limit. `face.font()` constructs a separate
owning `Font` from those bytes. Its SHA-256 identifies the standalone
file. To identify the original collection, retain its own digest and
the selected index.

## read names and metrics

`FontNames` (`glyphometry/names.hpp`) decodes the name table. `find` takes
a name ID and a language and falls back to English. `FontMetrics` and
`GlyphMetrics` (`glyphometry/metrics.hpp`) give the measures of a font and
of its glyphs, at a location of a variable font if one is given.

```cpp
#include <glyphometry/font.hpp>
#include <glyphometry/metrics.hpp>
#include <glyphometry/names.hpp>
#include <iostream>

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const glyphometry::FontFace face(argv[1]);
    const glyphometry::FontNames names(face);
    std::cout << names.find(glyphometry::NameId::family, "tr").value_or("?") << '\n';
    const glyphometry::AxisLocation bold{{"wght", 700}};
    const glyphometry::FontMetrics font(face, bold);
    std::cout << font.line.ascender << ' ' << font.line.descender << '\n';
    const glyphometry::GlyphMetrics glyphs(face, bold);
    std::cout << glyphs.advance(1) << ' ' << glyphs.vertical_origin(1) << '\n';
    return 0;
}
```

Font-wide values follow MVAR exactly. `line` holds the ascender, descender
and gap to set lines with: the typographic ones when OS/2 asks for them,
else those of hhea. Glyph advances use HVAR and VVAR, or the phantom points
of gvar without them, and round to design units. Vertical origins come from
VORG, then from the top bearing, then from the box of the glyph.

## map a stream of characters

For repeated nominal lookup, compile a page index once per font.

```cpp
#include <glyphometry/font.hpp>
#include <iostream>

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const auto map = glyphometry::FontCoverage(argv[1]).compile();
    const std::u32string_view text = U"İstanbul";
    std::vector<glyphometry::GlyphId> ids(text.size());
    map.lookup(text, ids);
    for (auto id : ids)
        std::cout << id << '\n';
}
```

An open font also provides `font.compile_map()`. A `GlyphMap` owns
its data. Copies share immutable pages. `lookup(cp)` uses one page
number and one entry within a 256-value block. Absent blocks share a
zero page. The batch overload requires exactly one output element per
input code point and allocates nothing. Invalid scalars and absent
mappings produce zero. Use `FontCoverage::glyph_id(base, selector)`
for explicit variation sequences. Text shaping, fallback, combining
marks and glyph positioning require separate processing.

`storage_bytes()` gives the size of the two arrays, excluding object
and allocator overhead. The page index is optional. The compact
`FontCoverage` ranges are preferable for occasional queries.

## import a web font through freetype

WOFF and WOFF2 need no adapter: open the file or its bytes as usual. The
optional `<glyphometry/freetype.hpp>` adapter takes a live `FT_Face`,
for a font that FreeType has already opened. Link that consumer to
FreeType. The core library has no FreeType dependency. WOFF and WOFF2 require a FreeType build with
the corresponding decoder enabled.

```cpp
#include <glyphometry/freetype.hpp>

glyphometry::Font read_font(FT_Face face, bool woff2) {
    const auto bytes = woff2 ? glyphometry::sfnt_from_woff2(face)
                             : glyphometry::sfnt_from_freetype(face);
    return glyphometry::Font(bytes);
}
```

The caller owns the FreeType face and provides exclusive access for
the duration of the call. The adapter copies the sfnt exposed by
FreeType and selects the face if it receives a collection. It imports
the stored font, without current variation coordinates or rendering
settings. The size limit checks the decoded data available to the
adapter. The caller is responsible for limits during decompression.
The digest of a decoded sfnt can differ from that of its web container.

Use `sfnt_from_woff2` when the original container was WOFF2. Some
decoders write an absolute file offset in the last loca entry. The
adapter checks every glyph start and fixes an invalid end only when
it matches the adjacent reconstructed tables, including the short
offset representation. It rebuilds the checksums and drops DSIG on
that path. Ordinary font loading and `sfnt_from_freetype` leave the
table contents untouched.

## choose a box

`control_bounds(points)` in `glyphometry/grid_bounds.hpp` takes a span
of `FixedPoint` and returns the min and max stored x and y values in
the original grid. It includes off-curve controls and isolated anchors,
supports the full signed 64-bit range and returns `std::nullopt` for an
empty span. It uses constant extra space, never allocates and takes
linear time.

A control box is useful as a quick containment check. If all the controls
fit, the curve fits. If any control lies outside, use
[`grid_bounds`](grid-bounds.md) to check the actual trace. The latter
also needs the on-curve flags and contour ends.
