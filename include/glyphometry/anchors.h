#pragma once

#include <glyphometry/c_api.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gm_xy {
    double x, y;
} gm_xy_t;

/* One on-curve node per segment of a closed contour. Handles are absolute
 * positions in design units. The degree describes the segment from this
 * node to the next, wrapping from the last node back to the first.
 * 1  line       The two handles are ignored and read back at their nodes.
 * 2  quadratic  outgoing and the next incoming must agree exactly.
 * 3  cubic      outgoing and the next incoming are the two controls. */
typedef struct gm_anchor {
    gm_xy_t position, incoming, outgoing;
    uint32_t degree;
} gm_anchor_t;

#define GM_ANCHORS_CUBIC UINT32_C(1)
#define GM_ANCHORS_EXACT UINT32_C(2)

/* Append a complete nonempty contour. The input is borrowed for this call.
 * Preserve the first node, segment order and zero-length lines. Positions
 * and used handles must be finite. Returns 1 on success, 0 on failure.
 * Failure leaves the outline unchanged. All three calls require a closed
 * outline and set gm_last_error() on failure. */
GM_API int gm_outline_append_anchors(gm_outline_t *outline, const gm_anchor_t *anchors, size_t count);

/* Return the number of anchors for a zero-based contour index, or 0 on error. */
GM_API size_t gm_outline_anchor_count(const gm_outline_t *outline, size_t contour);

/* Copy a whole contour. Capacity is in anchors. Flags 0 preserves degrees.
 * GM_ANCHORS_CUBIC elevates lines and quadratics before rounding to double.
 * GM_ANCHORS_EXACT rejects any loss in that conversion. Flags may be ORed.
 * Returns 1 on success, 0 on failure. Failure leaves the buffer untouched. */
GM_API int gm_outline_read_anchors(const gm_outline_t *outline, size_t contour, uint32_t flags,
                                   gm_anchor_t *out, size_t capacity);

#ifdef __cplusplus
}
#endif
