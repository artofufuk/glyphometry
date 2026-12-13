#pragma once

#include <glyphometry/editor.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gm_typeface gm_typeface_t;

typedef struct gm_letter {
    uint32_t scalar, advance;
    const gm_outline_t *outline;
} gm_letter_t;

typedef struct gm_typeface_options {
    const char *family;           /* UTF-8, at most 120 bytes */
    const char *postscript_name;  /* ASCII letters, digits and hyphens, at most 63 bytes */
    unsigned units_per_em;
    int ascent, descent;
    double tolerance;             /* design units */
} gm_typeface_options_t;

typedef struct gm_letter_report {
    uint32_t scalar, advance;
    size_t segments, pieces, stored, implied;
    gm_interval_t source_area, output_area, peak_squared, mean_squared;
    size_t contour, segment;
    gm_interval_t parameter; /* source location of the lower bound, when positive */
    double fill_change_upper; /* nonzero-fill symmetric difference, square design units */
} gm_letter_report_t;

/* Input outlines and strings are borrowed only during compilation. A
 * successful handle owns the reopened and checked font. No file I/O. */
GM_API gm_typeface_t *gm_typeface_compile(const gm_typeface_options_t *options,
                                           const gm_letter_t *letters, size_t count, const gm_cancel_t *cancel);
GM_API void gm_typeface_free(gm_typeface_t *font);
/* The bytes and digest stay valid until the handle is released. */
GM_API const uint8_t *gm_typeface_data(const gm_typeface_t *font, size_t *size);
GM_API const char *gm_typeface_sha256(const gm_typeface_t *font);
/* Index 0 corresponds to GID 1. Reports are in increasing Unicode order. */
GM_API int gm_typeface_report(const gm_typeface_t *font, size_t index, gm_letter_report_t *out);

#ifdef __cplusplus
}
#endif
