#include <glyphometry/editor.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void require(int ok, const char *label) {
    if (!ok) {
        fprintf(stderr, "variation_join_c_test failed: %s (last_error: %s)\n", label, gm_last_error());
        exit(1);
    }
}

static int interval_equal(gm_interval_t a, gm_interval_t b) {
    return a.lower == b.lower && a.upper == b.upper;
}

static int join_equal(gm_variation_join_t a, gm_variation_join_t b) {
    return a.decision == b.decision && a.vertices == b.vertices && a.checked == b.checked &&
           interval_equal(a.parameter, b.parameter);
}

static void expect_failure(const gm_font_t *font, uint32_t gid, size_t contour, size_t seam,
                           const gm_interval_t *box, size_t count, size_t max_vertices,
                           const gm_cancel_t *cancel, const char *label) {
    const gm_variation_join_t sentinel_out = {99u, 123u, 45u, {-11.0, -7.0}};
    const gm_interval_t sentinel_witness = {-77.0, -66.0};
    const gm_interval_t sentinel_reference = {-55.0, -44.0};
    gm_variation_join_t out = sentinel_out;
    gm_interval_t witness = sentinel_witness;
    gm_interval_t reference = sentinel_reference;

    const int status = gm_font_check_join(font, gid, contour, seam, box, count, max_vertices,
                                          cancel, &out, &witness, &reference);
    require(status == 0 && *gm_last_error() != '\0', label);
    require(join_equal(out, sentinel_out), label);
    require(interval_equal(witness, sentinel_witness), label);
    require(interval_equal(reference, sentinel_reference), label);
}

int main(int argc, char **argv) {
    require(argc == 2 && argv[1] && argv[1][0] != '\0', "expected path to Raleway.ttf");

    gm_font_t *font = gm_font_open(argv[1]);
    require(font != NULL, "open Raleway.ttf");

    const size_t axis_count = gm_font_axis_count(font);
    require(axis_count == 1 && *gm_last_error() == '\0', "single variable axis");
    gm_axis_t axis;
    require(gm_font_axis(font, 0, &axis) == 1 && strcmp(axis.tag, "wght") == 0 &&
            axis.minimum == 100.0 && axis.maximum == 900.0, "wght axis [100, 900]");
    const size_t glyph_count = gm_font_glyph_count(font);
    require(glyph_count > 555, "glyph 555 within font inventory");

    const uint32_t gid = 555u;
    const size_t contour = 0u;
    const size_t seam = 1u;
    const gm_interval_t sentinel_w = {-77.0, -66.0};
    const gm_interval_t sentinel_r = {-55.0, -44.0};

    const gm_interval_t lo_box = {100.0, 100.0};
    gm_variation_join_t res;
    gm_interval_t witness = sentinel_w;
    gm_interval_t reference = sentinel_r;
    for (size_t i = 0; i < 2; ++i) {
        const double weight = i ? axis.maximum : axis.minimum;
        const gm_interval_t point = {weight, weight};
        require(gm_font_check_join(font, gid, contour, seam, &point, 1, 4096, NULL,
                                   &res, &witness, &reference) && !*gm_last_error(), "endpoint call");
        require(res.decision == GM_JOIN_MERGEABLE && res.vertices == 1 && res.checked == 1 &&
                res.parameter.lower == 0.5 && res.parameter.upper == 0.5, "endpoint merges at 1/2");
        require(interval_equal(witness, sentinel_w) && interval_equal(reference, sentinel_r),
                "merge leaves witness and reference unchanged");
    }
    /* Optional NULL witness and reference outputs on accept. */
    require(gm_font_check_join(font, gid, contour, seam, &lo_box, 1, 4096, NULL, &res, NULL, NULL) == 1 &&
            *gm_last_error() == '\0' && res.decision == GM_JOIN_MERGEABLE &&
            res.parameter.lower == 0.5 && res.parameter.upper == 0.5, "null witness/reference on accept");

    /* Full [100, 900] rejects GID 555 contour 0 seam 1 at an internal knot. */
    const gm_interval_t full_box = {100.0, 900.0};
    gm_variation_join_t full_res;
    witness = sentinel_w;
    reference = sentinel_r;
    require(gm_font_check_join(font, gid, contour, seam, &full_box, 1, 4096, NULL,
                               &full_res, &witness, &reference) == 1 &&
            *gm_last_error() == '\0', "full [100, 900] definitive outcome");
    require(full_res.decision == GM_JOIN_NOT_SUBDIVISION && full_res.vertices == 3 &&
            full_res.checked == 2 && witness.lower == 500 && witness.upper == 500,
            "the internal knot maps back to wght 500");
    require(interval_equal(reference, sentinel_r), "unused reference");
    gm_variation_join_t witness_res;
    require(gm_font_check_join(font, gid, contour, seam, &witness, 1, 4096, NULL,
                               &witness_res, NULL, NULL) && !*gm_last_error() &&
            witness_res.decision == GM_JOIN_NOT_SUBDIVISION, "replay witness");
    /* Optional NULL witness and reference outputs on rejection. */
    gm_variation_join_t full_null_res;
    require(gm_font_check_join(font, gid, contour, seam, &full_box, 1, 4096, NULL,
                               &full_null_res, NULL, NULL) == 1 &&
            *gm_last_error() == '\0' && join_equal(full_null_res, full_res),
            "null witness/reference on rejection");

    /* Pre-cancel token. */
    gm_cancel_t *cancel = gm_cancel_new();
    require(cancel != NULL, "create cancel token");
    require(gm_font_check_join(font, gid, contour, seam, &lo_box, 1, 4096, cancel, &res, NULL, NULL) == 1 &&
            *gm_last_error() == '\0' && res.decision == GM_JOIN_MERGEABLE,
            "uncancelled token succeeds");
    gm_cancel_request(cancel);
    expect_failure(font, gid, contour, seam, &full_box, 1, 4096, cancel, "pre-cancelled full box");
    require(strstr(gm_last_error(), "cancel") != NULL, "cancellation diagnostic");
    expect_failure(font, gid, contour, seam, &lo_box, 1, 4096, cancel, "pre-cancelled endpoint");
    gm_cancel_free(cancel);

    /* Vertex cap. */
    expect_failure(font, gid, contour, seam, &lo_box, 1, 0, NULL, "zero vertex cap");
    expect_failure(font, gid, contour, seam, &full_box, 1, 1, NULL, "vertex cap 1 on full box");
    if (full_res.checked > 2)
        expect_failure(font, gid, contour, seam, &full_box, 1, full_res.checked - 1, NULL,
                       "vertex cap below checked count");

    const gm_interval_t invalid[] = {
        {99, 900}, {nextafter(100, 0), 900}, {100, nextafter(900, 1000)}, {100, 901}, {0, 1000},
        {900, 100}, {401, 400}, {NAN, 400}, {400, NAN}, {-INFINITY, 400}, {400, INFINITY}
    };
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i)
        expect_failure(font, gid, contour, seam, &invalid[i], 1, 4096, NULL, "invalid axis range");

    expect_failure(font, UINT32_MAX, contour, seam, &lo_box, 1, 4096, NULL, "gid UINT32_MAX");
    if (glyph_count <= UINT32_MAX)
        expect_failure(font, (uint32_t)glyph_count, contour, seam, &lo_box, 1, 4096, NULL, "gid == glyph_count");
    expect_failure(font, gid, 999u, seam, &lo_box, 1, 4096, NULL, "contour out of range");
    expect_failure(font, gid, SIZE_MAX, seam, &lo_box, 1, 4096, NULL, "contour SIZE_MAX");
    expect_failure(font, gid, contour, 999u, &lo_box, 1, 4096, NULL, "seam out of range");
    expect_failure(font, gid, contour, SIZE_MAX, &lo_box, 1, 4096, NULL, "seam SIZE_MAX");

    const gm_interval_t two_boxes[2] = {{100.0, 900.0}, {100.0, 900.0}};

    expect_failure(NULL, gid, contour, seam, &lo_box, 1, 4096, NULL, "null font");
    expect_failure(font, gid, contour, seam, NULL, 1, 4096, NULL, "null box");
    expect_failure(font, gid, contour, seam, &lo_box, 0, 4096, NULL, "zero axis count");
    expect_failure(font, gid, contour, seam, two_boxes, 2, 4096, NULL, "extra axis count");
    expect_failure(font, gid, contour, seam, &lo_box, SIZE_MAX, 4096, NULL, "SIZE_MAX axis count");

    /* Null out preserves witness and reference. */
    witness = sentinel_w;
    reference = sentinel_r;
    require(gm_font_check_join(font, gid, contour, seam, &full_box, 1, 4096, NULL,
                               NULL, &witness, &reference) == 0 &&
            *gm_last_error() != '\0' &&
            interval_equal(witness, sentinel_w) && interval_equal(reference, sentinel_r),
            "null out preserves witness and reference");

    /* Overlapping output buffers are rejected without modifying outputs. */
    const gm_variation_join_t sentinel_out = {99u, 123u, 45u, {-11.0, -7.0}};
    gm_variation_join_t out = sentinel_out;
    witness = sentinel_w;
    reference = sentinel_r;
    require(gm_font_check_join(font, gid, contour, seam, &full_box, 1, 4096, NULL,
                               &out, &witness, &witness) == 0 &&
            *gm_last_error() != '\0' &&
            join_equal(out, sentinel_out) && interval_equal(witness, sentinel_w),
            "reject witness == reference");
    require(gm_font_check_join(font, gid, contour, seam, &full_box, 1, 4096, NULL,
                               &out, &out.parameter, &reference) == 0 &&
            *gm_last_error() != '\0' &&
            join_equal(out, sentinel_out) && interval_equal(reference, sentinel_r),
            "reject witness overlapping out");
    require(gm_font_check_join(font, gid, contour, seam, &full_box, 1, 4096, NULL,
                               &out, &witness, &out.parameter) == 0 &&
            *gm_last_error() != '\0' &&
            join_equal(out, sentinel_out) && interval_equal(witness, sentinel_w),
            "reject reference overlapping out");

    gm_font_free(font);
    return 0;
}
