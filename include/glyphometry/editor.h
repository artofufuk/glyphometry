#pragma once

#include <glyphometry/plugin.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gm_editor gm_editor_t;
typedef struct gm_preview gm_preview_t;
typedef struct gm_cancel gm_cancel_t;

/* A glyph document owns 1..256 closed master drawings, initially at
 * revision 1. Copies all inputs. History holds up to 64 steps, or zero
 * to disable undo. All masters must share the same units and frame. */
GM_API gm_editor_t *gm_editor_new(const gm_outline_t *const *masters, size_t count, size_t history);
GM_API void gm_editor_free(gm_editor_t *editor);
GM_API uint64_t gm_editor_revision(const gm_editor_t *editor);
/* Return a caller-owned copy and optionally its revision in one snapshot. */
GM_API gm_outline_t *gm_editor_copy(const gm_editor_t *editor, size_t master, uint64_t *revision);

/* A cancellation request is thread safe and permanent for this token.
 * Keep it alive through the entire preview. NULL means no cancellation. */
GM_API gm_cancel_t *gm_cancel_new(void);
GM_API void gm_cancel_request(gm_cancel_t *token);
GM_API void gm_cancel_free(gm_cancel_t *token);

/* Host and plugin must agree on the exact option bytes. No document
 * locks are held during run. The module can be unloaded after return
 * once every other invocation has completed. */
GM_API gm_preview_t *gm_editor_preview(const gm_editor_t *editor, const gm_plugin_v1_t *plugin,
                                       const void *options, size_t options_size, const gm_cancel_t *cancel);
GM_API void gm_preview_free(gm_preview_t *preview);
GM_API uint64_t gm_preview_revision(const gm_preview_t *preview);
GM_API size_t gm_preview_master_count(const gm_preview_t *preview);
GM_API int gm_preview_has_edit(const gm_preview_t *preview);
/* Borrowed until gm_preview_free. For a report without changes, before
 * and after refer to the same immutable master drawing. */
GM_API const gm_outline_t *gm_preview_before(const gm_preview_t *preview, size_t master);
GM_API const gm_outline_t *gm_preview_after(const gm_preview_t *preview, size_t master);
GM_API size_t gm_preview_finding_count(const gm_preview_t *preview);
GM_API const gm_finding_t *gm_preview_finding(const gm_preview_t *preview, size_t index);

/* Audit corresponding contours over 0 < t < 1. bits is 0..64. The
 * visitor may stop early by returning 0. Earlier visits remain visible.
 * The two drawings must be closed and in the same coordinate frame. */
GM_API int gm_interpolation_hazards(const gm_outline_t *a, const gm_outline_t *b, unsigned bits,
                                    gm_hazard_visitor_fn visitor, void *user);

#define GM_JOIN_MERGEABLE UINT32_C(1)
#define GM_JOIN_NOT_SUBDIVISION UINT32_C(2)
#define GM_JOIN_PARAMETER_MISMATCH UINT32_C(3)

typedef struct gm_variation_join {
    uint32_t decision;
    size_t vertices, checked;
    gm_interval_t parameter;
} gm_variation_join_t;

/* Decide whether the seam on a variable glyph is an exact common curve
 * subdivision across a closed user-coordinate box (one interval per axis
 * in fvar order, fixed axes allowed). Rejects reversed, out-of-domain and
 * nonfinite bounds. witness and reference are optional output arrays of
 * count intervals, disjoint from each other and out. parameter is valid
 * only for GM_JOIN_MERGEABLE. On rejection, witness encloses the failing
 * user location. GM_JOIN_PARAMETER_MISMATCH also returns a second
 * location in reference. Unused arrays stay intact. max_vertices caps
 * the partition before evaluation. Returns 1 for any definitive
 * outcome, or 0 with gm_last_error() leaving all outputs unchanged. */
GM_API int gm_font_check_join(const gm_font_t *font, uint32_t gid, size_t contour, size_t seam,
                              const gm_interval_t *box, size_t count, size_t max_vertices,
                              const gm_cancel_t *cancel, gm_variation_join_t *out,
                              gm_interval_t *witness, gm_interval_t *reference);

/* Commit checks both document identity and the captured revision.
 * Every successful mutation increases the revision, including undo and
 * redo. A failed operation leaves the document and history unchanged. */
GM_API int gm_editor_commit(gm_editor_t *editor, const gm_preview_t *preview);
/* Import a complete new drawing from the host as one undoable edit. */
GM_API int gm_editor_replace(gm_editor_t *editor, uint64_t expected_revision,
                             const gm_outline_t *const *masters, size_t count);
GM_API int gm_editor_undo(gm_editor_t *editor, uint64_t expected_revision);
GM_API int gm_editor_redo(gm_editor_t *editor, uint64_t expected_revision);

#ifdef __cplusplus
}
#endif
