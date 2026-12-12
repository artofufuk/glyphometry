#pragma once

/*
 * Stable C11 ABI for embedding glyphometry as a font geometry engine or
 * binding it from other languages (Python ctypes/cffi, Rust, Go, Swift, etc.).
 *
 * All handles are opaque pointers freed with their matching *_free() function.
 * Functions never throw C++ exceptions across the ABI boundary; on failure
 * they return NULL or 0 and record a thread-local diagnostic in gm_last_error().
 */

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#  if defined(GLYPHOMETRY_C_API_EXPORTS)
#    define GM_API __declspec(dllexport)
#  elif defined(GLYPHOMETRY_C_API_SHARED)
#    define GM_API __declspec(dllimport)
#  else
#    define GM_API
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define GM_API __attribute__((visibility("default")))
#else
#  define GM_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gm_font gm_font_t;
typedef struct gm_outline gm_outline_t;
typedef struct gm_fast_outline gm_fast_outline_t;

typedef enum gm_direction {
    GM_DIRECTION_TRUETYPE = 0,
    GM_DIRECTION_POSTSCRIPT = 1
} gm_direction_t;

typedef enum gm_boolean_op {
    GM_BOOL_UNITE = 0,
    GM_BOOL_INTERSECT = 1,
    GM_BOOL_SUBTRACT = 2,
    GM_BOOL_EXCLUSIVE = 3
} gm_boolean_op_t;

typedef enum gm_offset_join {
    GM_JOIN_ROUND = 0,
    GM_JOIN_MITER = 1,
    GM_JOIN_BEVEL = 2
} gm_offset_join_t;

/* Callback sink for emitting an outline to a renderer or path builder. */
typedef struct gm_path_sink {
    void (*move_to)(double x, double y, void *user_data);
    void (*line_to)(double x, double y, void *user_data);
    void (*quad_to)(double cx, double cy, double x, double y, void *user_data);
    void (*cubic_to)(double c1x, double c1y, double c2x, double c2y, double x, double y, void *user_data);
    void (*close_path)(void *user_data);
} gm_path_sink_t;

/* Thread-local error message from the last failed call, or "" if none. */
GM_API const char *gm_last_error(void);

/* Font loading and glyph lookup. */
GM_API gm_font_t *gm_font_open(const char *path);
GM_API gm_font_t *gm_font_open_bytes(const uint8_t *data, size_t size);
GM_API void gm_font_free(gm_font_t *font);
GM_API unsigned gm_font_units_per_em(const gm_font_t *font);
GM_API size_t gm_font_glyph_count(const gm_font_t *font);
/* Returns 1 if codepoint is mapped and writes *out_gid, 0 otherwise. */
GM_API int gm_font_lookup(const gm_font_t *font, uint32_t codepoint, uint32_t *out_gid);
GM_API gm_outline_t *gm_font_outline(const gm_font_t *font, uint32_t gid);

/* Variable TrueType outlines. Axis indices and coordinate arrays follow
 * fvar order. The four-byte tag includes any trailing spaces and a final NUL.
 * Axis bounds and defaults are in user units. */
typedef struct gm_axis {
    char tag[5];
    double minimum, default_value, maximum;
    unsigned name_id;
    int hidden;
} gm_axis_t;

/* A static font has zero axes and leaves gm_last_error() empty. An
 * unsupported or invalid variation model returns zero with a diagnostic.
 * gm_font_axis uses a zero-based index and leaves *out unchanged on error. */
GM_API size_t gm_font_axis_count(const gm_font_t *font);
GM_API int gm_font_axis(const gm_font_t *font, size_t index, gm_axis_t *out);

/* Supply one finite user coordinate per axis. These calls clamp values to
 * the axis ranges and apply avar using the exact binary64 inputs.
 * gm_font_normalize writes count normalized doubles in [-1, 1], rounded
 * only on output. Input and output may coincide. Failure leaves out intact.
 * gm_font_outline_at takes user coordinates directly and returns a new,
 * unhinted outline owned by the caller. Release it with gm_outline_free. */
GM_API int gm_font_normalize(const gm_font_t *font, const double *coordinates, size_t count, double *out);
GM_API gm_outline_t *gm_font_outline_at(const gm_font_t *font, uint32_t gid,
                                        const double *coordinates, size_t count);

/* Unpositioned advance width in font units. Returns 1 on
 * success. On error returns zero and leaves *out unchanged. */
GM_API int gm_font_advance_at(const gm_font_t *font, uint32_t gid, const double *coordinates,
                              size_t count, double *out);

/* Outline lifecycle, builder and path emission. */
GM_API gm_outline_t *gm_outline_new(unsigned units_per_em);
GM_API gm_outline_t *gm_outline_clone(const gm_outline_t *outline);
GM_API void gm_outline_free(gm_outline_t *outline);
GM_API size_t gm_outline_contour_count(const gm_outline_t *outline);
GM_API unsigned gm_outline_units_per_em(const gm_outline_t *outline);

GM_API int gm_outline_move_to(gm_outline_t *outline, double x, double y);
GM_API int gm_outline_line_to(gm_outline_t *outline, double x, double y);
GM_API int gm_outline_quad_to(gm_outline_t *outline, double cx, double cy, double x, double y);
GM_API int gm_outline_cubic_to(gm_outline_t *outline, double c1x, double c1y, double c2x, double c2y, double x, double y);
GM_API int gm_outline_close(gm_outline_t *outline);

/* Emits closed contours. Keep the outline and sink alive and unchanged
 * throughout the visit. Returns 1 on success, 0 on error. */
GM_API int gm_outline_visit(const gm_outline_t *outline, const gm_path_sink_t *sink, void *user_data);

/* Geometry measurements and outline transformations. */
GM_API int gm_outline_bounds(const gm_outline_t *outline, double *xmin, double *ymin, double *xmax, double *ymax);
GM_API int gm_outline_area(const gm_outline_t *outline, double *out_area);
GM_API int gm_outline_perimeter(const gm_outline_t *outline, double tolerance, double *out_lower, double *out_upper);

typedef struct gm_interval {
    double lower, upper;
} gm_interval_t;

typedef enum gm_area_relation {
    GM_AREA_BELOW, GM_AREA_TOUCHES_FROM_BELOW, GM_AREA_EQUAL,
    GM_AREA_CROSSES, GM_AREA_TOUCHES_FROM_ABOVE, GM_AREA_ABOVE
} gm_area_relation_t;

typedef struct gm_area_level_result {
    gm_area_relation_t relation;
    int attained;
    gm_interval_t u, v;
} gm_area_level_t;

typedef struct gm_area_extrema_result {
    gm_interval_t minimum, maximum;
} gm_area_extrema_t;

/* Signed area over a bilinear cell. Use a zero-based contour index or
 * SIZE_MAX for the signed sum. When attained, u and v enclose one
 * solution, with bits (0..64) bisections per axis before outward rounding.
 * On failure returns 0 and leaves *out unchanged. */
GM_API int gm_area_level(const gm_outline_t *p00, const gm_outline_t *p10,
                         const gm_outline_t *p01, const gm_outline_t *p11,
                         size_t contour, double level, unsigned bits, gm_area_level_t *out);

/* Enclose the global signed area extrema on the same cell. Each interval
 * has width at most the coefficient span times 2^(-bits) before rounding.
 * The contour selector, bit limit and failure contract match gm_area_level. */
GM_API int gm_area_extrema(const gm_outline_t *p00, const gm_outline_t *p10,
                           const gm_outline_t *p01, const gm_outline_t *p11,
                           size_t contour, unsigned bits, gm_area_extrema_t *out);

typedef enum gm_join_fault {
    GM_JOIN_STATIONARY_INCOMING, GM_JOIN_STATIONARY_OUTGOING, GM_JOIN_NONACUTE, GM_JOIN_KINK
} gm_join_fault_t;

typedef struct gm_join_finding {
    size_t contour, segment;
    gm_join_fault_t fault;
    gm_interval_t u, v, peak_tangent; /* peak_tangent applies only to GM_JOIN_KINK. */
} gm_join_finding_t;

typedef struct gm_join_summary {
    size_t stationary_corners, outside_corners, within, findings;
} gm_join_summary_t;

/* Audit joins within the angle limit at all four masters. max_tangent is
 * finite and nonnegative. bits is in [0,64]. Pass NULL and zero capacity
 * for counts alone. Otherwise supply at least out->findings slots as
 * measured by the counts call. On failure both outputs remain unchanged. */
GM_API int gm_audit_joins(const gm_outline_t *p00, const gm_outline_t *p10,
                          const gm_outline_t *p01, const gm_outline_t *p11,
                          double max_tangent, unsigned bits, gm_join_summary_t *out,
                          gm_join_finding_t *findings, size_t capacity);

typedef struct gm_shape_key {
    char sha256[65];
    size_t primitives, symmetries;
} gm_shape_key_t;

typedef struct gm_shape_match {
    size_t count;
    gm_interval_t xx, xy, yx, yy, dx, dy;
} gm_shape_match_t;

/* Use the key to shortlist candidates. Confirm a hit with gm_match_shapes.
 * Both functions leave the destination untouched on failure. A successful
 * comparison with count zero is a definite nonmatch. For count > 0 the first
 * map is enclosed outwards, in left design units after normalizing the UPM.
 * The coordinate order is the same as gm_outline_transform. */
GM_API int gm_outline_shape_key(const gm_outline_t *outline, gm_shape_key_t *out);
GM_API int gm_match_shapes(const gm_outline_t *left, const gm_outline_t *right, gm_shape_match_t *out);

typedef struct gm_sweep_result {
    gm_interval_t distance, distance_squared, witness_axis;
    int target_met;
} gm_sweep_result_t;

/* Minimum boundary distance over a shared linear interpolation axis.
 * The four closed outlines use one grid. Each start/end pair must have
 * corresponding controls. target_met refers to the exact enclosure before
 * display rounding. Returns 0 without changing *out on failure. */
GM_API int gm_sweep_clearance(const gm_outline_t *left_start, const gm_outline_t *left_end,
                             const gm_outline_t *right_start, const gm_outline_t *right_end,
                             double tolerance, gm_sweep_result_t *out);

typedef enum gm_contact_decision {
    GM_CONTACT_UNDECIDED = 0,
    GM_CONTACT_CLEAR = 1,
    GM_CONTACT_WITHIN = 2
} gm_contact_decision_t;

typedef struct gm_contact_result {
    gm_contact_decision_t decision;
    double safe_before;
    gm_interval_t first_axis;
    int target_met;
} gm_contact_result_t;

/* First time the boundary distance is <= clearance. first_axis is valid
 * only for GM_CONTACT_WITHIN. [0, safe_before) is strictly clear even for
 * an undecided result. GM_CONTACT_CLEAR covers [0,1]. The requested width
 * is in axis units and is tested before outward rounding. Returns 0
 * without changing *out on failure. */
GM_API int gm_first_contact(const gm_outline_t *left_start, const gm_outline_t *left_end,
                           const gm_outline_t *right_start, const gm_outline_t *right_end,
                           double clearance, double axis_tolerance, gm_contact_result_t *out);

typedef struct gm_ink_window {
    double xmin, ymin, xmax, ymax;
} gm_ink_window_t;

typedef struct gm_ink_result {
    gm_interval_t left, right, shared, combined, added, removed, changed, iou, dice;
    int target_met;
} gm_ink_result_t;

/* Nonzero fill in squared left design units. Pass NULL for the whole plane.
 * target_met refers to rational bounds before outward binary64 rounding.
 * Returns 0 without changing *out on error. Both outlines must be closed. */
GM_API int gm_compare_ink(const gm_outline_t *a, const gm_outline_t *b, const gm_ink_window_t *window,
                          double max_area_width, gm_ink_result_t *out);

GM_API gm_outline_t *gm_outline_transform(const gm_outline_t *outline, double xx, double xy, double yx, double yy,
                                          double dx, double dy);
GM_API gm_outline_t *gm_outline_with_direction(const gm_outline_t *outline, gm_direction_t direction);
GM_API gm_outline_t *gm_outline_remove_overlaps(const gm_outline_t *outline, gm_direction_t direction, double tolerance);
GM_API gm_outline_t *gm_outline_combine(const gm_outline_t *a, const gm_outline_t *b, gm_boolean_op_t op,
                                        gm_direction_t direction, double tolerance);
GM_API gm_outline_t *gm_outline_offset(const gm_outline_t *outline, double distance, gm_offset_join_t join,
                                       gm_direction_t direction, double tolerance, double miter_limit);
GM_API gm_outline_t *gm_outline_to_quadratics(const gm_outline_t *outline, double tolerance, int preserve_tangents);

/* Certified inter-outline distance queries. Return 1 on success, 0 on empty/disjoint/error. */
GM_API int gm_curve_distance(const gm_outline_t *a, const gm_outline_t *b, double tolerance,
                             double *out_lower, double *out_upper);
GM_API int gm_fill_distance(const gm_outline_t *a, const gm_outline_t *b, double tolerance,
                            double *out_lower, double *out_upper, int *out_overlapping);
GM_API int gm_horizontal_distance(const gm_outline_t *left, const gm_outline_t *right, double tolerance,
                                  double *out_lower, double *out_upper, double *out_y);
GM_API int gm_hausdorff_distance(const gm_outline_t *a, const gm_outline_t *b, double tolerance,
                                 double *out_lower, double *out_upper);

/* Interactive floating-point queries (exact containment) and SDF rasterization. */
GM_API gm_fast_outline_t *gm_fast_outline_new(const gm_outline_t *outline);
GM_API void gm_fast_outline_free(gm_fast_outline_t *fast);
GM_API int gm_fast_contains(const gm_fast_outline_t *fast, double x, double y);
GM_API int gm_fast_nearest(const gm_fast_outline_t *fast, double x, double y,
                           double *out_dist, double *out_x, double *out_y);
GM_API int gm_fast_signed_distance(const gm_fast_outline_t *fast, double x, double y, double *out_sd);

/*
 * Renders an exact-sign signed distance field into out_pixels[width * height].
 * Row 0 corresponds to the top edge (ymax) and row (height - 1) to ymin,
 * sampled at pixel centers. Negative values lie inside the nonzero fill.
 * Limit: 16,777,216 pixels. For the original entry point the caller must
 * supply width * height floats. Prefer gm_fast_render_sdf_into for new code.
 * Returns 1 on success, 0 on invalid arguments or empty outline.
 */
GM_API int gm_fast_render_sdf(const gm_fast_outline_t *fast, double xmin, double ymin, double xmax, double ymax,
                              int width, int height, float *out_pixels);

/* capacity is measured in floats. On failure no pixels are written. */
GM_API int gm_fast_render_sdf_into(const gm_fast_outline_t *fast, double xmin, double ymin, double xmax, double ymax,
                                   int width, int height, float *out_pixels, size_t capacity);

#ifdef __cplusplus
}
#endif
