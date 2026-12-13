#include <glyphometry/anchors.h>

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void require(int ok, const char *label) {
    if (!ok) {
        fprintf(stderr, "anchor test failed: %s (%s)\n", label, gm_last_error());
        exit(1);
    }
}

static int same(gm_xy_t p, double x, double y) {
    return p.x == x && p.y == y;
}

static void mixed_path(void) {
    gm_outline_t *outline = gm_outline_new(1000);
    gm_anchor_t a[] = {
        {{0, 0}, {0, 24}, {NAN, NAN}, 1},
        {{6, 3}, {NAN, NAN}, {12, 9}, 2},
        {{18, 3}, {12, 9}, {24, 15}, 3}
    };
    require(outline && gm_outline_append_anchors(outline, a, 3), "mixed path");
    a[0].incoming.y = -1;
    require(gm_outline_anchor_count(outline, 0) == 3, "one anchor per segment");
    gm_anchor_t result[4] = {0};
    result[3].degree = 7;
    require(gm_outline_read_anchors(outline, 0, GM_ANCHORS_EXACT, result, 4), "lossless read");
    require(result[0].degree == 1 && same(result[0].outgoing, 0, 0) && same(result[1].incoming, 6, 3),
            "canonical line handles");
    require(result[1].degree == 2 && same(result[1].outgoing, 12, 9) && same(result[2].incoming, 12, 9),
            "shared quadratic control");
    require(result[2].degree == 3 && same(result[2].outgoing, 24, 15) && same(result[0].incoming, 0, 24),
            "closing cubic keeps original input");
    require(result[3].degree == 7, "capacity beyond count left alone");
    require(gm_outline_read_anchors(outline, 0, GM_ANCHORS_CUBIC | GM_ANCHORS_EXACT, result, 3), "cubic read");
    require(result[0].degree == 3 && same(result[0].outgoing, 2, 1) && same(result[1].incoming, 4, 2),
            "line elevation at thirds");
    require(result[1].degree == 3 && same(result[1].outgoing, 10, 7) && same(result[2].incoming, 14, 7),
            "quadratic elevation");
    require(result[2].degree == 3 && same(result[2].outgoing, 24, 15) && same(result[0].incoming, 0, 24),
            "cubic unchanged");
    require(gm_outline_append_anchors(outline, result, 3) && gm_outline_contour_count(outline) == 2 &&
                gm_outline_read_anchors(outline, 1, 0, result, 3) && result[0].degree == 3 &&
                gm_outline_read_anchors(outline, 0, 0, result, 3) && result[0].degree == 1,
            "elevation leaves source intact");
    gm_outline_free(outline);
}

static void line(double x, double y, void *user) {
    size_t *count = user;
    require(*count < 2 && x == 9 && y == 3, "visitor coordinates");
    ++*count;
}

static void degeneracies(void) {
    gm_outline_t *outline = gm_outline_new(1000);
    const gm_anchor_t pair[] = {{{9, 3}, {0, 0}, {0, 0}, 1}, {{9, 3}, {0, 0}, {0, 0}, 1}};
    require(outline && gm_outline_append_anchors(outline, pair, 2), "insert coincident pair");
    const gm_path_sink_t sink = {.line_to = line};
    size_t count = 0;
    require(gm_outline_anchor_count(outline, 0) == 2 && gm_outline_visit(outline, &sink, &count) && count == 2,
            "preserve zero-length lines and closing edge");
    gm_anchor_t single = {{0.125, -0.25}, {4, 6}, {4, 6}, 2};
    require(gm_outline_append_anchors(outline, &single, 1) && gm_outline_anchor_count(outline, 1) == 1 &&
                gm_outline_read_anchors(outline, 1, GM_ANCHORS_EXACT, &single, 1) &&
                same(single.position, 0.125, -0.25) && same(single.incoming, 4, 6) && same(single.outgoing, 4, 6),
            "one quadratic returning to its start");
    single = (gm_anchor_t){{-5, 2}, {8, 7}, {4, 3}, 3};
    require(gm_outline_append_anchors(outline, &single, 1) &&
                gm_outline_read_anchors(outline, 2, 0, &single, 1) &&
                same(single.incoming, 8, 7) && same(single.outgoing, 4, 3), "one cubic with distinct handles");
    gm_outline_free(outline);
}

static void failed_read(const gm_outline_t *outline, size_t index, uint32_t flags, size_t capacity) {
    gm_anchor_t out[2];
    unsigned char before[sizeof out];
    memset(out, 0xa5, sizeof out);
    memcpy(before, out, sizeof out);
    require(!gm_outline_read_anchors(outline, index, flags, out, capacity) && *gm_last_error() &&
                memcmp(before, out, sizeof out) == 0, "failed read preserves buffer");
}

static void invalid_inputs(void) {
    gm_outline_t *outline = gm_outline_new(1000);
    gm_anchor_t pair[] = {{{0, 0}, {3, 6}, {0, 0}, 1}, {{6, 0}, {6, 0}, {3, 6}, 2}};
    require(outline && !gm_outline_append_anchors(NULL, pair, 2) &&
                !gm_outline_append_anchors(outline, NULL, 2) && !gm_outline_append_anchors(outline, pair, 0) &&
                !gm_outline_append_anchors(outline, pair, SIZE_MAX), "bad input arrays");
    require(gm_outline_append_anchors(outline, pair, 2), "seed contour");
    pair[1].degree = 0;
    require(!gm_outline_append_anchors(outline, pair, 2), "invalid zero degree");
    pair[1].degree = UINT32_MAX;
    require(!gm_outline_append_anchors(outline, pair, 2), "invalid large degree");
    pair[1].degree = 2;
    pair[0].incoming.x = 3.0000000000000004;
    require(!gm_outline_append_anchors(outline, pair, 2), "unequal closing handles");
    pair[1].degree = 3;
    pair[0].incoming.x = NAN;
    require(!gm_outline_append_anchors(outline, pair, 2), "nonfinite handle");
    pair[0].incoming.x = 3;
    pair[1].position.y = INFINITY;
    require(!gm_outline_append_anchors(outline, pair, 2) && gm_outline_contour_count(outline) == 1,
            "bad input leaves no partial contours");
    pair[1].position.y = 0;
    failed_read(NULL, 0, 0, 2);
    failed_read(outline, 0, 0, 1);
    failed_read(outline, 0, UINT32_MAX, 2);
    failed_read(outline, SIZE_MAX, 0, 2);
    require(!gm_outline_read_anchors(outline, 0, 0, NULL, 2) && !gm_outline_anchor_count(NULL, 0) &&
                !gm_outline_anchor_count(outline, 1) && *gm_last_error(), "invalid anchor queries");
    require(gm_outline_move_to(outline, 1, 2) && gm_outline_line_to(outline, 3, 4) &&
                !gm_outline_append_anchors(outline, pair, 2) && !gm_outline_anchor_count(outline, 0), "open contour");
    failed_read(outline, 0, 0, 2);
    require(gm_outline_close(outline) && gm_outline_anchor_count(outline, 1) == 2 && !*gm_last_error(),
            "failed append preserves builder state and success clears error");
    gm_outline_free(outline);
}

static void rounding(void) {
    gm_outline_t *outline = gm_outline_new(1000);
    gm_anchor_t pair[] = {{{0, 0}, {0, 0}, {1, 2}, 3}, {{1, 0}, {1, 3}, {0, 0}, 1}};
    require(outline && gm_outline_append_anchors(outline, pair, 2), "late inexact handle");
    failed_read(outline, 0, GM_ANCHORS_EXACT | GM_ANCHORS_CUBIC, 2);
    require(gm_outline_read_anchors(outline, 0, GM_ANCHORS_CUBIC, pair, 2) &&
                same(pair[1].outgoing, 2.0 / 3, 0) && same(pair[0].incoming, 1.0 / 3, 0),
            "allow rounded thirds");
    gm_outline_t *shift = gm_outline_transform(outline, 1, 0, 0, 1, 0x1p53, 0);
    require(shift != NULL, "translate by a large power of two");
    failed_read(shift, 0, GM_ANCHORS_EXACT, 2);
    require(gm_outline_read_anchors(shift, 0, 0, pair, 2), "allow rounding of a translated node");
    gm_outline_t *overflow = gm_outline_transform(shift, DBL_MAX, 0, 0, 1, 0, 0);
    require(overflow != NULL, "exact internal coordinate beyond binary64");
    failed_read(overflow, 0, 0, 2);
    gm_outline_free(overflow);
    gm_outline_free(shift);
    gm_outline_free(outline);
}

int main(void) {
    mixed_path();
    degeneracies();
    invalid_inputs();
    rounding();
    return 0;
}
