#pragma once

#include <glyphometry/c_api.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gm_grid gm_grid_t;

typedef struct gm_grid_point {
    int32_t x, y;
    uint32_t on_curve; /* 1 for a stored node, 0 for a quadratic control. */
} gm_grid_point_t;

/* Plan one glyph across 1..256 corresponding closed masters. Tolerances
 * are finite distances in design units. curve_tolerance must be positive
 * and grid_tolerance may be zero. The final bound compares the decoded
 * curves to the originals. Stored coordinates must fit signed 32 bits.
 * Inputs are borrowed for this call only. NULL indicates failure. */
GM_API gm_grid_t *gm_grid_plan(const gm_outline_t *const *masters, size_t count,
                               double curve_tolerance, double grid_tolerance);
GM_API void gm_grid_free(gm_grid_t *grid);

/* Totals per master. A zero count with an empty gm_last_error() is valid. */
GM_API size_t gm_grid_stored(const gm_grid_t *grid);
GM_API size_t gm_grid_implied(const gm_grid_t *grid);

/* All indices are zero-based. Count returns the stored point count in
 * one contour, shared across masters. Read copies that many points in
 * contour order. Capacity is in points. Returns 1 on success or 0 on
 * failure, in which case the buffer is left unchanged. */
GM_API size_t gm_grid_count(const gm_grid_t *grid, size_t contour);
GM_API int gm_grid_read(const gm_grid_t *grid, size_t master, size_t contour,
                        gm_grid_point_t *out, size_t capacity);

/* Decode one master, including implied midpoints and zero-length lines.
 * The returned outline is independent. Release it with gm_outline_free. */
GM_API gm_outline_t *gm_grid_outline(const gm_grid_t *grid, size_t master);

#ifdef __cplusplus
}
#endif
