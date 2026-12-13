# native editor plugins

The [editor](../include/glyphometry/editor.h) holds the master drawings
of one glyph. A plugin runs against an immutable revision. It can report
a problem at a contour or segment, or propose a replacement for every
master. The host decides whether to publish the edit. This leaves the
application in charge of its own UI, file format and undo system.

## build the example

The [sample host](../examples/native-plugins/host.c) and three modules
use C11. Start in the repository root. Building the engine requires a
C++20 compiler and Boost headers.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGLYPHOMETRY_BUILD_SHARED_C_API=ON
cmake --build build --parallel 3
cmake --install build --prefix "$PWD/install"
cmake -S examples/native-plugins -B plugins -DCMAKE_PREFIX_PATH="$PWD/install"
cmake --build plugins --parallel 3
ctest --test-dir plugins --output-on-failure
```

On macOS or Linux with a single-configuration generator, run the host
with an absolute module path. Use only native code you trust. No font
files are modified.

```sh
plugins/glyphometry-host "$PWD/plugins/gm_remove_node.so"
plugins/glyphometry-host "$PWD/plugins/gm_inspect.so"
plugins/glyphometry-host "$PWD/plugins/gm_grid_fit.so" fixtures/historical/DejaVuSans-2.36.ttf 36
```

Without font arguments the host creates two split cubic arches with
opposite heights. The first command replaces each pair of cubics with
its original parent. Each contour goes from three anchors to two,
including the closing line. The second command detects zero signed
area at exactly t = 1/2. The third converts glyph 36 of the supplied
font. To work on multiple drawings, pass one font path and glyph ID
per master in order. The host loads each with the static outline API.
For variable positions use `gm_font_outline_at` in the embedding app.

## preview a variable font

Select the glyph, contour and outgoing segment by zero-based index. The
host checks the whole font's axis range by default. For a smaller scope,
append one lower and upper bound per axis in `fvar` order. A pair of
equal bounds fixes that axis.

```sh
font=fixtures/raleway/source/Raleway.ttf
module="$PWD/plugins/gm_remove_node.so"
plugins/glyphometry-host "$module" --variable "$font" 555 0 1
plugins/glyphometry-host "$module" --variable "$font" 555 0 1 100 100
```

The first command reports `keep node wght=[500, 500]` before loading
the module. The second checks weight 100 alone. It loads the module,
previews the merge and leaves the revision at 1. A preview always
displays the lower corner of the requested box. The font stays untouched.

The [variation check](variation-join.md) reads a compiled source glyph.
Use it only while the editor matches that source. Recheck a new source
revision after an edit. For unsaved drawings, the existing
`unsubdivide` callback checks the masters supplied by the editor.

## write a module

For a plugin-only build request `plugin_sdk`. The module has no link
dependency on the C++ engine, Boost or the shared C library.

```cmake
cmake_minimum_required(VERSION 3.20)
project(node_tool LANGUAGES C)
find_package(glyphometry 0.31 CONFIG REQUIRED COMPONENTS plugin_sdk)
add_library(node_tool MODULE node_tool.c)
target_compile_definitions(node_tool PRIVATE GM_BUILD_PLUGIN)
target_link_libraries(node_tool PRIVATE glyphometry::plugin_sdk)
set_target_properties(node_tool PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF C_VISIBILITY_PRESET hidden)
```

This inspector reports an empty master. Saving the following as
`node_tool.c` is sufficient to build it with the project above.

```c
#include <glyphometry/plugin.h>

static int check(const gm_host_v1_t *api, const gm_job_v1_t *job) {
    if (!api || !job || api->abi_version != GM_PLUGIN_ABI_V1 ||
        job->abi_version != GM_PLUGIN_ABI_V1 ||
        api->struct_size < sizeof(*api) || job->struct_size < sizeof(*job))
        return 0;
    for (size_t m = 0; m < job->master_count; ++m) {
        if (api->cancelled(job->run))
            return 0;
        if (!api->contour_count(job->masters[m])) {
            const gm_finding_t f = {GM_NOTE, m, SIZE_MAX, SIZE_MAX, "Empty master"};
            if (!api->report(job->run, &f))
                return 0;
        }
    }
    return 1;
}

GM_PLUGIN_EXPORT const gm_plugin_v1_t *gm_plugin_entry_v1(void) {
    static const gm_plugin_v1_t plugin = {
        GM_PLUGIN_ABI_V1, sizeof(gm_plugin_v1_t), "example.empty", "Empty masters", 0, check
    };
    return &plugin;
}
```

An inspector uses flags zero. A tool that may change a drawing sets
`GM_PLUGIN_EDIT`. The entry returns a static descriptor. Both its name
and identifier must be nonempty strings of at most 255 bytes. Return
exactly 1 from a successful invocation. To explain why a command cannot
be applied, submit a finding, stage nothing and return 1.

The [module examples](../examples/native-plugins) have distinct contracts.

- [Remove subdivision](../examples/native-plugins/remove_node.c) accepts
  two `size_t` values, the contour and outgoing segment. The default is
  contour 0, segment 1. [Exact reconstruction](unsubdivide.md) requires
  one rational split parameter common to every master. A failed
  mathematical match keeps the node and produces a warning.
- [Plan TrueType points](../examples/native-plugins/grid_fit.c) accepts
  two doubles for the before and after rounding tolerances, defaulting
  to 0.25 and 1 design unit. It stages the decoded curves for preview.
  Use [the grid API](grid.md) to retain the exact on-curve flags for a
  writer. Expanded paths alone do not identify which nodes were stored.
- [Inspect interpolation](../examples/native-plugins/inspect.c) accepts
  no options. It visits each consecutive pair in the given order. Supply
  corresponding masters along a single axis. Findings refer to the
  first master of the pair and the local interpolation parameter.

## embed in an editor

1. Capture the active glyph and a document generation from the application.
   Convert its paths into closed master drawings using [anchor arrays](anchors.md).
   Map the origin and y direction to a common design frame. Retain the
   original object IDs, component references, instructions and selection.
2. Create a `gm_editor_t` with `gm_editor_new`. The editor copies its
   inputs. For later host edits call `gm_editor_replace` with the
   expected revision. Changing a glyph, master count or design grid
   calls for a new document.
3. Pass a linked descriptor or the result of a trusted module entry to
   `gm_editor_preview`. A worker can do this without holding a UI lock.
   Display `gm_preview_before`, `gm_preview_after` and the indexed findings.
   Unchanged inspections have no edit to commit.
4. Recheck the application's own generation on its UI thread. Prepare
   every outgoing contour and resolve any point-dependent metadata before
   publishing. `GM_ANCHORS_CUBIC` exports only cubics. Combine it with
   `GM_ANCHORS_EXACT` to reject coordinates that cannot survive binary64.
   A failed export leaves its destination untouched.
5. Hold the application's document lock while coordinating the change.
   `gm_editor_commit` checks identity and revision and publishes all
   replacements in one operation. It controls only the in-memory glyph.
   Use the application's own transaction for host objects. If the host
   rejects the write, restore or resync the in-memory drawing as well.
   Release the preview after use.

For a C host, configure with `COMPONENTS c_api` and link
`glyphometry::c_api`. For a static C++ host, link
`glyphometry::glyphometry`. Both expose the same editor calls.
A native Illustrator adapter would use the
[Illustrator SDK](https://developer.adobe.com/illustrator/) to read and
write path objects and register commands. The example host uses its
own module format. No Adobe SDK or application is needed to run it.

## ownership and failure handling

- All module types in [plugin.h](../include/glyphometry/plugin.h) use the
  platform's native C ABI and default packing. Host and module need the
  same architecture and calling convention. Read a field only after
  checking the version and prefix size. Extensions append fields.
  Incompatible revisions need a new entry symbol.
- The invocation and all input handles are borrowed for the synchronous
  call. Only the invoking thread may use its callbacks. Never cast away
  const, retain a pointer, release a borrowed handle, throw through C,
  or call back after returning. Free temporary handles through the host
  table. Options are borrowed bytes whose schema is agreed per command.
- The host copies each report and each staged drawing before the callback
  returns. A module may release its own temporary data immediately.
  A failed report or stage invalidates the entire result. Each master
  must be submitted exactly once when editing. Submitted drawings must
  share a frame, units, contour and segment counts and segment degrees.
  The host cannot infer whether the designer matched the intended nodes.
- A preview owns the old and proposed drawings and report strings. It
  can outlive the editor and module. Unload a module only after all its
  invocations have finished. Destroy each editor, token and preview
  after its final concurrent caller returns.
- History is bounded to 64 steps. A revision increases after every edit,
  undo and redo. Publishing a new edit clears redo. Returning to an older
  drawing never revives an old preview. To avoid keeping two histories,
  use history size zero when the host owns undo and redo.
- Cancellation is cooperative. Use `gm_cancel_request` from a second
  thread and poll `cancelled` between operations. A long individual
  geometry call can finish before cancellation is observed. To discard
  a completed proposal just release it. Copy the thread-local diagnostic
  from `gm_last_error` before the next engine call.
- Inputs are bounded to 256 masters, 4,096 contours and 32,768 segments
  per master, 65,536 segments in total, and 2,048 bits per coordinate
  numerator or denominator. A run accepts up to 4,096 reports of 1,024
  bytes each. These limits bound data exchanged with the editor. A
  native module runs with the privileges of its host. Use a separate
  process for code outside the host's trust boundary.

## interpreting the audit

`gm_interpolation_hazards` considers control-wise linear interpolation.
The event kinds are `area_zero`, `control_collapse`, `smoothness_lost`,
`cusp`, `cubic_cusp` and `cubic_loop`. A contour event has segment
`SIZE_MAX`. For joins the segment starts at the affected node. Axis
intervals enclose transition times, with the requested 0 to 64 bits of
refinement before outward binary64 rounding. For a join cusp two times
bound the open interval of opposed tangents. An empty time list may
describe a condition throughout the interior. Zero signed area can also
come from cancellation. This check excludes intersections between
different segments and overlaps on collinear cubics.
